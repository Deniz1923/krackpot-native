#!/usr/bin/env python3
"""Explicit opt-in end-to-end synthetic solve; never registered with CTest."""
import pathlib
import subprocess
import sys
import tempfile
if len(sys.argv)!=3 or sys.argv[1]!="--allow-gpu":
    raise SystemExit("Usage: gpu_solve_test.py --allow-gpu /path/to/rckangaroo")
binary=pathlib.Path(sys.argv[2]).resolve()
with tempfile.TemporaryDirectory(prefix="rck-gpu-solve-") as directory:
    proc=subprocess.run([str(binary),"-gpu","0","-pubkey",
        "0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798",
        "-start","0","-range","32","-dp","14","-blocks","1","-delay-ms","50"],
        cwd=directory,capture_output=True,text=True,timeout=120)
    assert proc.returncode==0,(proc.stdout,proc.stderr)
    result=(pathlib.Path(directory)/"RESULTS.TXT").read_text().strip().split()[-1]
    assert int(result,16)==1,(result,proc.stdout)
    print("GPU end-to-end solve recovered the independently known key 1")
