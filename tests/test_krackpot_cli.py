"""Validate local planning without entering a GPU search."""
import pathlib
import subprocess
import sys
import tempfile
binary=str(pathlib.Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory(prefix="krackpot-cli-") as directory:
    exclusions=pathlib.Path(directory)/"excluded.txt"
    exclusions.write_text("400000000000000002 400000000000000004\n400000000000000004 400000000000000005\n")
    base=[binary,"--plan","--range-start","400000000000000000","--range-end","400000000000000009","--exclude",str(exclusions)]
    p=subprocess.run(base,cwd=directory,capture_output=True,text=True,timeout=5)
    assert p.returncode==0,(p.stdout,p.stderr)
    assert "explicitly excluded: 4; eligible: 6" in p.stdout,p.stdout
    assert not (pathlib.Path(directory)/"search-progress.dat").exists()
    for extra in [["--range-start","40000000000000000z"],["--range-end","1"]]:
        p=subprocess.run(base+extra,cwd=directory,capture_output=True,text=True,timeout=5)
        assert p.returncode!=0,(extra,p.stdout,p.stderr)
    exclusions.write_text("400000000000000004 400000000000000002\n")
    p=subprocess.run(base,cwd=directory,capture_output=True,text=True,timeout=5)
    assert p.returncode!=0,(p.stdout,p.stderr)
print("offline CLI range/exclusion planning passed")

for duration in ["0","31","nan","five"]:
    p=subprocess.run([binary,"--benchmark",duration],capture_output=True,text=True,timeout=5)
    assert p.returncode!=0 and "Using GPU:" not in p.stdout,(duration,p.stdout,p.stderr)

for value in ["garbage","-1","1tail"]:
    p=subprocess.run([binary,"--device",value,"--plan"],capture_output=True,text=True,timeout=5)
    assert p.returncode!=0 and "Using GPU:" not in p.stdout,(value,p.stdout,p.stderr)

for option in ["--selftest","--selftest-cpu"]:
    p=subprocess.run([binary,"--plan",option],capture_output=True,text=True,timeout=5)
    assert p.returncode!=0 and "cannot be combined" in p.stderr,(p.stdout,p.stderr)

# Saved work before the first exclusion must survive migration. This fixture's
# next key and FNV checksum are fixed independently of the import implementation.
with tempfile.TemporaryDirectory(prefix="krackpot-import-cli-") as directory:
    root=pathlib.Path(directory)
    source=root/'full.dat';target=root/'excluded.dat';exclusions=root/'exclusions.txt'
    original=("KRACKPOT_PROGRESS_V1\n00000000000000400000000000000000\n"
              "00000000000000400000000000000009\n00000000000000400000000000000003\n"
              "60405c99f8407eaf\n")
    source.write_text(original)
    exclusions.write_text('400000000000000005 400000000000000007\n')
    args=[binary,'--range-start','400000000000000000','--range-end','400000000000000009',
          '--exclude',str(exclusions),'--progress',str(target),'--import-progress',str(source)]
    p=subprocess.run(args,cwd=directory,capture_output=True,text=True,timeout=5)
    assert p.returncode==0,(p.stdout,p.stderr)
    assert 'Using GPU:' not in p.stdout and not (root/'calibration.bin').exists(),p.stdout
    saved=target.read_bytes()
    assert saved.decode().splitlines()[0]=='KRACKPOT_PROGRESS_V2'
    assert saved.decode().splitlines()[4]=='00000000000000400000000000000003'
    assert source.read_text()==original
    p=subprocess.run(args,cwd=directory,capture_output=True,text=True,timeout=5)
    assert p.returncode==0 and target.read_bytes()==saved,(p.stdout,p.stderr)
    for conflict in ('--plan','--selftest','--selftest-cpu','--benchmark'):
        extra=[conflict,'1'] if conflict=='--benchmark' else [conflict]
        p=subprocess.run(args+extra,cwd=directory,capture_output=True,text=True,timeout=5)
        assert p.returncode!=0 and 'Using GPU:' not in p.stdout,(p.stdout,p.stderr)
        assert target.read_bytes()==saved and source.read_text()==original
print('CPU-only one-way progress import passed')

with tempfile.TemporaryDirectory(prefix='krackpot-order-plan-') as directory:
    for flag,label in [('--shuffle','Shuffled chunks'),('--sequential','Sequential')]:
        p=subprocess.run([binary,'--plan',flag],cwd=directory,capture_output=True,text=True,timeout=5)
        assert p.returncode==0 and label in p.stdout,(p.stdout,p.stderr)
        assert not list(pathlib.Path(directory).iterdir())
    for extra in [['--shuffle','--sequential'],['--shuffle','--selftest'],
                  ['--shuffle','--benchmark','1']]:
        p=subprocess.run([binary]+extra,cwd=directory,capture_output=True,text=True,timeout=5)
        assert p.returncode!=0 and 'Using GPU:' not in p.stdout,(p.stdout,p.stderr)
print('offline order selection passed')

for options in [['--benchmark-keys','0','--benchmark','1'],
                ['--benchmark-keys','268435457','--benchmark','1'],
                ['--benchmark-keys','wrong','--benchmark','1'],['--benchmark-keys','67108864']]:
    p=subprocess.run([binary]+options,capture_output=True,text=True,timeout=5)
    assert p.returncode!=0 and 'Using GPU:' not in p.stdout,(options,p.stdout,p.stderr)
