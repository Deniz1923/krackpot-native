#!/usr/bin/env python3
"""Opt-in GPU test. Never registered with CTest. Runs sequentially, in /tmp."""
import pathlib
import re
import signal
import subprocess
import sys
import tempfile
import time

if len(sys.argv)!=3 or sys.argv[1]!="--allow-gpu":
    raise SystemExit("Explicit opt-in required: gpu_resume_test.py --allow-gpu /path/to/rckangaroo")
binary=pathlib.Path(sys.argv[2]).resolve()
with tempfile.TemporaryDirectory(prefix="rck-gpu-resume-") as directory:
    checkpoint=pathlib.Path(directory)/"state.rck"
    common=[str(binary),"-gpu","0","-pubkey","0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798",
            "-start","0","-range","96","-dp","14","-blocks","1","-delay-ms","50","-save-seconds","1"]
    def run(resume):
        logpath=pathlib.Path(directory)/("resume.log" if resume else "start.log")
        with logpath.open("w") as log:
            proc=subprocess.Popen(common+["-resume" if resume else "-checkpoint",str(checkpoint)],
                                  cwd=directory,stdout=log,stderr=subprocess.STDOUT)
            old=checkpoint.stat().st_mtime_ns if resume else 0
            try:
                deadline=time.monotonic()+60
                while not checkpoint.exists() or checkpoint.stat().st_mtime_ns==old:
                    if proc.poll() is not None:raise RuntimeError(logpath.read_text())
                    if time.monotonic()>deadline:raise TimeoutError("No checkpoint within 60 seconds")
                    time.sleep(.1)
                proc.send_signal(signal.SIGINT)
                assert proc.wait(timeout=30)==0,logpath.read_text()
            finally:
                if proc.poll() is None:
                    proc.kill();proc.wait()
        return logpath.read_text()
    first=run(False)
    before=int(re.findall(r"Checkpoint saved: .* \((\d+) DPs\)",first)[-1])
    second=run(True)
    loaded=int(re.search(r"Checkpoint loaded: .* \((\d+) DPs\)",second)[1])
    after=int(re.findall(r"Checkpoint saved: .* \((\d+) DPs\)",second)[-1])
    assert loaded==before and after>=loaded,(before,loaded,after,second)
    print(f"GPU resume integration passed: {loaded} DPs restored, {after} after continuation")
