#!/usr/bin/env python3
"""Profile one synthetic dispatch with Nsight Compute and temperature monitoring.

Requires a separately installed ncu CLI. Does not alter driver permissions,
clocks, power limits, or search progress. Administrative counters may require
running this whole controller under sudo (so it can also stop CUDA children).
"""
import argparse
import datetime
import hashlib
import os
from pathlib import Path
import signal
import subprocess
import tempfile

from benchmark_krackpot import build_configuration, parse_measurement, require_idle, save_report
from tune_kernel import ROOT, cool_down, guarded_run, handle_termination, temperature_ceiling


def find_counter_report(folder):
    # Nsight versions can export either plain or compressed report containers.
    for suffix in ('.ncu-repz','.ncu-rep'):
        path=folder/('kernel'+suffix)
        if path.is_file() and path.stat().st_size>0:return path
    raise ValueError(f'profiler did not produce a nonempty .ncu-rep or .ncu-repz report in {folder}')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ncu',type=Path,required=True)
    parser.add_argument('--binary',type=Path,default=ROOT/'build-reg96/krackpot_native')
    parser.add_argument('--analysis',choices=('basic','stalls'),default='basic')
    parser.add_argument('--allow-gpu',action='store_true')
    args=parser.parse_args()
    if not args.allow_gpu:parser.error('--allow-gpu is required')
    binary=args.binary.resolve(strict=True);ncu=args.ncu.resolve(strict=True)
    signal.signal(signal.SIGTERM,handle_termination)
    os.umask(0o077)
    os.environ['NV_COMPUTE_PROFILER_DISABLE_STOCK_FILE_DEPLOYMENT']='1'
    require_idle()
    specifications=subprocess.run(['nvidia-smi','-q','-d','TEMPERATURE'],capture_output=True,
                                  text=True,check=True,timeout=2).stdout
    limit=min(85,temperature_ceiling(specifications))
    if limit<=55:raise ValueError('device cutoff is below the cooldown temperature')
    for parent in (ROOT/'runs',ROOT/'runs/profiles'):
        try:parent.mkdir()
        except FileExistsError:pass
        else:
            if os.geteuid()==0 and 'SUDO_UID' in os.environ and 'SUDO_GID' in os.environ:
                os.chown(parent,int(os.environ['SUDO_UID']),int(os.environ['SUDO_GID']))
    folder=ROOT/'runs/profiles'/datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S.%fZ')
    folder.mkdir(parents=True,exist_ok=False)
    report_path=folder/'report.json'
    report=dict(binary=str(binary),binary_sha256=hashlib.sha256(binary.read_bytes()).hexdigest(),
                configuration=build_configuration(binary),analysis=args.analysis,cutoff_c=limit,
                temperature_specifications=specifications,complete=False)
    save_report(report_path,report)
    print(f'Report: {report_path}\nCutoff: {limit} C; cooldown: 55 C',flush=True)
    try:
        version=subprocess.run([str(ncu),'--version'],capture_output=True,text=True,check=True,timeout=5)
        report['profiler_version']=version.stdout
        before=cool_down(55,limit);require_idle()
        # 64M keys take much longer than 0.01s on this GPU: one dispatch,
        # then the native benchmark verifies the known synthetic hit and exits.
        # Kernel replay can execute it multiple times to gather the counters.
        command=[str(ncu),'--clock-control','none','--cache-control','none',
                 '--replay-mode','kernel','--launch-count','1','--target-processes','application-only',
                 '--kernel-name-base','function','--kernel-name','search_kernel',
                 '--export',str(folder/'kernel'),'--force-overwrite']
        if args.analysis=='basic':command+=['--set','basic']
        else:
            for section in ('SchedulerStats','WarpStateStats','MemoryWorkloadAnalysis','ComputeWorkloadAnalysis'):
                command+=['--section',section]
        command += [str(binary),'--benchmark','0.01','--benchmark-keys','67108864']
        report.update(command=command,before=before)
        save_report(report_path,report)
        with tempfile.TemporaryDirectory(prefix='krackpot-profile-') as scratch:
            result=guarded_run(command,scratch,limit,timeout=45,process_group=True)
        report.update(result=result,measurement=parse_measurement(result['output']))
        if report['measurement']['batches']!=1:raise ValueError('expected exactly one validated synthetic dispatch')
        report['counter_report']=str(find_counter_report(folder))
        report['complete']=True
        print(result['output'],flush=True)
        print(f"Sampled peak: {result['peak_c']:.0f} C. Profiling time is not normal search throughput.",flush=True)
    except BaseException as error:
        report['error']=f'{type(error).__name__}: {error}'
        raise
    finally:
        save_report(report_path,report)
        # A scoped sudo run should leave its newly created reports readable by
        # the invoking user. Never recurse into existing search directories.
        if os.geteuid()==0 and 'SUDO_UID' in os.environ and 'SUDO_GID' in os.environ:
            uid,gid=int(os.environ['SUDO_UID']),int(os.environ['SUDO_GID'])
            for path in folder.rglob('*'):os.chown(path,uid,gid,follow_symlinks=False)
            os.chown(folder,uid,gid)


if __name__=='__main__':main()
