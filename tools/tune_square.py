#!/usr/bin/env python3
"""Validate and compare generic/specialized squaring in thermally bounded GPU bursts."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import statistics
import struct
import subprocess
import sys
import tempfile

from benchmark_krackpot import require_idle,save_report,parse_measurement,build_configuration
from tune_kernel import guarded_run,cool_down,temperature_ceiling,handle_termination
from verify_kernel_resume import resume_directory

ROOT=Path(__file__).resolve().parents[1]

def main():
    signal.signal(signal.SIGTERM,handle_termination)
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--allow-gpu',action='store_true')
    args=parser.parse_args()
    if not args.allow_gpu:parser.error('--allow-gpu is required')
    require_idle()
    specs=subprocess.run(['nvidia-smi','-q','-d','TEMPERATURE'],capture_output=True,text=True,check=True,timeout=2).stdout
    limit=min(85,temperature_ceiling(specs))
    if limit<=55:parser.error('device cutoff is below the cooldown target')
    configs={}
    for name in ('baseline','specialized'):
        binary=ROOT/f'build-square-{name}/krackpot_native'
        configs[name]=dict(path=str(binary),sha256=hashlib.sha256(binary.read_bytes()).hexdigest(),
                           configuration=build_configuration(binary))
        expected=dict(KRACKPOT_MAX_REGISTERS='96',KRACKPOT_BATCH_HALF='128',KRACKPOT_BATCHES_PER_THREAD='4',
                      KRACKPOT_SPECIALIZED_SQUARE='ON' if name=='specialized' else 'OFF')
        if any(configs[name]['configuration'].get(k)!=v for k,v in expected.items()):parser.error('unexpected candidate build configuration')
        configs[name]['arithmetic_test_sha256']=hashlib.sha256((binary.parent/'test_square_gpu').read_bytes()).hexdigest()
    os.umask(0o077)
    folder=ROOT/'runs/benchmarks'/datetime.datetime.now(datetime.timezone.utc).strftime('square-tuning-%Y%m%dT%H%M%SZ')
    folder.mkdir(parents=True,exist_ok=False);path=folder/'report.json'
    report=dict(configurations=configs,cutoff_c=limit,burst_seconds=2,dispatch_keys=67108864,
                tests=[],trials=[],resume=[],complete=False)
    save_report(path,report);print(f'Report: {path}; temperature cutoff {limit} C',flush=True)
    sys.path.insert(0,str(ROOT/'tests'))
    from test_square import cases,P
    values=cases();vectors=folder/'vectors.bin'
    with vectors.open('wb') as f:
        f.write(struct.pack('<I',len(values)))
        for a in values:
            inverse=pow(a%P,-1,P) if a%P else 0
            f.write(a.to_bytes(32,'little')+(a*a).to_bytes(64,'little')+
                    pow(a,2,P).to_bytes(32,'little')+inverse.to_bytes(32,'little'))
    report['vectors']=dict(count=len(values),sha256=hashlib.sha256(vectors.read_bytes()).hexdigest())
    try:
        with tempfile.TemporaryDirectory(prefix='krackpot-square-benchmark-') as scratch:
            def run(name,kind):
                require_idle();before=cool_down(55,limit);require_idle()
                binary=Path(configs[name]['path'])
                command=([str(binary.parent/'test_square_gpu'),'--allow-gpu',str(vectors)] if kind=='vectors'
                         else [str(binary),'--selftest'] if kind=='pipeline'
                         else [str(binary),'--benchmark','2','--benchmark-keys','67108864'])
                report['active']=dict(name=name,kind=kind,before=before);save_report(path,report)
                print(f'{kind}: {name}, starting {before["temperature"]:.0f} C',flush=True)
                result=guarded_run(command,scratch,limit)
                record=dict(name=name,kind=kind,**result)
                if kind=='benchmark':record.update(parse_measurement(result['output']))
                elif kind=='pipeline' and 'GPU pipeline selftest: all tests passed' not in result['output']:raise ValueError('missing pipeline success')
                elif kind=='vectors' and f'GPU arithmetic: {len(values)} ' not in result['output']:raise ValueError('missing vector success')
                report['trials' if kind=='benchmark' else 'tests'].append(record)
                report.pop('active',None);save_report(path,report);require_idle()
                if kind=='benchmark':print(f"  {record['mkeys_per_second']:.2f} Mkeys/s; peak {record['peak_c']:.0f} C",flush=True)
                else:print(f"  passed; peak {record['peak_c']:.0f} C",flush=True)
            run('specialized','vectors')
            for name in ('baseline','specialized'):run(name,'pipeline')
            for name in ('baseline','specialized','specialized','baseline','baseline','specialized','specialized','baseline'):
                run(name,'benchmark')
        trials=report['trials'];gains=[]
        for i in range(0,8,2):
            pair={t['name']:t['mkeys_per_second'] for t in trials[i:i+2]}
            gains.append(100*(pair['specialized']/pair['baseline']-1))
        medians={n:statistics.median(t['mkeys_per_second'] for t in trials if t['name']==n) for n in configs}
        report['summary']=dict(median_mkeys_per_second=medians,paired_gain_percent=gains,
                               median_paired_gain_percent=statistics.median(gains),wins=sum(g>0 for g in gains))
        if all(g>0 for g in gains) and statistics.median(gains)>2:
            with resume_directory(path,report) as scratch:
                previous=None
                for name in ('baseline','specialized'):
                    require_idle();cool_down(55,limit);require_idle()
                    print(f'Resume check: {name}',flush=True)
                    result=guarded_run([configs[name]['path'],'--shuffle'],scratch,limit,stop_after=2)
                    record=dict(name=name,**result);report['resume'].append(record);save_report(path,report)
                    if (scratch/'solution.txt').exists():raise ValueError('Puzzle solution found; preserved beside report')
                    lines=(scratch/'search-progress.dat').read_text().splitlines()
                    if lines[0]!='KRACKPOT_PROGRESS_V3' or int(lines[6])!=32:raise ValueError('invalid resume format')
                    count=(int(lines[7],16)<<32)+int(lines[8],16)
                    match=re.search(r'Total checked this session: (\d+)',result['output'])
                    if not match or int(match.group(1))<=0:raise ValueError('no committed resume work')
                    if previous:
                        old,old_count=previous
                        expected=f'saved permutation position {int(old[7],16)}, offset {int(old[8],16)}'
                        if lines[5]!=old[5] or expected not in result['output'] or count-old_count!=int(match.group(1)):
                            raise ValueError('cross-build resume mismatch')
                    elif count!=int(match.group(1)):raise ValueError('first committed count mismatch')
                    previous=(lines,count);record['committed_keys']=count;save_report(path,report)
                report['resume_passed']=True
        report['complete']=True;print(json.dumps(report['summary'],indent=2),flush=True)
    except BaseException as error:
        report['error']=f'{type(error).__name__}: {error}';raise
    finally:save_report(path,report)

if __name__=='__main__':main()
