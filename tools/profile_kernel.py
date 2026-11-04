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
import sys
import tempfile

from benchmark_krackpot import build_configuration, parse_measurement, require_idle, save_report, competing_processes
from tune_kernel import ROOT, cool_down, guarded_run, handle_termination, temperature_ceiling
from optimization_suite import require_ac,ac_sensor,source_fingerprint


def find_counter_report(folder):
    # Nsight versions can export either plain or compressed report containers.
    for suffix in ('.ncu-repz','.ncu-rep'):
        path=folder/('kernel'+suffix)
        if path.is_file() and path.stat().st_size>0:return path
    raise ValueError(f'profiler did not produce a nonempty .ncu-rep or .ncu-repz report in {folder}')


def verify_profiler_ownership(pgid,rows=None,get_group=os.getpgid):
    if rows is None:
        rows=subprocess.run(['nvidia-smi','--query-compute-apps=pid,used_gpu_memory',
                             '--format=csv,noheader,nounits'],capture_output=True,text=True,
                            check=True,timeout=1).stdout
    for row in competing_processes(rows):
        try:owned=get_group(int(row.split(',')[0]))==pgid
        except (ValueError,OSError):owned=False
        if not owned:raise ValueError(f'competing CUDA client detected during profiling: {row}')


def profile_command(ncu,binary,folder,analysis):
    keys=4194304 if analysis in ('source','software') else 67108864
    command=[str(ncu),'--clock-control','none','--cache-control','none',
             '--replay-mode','kernel','--launch-count','1','--target-processes','application-only',
             '--kernel-name-base','function','--kernel-name','search_kernel',
             '--export',str(folder/'kernel'),'--force-overwrite']
    if analysis=='basic':command+=['--set','basic']
    elif analysis=='stalls':
        for section in ('SchedulerStats','WarpStateStats','MemoryWorkloadAnalysis','ComputeWorkloadAnalysis'):
            command+=['--section',section]
    elif analysis in ('source','software'):
        metrics='inst_executed,thread_inst_executed_true'
        if analysis=='source':metrics+=',smsp__pcsamp_sample_count,group:smsp__pcsamp_warp_stall_reasons_not_issued'
        command+=['--metrics',metrics,'--warp-sampling-max-passes','1']
    else:raise ValueError('unknown profiling analysis')
    # Even the smaller dispatch takes >1ms on this GPU. Instrumentation can
    # replay it and add substantial time; the solver still validates one hit.
    command += [str(binary),'--benchmark','0.001','--benchmark-keys',str(keys)]
    return command,keys


def profile_bundle(ncu,binary):
    # Each child owns its guarded profiler session and performs a fresh
    # cooldown. A failed measurement prevents all later GPU launches.
    for analysis in ('basic','stalls','source'):
        command=[sys.executable,str(Path(__file__).resolve()),'--ncu',str(ncu),
                 '--binary',str(binary),'--analysis',analysis,'--allow-gpu']
        child=subprocess.Popen(command)
        try:
            result=child.wait()
            if result:raise subprocess.CalledProcessError(result,command)
        finally:
            # Forward cancellation to the child controller, which cleans its
            # own dedicated ncu/CUDA process group before exiting. Defer a
            # second cancellation until that handoff has completed.
            mask=signal.pthread_sigmask(signal.SIG_BLOCK,{signal.SIGTERM,signal.SIGINT})
            try:
                if child.poll() is None:
                    child.terminate();child.wait(timeout=10)
            finally:signal.pthread_sigmask(signal.SIG_SETMASK,mask)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ncu',type=Path,required=True)
    parser.add_argument('--binary',type=Path,default=ROOT/'build-reg96/krackpot_native')
    parser.add_argument('--analysis',choices=('basic','stalls','source','software','all'),default='basic')
    parser.add_argument('--allow-gpu',action='store_true')
    args=parser.parse_args()
    if not args.allow_gpu:parser.error('--allow-gpu is required')
    binary=args.binary.resolve(strict=True);ncu=args.ncu.resolve(strict=True)
    signal.signal(signal.SIGTERM,handle_termination)
    if args.analysis=='all':profile_bundle(ncu,binary);return
    os.umask(0o077)
    os.environ['LC_ALL']='C'
    os.environ['NV_COMPUTE_PROFILER_DISABLE_STOCK_FILE_DEPLOYMENT']='1'
    require_ac()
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
                temperature_specifications=specifications,source_sha256=source_fingerprint(ROOT),complete=False)
    save_report(report_path,report)
    print(f'Report: {report_path}\nCutoff: {limit} C; cooldown: 55 C',flush=True)
    try:
        version=subprocess.run([str(ncu),'--version'],capture_output=True,text=True,check=True,timeout=5)
        report['profiler_version']=version.stdout
        sensor=ac_sensor()
        before=cool_down(55,limit,sensor=sensor);require_ac();require_idle()
        command,keys=profile_command(ncu,binary,folder,args.analysis)
        report.update(command=command,before=before,dispatch_keys=keys)
        save_report(report_path,report)
        with tempfile.TemporaryDirectory(prefix='krackpot-profile-') as scratch:
            result=guarded_run(command,scratch,limit,timeout=45,process_group=True,sensor=sensor,
                               process_check=verify_profiler_ownership)
        require_ac();require_idle()
        report.update(result=result,measurement=parse_measurement(result['output']))
        if report['measurement']['batches']!=1:raise ValueError('expected exactly one validated synthetic dispatch')
        report['counter_report']=str(find_counter_report(folder))
        for page,filename in (('details','details.txt'),('raw','counters.csv')):
            with (folder/filename).open('w') as f:
                export=[str(ncu),'--import',report['counter_report'],'--page',page]
                if page=='raw':export+=['--csv']
                subprocess.run(export,stdout=f,stderr=subprocess.STDOUT,check=True,timeout=30)
        if args.analysis in ('source','software'):
            source_metrics='inst_executed,thread_inst_executed_true'
            if args.analysis=='source':source_metrics+=',smsp__pcsamp_sample_count,group:smsp__pcsamp_warp_stall_reasons_not_issued'
            with (folder/'source.csv').open('w') as f:
                subprocess.run([str(ncu),'--import',report['counter_report'],'--page','source',
                                '--print-source','cuda,sass','--csv','--metrics',source_metrics],
                               stdout=f,stderr=subprocess.STDOUT,check=True,timeout=30)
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
