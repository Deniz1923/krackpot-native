#!/usr/bin/env python3
"""Opt-in GPU stop/resume checks in isolated directories, never real search state."""
import argparse
import pathlib
import re
import signal
import subprocess
import sys
import tempfile
import time

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary',type=pathlib.Path)
    parser.add_argument('--allow-gpu',action='store_true')
    parser.add_argument('--shuffle',action='store_true',help='check shuffled resume instead of sequential')
    parser.add_argument('--all-orders',action='store_true',help='check both modes, one at a time (four 4-second runs)')
    args=parser.parse_args()
    if not args.allow_gpu:parser.error('explicit --allow-gpu is required')
    sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
    from benchmark_krackpot import require_idle
    binary=args.binary.resolve()
    modes=(False,True) if args.all_orders else (args.shuffle,)
    for shuffled in modes:
        require_idle()
        with tempfile.TemporaryDirectory(prefix='krackpot-resume-') as directory:
            state=pathlib.Path(directory)/'search-progress.dat'

            def run():
                require_idle()
                process=subprocess.Popen([str(binary)]+(['--shuffle'] if shuffled else []),cwd=directory,
                                         stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
                try:
                    time.sleep(4)
                    if process.poll() is not None:
                        raise AssertionError(f'solver stopped early: {process.communicate()[0]}')
                    process.send_signal(signal.SIGINT)
                    output,_=process.communicate(timeout=20)
                    assert process.returncode==0,output
                finally:
                    if process.poll() is None:
                        process.terminate()
                        try:process.wait(timeout=5)
                        except subprocess.TimeoutExpired:
                            process.kill();process.wait(timeout=5)
                require_idle()
                lines=state.read_text().splitlines()
                if shuffled:
                    assert lines[0]=='KRACKPOT_PROGRESS_V3',lines
                    assert int(lines[6])==32 and int(lines[4],16)==2**70,lines
                    value=(int(lines[7],16)<<32)+int(lines[8],16)
                else:
                    assert lines[0]=='KRACKPOT_PROGRESS_V1',lines
                    value=int(lines[3],16)-2**70
                reported=re.search(r'Total checked this session: (\d+)',output)
                assert reported,output
                return output,lines,value,int(reported.group(1))

            first_output,first,first_value,first_reported=run()
            assert first_value>0 and first_value==first_reported,first_output
            second_output,second,second_value,second_reported=run()
            if shuffled:
                assert second[5]==first[5],(first,second)
                expected=f'saved permutation position {int(first[7],16)}, offset {int(first[8],16)}'
                assert expected in second_output,second_output
            else:
                assert f'next key: 0x{int(first[3],16):064x}' in second_output,second_output
            assert second_value>first_value and second_value-first_value==second_reported,second_output
            print(f'GPU {"shuffled" if shuffled else "sequential"} stop/resume passed: '
                  f'{first_value:,} saved keys, {second_value:,} after continuation',flush=True)


if __name__=='__main__':main()
