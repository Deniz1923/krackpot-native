"""These invocations must all exit before CUDA initialization."""
import subprocess
import sys
binary=sys.argv[1]
for args, code in [([],2),(["--help"],0),(["-gpu"],2),(["-gpu","0","-dp"],2),(["-gpu","0","-dp","60"],2),(["-gpu","0","-delay-ms","bad"],2),(["-gpu","0"],2),(["-gpu","0","-range","40oops"],2),(["-gpu","0","-start",""],2)]:
 p=subprocess.run([binary,*args],capture_output=True,text=True,timeout=5)
 assert p.returncode==code,(args,p.returncode,p.stdout,p.stderr)
 assert "CUDA devices:" not in p.stdout,(args,p.stdout)
print("CLI validation passed without GPU initialization")
base=["-gpu","0","-pubkey","0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798","-start","0","-range","32","-dp","14"]
for extra in [["-range","40oops"],["-start",""],["-start","ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"]]:
 p=subprocess.run([binary,*base,*extra],capture_output=True,text=True,timeout=5)
 assert p.returncode==2,(extra,p.returncode,p.stdout,p.stderr)
 assert "No supported GPUs" not in p.stdout and "CUDA devices:" not in p.stdout,(extra,p.stdout)

for args,want,needle in [
 (["--plan","-range","139","-dp","auto","-dp-memory-mib","4096"],0,"Selected DP: 44"),
 (["--plan","-range","139","-dp","auto","-dp-memory-mib","4096","-turbo"],2,""),
 ([*base,"-dp","44","-turbo"],2,""),
 ([*base,"-dp","61"],2,""),
]:
 p=subprocess.run([binary,*args],capture_output=True,text=True,timeout=5)
 assert p.returncode==want,(args,p.returncode,p.stdout,p.stderr)
 assert needle in p.stdout,(args,p.stdout)
 assert "CUDA devices:" not in p.stdout,(args,p.stdout)
