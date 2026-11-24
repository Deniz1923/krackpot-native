#!/usr/bin/env python3
"""Prepare on CPU; compare isolated CUDA optimization candidates on AC power."""
import argparse
import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import re
import signal
import statistics
import struct
import subprocess
import sys
import tempfile

from benchmark_krackpot import save_report,parse_measurement,require_idle,competing_processes
from tune_kernel import guarded_run,cool_down,read_sensor,temperature_ceiling,handle_termination
from verify_kernel_resume import resume_directory

ROOT=Path(__file__).resolve().parents[1]
PREPARED=ROOT/'runs/optimization-suite/prepared.json'
DEFAULTS=dict(KRACKPOT_MAX_REGISTERS='96',KRACKPOT_BATCH_HALF='128',
              KRACKPOT_BATCHES_PER_THREAD='4',KRACKPOT_SPECIALIZED_SQUARE='OFF',
              KRACKPOT_SHA_VARIANT='0',KRACKPOT_RIPEMD_UNROLL='16',
              KRACKPOT_HASH_NOINLINE='OFF',KRACKPOT_MUL_COMPACT='OFF',KRACKPOT_BLOCK_SIZE='64',
              KRACKPOT_MUL_COLUMN='OFF',KRACKPOT_REDUCE_FUSED='OFF',KRACKPOT_MUL_PTX='0',
              KRACKPOT_SHA_NOINLINE='OFF',KRACKPOT_RIPEMD_NOINLINE='OFF',KRACKPOT_INVERSE_NOINLINE='OFF',
              KRACKPOT_SHA_SCHEDULE='0',KRACKPOT_RIPEMD_SCHEDULE='0',KRACKPOT_POINT_SHARED='OFF',
              KRACKPOT_RIPEMD_EARLY='OFF',KRACKPOT_PACK_PRMT='OFF',
              KRACKPOT_TABLE_PLACEMENT='0',KRACKPOT_FULL_BATCH_FAST='OFF',
              KRACKPOT_HASH_REG_ABI='OFF',KRACKPOT_WINDOWED_INIT='OFF',
              KRACKPOT_REDUCE_PTX='OFF',KRACKPOT_LAZY_MOD='OFF',KRACKPOT_INV_SAFEGCD='OFF',
              KRACKPOT_HASH_FMA='0',
              KRACKPOT_REDUCE_SCHEDULE='0',KRACKPOT_INVERSE_COMPACT='OFF',
              KRACKPOT_ADD_PTX='OFF',KRACKPOT_REDUCE_COMPACT='OFF',KRACKPOT_SQUARE_PTX='0',
              KRACKPOT_SPLIT_KERNELS='OFF',KRACKPOT_SPLIT_BUFFER_KEYS='33554432',
              KRACKPOT_HASH_BLOCK_SIZE='128',KRACKPOT_HASH_MAX_REGISTERS='64',
              KRACKPOT_HASH_KEYS_PER_THREAD='1')

def now():return datetime.datetime.now(datetime.timezone.utc).isoformat()
def file_hash(path):return hashlib.sha256(path.read_bytes()).hexdigest()

def source_fingerprint(root):
    paths=[root/'CMakeLists.txt']
    for directory in ('include','src','tools','tests'):
        paths.extend(p for p in (root/directory).rglob('*') if p.suffix in ('.h','.c','.cu','.py'))
    h=hashlib.sha256()
    for p in sorted(set(paths)):
        if p.is_file():h.update(str(p.relative_to(root)).encode()+b'\0'+p.read_bytes()+b'\0')
    return h.hexdigest()

def candidates(batch='original'):
    if batch=='fma-offload':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',
                               KRACKPOT_MUL_PTX='3',KRACKPOT_SQUARE_PTX='3',
                               KRACKPOT_RIPEMD_SCHEDULE='3',KRACKPOT_ADD_PTX='ON',
                               KRACKPOT_REDUCE_COMPACT='ON',KRACKPOT_INV_SAFEGCD='ON')
        variants=[('baseline',{}),
                  ('fma-shr-add',dict(KRACKPOT_HASH_FMA='1')),
                  ('fma-all-add',dict(KRACKPOT_HASH_FMA='2')),
                  ('fma-rot-light',dict(KRACKPOT_HASH_FMA='3')),
                  ('fma-rot-heavy',dict(KRACKPOT_HASH_FMA='4'))]
        return [dict(name=n,build_tag='fma-offload-'+n,flags=baseline|f) for n,f in variants]
    if batch=='safegcd-opt':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',
                               KRACKPOT_MUL_PTX='3',KRACKPOT_SQUARE_PTX='3',
                               KRACKPOT_RIPEMD_SCHEDULE='3',KRACKPOT_ADD_PTX='ON',
                               KRACKPOT_REDUCE_COMPACT='ON',KRACKPOT_INV_SAFEGCD='ON')
        variants=[('baseline',{}),
                  ('lazy-mod',dict(KRACKPOT_LAZY_MOD='ON')),
                  ('half64',dict(KRACKPOT_BATCH_HALF='64')),
                  ('half64-g8',dict(KRACKPOT_BATCH_HALF='64',KRACKPOT_BATCHES_PER_THREAD='8')),
                  ('half32-g8',dict(KRACKPOT_BATCH_HALF='32',KRACKPOT_BATCHES_PER_THREAD='8'))]
        return [dict(name=n,build_tag='safegcd-opt-'+n,flags=baseline|f) for n,f in variants]
    if batch=='int32-opt':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',
                               KRACKPOT_MUL_PTX='3',KRACKPOT_SQUARE_PTX='3',
                               KRACKPOT_RIPEMD_SCHEDULE='3',KRACKPOT_ADD_PTX='ON',
                               KRACKPOT_REDUCE_COMPACT='ON')
        variants=[('baseline',{}),
                  ('safegcd',dict(KRACKPOT_INV_SAFEGCD='ON')),
                  ('reduce-ptx',dict(KRACKPOT_REDUCE_PTX='ON')),
                  ('lazy-mod',dict(KRACKPOT_LAZY_MOD='ON'))]
        return [dict(name=n,build_tag='int32-opt-'+n,flags=baseline|f) for n,f in variants]
    if batch=='kernel-opt':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',
                               KRACKPOT_MUL_PTX='3',KRACKPOT_SQUARE_PTX='3',
                               KRACKPOT_RIPEMD_SCHEDULE='3',KRACKPOT_ADD_PTX='ON',
                               KRACKPOT_REDUCE_COMPACT='ON')
        variants=[('baseline',{}),
                  ('restrict-hoist',dict(KRACKPOT_TABLE_PLACEMENT='1')),
                  ('const-tables',dict(KRACKPOT_TABLE_PLACEMENT='2')),
                  ('full-batch',dict(KRACKPOT_FULL_BATCH_FAST='ON')),
                  ('hash-reg-abi',dict(KRACKPOT_HASH_REG_ABI='ON')),
                  ('windowed-init',dict(KRACKPOT_WINDOWED_INIT='ON'))]
        return [dict(name=n,build_tag='kernel-opt-'+n,flags=baseline|f) for n,f in variants]
    if batch=='geometry-ptx':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',
                               KRACKPOT_MUL_PTX='3',KRACKPOT_SQUARE_PTX='3',
                               KRACKPOT_RIPEMD_SCHEDULE='3',KRACKPOT_ADD_PTX='ON',
                               KRACKPOT_REDUCE_COMPACT='ON')
        variants=[('baseline',{}),
                  ('reg80',dict(KRACKPOT_MAX_REGISTERS='80')),
                  ('reg128',dict(KRACKPOT_MAX_REGISTERS='128')),
                  ('reg0',dict(KRACKPOT_MAX_REGISTERS='0')),
                  ('half64',dict(KRACKPOT_BATCH_HALF='64')),
                  ('half256',dict(KRACKPOT_BATCH_HALF='256')),
                  ('batches2',dict(KRACKPOT_BATCHES_PER_THREAD='2')),
                  ('batches8',dict(KRACKPOT_BATCHES_PER_THREAD='8')),
                  ('block128',dict(KRACKPOT_BLOCK_SIZE='128'))]
        return [dict(name=n,build_tag='geom-ptx-'+n,flags=baseline|f) for n,f in variants]
    if batch=='ripemd-early':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',
                               KRACKPOT_MUL_PTX='3',KRACKPOT_SQUARE_PTX='3',
                               KRACKPOT_RIPEMD_SCHEDULE='3',KRACKPOT_ADD_PTX='ON',
                               KRACKPOT_REDUCE_COMPACT='ON')
        return [dict(name='baseline',build_tag='ripemd-early-baseline',flags=baseline),
                dict(name='ripemd-early',build_tag='ripemd-early-cand',flags=baseline|dict(KRACKPOT_RIPEMD_EARLY='ON'))]
    if batch=='hash-opt':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',
                               KRACKPOT_MUL_PTX='3',KRACKPOT_SQUARE_PTX='3',
                               KRACKPOT_RIPEMD_SCHEDULE='3',KRACKPOT_ADD_PTX='ON',
                               KRACKPOT_REDUCE_COMPACT='ON')
        variants=[('baseline',{}),
                  ('sha-const',dict(KRACKPOT_SHA_SCHEDULE='3')),
                  ('ripemd-early',dict(KRACKPOT_RIPEMD_EARLY='ON')),
                  ('pack-prmt',dict(KRACKPOT_PACK_PRMT='ON')),
                  ('all-three',dict(KRACKPOT_SHA_SCHEDULE='3',KRACKPOT_RIPEMD_EARLY='ON',KRACKPOT_PACK_PRMT='ON'))]
        return [dict(name=n,build_tag='hash-opt-'+n,flags=baseline|f) for n,f in variants]
    if batch=='square-ptx':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',
                               KRACKPOT_MUL_PTX='3',KRACKPOT_RIPEMD_SCHEDULE='3',
                               KRACKPOT_ADD_PTX='ON',KRACKPOT_REDUCE_COMPACT='ON')
        variants=[('baseline',{}),('square-auto',dict(KRACKPOT_SQUARE_PTX='1')),
                  ('square-noinline',dict(KRACKPOT_SQUARE_PTX='2')),
                  ('square-inline',dict(KRACKPOT_SQUARE_PTX='3'))]
        return [dict(name=n,build_tag='square-ptx-'+n,flags=baseline|f) for n,f in variants]
    if batch=='field-ptx':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',
                               KRACKPOT_MUL_PTX='3',KRACKPOT_RIPEMD_SCHEDULE='3')
        variants=[('baseline',{}),('add-ptx',dict(KRACKPOT_ADD_PTX='ON')),
                  ('reduce-compact',dict(KRACKPOT_REDUCE_COMPACT='ON')),
                  ('both',dict(KRACKPOT_ADD_PTX='ON',KRACKPOT_REDUCE_COMPACT='ON'))]
        return [dict(name=n,build_tag='field-ptx-'+n,flags=baseline|f) for n,f in variants]
    if batch=='ripemd-const':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',KRACKPOT_MUL_PTX='3')
        variants=[('baseline',{}),('const-tables',dict(KRACKPOT_RIPEMD_SCHEDULE='2')),
                  ('const-interleaved',dict(KRACKPOT_RIPEMD_SCHEDULE='3')),
                  ('const-split-lanes',dict(KRACKPOT_RIPEMD_SCHEDULE='4'))]
        return [dict(name=n,build_tag='ripemd-const-'+n,flags=baseline|f) for n,f in variants]
    if batch=='split-kernels':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',KRACKPOT_MUL_PTX='3')
        split=baseline|dict(KRACKPOT_SPLIT_KERNELS='ON')
        variants=[
            ('baseline',baseline),
            ('c96-h64-b128',split|dict(KRACKPOT_HASH_MAX_REGISTERS='64',KRACKPOT_HASH_BLOCK_SIZE='128')),
            ('c96-h48-b256',split|dict(KRACKPOT_HASH_MAX_REGISTERS='48',KRACKPOT_HASH_BLOCK_SIZE='256')),
            ('c96-h64-b256',split|dict(KRACKPOT_HASH_MAX_REGISTERS='64',KRACKPOT_HASH_BLOCK_SIZE='256')),
            ('c80-h64-b128',split|dict(KRACKPOT_MAX_REGISTERS='80',KRACKPOT_HASH_MAX_REGISTERS='64',KRACKPOT_HASH_BLOCK_SIZE='128')),
            ('c96-h48-roll',split|dict(KRACKPOT_HASH_MAX_REGISTERS='48',KRACKPOT_HASH_BLOCK_SIZE='128',KRACKPOT_SHA_VARIANT='1')),
            ('c96-h64-k4',split|dict(KRACKPOT_HASH_MAX_REGISTERS='64',KRACKPOT_HASH_BLOCK_SIZE='128',KRACKPOT_HASH_KEYS_PER_THREAD='4')),
        ]
        return [dict(name=n,build_tag='split-'+n,flags=f) for n,f in variants]
    if batch=='inversion':
        baseline=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',KRACKPOT_MUL_PTX='3')
        return [dict(name='baseline',build_tag='inversion-baseline',flags=baseline),
                dict(name='compact',build_tag='inversion-compact',flags=baseline|dict(KRACKPOT_INVERSE_COMPACT='ON'))]
    if batch=='reduction':
        defaults=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',KRACKPOT_MUL_PTX='3')
        return [dict(name=name,build_tag='reduction-'+name,flags=defaults|dict(KRACKPOT_REDUCE_SCHEDULE=str(i)))
                for i,name in enumerate(('baseline','ptx-fold','stream-fold'))]
    if batch=='point-pairs':
        defaults=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',KRACKPOT_MUL_PTX='3')
        return [dict(name=n,build_tag='point-pairs-'+n,flags=defaults|f) for n,f in
                [('baseline',{}),('shared-inputs',dict(KRACKPOT_POINT_SHARED='ON'))]]
    if batch=='hash-scheduling':
        defaults=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON',KRACKPOT_MUL_PTX='3')
        return [dict(name=n,build_tag='hash-scheduling-'+n,flags=defaults|f) for n,f in
                [('baseline',{}),('sha-preadd',dict(KRACKPOT_SHA_SCHEDULE='1')),
                 ('sha-ptx',dict(KRACKPOT_SHA_SCHEDULE='2')),('ripemd-paired',dict(KRACKPOT_RIPEMD_SCHEDULE='1'))]]
    if batch=='mul-ptx':
        defaults=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON')
        return [dict(name=n,build_tag='mul-ptx-'+n,flags=defaults|f) for n,f in
                [('baseline',{}),('product-carry',dict(KRACKPOT_MUL_PTX='1')),
                 ('row-sweeps',dict(KRACKPOT_MUL_PTX='2')),('column-carry',dict(KRACKPOT_MUL_PTX='3'))]]
    if batch=='boundaries':
        defaults=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON')
        variants=[('baseline',{}),('sha-noinline',dict(KRACKPOT_SHA_NOINLINE='ON')),
                  ('ripemd-noinline',dict(KRACKPOT_RIPEMD_NOINLINE='ON')),
                  ('inverse-noinline',dict(KRACKPOT_INVERSE_NOINLINE='ON'))]
        return [dict(name=n,build_tag='boundaries-'+n,flags=defaults|f) for n,f in variants]
    if batch=='geometry':
        defaults=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON',KRACKPOT_REDUCE_FUSED='ON')
        variants=[('baseline',{}),('reg80',dict(KRACKPOT_MAX_REGISTERS='80')),
                  ('reg112',dict(KRACKPOT_MAX_REGISTERS='112')),
                  ('batches2',dict(KRACKPOT_BATCHES_PER_THREAD='2')),
                  ('batches8',dict(KRACKPOT_BATCHES_PER_THREAD='8'))]
        return [dict(name=n,build_tag='geometry-'+n,flags=defaults|f) for n,f in variants]
    if batch=='arithmetic':
        defaults=DEFAULTS|dict(KRACKPOT_HASH_NOINLINE='ON')
        return [dict(name=n,build_tag='arithmetic-'+n,flags=defaults|f) for n,f in
                [('baseline',{}),('mul-column',dict(KRACKPOT_MUL_COLUMN='ON')),
                 ('reduce-fused',dict(KRACKPOT_REDUCE_FUSED='ON'))]]
    variants=[('baseline',{}),('sha-rolling',dict(KRACKPOT_SHA_VARIANT='1')),
              ('sha-chunks',dict(KRACKPOT_SHA_VARIANT='2')),
              ('hash-noinline',dict(KRACKPOT_HASH_NOINLINE='ON')),
              ('ripemd-unroll4',dict(KRACKPOT_RIPEMD_UNROLL='4')),
              ('mul-compact',dict(KRACKPOT_MUL_COMPACT='ON')),
              ('block128',dict(KRACKPOT_BLOCK_SIZE='128'))]
    variants.extend((f'reg{r}',dict(KRACKPOT_MAX_REGISTERS=str(r))) for r in (80,112,128,0))
    return [dict(name=n,flags=DEFAULTS|flags) for n,flags in variants]

def require_ac(root=Path('/sys/class/power_supply')):
    adapters={}
    try:
        for p in root.iterdir():
            try:
                kind=(p/'type').read_text().strip()
                if kind in ('Mains','USB','USB_C','USB_PD','USB_PD_DRP','USB_DCP','USB_CDP','USB_ACA'):
                    value=(p/'online').read_text().strip()
                    adapters[p.name]=value=='1' if value in ('0','1') else None
            except OSError:continue
    except OSError:pass
    if not any(value is True for value in adapters.values()):
        raise ValueError('AC power is disconnected or cannot be verified; refusing GPU work')
    return adapters

def ac_sensor(root=Path('/sys/class/power_supply'),sensor=read_sensor):
    def read():
        power=require_ac(root)
        return sensor()|{'external_power':power}
    return read

def verify_compute_ownership(pid,rows=None):
    if rows is None:
        rows=subprocess.run(['nvidia-smi','--query-compute-apps=pid,used_gpu_memory',
                             '--format=csv,noheader,nounits'],capture_output=True,text=True,
                            check=True,timeout=1).stdout
    for row in competing_processes(rows):
        try:owned=int(row.split(',')[0])==pid
        except ValueError:owned=False
        if not owned:raise ValueError(f'competing CUDA client detected during test: {row}')

def validate_manifest(root,data):
    if source_fingerprint(root)!=data['source_sha256']:
        raise ValueError('source changed since preparation; run --prepare again')
    entries=list(data['configurations'].values())+[dict(artifacts=data.get('vectors',{}))]
    for entry in entries:
        for artifact in entry['artifacts'].values():
            p=Path(artifact['path'])
            if not p.is_file() or file_hash(p)!=artifact['sha256']:
                raise ValueError(f'prepared artifact changed or missing: {p}; run --prepare again')

def summarize_pairs(rows,baseline,candidate):
    if len(rows) not in (4,8):raise ValueError('need complete ABBA or ABBAABBA comparison')
    expected=(baseline,candidate,candidate,baseline)*(len(rows)//4)
    if tuple(r['name'] for r in rows)!=expected:raise ValueError('invalid balanced comparison order')
    gains=[];telemetry=[]
    for i in range(0,len(rows),2):
        pair={r['name']:r['mkeys_per_second'] for r in rows[i:i+2]}
        if any(not math.isfinite(v) or v<=0 for v in pair.values()):raise ValueError('invalid benchmark speed')
        gains.append(100*(pair[candidate]/pair[baseline]-1))
        context={}
        for run in rows[i:i+2]:
            # The first and last samples are outside the child process lifetime.
            samples=run.get('samples',[])[1:-1]
            context[run['name']]=dict(peak_c=run.get('peak_c'))
            for metric in ('clock_mhz','watts'):
                values=[s[metric] for s in samples if metric in s]
                context[run['name']][f'median_{metric}']=statistics.median(values) if values else None
        telemetry.append(context)
    return dict(paired_gain_percent=gains,median_gain_percent=statistics.median(gains),
                min_gain_percent=min(gains),max_gain_percent=max(gains),pair_telemetry=telemetry,
                qualifies=len(rows)==8 and min(gains)>0 and statistics.median(gains)>2,
                promising=min(gains)>0 and statistics.median(gains)>1)

def build_candidate(config):
    folder=ROOT/f'build-suite-{config.get("build_tag",config["name"])}'
    folder.mkdir(exist_ok=True)
    command=['cmake','-S',str(ROOT),'-B',str(folder),'-DCMAKE_BUILD_TYPE=Release',
             '-DCMAKE_CUDA_ARCHITECTURES=89','-DBUILD_TESTING=ON','-DCMAKE_CUDA_FLAGS=']
    command += [f'-D{k}={v}' for k,v in config['flags'].items()]
    log=folder/'prepare.log'
    with log.open('w') as f:
        for cmd in (command,['cmake','--build',str(folder),'--parallel','2'],
                    [str(folder/'krackpot_native'),'--selftest-cpu']):
            result=subprocess.run(cmd,stdout=f,stderr=subprocess.STDOUT,timeout=600)
            if result.returncode:raise ValueError(f'CPU build/check failed; see {log}')
    # Disassembly/resource inspection reads the executable; it does not use CUDA.
    with (folder/'resources.txt').open('w') as f:
        subprocess.run(['/opt/cuda/bin/cuobjdump','--dump-resource-usage',str(folder/'krackpot_native')],
                       stdout=f,stderr=subprocess.STDOUT,check=True,timeout=30)
    with (folder/'kernel.sass').open('w') as f:
        subprocess.run(['/opt/cuda/bin/cuobjdump','--dump-sass',str(folder/'krackpot_native')],
                       stdout=f,stderr=subprocess.STDOUT,check=True,timeout=30)
    instructions=[line.strip() for line in (folder/'kernel.sass').read_text().splitlines()
                  if re.match(r'\s*/\*[0-9a-f]+\*/\s+\S',line)]
    artifacts={}
    for key,name in (('solver','krackpot_native'),('hash','test_hash_gpu'),('arithmetic','test_square_gpu'),('field','test_field_gpu')):
        p=folder/name;artifacts[key]=dict(path=str(p),sha256=file_hash(p))
    return config|dict(artifacts=artifacts,sass_instructions=len(instructions),
                       sass_sha256=hashlib.sha256('\n'.join(instructions).encode()).hexdigest())

def prepare(batch='original',prepared_path=None):
    if prepared_path is None:prepared_path=PREPARED
    stamp=source_fingerprint(ROOT);configs={}
    os.umask(0o077);prepared_path.parent.mkdir(parents=True,exist_ok=True)
    for config in candidates(batch):
        print(f'CPU build/check: {config["name"]}',flush=True)
        configs[config['name']]=build_candidate(config)
    baseline=Path(configs['baseline']['artifacts']['solver']['path']).parent
    subprocess.run(['ctest','--test-dir',str(baseline),'--output-on-failure'],check=True,timeout=180)
    sys.path.insert(0,str(ROOT/'tests'))
    from test_hash_variants import vectors
    from test_square import cases,P
    hash_path=prepared_path.parent/'hash-vectors.bin'
    count=vectors(hash_path,random_messages=16384 if batch in ('hash-scheduling','ripemd-const','hash-opt','ripemd-early','fma-offload') else 1024)
    arithmetic=prepared_path.parent/'arithmetic-vectors.bin';values=cases()
    with arithmetic.open('wb') as f:
        f.write(struct.pack('<I',len(values)))
        for a in values:
            inverse=pow(a%P,-1,P) if a%P else 0
            f.write(a.to_bytes(32,'little')+(a*a).to_bytes(64,'little')+
                    pow(a,2,P).to_bytes(32,'little')+inverse.to_bytes(32,'little'))
    from test_field import vectors as field_vectors
    field_path=prepared_path.parent/'field-vectors.bin'
    field_count=field_vectors(field_path,random_pairs=50000 if batch in ('mul-ptx','reduction','field-ptx','square-ptx','int32-opt','safegcd-opt') else 12000)
    if source_fingerprint(ROOT)!=stamp:raise ValueError('source changed during preparation; repeat --prepare')
    data=dict(version=1,batch=batch,prepared_utc=now(),source_sha256=stamp,configurations=configs,
              vectors={n:dict(path=str(p),sha256=file_hash(p),count=c) for n,p,c in
                       (('hash',hash_path,count),('arithmetic',arithmetic,len(values)),('field',field_path,field_count))},
              production_binary_sha256=file_hash(ROOT/'build-reg96/krackpot_native'))
    save_report(prepared_path,data)
    print(f'Prepared {len(configs)} configurations; no GPU commands executed.\nManifest: {prepared_path}',flush=True)

def run_suite(resume=None,prepared_path=None):
    if prepared_path is None:prepared_path=PREPARED
    require_ac() # Must happen before any nvidia-smi call or CUDA child.
    signal.signal(signal.SIGTERM,handle_termination);os.umask(0o077)
    if resume:
        path=resume.resolve(strict=True);report=json.loads(path.read_text())
        data=report['prepared']
        if report.get('complete'):print(f'Already completed: {path}');return
    else:
        data=json.loads(prepared_path.read_text())
        folder=prepared_path.parent/datetime.datetime.now(datetime.timezone.utc).strftime('run-%Y%m%dT%H%M%S.%fZ')
        folder.mkdir(exist_ok=False);path=folder/'report.json'
        report=dict(prepared=data,started_utc=now(),actions={},screening={},confirmation={},complete=False)
    validate_manifest(ROOT,data);require_idle()
    specs=subprocess.run(['nvidia-smi','-q','-d','TEMPERATURE'],capture_output=True,text=True,check=True,timeout=2).stdout
    limit=min(85,temperature_ceiling(specs))
    if limit<=55:raise ValueError('device cutoff is below cooldown target')
    report.update(cutoff_c=limit,temperature_specifications=specs)
    save_report(path,report);print(f'Report: {path}\nAC required throughout; cutoff {limit} C.',flush=True)
    sensor=ac_sensor();configs=data['configurations']
    def persist():save_report(path,report)
    def action(action_id,name,kind,workdir=None,benchmark_keys=None):
        if action_id in report['actions']:return report['actions'][action_id]
        validate_manifest(ROOT,data);require_ac();require_idle()
        before=cool_down(55,limit,sensor=sensor);require_ac();require_idle()
        entry=configs[name];art=entry['artifacts'];binary=art['solver']['path']
        if kind in ('hash','arithmetic','field'):
            command=[art[kind]['path'],'--allow-gpu',data['vectors'][kind]['path']]
        elif kind=='pipeline':command=[binary,'--selftest']
        elif kind=='resume':command=[binary,'--shuffle']
        else:command=[binary,'--benchmark','2','--benchmark-keys',str(benchmark_keys or (67108864 if kind=='screen' else 268435456))]
        report['active']=dict(id=action_id,name=name,kind=kind,before=before);persist()
        print(f'{action_id}: {name}, start {before["temperature"]:.0f} C',flush=True)
        with tempfile.TemporaryDirectory(prefix='krackpot-suite-') as scratch:
            result=guarded_run(command,workdir or scratch,limit,sensor=sensor,timeout=20,
                               stop_after=2 if kind=='resume' else None,process_group=True,
                               process_check=verify_compute_ownership)
        record=dict(name=name,kind=kind,command=command,before=before,finished_utc=now(),**result)
        if kind in ('screen','confirm'):record.update(parse_measurement(result['output']))
        else:
            marker={'hash':f'GPU hash vectors: {data["vectors"]["hash"]["count"]} ',
                    'arithmetic':f'GPU arithmetic: {data["vectors"]["arithmetic"]["count"]} ',
                    'field':f'GPU field vectors: {data["vectors"]["field"]["count"]} ',
                    'pipeline':'GPU pipeline selftest: all tests passed','resume':'Search stopped.'}[kind]
            if marker not in result['output']:raise ValueError(f'missing {kind} success marker')
        # Do not cache a measurement rejected by the final environment checks.
        require_ac();require_idle()
        # Checkpoint actions are committed only after their state is validated.
        if kind!='resume':report['actions'][action_id]=record
        report.pop('active',None);persist()
        if 'mkeys_per_second' in record:print(f'  {record["mkeys_per_second"]:.2f} Mkeys/s; peak {record["peak_c"]:.0f} C',flush=True)
        return record
    def correctness(name):
        for kind in ('hash','arithmetic','field','pipeline'):action(f'correctness/{name}/{kind}',name,kind)
    def compare(name,phase,baseline='baseline'):
        order=(baseline,name,name,baseline)*(1 if phase=='screen' else 2)
        rows=[action(f'{phase}/{baseline}/{name}/{i}',n,phase) for i,n in enumerate(order)]
        summary=summarize_pairs(rows,baseline,name)
        print(f'  {name} vs {baseline}, median {summary["median_gain_percent"]:+.2f}%, '
              f'pairs {summary["min_gain_percent"]:+.2f}% to {summary["max_gain_percent"]:+.2f}%',flush=True)
        return summary
    try:
        for name in list(configs):correctness(name)
        for name in list(configs):
            if name=='baseline' or name=='combined':continue
            summary=compare(name,'screen');report['screening'][name]=summary;persist()
            if summary['promising']:
                report['confirmation'][name]=compare(name,'confirm');persist()
        winners=[n for n,s in report['confirmation'].items() if n!='combined' and s['qualifies']]
        # Pick the best measured alternative for each knob; no combinatorial grid.
        defaults=configs['baseline']['flags']
        flags=defaults.copy();best_by_knob={}
        for name in winners:
            gain=report['confirmation'][name]['median_gain_percent']
            for key,value in configs[name]['flags'].items():
                if value!=defaults[key] and gain>best_by_knob.get(key,(-1,None))[0]:best_by_knob[key]=(gain,value)
        for key,(_,value) in best_by_knob.items():flags[key]=value
        if len(best_by_knob)>1 and all(flags!=configs[w]['flags'] for w in winners):
            if 'combined' not in configs:
                print('CPU build: combination of independently confirmed changes',flush=True)
                require_ac();configs['combined']=build_candidate(dict(name='combined',
                    build_tag=data.get('batch','original')+'-combined',flags=flags));persist()
            correctness('combined')
            report['confirmation']['combined']=compare('combined','confirm');persist()
            if report['confirmation']['combined']['qualifies']:
                best=max(winners,key=lambda n:report['confirmation'][n]['median_gain_percent'])
                report['combination_vs_best']=compare('combined','confirm',baseline=best);persist()
                if report['combination_vs_best']['qualifies']:winners.append('combined')
        for name in winners:
            if report.get('resume_verified',{}).get(name):continue
            with resume_directory(path,report) as scratch:
                previous=None;records=[]
                for i,n in enumerate(('baseline',name,'baseline')):
                    record=action(f'resume/{name}/{i}',n,'resume',scratch)
                    if (scratch/'solution.txt').exists():raise ValueError('Solution found; preserving it beside the report')
                    lines=(scratch/'search-progress.dat').read_text().splitlines()
                    if lines[0]!='KRACKPOT_PROGRESS_V3' or int(lines[6])!=32:raise ValueError('invalid resume format')
                    count=(int(lines[7],16)<<32)+int(lines[8],16)
                    match=re.search(r'Total checked this session: (\d+)',record['output'])
                    if not match or int(match.group(1))<=0:raise ValueError('no committed resume work')
                    tested=int(match.group(1))
                    if previous:
                        old,old_count=previous
                        expected=f'saved permutation position {int(old[7],16)}, offset {int(old[8],16)}'
                        if lines[5]!=old[5] or expected not in record['output'] or count-old_count!=tested:raise ValueError('cross-build resume mismatch')
                    elif count!=tested:raise ValueError('initial committed resume count mismatch')
                    previous=(lines,count);records.append(record)
                report.setdefault('resume_verified',{})[name]=records;persist()
        if data.get('batch')=='inversion':
            rows=[]
            for i,variant in enumerate(('cap','aligned','aligned','cap')*2):
                keys=260536320 if variant=='aligned' else 268435456
                entry=action(f'dispatch/{i}/{variant}','baseline','confirm',benchmark_keys=keys)
                rows.append(entry|dict(name=variant))
            report['dispatch_comparison']=summarize_pairs(rows,'cap','aligned')
        report.update(complete=True,finished_utc=now(),measured_winners=winners,
                      recommendation='No automatic promotion. Review confirmation, temperatures/clocks, and resume results.')
        report.pop('error',None);persist()
        print(json.dumps(dict(measured_winners=winners,report=str(path)),indent=2),flush=True)
    except BaseException as error:
        report['error']=f'{type(error).__name__}: {error}';persist();raise
    finally:persist()

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    modes=parser.add_mutually_exclusive_group(required=True)
    modes.add_argument('--plan',action='store_true');modes.add_argument('--prepare',action='store_true')
    modes.add_argument('--run',action='store_true');modes.add_argument('--resume',type=Path)
    parser.add_argument('--batch',choices=('original','arithmetic','geometry','boundaries','mul-ptx','hash-scheduling','point-pairs','reduction','inversion','split-kernels','ripemd-const','field-ptx','square-ptx','hash-opt','ripemd-early','geometry-ptx','kernel-opt','int32-opt','safegcd-opt','fma-offload'),default='original')
    parser.add_argument('--allow-gpu',action='store_true');args=parser.parse_args()
    prepared_path=PREPARED if args.batch=='original' else ROOT/f'runs/{args.batch}-suite/prepared.json'
    if args.plan:
        print(json.dumps(dict(candidates=candidates(args.batch),gpu_now=False,cutoff_c=85,burst_seconds=2,ac_required=True),indent=2));return
    if args.prepare:prepare(args.batch,prepared_path);return
    if not args.allow_gpu:parser.error('--allow-gpu is required for --run/--resume')
    run_suite(args.resume,prepared_path)

if __name__=='__main__':main()
