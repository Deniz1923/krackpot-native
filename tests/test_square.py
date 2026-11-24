"""Independent integer checks of the actual device-header arithmetic, compiled for CPU."""
import ctypes
from pathlib import Path
import random
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
P=2**256-2**32-977

def cases():
    values=[0,1,2,P-2,P-1,P,P+1,2**256-1]
    for bit in range(256):
        values.extend([1<<bit,(1<<bit)-1,min(2**256-1,(1<<bit)+1)])
    rng=random.Random(0x535155415245)
    values.extend(rng.getrandbits(256) for _ in range(20000))
    for limb in range(8):
        for value in (0xffffffff,0xfffffffe,0x80000000,1):values.append(value<<(32*limb))
    return values

def main():
    with tempfile.TemporaryDirectory(prefix='krackpot-square-cpu-') as directory:
        folder=Path(directory)
        source=folder/'square.cpp'
        source.write_text('''
#define __device__
#define __forceinline__ inline
#define KRACKPOT_SPECIALIZED_SQUARE 1
#include "uint256_device.h"
#include <cstring>
extern "C" void test_square(const uint32_t *input,uint32_t *raw,uint32_t *field,uint32_t *alias) {
    uint256_t a,r;std::memcpy(&a,input,32);
    u256_square(&a,raw);
    fp_sqr(&a,&r);std::memcpy(field,&r,32);
    fp_sqr(&a,&a);std::memcpy(alias,&a,32);
}
extern "C" void test_inverse(const uint32_t *input,uint32_t *out) {
    uint256_t a,r;std::memcpy(&a,input,32);fp_inv(&a,&r);std::memcpy(out,&r,32);
}
''')
        library=folder/'square.so'
        subprocess.run(['c++','-O3','-std=c++17','-shared','-fPIC','-I'+str(ROOT/'include'),str(source),'-o',str(library)],check=True)
        lib=ctypes.CDLL(str(library));pointer=ctypes.POINTER(ctypes.c_uint32)
        lib.test_square.argtypes=[pointer]*4;lib.test_square.restype=None
        lib.test_inverse.argtypes=[pointer]*2;lib.test_inverse.restype=None
        def limbs(value):return (ctypes.c_uint32*8)(*((value>>(32*i))&0xffffffff for i in range(8)))
        def integer(words):return sum(int(x)<<(32*i) for i,x in enumerate(words))
        values=cases()
        for value in values:
            raw=(ctypes.c_uint32*16)();field=(ctypes.c_uint32*8)();alias=(ctypes.c_uint32*8)()
            lib.test_square(limbs(value),raw,field,alias)
            assert integer(raw)==value*value,('raw square',hex(value))
            assert integer(field)==pow(value,2,P),('field square',hex(value))
            assert integer(alias)==pow(value,2,P),('in-place square',hex(value))
        for value in values[:1000]:
            a=value%P
            if not a:continue
            output=(ctypes.c_uint32*8)();lib.test_inverse(limbs(a),output)
            assert integer(output)==pow(a,-1,P),('inverse with specialized squares',hex(a))

        # Also test safegcd inverse and lazy-mod paths compiled directly from uint256_device.h.
        sg_src=folder/'safegcd.cpp'
        sg_src.write_text('''
#define __device__
#define __forceinline__ inline
#define KRACKPOT_SPECIALIZED_SQUARE 1
#define KRACKPOT_REDUCE_FUSED 1
#define KRACKPOT_REDUCE_COMPACT 1
#define KRACKPOT_LAZY_MOD 1
#define KRACKPOT_INV_SAFEGCD 1
#include "uint256_device.h"
#include <cstring>
extern "C" void test_safegcd(const uint32_t *input,uint32_t *out) {
    uint256_t a,r;std::memcpy(&a,input,32);fp_inv(&a,&r);std::memcpy(out,&r,32);
}
extern "C" void test_lazy_sqr(const uint32_t *input,uint32_t *out) {
    uint256_t a,r;std::memcpy(&a,input,32);fp_sqr_lazy(&a,&r);std::memcpy(out,&r,32);
}
''')
        sg_lib_path=folder/'safegcd.so'
        subprocess.run(['c++','-O3','-std=c++17','-shared','-fPIC','-I'+str(ROOT/'include'),str(sg_src),'-o',str(sg_lib_path)],check=True)
        sg_lib=ctypes.CDLL(str(sg_lib_path))
        sg_lib.test_safegcd.argtypes=[pointer]*2;sg_lib.test_safegcd.restype=None
        sg_lib.test_lazy_sqr.argtypes=[pointer]*2;sg_lib.test_lazy_sqr.restype=None
        for value in values[:1500]:
            output=(ctypes.c_uint32*8)()
            sg_lib.test_safegcd(limbs(value),output)
            want=pow(value%P,-1,P) if value%P else 0
            assert integer(output)==want,('safegcd inverse',hex(value),hex(integer(output)),hex(want))
            sg_lib.test_lazy_sqr(limbs(value),output)
            got_sq=integer(output)
            assert got_sq<(1<<256) and (got_sq%P)==pow(value,2,P),('lazy sqr',hex(value))
        print(f'{len(values):,} raw/field/in-place squares, safegcd, and lazy-mod checks match independent Python integers')

if __name__=='__main__':main()
