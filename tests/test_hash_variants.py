"""Check the actual CUDA hash headers on CPU against independent hashlib."""
import ctypes
import hashlib
from pathlib import Path
import random
import struct
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]

def messages():
    values=[bytes([prefix])+bytes([fill])*32 for prefix in (2,3) for fill in (0,255)]
    for bit in range(256):
        values.append(bytes([2+(bit%2)])+(1<<bit).to_bytes(32,'big'))
    rng=random.Random(0x5348413136)
    values.extend(bytes([2+(i%2)])+rng.randbytes(32) for i in range(1024))
    return values

def vectors(path):
    values=messages()
    with path.open('wb') as f:
        f.write(struct.pack('<I',len(values)))
        for message in values:
            words=struct.unpack('>9I',message+b'\0'*3)
            sha=hashlib.sha256(message).digest()
            f.write(struct.pack('<9I',*words)+sha+hashlib.new('ripemd160',sha).digest())
    return len(values)

def main():
    with tempfile.TemporaryDirectory(prefix='krackpot-hash-cpu-') as d:
        folder=Path(d);source=folder/'hash.cpp'
        source.write_text('''
#define __device__
#define __constant__
#define __forceinline__ inline
#include "sha256.h"
#include "ripemd160.h"
extern "C" void check_hash(const uint32_t *input,uint32_t *sha,uint32_t *rm) {
    sha256_pubkey33(input,sha);
    uint32_t little[8];
    for(int i=0;i<8;i++)little[i]=__builtin_bswap32(sha[i]);
    ripemd160_sha32(little,rm);
}
#if KRACKPOT_SHA_VARIANT != 0
extern "C" void direct_rolling(const uint32_t *input,uint32_t *sha) {
    sha256_pubkey33_rolling(input,sha);
}
#endif
''')
        count=0;pointer=ctypes.POINTER(ctypes.c_uint32)
        for variant in (0,1,2):
            for unroll in (16,4):
                libpath=folder/f'hash-{variant}-{unroll}.so'
                subprocess.run(['c++','-O2','-shared','-fPIC','-I'+str(ROOT/'include'),
                                f'-DKRACKPOT_SHA_VARIANT={variant}',f'-DKRACKPOT_RIPEMD_UNROLL={unroll}',
                                str(source),'-o',str(libpath)],check=True)
                lib=ctypes.CDLL(str(libpath));lib.check_hash.argtypes=[pointer]*3
                if variant:lib.direct_rolling.argtypes=[pointer]*2
                for message in messages():
                    words=(ctypes.c_uint32*9)(*struct.unpack('>9I',message+b'\0'*3))
                    sha=(ctypes.c_uint32*8)();rm=(ctypes.c_uint32*5)()
                    lib.check_hash(words,sha,rm)
                    expected=hashlib.sha256(message).digest()
                    assert struct.pack('>8I',*sha)==expected,(variant,unroll,'sha')
                    assert struct.pack('<5I',*rm)==hashlib.new('ripemd160',expected).digest(),(variant,unroll,'ripemd')
                    if variant:
                        lib.direct_rolling(words,sha)
                        assert struct.pack('>8I',*sha)==expected,'direct rolling'
                    count+=1
        print(f'{count:,} SHA-256/HASH160 checks passed across all six hash configurations')

if __name__=='__main__':main()
