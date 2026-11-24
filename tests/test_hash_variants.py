"""Check the actual CUDA hash headers on CPU against independent hashlib."""
import ctypes
import hashlib
from pathlib import Path
import random
import struct
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]

def messages(random_messages=1024):
    values=[bytes([prefix])+bytes([fill])*32 for prefix in (2,3) for fill in (0,255)]
    for bit in range(256):
        values.append(bytes([2+(bit%2)])+(1<<bit).to_bytes(32,'big'))
    rng=random.Random(0x5348413136)
    values.extend(bytes([2+(i%2)])+rng.randbytes(32) for i in range(random_messages))
    return values

def vectors(path,random_messages=1024):
    values=messages(random_messages=random_messages)
    with path.open('wb') as f:
        f.write(struct.pack('<I',len(values)))
        for message in values:
            words=struct.unpack('>9I',message+b'\0'*3)
            sha=hashlib.sha256(message).digest()
            f.write(struct.pack('<9I',*words)+sha+hashlib.new('ripemd160',sha).digest())
    return len(values)

def main():
    a,b,c=0xf0,0xcc,0xaa
    assert a^b^c==0x96 and ((a&b)^(~a&c))==0xca and ((a&b)^(a&c)^(b&c))==0xe8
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
#if KRACKPOT_RIPEMD_SCHEDULE >= 2
extern "C" int check_early_match(const uint32_t *input,const uint32_t *target) {
    uint32_t sha[8],little[8];
    sha256_pubkey33(input,sha);
    for(int i=0;i<8;i++)little[i]=__builtin_bswap32(sha[i]);
    return ripemd160_sha32_match(little,target);
}
#endif
''')
        count=0;pointer=ctypes.POINTER(ctypes.c_uint32)
        configs=[(v,u,0,0,0) for v in (0,1,2) for u in (16,4)]
        configs += [(0,16,s,r,0) for s,r in ((1,0),(2,0),(0,1),(1,1),(2,1),(0,2),(0,3),(0,4),(3,3))]
        configs += [(0,16,0,3,f) for f in (1,2,3,4)]
        for variant,unroll,sha_schedule,rm_schedule,hash_fma in configs:
            libpath=folder/f'hash-{variant}-{unroll}-{sha_schedule}-{rm_schedule}-{hash_fma}.so'
            subprocess.run(['c++','-O2','-shared','-fPIC','-I'+str(ROOT/'include'),
                            f'-DKRACKPOT_SHA_VARIANT={variant}',f'-DKRACKPOT_RIPEMD_UNROLL={unroll}',
                            f'-DKRACKPOT_SHA_SCHEDULE={sha_schedule}',f'-DKRACKPOT_RIPEMD_SCHEDULE={rm_schedule}',
                            f'-DKRACKPOT_HASH_FMA={hash_fma}',
                            str(source),'-o',str(libpath)],check=True)
            lib=ctypes.CDLL(str(libpath));lib.check_hash.argtypes=[pointer]*3
            if variant:lib.direct_rolling.argtypes=[pointer]*2
            if rm_schedule>=2:
                lib.check_early_match.argtypes=[pointer]*2
                lib.check_early_match.restype=ctypes.c_int
            for message in messages():
                words=(ctypes.c_uint32*9)(*struct.unpack('>9I',message+b'\0'*3))
                sha=(ctypes.c_uint32*8)();rm=(ctypes.c_uint32*5)()
                lib.check_hash(words,sha,rm)
                expected=hashlib.sha256(message).digest()
                expected_rm=hashlib.new('ripemd160',expected).digest()
                assert struct.pack('>8I',*sha)==expected,(variant,unroll,sha_schedule,rm_schedule,'sha')
                assert struct.pack('<5I',*rm)==expected_rm,(variant,unroll,sha_schedule,rm_schedule,'ripemd')
                if variant:
                    lib.direct_rolling(words,sha)
                    assert struct.pack('>8I',*sha)==expected,'direct rolling'
                if rm_schedule>=2:
                    assert lib.check_early_match(words,rm)==1,'early exact match'
                    for flip in range(5):
                        bad=(ctypes.c_uint32*5)(*rm);bad[flip]^=1
                        assert lib.check_early_match(words,bad)==0,('early mismatch',flip)
                count+=1
        print(f'{count:,} SHA-256/HASH160 checks passed across {len(configs)} hash configurations')

if __name__=='__main__':main()
