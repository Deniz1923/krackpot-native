#!/usr/bin/env python3
"""Build isolated geometry candidates and compare them in temperature-limited bursts."""
import argparse
import concurrent.futures
import datetime
import hashlib
import json
import math
import os
import re
import signal
from pathlib import Path
import statistics
import subprocess
import tempfile
import time

from benchmark_krackpot import parse_measurement, require_idle, save_report, power_state

ROOT=Path(__file__).resolve().parents[1]
CONFIGS=[(128,2),(128,4),(128,8),(64,2),(64,4),(64,8)]

def handle_termination(signum,frame):
    # Route controller termination through guarded_run/report cleanup.
    raise SystemExit(128+signum)

def parse_sensor(text):
    values=[float(x.strip()) for x in text.strip().split(',')]
    if len(values)!=3 or not all(math.isfinite(x) for x in values) or not 0<=values[0]<=120:
        raise ValueError('invalid GPU temperature telemetry')
    return dict(temperature=values[0],watts=values[1],clock_mhz=values[2])

def read_sensor():
    result=subprocess.run(['nvidia-smi','--query-gpu=temperature.gpu,power.draw,clocks.sm',
                           '--format=csv,noheader,nounits'],capture_output=True,text=True,check=True,timeout=1)
    return parse_sensor(result.stdout)

def check_temperature(sample,limit):
    temperature=sample['temperature']
    if not math.isfinite(temperature) or temperature>=limit:
        raise ValueError(f'GPU temperature cutoff reached: {temperature} C (limit {limit} C)')

def temperature_ceiling(text):
    values=[]
    for label in ('GPU Target Temperature(?: Specification)?','GPU Max Operating Temp'):
        match=re.search(label+r'\s*:\s*(\d+)\s*C',text)
        if match:values.append(int(match.group(1)))
    # Unavailable limits retain the conservative fallback. T.Limit offsets
    # are deliberately not interpreted as absolute temperatures.
    return min(values)-2 if values else 65

def guarded_run(command,cwd,limit,sensor=read_sensor,timeout=8,stop_after=None,process_group=False,process_check=None):
    samples=[sensor()];check_temperature(samples[-1],limit)
    with tempfile.TemporaryFile(mode='w+') as log:
        process=subprocess.Popen(command,cwd=cwd,stdout=log,stderr=subprocess.STDOUT,
                                 start_new_session=process_group)
        started=time.monotonic()
        stop_sent=False
        try:
            while process.poll() is None:
                if process_check is not None:process_check(process.pid)
                samples.append(sensor());check_temperature(samples[-1],limit)
                if stop_after is not None and not stop_sent and time.monotonic()-started>=stop_after:
                    process.send_signal(signal.SIGINT);stop_sent=True
                if time.monotonic()-started>timeout:raise ValueError('GPU child runtime limit exceeded')
                time.sleep(0.2)
            samples.append(sensor());check_temperature(samples[-1],limit)
            if process_check is not None:process_check(process.pid)
            log.seek(0);output=log.read()
            if process.returncode:raise ValueError(f'GPU child exited {process.returncode}:\n{output}')
            return dict(output=output,samples=samples,peak_c=max(s['temperature'] for s in samples))
        finally:
            if process_group:
                # A profiler is a launcher: its CUDA descendants can outlive it.
                # Only signal the dedicated session created for this run.
                # Defer cancellation until TERM/KILL/reaping have finished;
                # cancellation during the grace period must not strand CUDA.
                old_mask=signal.pthread_sigmask(signal.SIG_BLOCK,{signal.SIGTERM,signal.SIGINT})
                try:
                    try:os.killpg(process.pid,signal.SIGTERM)
                    except ProcessLookupError:pass
                    else:
                        time.sleep(0.5)
                        try:os.killpg(process.pid,signal.SIGKILL)
                        except ProcessLookupError:pass
                    process.wait(timeout=1)
                finally:signal.pthread_sigmask(signal.SIG_SETMASK,old_mask)
            elif process.poll() is None:
                process.terminate()
                try:process.wait(timeout=0.5)
                except subprocess.TimeoutExpired:
                    process.kill();process.wait(timeout=1)

def cool_down(start_c,limit,sensor=read_sensor):
    started=time.monotonic();last_print=0
    # An idle gap also avoids back-to-back bursts if the sensor updates slowly.
    while True:
        sample=sensor();check_temperature(sample,limit)
        elapsed=time.monotonic()-started
        if elapsed>=10 and sample['temperature']<=start_c:return sample
        if elapsed>180:raise ValueError('GPU did not cool sufficiently within three minutes; stopping tests')
        if elapsed-last_print>=10:
            print(f"Cooling: {sample['temperature']:.0f} C; waiting for <= {start_c} C",flush=True)
            last_print=elapsed
        time.sleep(1)

def configurations():
    return [dict(name=f'h{h}-g{g}',half=h,groups=g,
                 binary=str(ROOT/f'build-opt-h{h}-g{g}'/'krackpot_native')) for h,g in CONFIGS]

def build(config):
    folder=str(Path(config['binary']).parent)
    commands=[['cmake','-S',str(ROOT),'-B',folder,'-DCMAKE_BUILD_TYPE=Release',
               '-DCMAKE_CUDA_ARCHITECTURES=89','-DKRACKPOT_MAX_REGISTERS=96','-DBUILD_TESTING=OFF',
               f"-DKRACKPOT_BATCH_HALF={config['half']}",f"-DKRACKPOT_BATCHES_PER_THREAD={config['groups']}"],
              ['cmake','--build',folder,'-j2'],[config['binary'],'--selftest-cpu']]
    log=[]
    for command in commands:
        result=subprocess.run(command,capture_output=True,text=True,timeout=180)
        log.append(result.stdout+result.stderr)
        if result.returncode:raise ValueError(f"Build failed: {config['name']}\n{log[-1]}")
    (Path(folder)/'tuning-build.log').write_text('\n'.join(log))
    return config['name']

def main():
    signal.signal(signal.SIGTERM,handle_termination)
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-only',action='store_true',help='CPU compilation only; no NVIDIA queries or GPU workloads')
    parser.add_argument('--allow-gpu',action='store_true')
    parser.add_argument('--limit-c',type=int,default=85)
    parser.add_argument('--start-c',type=int,default=55)
    args=parser.parse_args()
    if not args.build_only and not args.allow_gpu:parser.error('--allow-gpu is required')
    if not 40<=args.start_c<args.limit_c<=95:parser.error('require 40<=start-c<limit-c<=95')
    configs=configurations()
    if args.build_only:
        with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
            for name in pool.map(build,configs):print(f'Built and CPU-verified: {name}',flush=True)
        return
    require_idle()
    specifications=subprocess.run(['nvidia-smi','-q','-d','TEMPERATURE'],capture_output=True,
                                  text=True,check=True,timeout=2).stdout
    requested_limit=args.limit_c
    args.limit_c=min(args.limit_c,temperature_ceiling(specifications))
    if args.start_c>=args.limit_c:parser.error('cooldown temperature must be below the device-derived cutoff')
    print(f'Temperature cutoff: {args.limit_c} C; cooldown: {args.start_c} C',flush=True)
    for config in configs:
        path=Path(config['binary'])
        if not path.is_file():parser.error('build candidates first with --build-only')
        config['sha256']=hashlib.sha256(path.read_bytes()).hexdigest()
    os.umask(0o077)
    folder=ROOT/'runs/benchmarks'/datetime.datetime.now(datetime.timezone.utc).strftime('thermal-tuning-%Y%m%dT%H%M%SZ')
    folder.mkdir(parents=True,exist_ok=False)
    report_path=folder/'report.json'
    report=dict(configurations=configs,cutoff_c=args.limit_c,start_c=args.start_c,burst_seconds=2,
                requested_cutoff_c=requested_limit,temperature_specifications=specifications,
                dispatch_keys=67108864,trials=[],correctness=[],complete=False,
                power_supply=power_state(),monitor='GPU core temperature, sampled approximately every 0.2 seconds; no clock/power/fan changes')
    save_report(report_path,report)
    print(f'Report: {report_path}',flush=True)
    try:
        with tempfile.TemporaryDirectory(prefix='krackpot-thermal-tuning-') as scratch:
            def run(config,test=False):
                require_idle();before=cool_down(args.start_c,args.limit_c);require_idle()
                print(f"{'Correctness' if test else '2-second benchmark'} {config['name']}, starting {before['temperature']:.0f} C",flush=True)
                command=[config['binary'],'--selftest'] if test else [config['binary'],'--benchmark','2','--benchmark-keys','67108864']
                report['active']=dict(name=config['name'],test=test,before=before)
                save_report(report_path,report)
                result=guarded_run(command,scratch,args.limit_c)
                record=dict(name=config['name'],**result)
                if not test:record.update(parse_measurement(result['output']))
                elif 'GPU pipeline selftest: all tests passed' not in result['output']:raise ValueError('Missing correctness success marker')
                report['correctness' if test else 'trials'].append(record)
                report.pop('active',None)
                save_report(report_path,report)
                if not test:print(f"  {record['mkeys_per_second']:.2f} Mkeys/s, peak {record['peak_c']:.0f} C",flush=True)
                require_idle()
            for config in configs:run(config,test=True)
            # Reverse second round to reduce systematic ordering/heat bias.
            for config in configs+list(reversed(configs)):run(config)
            medians={c['name']:statistics.median(t['mkeys_per_second'] for t in report['trials'] if t['name']==c['name']) for c in configs}
            report['screening_medians']=medians
            best=max(configs,key=lambda c:medians[c['name']]);baseline=configs[0]
            if best!=baseline and medians[best['name']]>medians[baseline['name']]*1.02:
                print(f"Confirming {best['name']} against baseline in ABBA order",flush=True)
                begin=len(report['trials'])
                for config in (baseline,best,best,baseline):run(config)
                recent=report['trials'][begin:]
                gains=[100*(recent[1]['mkeys_per_second']/recent[0]['mkeys_per_second']-1),
                       100*(recent[2]['mkeys_per_second']/recent[3]['mkeys_per_second']-1)]
                report['confirmation']=dict(candidate=best['name'],paired_gain_percent=gains)
            report['complete']=True
            print(json.dumps({k:report[k] for k in ('screening_medians','confirmation') if k in report},indent=2),flush=True)
    except BaseException as error:
        report['error']=f'{type(error).__name__}: {error}';raise
    finally:
        save_report(report_path,report)

if __name__=='__main__':main()
