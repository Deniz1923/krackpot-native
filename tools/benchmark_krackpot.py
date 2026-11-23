#!/usr/bin/env python3
"""Sequential standard/optimized build comparison; requires --allow-gpu opt-in."""
import argparse
import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile
import time

ORDER = ('64', '96', '96', '64', '64', '96', '96', '64')
TELEMETRY = ['nvidia-smi', '--query-gpu=memory.used,memory.free,utilization.gpu,power.draw,temperature.gpu,clocks.sm,clocks.mem,pstate',
             '--format=csv,noheader,nounits']


def parse_measurement(output):
    rows = re.findall(r'^Synthetic benchmark: (\d+) batches, ([\d.]+) seconds, ([\d.]+) Mkeys/s wall',
                      output, re.MULTILINE)
    if len(rows) != 1:
        raise ValueError('expected exactly one successful benchmark measurement')
    batches, elapsed, speed = int(rows[0][0]), float(rows[0][1]), float(rows[0][2])
    if batches <= 0 or elapsed <= 0 or speed <= 0 or not all(map(math.isfinite, (elapsed, speed))):
        raise ValueError('empty or invalid benchmark measurement')
    return dict(batches=batches, seconds=elapsed, mkeys_per_second=speed)


def summarize(trials):
    if tuple(t['registers'] for t in trials) != ORDER:
        raise ValueError('need all eight balanced ABBAABBA trials')
    ratios = []
    for i in range(0, len(trials), 2):
        pair = {t['registers']: t['mkeys_per_second'] for t in trials[i:i + 2]}
        ratios.append(pair['96'] / pair['64'])
    wins = sum(r > 1 for r in ratios)
    return dict(median_mkeys_per_second={r: statistics.median(t['mkeys_per_second'] for t in trials
                                                            if t['registers'] == r) for r in ('64', '96')},
                paired_gain_percent=[100 * (r - 1) for r in ratios],
                median_paired_gain_percent=100 * (statistics.median(ratios) - 1),
                pairs_won_by_96=wins,
                faster_in_all_pairs='96' if wins == 4 else '64' if all(r < 1 for r in ratios) else None,
                interpretation='Short comparison, not statistical proof; no build defaults changed.')


def read_command(command):
    return subprocess.run(command, capture_output=True, text=True, check=True, timeout=10).stdout.strip()


def power_state():
    return {str(p.parent.name): p.read_text().strip()
            for p in Path('/sys/class/power_supply').glob('*/online')}

def build_configuration(binary):
    cache=binary.parent/'CMakeCache.txt'
    wanted={'KRACKPOT_MAX_REGISTERS','KRACKPOT_BATCH_HALF','KRACKPOT_BATCHES_PER_THREAD',
            'CMAKE_CUDA_ARCHITECTURES','KRACKPOT_SPECIALIZED_SQUARE','KRACKPOT_HASH_NOINLINE',
            'KRACKPOT_SHA_VARIANT','KRACKPOT_RIPEMD_UNROLL','KRACKPOT_MUL_COMPACT',
            'KRACKPOT_MUL_COLUMN','KRACKPOT_REDUCE_FUSED','KRACKPOT_REDUCE_COMPACT',
            'KRACKPOT_REDUCE_SCHEDULE',
            'KRACKPOT_MUL_PTX','KRACKPOT_SQUARE_PTX','KRACKPOT_ADD_PTX',
            'KRACKPOT_SHA_SCHEDULE','KRACKPOT_RIPEMD_SCHEDULE','KRACKPOT_RIPEMD_EARLY','KRACKPOT_PACK_PRMT',
            'KRACKPOT_POINT_SHARED',
            'KRACKPOT_SHA_NOINLINE','KRACKPOT_RIPEMD_NOINLINE','KRACKPOT_INVERSE_NOINLINE',
            'KRACKPOT_INVERSE_COMPACT',
            'KRACKPOT_SPLIT_KERNELS','KRACKPOT_SPLIT_BUFFER_KEYS','KRACKPOT_HASH_BLOCK_SIZE',
            'KRACKPOT_HASH_MAX_REGISTERS','KRACKPOT_HASH_KEYS_PER_THREAD',
            'KRACKPOT_BLOCK_SIZE','CMAKE_CUDA_FLAGS','CMAKE_BUILD_TYPE'}
    result={}
    for line in cache.read_text().splitlines():
        if ':' in line and '=' in line:
            name=line.split(':',1)[0]
            if name in wanted:result[name]=line.split('=',1)[1]
    return result


def process_executable(pid):
    try:
        return os.readlink(f'/proc/{pid}/exe')
    except OSError:
        return None


def own_desktop(pid):
    try:
        process = Path(f'/proc/{pid}')
        return process.stat().st_uid == os.getuid() and (process / 'comm').read_text().strip() == 'kwin_wayland'
    except OSError:
        return False


def competing_processes(rows, executable=process_executable, desktop=own_desktop):
    competing = []
    for row in rows.splitlines():
        if not row.strip():
            continue
        try:
            pid = int(row.split(',')[0])
        except ValueError:
            competing.append(row)
            continue
        # This driver lists KDE's desktop compositor as a small CUDA client.
        # Some desktop processes deny /proc/exe reads; then check owner and comm.
        path = executable(pid)
        if path != '/usr/bin/kwin_wayland' and not (path is None and desktop(pid)):
            competing.append(row)
    return competing


def require_idle():
    active = read_command(['nvidia-smi', '--query-compute-apps=pid,used_gpu_memory',
                           '--format=csv,noheader,nounits'])
    competing = competing_processes(active)
    if competing:
        raise ValueError('stop other CUDA workloads before comparing; active processes:\n' + '\n'.join(competing))
    return active


def sync_directory(path):
    fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def save_report(path, report):
    # Persist each completed measurement so a later freeze retains earlier evidence.
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode='w', dir=path.parent, prefix='.' + path.name,
                                         suffix='.tmp', delete=False) as f:
            temporary = Path(f.name)
            json.dump(report, f, indent=2)
            f.write('\n')
            f.flush()
            os.fsync(f.fileno())
        os.replace(temporary, path)
        sync_directory(path.parent)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def trial(binary, duration, scratch):
    # Only our own child is terminated on interruption/timeout. No GPU reset.
    process = subprocess.Popen([str(binary), '--benchmark', str(duration)], cwd=scratch,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        output, _ = process.communicate(timeout=duration + 25)
        if process.returncode:
            raise ValueError(f'benchmark exited {process.returncode}:\n{output}')
        return dict(parse_measurement(output), output=output)
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)


def main():
    root = Path(__file__).resolve().parents[1]
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--allow-gpu', action='store_true', help='explicitly permit about one minute of GPU work')
    p.add_argument('--output', type=Path, help='JSON report path (default: runs/benchmarks/<UTC>.json)')
    a = p.parse_args()
    if not a.allow_gpu:
        p.error('GPU work is disabled; run with --allow-gpu only when ready')
    binaries = {r: root / b / 'krackpot_native' for r, b in (('64', 'build'), ('96', 'build-reg96'))}
    for binary in binaries.values():
        if not binary.is_file():
            p.error(f'build missing: {binary}')
    # Read-only guard; do not run alongside another CUDA search or model.
    initial_processes = require_idle()
    now = datetime.datetime.now(datetime.timezone.utc)
    output_path = a.output or root / 'runs/benchmarks' / (now.strftime('%Y%m%dT%H%M%S.%fZ') + '.json')
    if output_path.exists():
        p.error(f'report already exists: {output_path}')
    report = dict(started_at_utc=now.isoformat(), order=ORDER, warmup_seconds=2, trial_seconds=5,
                  initial_gpu_processes=initial_processes,
                  desktop_allowance='System kwin_wayland executable, or same-user kwin_wayland when executable path is unavailable.',
                  gpu=read_command(['nvidia-smi', '--query-gpu=name,driver_version', '--format=csv,noheader']),
                  binaries={r: dict(path=str(b), sha256=hashlib.sha256(b.read_bytes()).hexdigest(),configuration=build_configuration(b))
                            for r, b in binaries.items()}, trials=[], warmups=[], complete=False)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    # Reserve without overwriting; subsequent writes replace only this report.
    with output_path.open('x') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
        f.flush()
        os.fsync(f.fileno())
    sync_directory(output_path.parent)
    print('Sequential comparison: two 2-second warmups, then eight 5-second trials (ABBAABBA).', flush=True)
    print('This compares complete builds; register caps and kernel geometry may differ.',flush=True)
    print(f'Report: {output_path}', flush=True)
    try:
        # All calibration writes go into temporary scratch; search cursors are untouched.
        with tempfile.TemporaryDirectory(prefix='krackpot-benchmark-') as scratch:
            for r in ('64', '96'):
                require_idle()
                report['warmups'].append(dict(registers=r, **trial(binaries[r], 2, scratch)))
                save_report(output_path, report)
                require_idle()
                time.sleep(1)
            for r in ORDER:
                require_idle()
                telemetry = read_command(TELEMETRY)
                power = power_state()
                result = dict(registers=r, telemetry_before=telemetry, power_supply_online=power,
                              **trial(binaries[r], 5, scratch))
                report['trials'].append(result)
                save_report(output_path, report)
                require_idle()
                print(f"{r} registers: {result['mkeys_per_second']:.2f} Mkeys/s", flush=True)
                time.sleep(1)
        report['summary'] = summarize(report['trials'])
        report['complete'] = True
        print(json.dumps(report['summary'], indent=2))
    except BaseException as e:
        report['error'] = f'{type(e).__name__}: {e}'
        raise
    finally:
        save_report(output_path, report)
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.SubprocessError) as e:
        sys.exit(str(e))
