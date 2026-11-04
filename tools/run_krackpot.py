#!/usr/bin/env python3
"""Run offline Puzzle #71, skipping only the fixed local reported-coverage snapshot."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys

SNAPSHOT = 'p71site-2026-11-02'


def prepare(root, registers, shuffled=True):
    snapshot = root / 'config/coverage' / SNAPSHOT
    exclusions = snapshot / 'excluded.txt'
    metadata = json.loads((snapshot / 'metadata.json').read_text())
    digest = hashlib.sha256(exclusions.read_bytes()).hexdigest()
    if digest != metadata['exclusions_sha256']:
        raise ValueError('snapshot digest mismatch; restore the fixed snapshot or import a new policy')
    binary = root / ('build' if registers == '64' else 'build-reg96') / 'krackpot_native'
    if not binary.is_file() or not os.access(binary, os.X_OK):
        raise ValueError(f'build the solver first; executable missing: {binary}')
    # Same policy/cursor for both register caps; changing builds must not restart work.
    run = root / 'runs' / f'puzzle71-{SNAPSHOT}-{digest[:12]}'
    command = [str(binary), '--device', '0', '--exclude', str(exclusions),
               '--progress', str(run / 'search-progress.dat'), '--shuffle' if shuffled else '--sequential']
    if os.path.lexists(root/'search-progress.dat'):
        command+=['--count-progress',str(root/'search-progress.dat')]
    return command, run, metadata


def carry_full_progress(root, command):
    source=root/'search-progress.dat'
    if os.path.lexists(source):
        print(f'Preserving saved full-range progress from: {source}',flush=True)
        # The solver validates and locks both files. This action exits before CUDA.
        return subprocess.run(command+['--import-progress',str(source)],check=False).returncode
    return 0


def main():
    root = Path(__file__).resolve().parents[1]
    preferred = root / 'build-reg96/krackpot_native'
    default_registers = '96' if preferred.is_file() and os.access(preferred, os.X_OK) else '64'
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--registers', choices=('64', '96'), default=default_registers,
                   help='build register cap; shared cursor (default: 96 if built, otherwise 64)')
    p.add_argument('--sequential',action='store_true',help='ascending order instead of default shuffled chunks; shares progress')
    mode = p.add_mutually_exclusive_group()
    mode.add_argument('--dry-run', action='store_true', help='print command; no GPU or file writes')
    mode.add_argument('--plan', action='store_true', help='validate local policy with CPU only; no file writes')
    mode.add_argument('--prepare-progress', action='store_true', help='import saved full-range progress and exit; no GPU work')
    a = p.parse_args()
    try:
        command, run, meta = prepare(root, a.registers, shuffled=not a.sequential)
    except (OSError, ValueError, KeyError) as e:
        p.exit(1, f'{e}\n')
    print(f'Puzzle #71: searching keys not reported cleared in {SNAPSHOT}.')
    print(f"Skipping {meta['unique_chunks']:,} reported chunks ({meta['coverage_percent']:.8f}%).")
    print('Third-party claims are not proof of scanning. Solver stays offline.')
    print(f'Progress: {run / "search-progress.dat"}')
    print('Order: '+('sequential' if a.sequential else 'shuffled chunks of 2^32 keys; saved order resumes'))
    source=root/'search-progress.dat'
    if os.path.lexists(source):
        print(f'Saved full-range progress will be validated and carried forward from: {source}')
    if a.dry_run:
        if os.path.lexists(source):
            print(shlex.join(command+['--import-progress',str(source)]))
        print(shlex.join(command))
        return 0
    if a.plan:
        sys.stdout.flush()
        return subprocess.run(command + ['--plan'], check=False).returncode
    os.umask(0o077)
    run.mkdir(parents=True, exist_ok=True, mode=0o700)
    imported=carry_full_progress(root,command)
    if imported:
        return imported
    if a.prepare_progress:
        print('Progress preparation finished; no GPU work started.')
        return 0
    os.chdir(run)
    print(f'Build: {a.registers} registers. Existing progress resumes automatically.')
    print(f'Verified solution, if found: {run / "solution.txt"}')
    print('Press Ctrl+C to save and stop.', flush=True)
    os.execv(command[0], command)


if __name__ == '__main__':
    sys.exit(main())
