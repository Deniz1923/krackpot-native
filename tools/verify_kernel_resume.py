#!/usr/bin/env python3
"""Temperature-limited resume check from baseline geometry to a measured candidate."""
import argparse
import contextlib
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile

from benchmark_krackpot import require_idle,save_report,sync_directory
from tune_kernel import guarded_run,cool_down,read_sensor,temperature_ceiling
import subprocess

@contextlib.contextmanager
def resume_directory(result_path,report):
    # No TemporaryDirectory finalizer: a failed backup must retain its source.
    scratch=Path(tempfile.mkdtemp(prefix='krackpot-geometry-resume-'))
    report['scratch_directory']=str(scratch);save_report(result_path,report)
    try:yield scratch
    finally:
        if (scratch/'solution.txt').exists():
            try:
                with (scratch/'solution.txt').open('rb') as source:
                    with (result_path.parent/'found-during-resume.txt').open('xb') as target:
                        shutil.copyfileobj(source,target);target.flush();os.fsync(target.fileno())
                sync_directory(result_path.parent)
            except BaseException as error:
                report['preserved_scratch']=str(scratch)
                raise RuntimeError(f'Solution backup failed; original retained in {scratch}') from error
        shutil.rmtree(scratch)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report',type=Path)
    parser.add_argument('--allow-gpu',action='store_true')
    args=parser.parse_args()
    if not args.allow_gpu:parser.error('--allow-gpu is required')
    data=json.loads(args.report.read_text())
    if not data.get('complete') or not data.get('confirmation'):parser.error('completed comparison and confirmation required')
    configs={c['name']:c for c in data['configurations']}
    candidate=configs[data['confirmation']['candidate']]
    if min(data['confirmation']['paired_gain_percent'])<=0:parser.error('candidate did not win both confirmation pairs')
    report=dict(runs=[],complete=False)
    result_path=args.report.parent/'resume-verification.json'
    if result_path.exists():parser.error('verification report already exists')
    os.umask(0o077)
    specs=subprocess.run(['nvidia-smi','-q','-d','TEMPERATURE'],capture_output=True,text=True,check=True,timeout=2).stdout
    limit=min(data['cutoff_c'],temperature_ceiling(specs))
    report['cutoff_c']=limit
    save_report(result_path,report)
    try:
        with resume_directory(result_path,report) as scratch:
                previous=None
                for config in (configs['h128-g2'],candidate):
                    binary=Path(config['binary'])
                    if hashlib.sha256(binary.read_bytes()).hexdigest()!=config['sha256']:raise ValueError('candidate binary changed since benchmark')
                    require_idle();cool_down(data['start_c'],limit);require_idle()
                    print(f"Resume verification {config['name']}, starting {read_sensor()['temperature']:.0f} C",flush=True)
                    result=guarded_run([str(binary),'--shuffle'],scratch,limit,stop_after=2)
                    record=dict(name=config['name'],**result);report['runs'].append(record);save_report(result_path,report)
                    if (scratch/'solution.txt').exists():raise ValueError('Puzzle solution found during test; preserved beside verification report')
                    lines=(scratch/'search-progress.dat').read_text().splitlines()
                    if lines[0]!='KRACKPOT_PROGRESS_V3' or int(lines[6])!=32:raise ValueError('invalid resume state')
                    count=(int(lines[7],16)<<32)+int(lines[8],16)
                    match=re.search(r'Total checked this session: (\d+)',result['output'])
                    if not match or int(match.group(1))<=0:raise ValueError('no completed GPU work')
                    tested=int(match.group(1))
                    if previous:
                        old,old_count=previous
                        expected=f'saved permutation position {int(old[7],16)}, offset {int(old[8],16)}'
                        if lines[5]!=old[5] or expected not in result['output'] or count-old_count!=tested:
                            raise ValueError('resume seed/position/committed work mismatch')
                    elif count!=tested:raise ValueError('initial committed work mismatch')
                    previous=(lines,count);record['committed_keys']=count;save_report(result_path,report)
                    require_idle()
                report['complete']=True
                print(f"Cross-geometry resume passed; peak {max(r['peak_c'] for r in report['runs']):.0f} C",flush=True)
    except BaseException as error:
        report['error']=f'{type(error).__name__}: {error}';raise
    finally:save_report(result_path,report)

if __name__=='__main__':
    import signal
    from tune_kernel import handle_termination
    signal.signal(signal.SIGTERM,handle_termination)
    main()
