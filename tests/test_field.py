"""Independent Python integer and affine-curve oracles for actual device code."""
import ctypes
from pathlib import Path
import random
import struct
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
P=2**256-2**32-977
MASK=2**256-1
G=(0x79be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798,
   0x483ada7726a3c4655da4fbfc0e1108a8fd17b448a68554199c47d08ffb10d4b8)

def words(value,n=8):return [(value>>(32*i))&0xffffffff for i in range(n)]

def add(a,b):
    if a is None:return b
    if b is None:return a
    x,y=a;u,v=b
    if x==u:
        if (y+v)%P==0:return None
        slope=3*x*x*pow(2*y,-1,P)%P
    else:slope=(v-y)*pow(u-x,-1,P)%P
    rx=(slope*slope-x-u)%P
    return rx,(slope*(x-rx)-y)%P

def multiply(k):
    r=None;p=G
    while k:
        if k&1:r=add(r,p)
        p=add(p,p);k>>=1
    return r

def records(random_pairs=12000):
    rng=random.Random(0x4649454c44)
    edges=[0,1,2,977,2**32-1,2**32,2**32+977,P-2,P-1,P,P+1,MASK]
    pairs=[(a,b) for a in edges for b in edges]
    for bit in range(256):
        a=(1<<bit)-1
        pairs.extend([(a,MASK),(a,MASK^a),(1<<bit,1<<((bit+127)%256))])
    # Arbitrary 512-bit values, including exact multiples of p and their neighbors.
    for k in [1,2,977,2**32-1,2**32,2**256-1,2**256,2**256+2**32+977]:
        for delta in (-1,0,1):
            t=k*P+delta
            if 0<=t<2**512:pairs.append((t&MASK,t>>256))
    pairs.extend((rng.getrandbits(256),rng.getrandbits(256)) for _ in range(random_pairs))
    for a,b in pairs:
        expected=words(a*b,16)+words((a+(b<<256))%P)
        expected+=words(a*b%P)*3+words(a*a%P)
        yield [0]+words(a)+words(b)+[0]*24+expected+[0]*(104-len(expected))
    points=[None,G]
    for _ in range(126):points.append(add(points[-1],G))
    points.extend(multiply(rng.getrandbits(256)) for _ in range(32))
    for i,a in enumerate(points):
        # Same/opposite points and unrelated additions, with nontrivial Jacobian Z.
        for b in (G,a if a else G,(a[0],-a[1]%P) if a else G,points[rng.randrange(1,len(points))]):
            z=rng.choice([1,2,P-1,rng.randrange(1,P)]) if a else 0
            x,y=a if a else (0,0)
            inp=words(x*z*z%P)+words(y*pow(z,3,P)%P)+words(z)+words(b[0])+words(b[1])
            def affine(p):return words(p[0])+words(p[1])+[0] if p else [0]*16+[1]
            expected=affine(add(a,a))+affine(add(a,b))
            general=affine(add(a,b) if a and a[0]!=b[0] else None)
            yield [1]+inp+expected*2+general*2+[0]*2
    for a in points[1:]:
        for b in (G,points[rng.randrange(1,len(points))]):
            if a[0]==b[0]:continue
            plus=add(a,b);minus=add(a,(b[0],-b[1]%P))
            expected=words(plus[0])+words(plus[1])+[0]+words(minus[0])+words(minus[1])+[0]
            inp=words(a[0])+words(a[1])+words(b[0])+words(b[1])+[0]*8
            yield [2]+inp+expected*2+[0]*36
    # Direct canonical fp_add / fp_sub / fp_neg / fp_dbl / fp_tri + alias checks (kind 3).
    c_edges=[0,1,2,976,977,978,2**32-1,2**32,2**32+976,2**32+977,2**32+978,P-2**32-978,P-2**32-977,P-2,P-1]
    c_pairs=[(a,b) for a in c_edges for b in c_edges]
    for v in (1,2,977,2**32,2**32+977,2**128,(P-1)//2):
        for delta in (-1,0,1):
            b=(P-v+delta)%P
            c_pairs.append((v%P,b))
    c_pairs.extend((rng.randrange(P),rng.randrange(P)) for _ in range(min(4000,random_pairs)))
    for a,b in c_pairs:
        expected=(words((a+b)%P)*3+words((2*a)%P)+words((a-b)%P)*3+words(0)+
                  words((-a)%P)*2+words((2*a)%P)+words((3*a)%P))
        yield [3]+words(a)+words(b)+[0]*24+expected+[0]*(104-len(expected))

def vectors(path,random_pairs=12000):
    rows=list(records(random_pairs=random_pairs))
    with Path(path).open('wb') as f:
        f.write(struct.pack('<I',len(rows)))
        for row in rows:
            assert len(row)==145
            f.write(struct.pack('<145I',*row))
    return len(rows)

def main():
    rows=list(records());array=ctypes.c_uint32*145;output=ctypes.c_uint32*104
    with tempfile.TemporaryDirectory(prefix='krackpot-field-') as tmp:
        folder=Path(tmp);source=folder/'test.cpp'
        source.write_text('''#define __device__
#define __forceinline__ inline
#include "field_vectors.h"
extern "C" void evaluate(const field_vector *v,uint32_t *r){evaluate_field(v,r);}
''')
        for name,mul,reduce,shared,schedule,compact in [('baseline',0,0,0,0,0),('column',1,0,0,0,0),('fused',0,1,0,0,0),('combined',1,1,0,0,0),('shared-pair',0,1,1,0,0),('stream-fold',0,1,0,2,0),('compact-inverse',0,1,0,0,0),('reduce-compact',0,1,0,0,1)]:
            binary=folder/(name+'.so')
            subprocess.run(['c++','-O2','-std=c++17','-shared','-fPIC','-I'+str(ROOT/'include'),
                            '-I'+str(ROOT/'tests'),f'-DKRACKPOT_MUL_COLUMN={mul}',
                            f'-DKRACKPOT_REDUCE_FUSED={reduce}',f'-DKRACKPOT_POINT_SHARED={shared}',
                            f'-DKRACKPOT_REDUCE_SCHEDULE={schedule}',
                            f'-DKRACKPOT_REDUCE_COMPACT={compact}',
                            f'-DKRACKPOT_INVERSE_COMPACT={int(name == "compact-inverse")}',
                            str(source),'-o',str(binary)],check=True)
            lib=ctypes.CDLL(str(binary));lib.evaluate.argtypes=[ctypes.POINTER(ctypes.c_uint32)]*2
            lib.evaluate.restype=None
            for i,row in enumerate(rows):
                out=output();lib.evaluate(array(*row),out)
                assert list(out)==row[41:],(name,i,'curve' if row[0] else 'field')
            print(f'{name}: {len(rows)} independent field/curve vectors passed',flush=True)

if __name__=='__main__':main()
