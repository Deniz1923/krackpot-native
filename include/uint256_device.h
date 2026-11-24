#ifndef UINT256_DEVICE_H
#define UINT256_DEVICE_H

#include "uint256.h"

/*
 * Device-side 256-bit arithmetic modulo the secp256k1 field prime
 *   p = 2^256 - 2^32 - 977 = 0xFFFFFFFF...FFFFFFFEFFFFFC2F.
 *
 * Limbs are little-endian 32-bit words. Products are formed as 512-bit
 * values and reduced with the pseudo-Mersenne identity
 *   2^256 = 2^32 + 977 (mod p).
 */

static __device__ __forceinline__ uint256_t p256_value(void) {
    uint256_t p = {{
        0xFFFFFC2F, 0xFFFFFFFE, 0xFFFFFFFF, 0xFFFFFFFF,
        0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF
    }};
    return p;
}

static __device__ __forceinline__ uint32_t u256_is_zero(const uint256_t *a) {
    return (a->limbs[0] | a->limbs[1] | a->limbs[2] | a->limbs[3] |
            a->limbs[4] | a->limbs[5] | a->limbs[6] | a->limbs[7]) == 0;
}

static __device__ __forceinline__ uint32_t u256_eq(const uint256_t *a, const uint256_t *b) {
    return ((a->limbs[0] ^ b->limbs[0]) | (a->limbs[1] ^ b->limbs[1]) |
            (a->limbs[2] ^ b->limbs[2]) | (a->limbs[3] ^ b->limbs[3]) |
            (a->limbs[4] ^ b->limbs[4]) | (a->limbs[5] ^ b->limbs[5]) |
            (a->limbs[6] ^ b->limbs[6]) | (a->limbs[7] ^ b->limbs[7])) == 0;
}

static __device__ __forceinline__ uint32_t u256_geq(const uint256_t *a, const uint256_t *b) {
    for (int i = 7; i >= 0; i--) {
        if (a->limbs[i] != b->limbs[i])
            return a->limbs[i] > b->limbs[i];
    }
    return 1;
}

static __device__ __forceinline__ void u256_add_raw(const uint256_t *a, const uint256_t *b,
                                             uint256_t *r, uint32_t *carry) {
#if defined(__CUDA_ARCH__) && KRACKPOT_ADD_PTX
    uint32_t c;
    asm("{ .reg .u32 t<8>, cy;\n\t"
        "add.cc.u32  t0, %9,  %17;\n\t"
        "addc.cc.u32 t1, %10, %18;\n\t"
        "addc.cc.u32 t2, %11, %19;\n\t"
        "addc.cc.u32 t3, %12, %20;\n\t"
        "addc.cc.u32 t4, %13, %21;\n\t"
        "addc.cc.u32 t5, %14, %22;\n\t"
        "addc.cc.u32 t6, %15, %23;\n\t"
        "addc.cc.u32 t7, %16, %24;\n\t"
        "addc.u32    cy, 0,   0;\n\t"
        "mov.b32 %0, t0; mov.b32 %1, t1; mov.b32 %2, t2; mov.b32 %3, t3;\n\t"
        "mov.b32 %4, t4; mov.b32 %5, t5; mov.b32 %6, t6; mov.b32 %7, t7;\n\t"
        "mov.b32 %8, cy; }"
        : "=r"(r->limbs[0]), "=r"(r->limbs[1]), "=r"(r->limbs[2]), "=r"(r->limbs[3]),
          "=r"(r->limbs[4]), "=r"(r->limbs[5]), "=r"(r->limbs[6]), "=r"(r->limbs[7]),
          "=r"(c)
        : "r"(a->limbs[0]), "r"(a->limbs[1]), "r"(a->limbs[2]), "r"(a->limbs[3]),
          "r"(a->limbs[4]), "r"(a->limbs[5]), "r"(a->limbs[6]), "r"(a->limbs[7]),
          "r"(b->limbs[0]), "r"(b->limbs[1]), "r"(b->limbs[2]), "r"(b->limbs[3]),
          "r"(b->limbs[4]), "r"(b->limbs[5]), "r"(b->limbs[6]), "r"(b->limbs[7]));
    *carry = c;
#else
    uint64_t c = 0;
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        uint64_t s = (uint64_t)a->limbs[i] + b->limbs[i] + c;
        r->limbs[i] = (uint32_t)s;
        c = s >> 32;
    }
    *carry = (uint32_t)c;
#endif
}

static __device__ __forceinline__ void u256_sub_raw(const uint256_t *a, const uint256_t *b,
                                             uint256_t *r, uint32_t *borrow) {
#if defined(__CUDA_ARCH__) && KRACKPOT_ADD_PTX
    uint32_t bw;
    asm("{ .reg .u32 t<8>, b;\n\t"
        "sub.cc.u32  t0, %9,  %17;\n\t"
        "subc.cc.u32 t1, %10, %18;\n\t"
        "subc.cc.u32 t2, %11, %19;\n\t"
        "subc.cc.u32 t3, %12, %20;\n\t"
        "subc.cc.u32 t4, %13, %21;\n\t"
        "subc.cc.u32 t5, %14, %22;\n\t"
        "subc.cc.u32 t6, %15, %23;\n\t"
        "subc.cc.u32 t7, %16, %24;\n\t"
        "subc.u32    b,  0,   0;\n\t"
        "mov.b32 %0, t0; mov.b32 %1, t1; mov.b32 %2, t2; mov.b32 %3, t3;\n\t"
        "mov.b32 %4, t4; mov.b32 %5, t5; mov.b32 %6, t6; mov.b32 %7, t7;\n\t"
        "mov.b32 %8, b; }"
        : "=r"(r->limbs[0]), "=r"(r->limbs[1]), "=r"(r->limbs[2]), "=r"(r->limbs[3]),
          "=r"(r->limbs[4]), "=r"(r->limbs[5]), "=r"(r->limbs[6]), "=r"(r->limbs[7]),
          "=r"(bw)
        : "r"(a->limbs[0]), "r"(a->limbs[1]), "r"(a->limbs[2]), "r"(a->limbs[3]),
          "r"(a->limbs[4]), "r"(a->limbs[5]), "r"(a->limbs[6]), "r"(a->limbs[7]),
          "r"(b->limbs[0]), "r"(b->limbs[1]), "r"(b->limbs[2]), "r"(b->limbs[3]),
          "r"(b->limbs[4]), "r"(b->limbs[5]), "r"(b->limbs[6]), "r"(b->limbs[7]));
    *borrow = bw & 1u;
#else
    uint64_t b_w = 0;
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        uint64_t s = (uint64_t)a->limbs[i] - b->limbs[i] - b_w;
        r->limbs[i] = (uint32_t)s;
        b_w = (s >> 63) & 1;
    }
    *borrow = (uint32_t)b_w;
#endif
}

static __device__ __forceinline__ void fp_add(const uint256_t *a, const uint256_t *b, uint256_t *r) {
#if defined(__CUDA_ARCH__) && KRACKPOT_ADD_PTX
    /* Canonical a, b < p = 2^256 - c (c = 2^32 + 977).
     * a + b >= p iff (a + b) overflows 2^256 OR (a + b) + c overflows 2^256. */
    asm("{ .reg .u32 s<8>, u<8>, cab, cred, use_u;\n\t"
        ".reg .pred p;\n\t"
        "add.cc.u32  s0, %8,  %16;\n\t"
        "addc.cc.u32 s1, %9,  %17;\n\t"
        "addc.cc.u32 s2, %10, %18;\n\t"
        "addc.cc.u32 s3, %11, %19;\n\t"
        "addc.cc.u32 s4, %12, %20;\n\t"
        "addc.cc.u32 s5, %13, %21;\n\t"
        "addc.cc.u32 s6, %14, %22;\n\t"
        "addc.cc.u32 s7, %15, %23;\n\t"
        "addc.u32    cab, 0,  0;\n\t"
        "add.cc.u32  u0, s0,  977;\n\t"
        "addc.cc.u32 u1, s1,  1;\n\t"
        "addc.cc.u32 u2, s2,  0;\n\t"
        "addc.cc.u32 u3, s3,  0;\n\t"
        "addc.cc.u32 u4, s4,  0;\n\t"
        "addc.cc.u32 u5, s5,  0;\n\t"
        "addc.cc.u32 u6, s6,  0;\n\t"
        "addc.cc.u32 u7, s7,  0;\n\t"
        "addc.u32    cred, 0, 0;\n\t"
        "or.b32      use_u, cab, cred;\n\t"
        "setp.ne.u32 p, use_u, 0;\n\t"
        "selp.u32    %0, u0, s0, p;\n\t"
        "selp.u32    %1, u1, s1, p;\n\t"
        "selp.u32    %2, u2, s2, p;\n\t"
        "selp.u32    %3, u3, s3, p;\n\t"
        "selp.u32    %4, u4, s4, p;\n\t"
        "selp.u32    %5, u5, s5, p;\n\t"
        "selp.u32    %6, u6, s6, p;\n\t"
        "selp.u32    %7, u7, s7, p; }"
        : "=r"(r->limbs[0]), "=r"(r->limbs[1]), "=r"(r->limbs[2]), "=r"(r->limbs[3]),
          "=r"(r->limbs[4]), "=r"(r->limbs[5]), "=r"(r->limbs[6]), "=r"(r->limbs[7])
        : "r"(a->limbs[0]), "r"(a->limbs[1]), "r"(a->limbs[2]), "r"(a->limbs[3]),
          "r"(a->limbs[4]), "r"(a->limbs[5]), "r"(a->limbs[6]), "r"(a->limbs[7]),
          "r"(b->limbs[0]), "r"(b->limbs[1]), "r"(b->limbs[2]), "r"(b->limbs[3]),
          "r"(b->limbs[4]), "r"(b->limbs[5]), "r"(b->limbs[6]), "r"(b->limbs[7]));
#else
    uint256_t p = p256_value();
    uint256_t s;
    uint32_t carry;
    u256_add_raw(a, b, &s, &carry);
    if (carry || u256_geq(&s, &p)) {
        uint32_t borrow;
        u256_sub_raw(&s, &p, r, &borrow);
    } else {
        *r = s;
    }
#endif
}

static __device__ __forceinline__ void fp_sub(const uint256_t *a, const uint256_t *b, uint256_t *r) {
#if defined(__CUDA_ARCH__) && KRACKPOT_ADD_PTX
    /* Canonical a, b < p: if a < b (bw = 0xffffffff), add p mod 2^256 by
     * subtracting c = 2^32 + 977; otherwise subtract 0. */
    asm("{ .reg .u32 s<8>, bw, c0, c1;\n\t"
        "sub.cc.u32  s0, %8,  %16;\n\t"
        "subc.cc.u32 s1, %9,  %17;\n\t"
        "subc.cc.u32 s2, %10, %18;\n\t"
        "subc.cc.u32 s3, %11, %19;\n\t"
        "subc.cc.u32 s4, %12, %20;\n\t"
        "subc.cc.u32 s5, %13, %21;\n\t"
        "subc.cc.u32 s6, %14, %22;\n\t"
        "subc.cc.u32 s7, %15, %23;\n\t"
        "subc.u32    bw, 0,   0;\n\t"
        "and.b32     c0, bw,  977;\n\t"
        "and.b32     c1, bw,  1;\n\t"
        "sub.cc.u32  s0, s0,  c0;\n\t"
        "subc.cc.u32 s1, s1,  c1;\n\t"
        "subc.cc.u32 s2, s2,  0;\n\t"
        "subc.cc.u32 s3, s3,  0;\n\t"
        "subc.cc.u32 s4, s4,  0;\n\t"
        "subc.cc.u32 s5, s5,  0;\n\t"
        "subc.cc.u32 s6, s6,  0;\n\t"
        "subc.u32    s7, s7,  0;\n\t"
        "mov.b32 %0, s0; mov.b32 %1, s1; mov.b32 %2, s2; mov.b32 %3, s3;\n\t"
        "mov.b32 %4, s4; mov.b32 %5, s5; mov.b32 %6, s6; mov.b32 %7, s7; }"
        : "=r"(r->limbs[0]), "=r"(r->limbs[1]), "=r"(r->limbs[2]), "=r"(r->limbs[3]),
          "=r"(r->limbs[4]), "=r"(r->limbs[5]), "=r"(r->limbs[6]), "=r"(r->limbs[7])
        : "r"(a->limbs[0]), "r"(a->limbs[1]), "r"(a->limbs[2]), "r"(a->limbs[3]),
          "r"(a->limbs[4]), "r"(a->limbs[5]), "r"(a->limbs[6]), "r"(a->limbs[7]),
          "r"(b->limbs[0]), "r"(b->limbs[1]), "r"(b->limbs[2]), "r"(b->limbs[3]),
          "r"(b->limbs[4]), "r"(b->limbs[5]), "r"(b->limbs[6]), "r"(b->limbs[7]));
#else
    uint256_t p = p256_value();
    uint256_t s;
    uint32_t borrow;
    u256_sub_raw(a, b, &s, &borrow);
    if (borrow) {
        uint32_t carry;
        u256_add_raw(&s, &p, r, &carry);
    } else {
        *r = s;
    }
#endif
}

static __device__ __forceinline__ void fp_neg(const uint256_t *a, uint256_t *r) {
#if defined(__CUDA_ARCH__) && KRACKPOT_ADD_PTX
    uint32_t nz = a->limbs[0] | a->limbs[1] | a->limbs[2] | a->limbs[3] |
                  a->limbs[4] | a->limbs[5] | a->limbs[6] | a->limbs[7];
    asm("{ .reg .u32 s<8>;\n\t"
        ".reg .pred p;\n\t"
        "sub.cc.u32  s0, 0xFFFFFC2F, %8;\n\t"
        "subc.cc.u32 s1, 0xFFFFFFFE, %9;\n\t"
        "subc.cc.u32 s2, 0xFFFFFFFF, %10;\n\t"
        "subc.cc.u32 s3, 0xFFFFFFFF, %11;\n\t"
        "subc.cc.u32 s4, 0xFFFFFFFF, %12;\n\t"
        "subc.cc.u32 s5, 0xFFFFFFFF, %13;\n\t"
        "subc.cc.u32 s6, 0xFFFFFFFF, %14;\n\t"
        "subc.u32    s7, 0xFFFFFFFF, %15;\n\t"
        "setp.ne.u32 p, %16, 0;\n\t"
        "selp.u32    %0, s0, 0, p;\n\t"
        "selp.u32    %1, s1, 0, p;\n\t"
        "selp.u32    %2, s2, 0, p;\n\t"
        "selp.u32    %3, s3, 0, p;\n\t"
        "selp.u32    %4, s4, 0, p;\n\t"
        "selp.u32    %5, s5, 0, p;\n\t"
        "selp.u32    %6, s6, 0, p;\n\t"
        "selp.u32    %7, s7, 0, p; }"
        : "=r"(r->limbs[0]), "=r"(r->limbs[1]), "=r"(r->limbs[2]), "=r"(r->limbs[3]),
          "=r"(r->limbs[4]), "=r"(r->limbs[5]), "=r"(r->limbs[6]), "=r"(r->limbs[7])
        : "r"(a->limbs[0]), "r"(a->limbs[1]), "r"(a->limbs[2]), "r"(a->limbs[3]),
          "r"(a->limbs[4]), "r"(a->limbs[5]), "r"(a->limbs[6]), "r"(a->limbs[7]),
          "r"(nz));
#else
    if (u256_is_zero(a)) {
        *r = *a;
        return;
    }
    uint256_t p = p256_value();
    uint32_t borrow;
    u256_sub_raw(&p, a, r, &borrow);
#endif
}

static __device__ __forceinline__ uint64_t mul32(uint32_t a, uint32_t b) {
    return (uint64_t)a * b;
}

#if KRACKPOT_REDUCE_SCHEDULE
static __device__ __forceinline__ uint32_t reduce_first_limb(uint32_t *low, uint32_t high,
                                                            uint32_t previous, uint32_t carry) {
#if defined(__CUDA_ARCH__) && KRACKPOT_REDUCE_SCHEDULE == 1
    uint32_t next;
    asm("{ .reg .u32 l,h;\n\t"
        "mad.lo.cc.u32 l, %2, 977, %0;\n\t"
        "madc.hi.u32 h, %2, 977, 0;\n\t"
        "add.cc.u32 l, l, %3; addc.u32 h, h, 0;\n\t"
        "add.cc.u32 l, l, %4; addc.u32 h, h, 0;\n\t"
        "mov.b32 %0, l; mov.b32 %1, h; }"
        : "+r"(*low), "=r"(next) : "r"(high), "r"(previous), "r"(carry));
    return next;
#else
    uint64_t sum = (uint64_t)high * 977u + *low + previous + carry;
    *low = (uint32_t)sum;
    return (uint32_t)(sum >> 32);
#endif
}
#endif

#if KRACKPOT_REDUCE_SCHEDULE == 2
static __device__ __forceinline__ uint64_t mul_fold_columns(const uint256_t *a, const uint256_t *b, uint32_t *r) {
    uint32_t lo = 0, mid = 0, hi = 0, carry = 0, previous = 0;
    #pragma unroll
    for (int column = 0; column < 16; column++) {
        #pragma unroll
        for (int i = 0; i < 8; i++) {
            int j = column - i;
            if (j >= 0 && j < 8) {
#if defined(__CUDA_ARCH__)
                asm("{ .reg .u32 l, m, h;\n\t"
                    "mad.lo.cc.u32 l, %3, %4, %0;\n\t"
                    "madc.hi.cc.u32 m, %3, %4, %1;\n\t"
                    "addc.u32 h, %2, 0;\n\t"
                    "mov.b32 %0, l; mov.b32 %1, m; mov.b32 %2, h; }"
                    : "+r"(lo), "+r"(mid), "+r"(hi)
                    : "r"(a->limbs[i]), "r"(b->limbs[j]));
#else
                uint64_t product = (uint64_t)a->limbs[i] * b->limbs[j] + lo;
                lo = (uint32_t)product;
                uint64_t upper = (product >> 32) + mid;
                mid = (uint32_t)upper;
                hi += upper >> 32;
#endif
            }
        }
        if (column >= 8) {
            carry = reduce_first_limb(&r[column-8],lo,previous,carry);
            previous = lo;
        } else {
            r[column] = lo;
        }
        lo = mid; mid = hi; hi = 0;
    }
    return (uint64_t)previous + carry;
}
#endif

/* 256x256 -> 512-bit product. */
static __device__ void u256_mul(const uint256_t *a, const uint256_t *b, uint32_t r[16]) {
#if defined(__CUDA_ARCH__) && KRACKPOT_MUL_PTX == 1
    #pragma unroll
    for (int k = 0; k < 16; k++) r[k] = 0;
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        uint32_t carry = 0;
        #pragma unroll
        for (int j = 0; j < 8; j++) {
            /* Keep the entire CC lifetime inside one asm block. */
            asm("{ .reg .u32 lo, hi;\n\t"
                "mad.lo.cc.u32 lo, %2, %3, %4;\n\t"
                "madc.hi.u32 hi, %2, %3, 0;\n\t"
                "add.cc.u32 lo, lo, %5;\n\t"
                "addc.u32 hi, hi, 0;\n\t"
                "mov.b32 %0, lo; mov.b32 %1, hi; }"
                : "=r"(r[i+j]), "=r"(carry)
                : "r"(a->limbs[i]), "r"(b->limbs[j]), "r"(r[i+j]), "r"(carry));
        }
        r[i+8] = carry;
    }
#elif defined(__CUDA_ARCH__) && KRACKPOT_MUL_PTX == 2
    #pragma unroll
    for (int k = 0; k < 16; k++) r[k] = 0;
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        /* Low products propagate carries first; high products form the next sweep. */
        asm("{ .reg .u32 t<9>;\n\t"
            "mad.lo.cc.u32  t0, %9, %10, %18;\n\t"
            "madc.lo.cc.u32 t1, %9, %11, %19;\n\t"
            "madc.lo.cc.u32 t2, %9, %12, %20;\n\t"
            "madc.lo.cc.u32 t3, %9, %13, %21;\n\t"
            "madc.lo.cc.u32 t4, %9, %14, %22;\n\t"
            "madc.lo.cc.u32 t5, %9, %15, %23;\n\t"
            "madc.lo.cc.u32 t6, %9, %16, %24;\n\t"
            "madc.lo.cc.u32 t7, %9, %17, %25;\n\t"
            "addc.u32 t8, 0, 0;\n\t"
            "mad.hi.cc.u32  t1, %9, %10, t1;\n\t"
            "madc.hi.cc.u32 t2, %9, %11, t2;\n\t"
            "madc.hi.cc.u32 t3, %9, %12, t3;\n\t"
            "madc.hi.cc.u32 t4, %9, %13, t4;\n\t"
            "madc.hi.cc.u32 t5, %9, %14, t5;\n\t"
            "madc.hi.cc.u32 t6, %9, %15, t6;\n\t"
            "madc.hi.cc.u32 t7, %9, %16, t7;\n\t"
            "madc.hi.u32 t8, %9, %17, t8;\n\t"
            "mov.b32 %0, t0; mov.b32 %1, t1; mov.b32 %2, t2;\n\t"
            "mov.b32 %3, t3; mov.b32 %4, t4; mov.b32 %5, t5;\n\t"
            "mov.b32 %6, t6; mov.b32 %7, t7; mov.b32 %8, t8; }"
            : "=r"(r[i]), "=r"(r[i+1]), "=r"(r[i+2]), "=r"(r[i+3]),
              "=r"(r[i+4]), "=r"(r[i+5]), "=r"(r[i+6]), "=r"(r[i+7]), "=r"(r[i+8])
            : "r"(a->limbs[i]), "r"(b->limbs[0]), "r"(b->limbs[1]), "r"(b->limbs[2]),
              "r"(b->limbs[3]), "r"(b->limbs[4]), "r"(b->limbs[5]), "r"(b->limbs[6]),
              "r"(b->limbs[7]), "r"(r[i]), "r"(r[i+1]), "r"(r[i+2]), "r"(r[i+3]),
              "r"(r[i+4]), "r"(r[i+5]), "r"(r[i+6]), "r"(r[i+7]));
    }
#elif defined(__CUDA_ARCH__) && KRACKPOT_MUL_PTX == 3
    uint32_t lo = 0, mid = 0, hi = 0;
    #pragma unroll
    for (int column = 0; column < 15; column++) {
        #pragma unroll
        for (int i = 0; i < 8; i++) {
            int j = column - i;
            if (j >= 0 && j < 8) {
                asm("{ .reg .u32 l, m, h;\n\t"
                    "mad.lo.cc.u32 l, %3, %4, %0;\n\t"
                    "madc.hi.cc.u32 m, %3, %4, %1;\n\t"
                    "addc.u32 h, %2, 0;\n\t"
                    "mov.b32 %0, l; mov.b32 %1, m; mov.b32 %2, h; }"
                    : "+r"(lo), "+r"(mid), "+r"(hi)
                    : "r"(a->limbs[i]), "r"(b->limbs[j]));
            }
        }
        r[column] = lo;
        lo = mid; mid = hi; hi = 0;
    }
    r[15] = lo;
#elif KRACKPOT_MUL_COLUMN
    /* At most eight 64-bit products plus the previous column's carry:
     * less than 2^68, so this 96-bit accumulator cannot overflow. */
    uint64_t lo = 0;
    uint32_t hi = 0;
    #pragma unroll
    for (int column = 0; column < 15; column++) {
        #pragma unroll
        for (int i = 0; i < 8; i++) {
            int j = column - i;
            if (j >= 0 && j < 8) {
                uint64_t previous = lo;
                lo += (uint64_t)a->limbs[i] * b->limbs[j];
                hi += lo < previous;
            }
        }
        r[column] = (uint32_t)lo;
        lo = (lo >> 32) | ((uint64_t)hi << 32);
        hi = 0;
    }
    r[15] = (uint32_t)lo;
#else
    #pragma unroll
    for (int i = 0; i < 16; i++) r[i] = 0;

    #if KRACKPOT_MUL_COMPACT
    #pragma unroll 1
    #endif
    for (int i = 0; i < 8; i++) {
        uint64_t carry = 0;
        #if KRACKPOT_MUL_COMPACT
        #pragma unroll 1
        #endif
        for (int j = 0; j < 8; j++) {
            uint64_t sum = (uint64_t)a->limbs[i] * b->limbs[j] +
                           r[i + j] + carry;
            r[i + j] = (uint32_t)sum;
            carry = sum >> 32;
        }
        r[i + 8] = (uint32_t)carry;
    }
#endif
}

/* Symmetric Comba square: 8 diagonal and 28 distinct cross-products.
 * acc_hi:acc_lo is a 96-bit column accumulator. Doubling a cross-product
 * needs its 65th bit; adding it can also carry out of acc_lo. Each column
 * contains at most eight full products, so the accumulator cannot overflow.
 * The separate 512-bit output must not alias the input. */
static __device__ __forceinline__ void u256_square(const uint256_t *a,uint32_t r[16]) {
#if defined(__CUDA_ARCH__) && KRACKPOT_SQUARE_PTX
    /* Pass 1: accumulate the 28 strictly off-diagonal products (i < j) in
     * columns 1..13 using a 96-bit PTX carry accumulator. */
    uint32_t lo = 0, mid = 0, hi = 0;
    #pragma unroll
    for (int column = 1; column < 14; column++) {
        #pragma unroll
        for (int i = 0; i < 8; i++) {
            int j = column - i;
            if (j > i && j < 8) {
                asm("{ .reg .u32 l, m, h;\n\t"
                    "mad.lo.cc.u32 l, %3, %4, %0;\n\t"
                    "madc.hi.cc.u32 m, %3, %4, %1;\n\t"
                    "addc.u32 h, %2, 0;\n\t"
                    "mov.b32 %0, l; mov.b32 %1, m; mov.b32 %2, h; }"
                    : "+r"(lo), "+r"(mid), "+r"(hi)
                    : "r"(a->limbs[i]), "r"(a->limbs[j]));
            }
        }
        r[column] = lo;
        lo = mid; mid = hi; hi = 0;
    }
    r[14] = lo;
    /* Pass 2: double off-diagonals (max off-diagonal sum < 2^480, so r[15]
     * before doubling is provably 0) using independent funnel shifts. */
    r[15] = r[14] >> 31;
    #pragma unroll
    for (int k = 14; k >= 2; k--) {
        r[k] = __funnelshift_l(r[k - 1], r[k], 1);
    }
    r[1] <<= 1;
    /* Pass 3: add the eight 64-bit diagonal squares a[k]^2 in two carry-linked
     * PTX blocks (staying under the 30-operand inline asm limit). */
    uint32_t carry;
    asm("{ .reg .u32 s<8>, c;\n\t"
        "mad.lo.cc.u32  s0, %9,  %9,  0;\n\t"
        "madc.hi.cc.u32 s1, %9,  %9,  %1;\n\t"
        "madc.lo.cc.u32 s2, %10, %10, %2;\n\t"
        "madc.hi.cc.u32 s3, %10, %10, %3;\n\t"
        "madc.lo.cc.u32 s4, %11, %11, %4;\n\t"
        "madc.hi.cc.u32 s5, %11, %11, %5;\n\t"
        "madc.lo.cc.u32 s6, %12, %12, %6;\n\t"
        "madc.hi.cc.u32 s7, %12, %12, %7;\n\t"
        "addc.u32       c,  0,   0;\n\t"
        "mov.b32 %0, s0; mov.b32 %1, s1; mov.b32 %2, s2; mov.b32 %3, s3;\n\t"
        "mov.b32 %4, s4; mov.b32 %5, s5; mov.b32 %6, s6; mov.b32 %7, s7;\n\t"
        "mov.b32 %8, c; }"
        : "=r"(r[0]), "+r"(r[1]), "+r"(r[2]), "+r"(r[3]),
          "+r"(r[4]), "+r"(r[5]), "+r"(r[6]), "+r"(r[7]), "=r"(carry)
        : "r"(a->limbs[0]), "r"(a->limbs[1]), "r"(a->limbs[2]), "r"(a->limbs[3]));
    asm("{ .reg .u32 s<8>, tmp;\n\t"
        "add.cc.u32     tmp, %8, 0xFFFFFFFF;\n\t"
        "madc.lo.cc.u32 s0, %9,  %9,  %0;\n\t"
        "madc.hi.cc.u32 s1, %9,  %9,  %1;\n\t"
        "madc.lo.cc.u32 s2, %10, %10, %2;\n\t"
        "madc.hi.cc.u32 s3, %10, %10, %3;\n\t"
        "madc.lo.cc.u32 s4, %11, %11, %4;\n\t"
        "madc.hi.cc.u32 s5, %11, %11, %5;\n\t"
        "madc.lo.cc.u32 s6, %12, %12, %6;\n\t"
        "madc.hi.u32    s7, %12, %12, %7;\n\t"
        "mov.b32 %0, s0; mov.b32 %1, s1; mov.b32 %2, s2; mov.b32 %3, s3;\n\t"
        "mov.b32 %4, s4; mov.b32 %5, s5; mov.b32 %6, s6; mov.b32 %7, s7; }"
        : "+r"(r[8]), "+r"(r[9]), "+r"(r[10]), "+r"(r[11]),
          "+r"(r[12]), "+r"(r[13]), "+r"(r[14]), "+r"(r[15])
        : "r"(carry), "r"(a->limbs[4]), "r"(a->limbs[5]), "r"(a->limbs[6]), "r"(a->limbs[7]));
#else
    uint64_t acc_lo=0;
    uint32_t acc_hi=0;
    #pragma unroll
    for(int column=0;column<15;column++){
        #pragma unroll
        for(int i=0;i<8;i++){
            int j=column-i;
            if(j>=i && j<8){
                uint64_t product=(uint64_t)a->limbs[i]*a->limbs[j];
                uint32_t high=0;
                if(i!=j){high=(uint32_t)(product>>63);product<<=1;}
                uint64_t previous=acc_lo;
                acc_lo+=product;
                acc_hi+=high+(acc_lo<previous);
            }
        }
        r[column]=(uint32_t)acc_lo;
        acc_lo=(acc_lo>>32)|((uint64_t)acc_hi<<32);
        acc_hi=0;
    }
    r[15]=(uint32_t)acc_lo;
#endif
}

#if KRACKPOT_REDUCE_SCHEDULE == 2
/* e <= 2^32+977. After adding e*(2^32+977), the carry is at most one.
 * If folding that carry overflows, the wrapped value is below 2^32+977. */
static __device__ __forceinline__ void reduce_finish(uint256_t rr, uint64_t e, uint256_t *out) {
    /* e*977 fits 42 bits. e*B is added in the following limb. */
    uint64_t carry = e*977u;
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        if (i == 1) carry += e;
        carry += rr.limbs[i];
        rr.limbs[i] = (uint32_t)carry;
        carry >>= 32;
    }
    #pragma unroll
    for (int fold = 0; fold < 2; fold++) {
        e = carry;
        carry *= 977u;
        #pragma unroll
        for (int i = 0; i < 8; i++) {
            if (i == 1) carry += e;
            carry += rr.limbs[i];
            rr.limbs[i] = (uint32_t)carry;
            carry >>= 32;
        }
    }
    uint256_t p = p256_value();
    if (u256_geq(&rr, &p)) {
        uint32_t borrow;
        u256_sub_raw(&rr, &p, out, &borrow);
    } else *out = rr;
}
#endif

#ifndef KRACKPOT_REDUCE_PTX
#define KRACKPOT_REDUCE_PTX 0
#endif
#ifndef KRACKPOT_LAZY_MOD
#define KRACKPOT_LAZY_MOD 0
#endif
#ifndef KRACKPOT_INV_SAFEGCD
#define KRACKPOT_INV_SAFEGCD 0
#endif

/* Reduce a 512-bit value modulo p using 2^256 = 2^32 + 977. */
static __device__ void mod_p(const uint32_t a[16], uint256_t *out) {
#if KRACKPOT_REDUCE_FUSED
    /* B=2^32, c=B+977, p=B^8-c. Fuse lo + 977*hi + B*hi
     * into one limb pass. Each sum is < 980*B, safely below 2^64.
     * Its high part e is <= B+977. A second fold adds e*c (<2^65).
     * The next carry is at most one. If folding it overflows again,
     * the wrapped value is <c; one final fold then cannot overflow. */
#if defined(__CUDA_ARCH__) && KRACKPOT_REDUCE_COMPACT && KRACKPOT_REDUCE_PTX && !KRACKPOT_REDUCE_SCHEDULE
    uint256_t rr;
    uint32_t e0, e1;
    asm("{ .reg .u32 t<8>, c0, r0, r1;\n\t"
        "mad.lo.cc.u32  t0, %18, 977, %10;\n\t"
        "madc.lo.cc.u32 t1, %19, 977, %11;\n\t"
        "madc.lo.cc.u32 t2, %20, 977, %12;\n\t"
        "madc.lo.cc.u32 t3, %21, 977, %13;\n\t"
        "madc.lo.cc.u32 t4, %22, 977, %14;\n\t"
        "madc.lo.cc.u32 t5, %23, 977, %15;\n\t"
        "madc.lo.cc.u32 t6, %24, 977, %16;\n\t"
        "madc.lo.cc.u32 t7, %25, 977, %17;\n\t"
        "addc.u32       c0, 0,   0;\n\t"
        "mad.hi.cc.u32  t1, %18, 977, t1;\n\t"
        "madc.hi.cc.u32 t2, %19, 977, t2;\n\t"
        "madc.hi.cc.u32 t3, %20, 977, t3;\n\t"
        "madc.hi.cc.u32 t4, %21, 977, t4;\n\t"
        "madc.hi.cc.u32 t5, %22, 977, t5;\n\t"
        "madc.hi.cc.u32 t6, %23, 977, t6;\n\t"
        "madc.hi.cc.u32 t7, %24, 977, t7;\n\t"
        "madc.hi.u32    r0, %25, 977, c0;\n\t"
        "add.cc.u32     t1, t1,  %18;\n\t"
        "addc.cc.u32    t2, t2,  %19;\n\t"
        "addc.cc.u32    t3, t3,  %20;\n\t"
        "addc.cc.u32    t4, t4,  %21;\n\t"
        "addc.cc.u32    t5, t5,  %22;\n\t"
        "addc.cc.u32    t6, t6,  %23;\n\t"
        "addc.cc.u32    t7, t7,  %24;\n\t"
        "addc.cc.u32    r0, r0,  %25;\n\t"
        "addc.u32       r1, 0,   0;\n\t"
        "mov.b32 %0, t0; mov.b32 %1, t1; mov.b32 %2, t2; mov.b32 %3, t3;\n\t"
        "mov.b32 %4, t4; mov.b32 %5, t5; mov.b32 %6, t6; mov.b32 %7, t7;\n\t"
        "mov.b32 %8, r0; mov.b32 %9, r1; }"
        : "=r"(rr.limbs[0]), "=r"(rr.limbs[1]), "=r"(rr.limbs[2]), "=r"(rr.limbs[3]),
          "=r"(rr.limbs[4]), "=r"(rr.limbs[5]), "=r"(rr.limbs[6]), "=r"(rr.limbs[7]),
          "=r"(e0), "=r"(e1)
        : "r"(a[0]), "r"(a[1]), "r"(a[2]), "r"(a[3]),
          "r"(a[4]), "r"(a[5]), "r"(a[6]), "r"(a[7]),
          "r"(a[8]), "r"(a[9]), "r"(a[10]), "r"(a[11]),
          "r"(a[12]), "r"(a[13]), "r"(a[14]), "r"(a[15]));
    asm("{ .reg .u32 f0, f1, f2, t, s<8>, u<8>, c2, c3, use_u;\n\t"
        ".reg .pred p;\n\t"
        "mul.lo.u32  f0, %16, 977;\n\t"
        "mul.hi.u32  t,  %16, 977;\n\t"
        "mad.lo.u32  f1, %17, 977, t;\n\t"
        "add.cc.u32  f1, f1,  %16;\n\t"
        "addc.u32    f2, %17, 0;\n\t"
        "add.cc.u32  s0, %8,  f0;\n\t"
        "addc.cc.u32 s1, %9,  f1;\n\t"
        "addc.cc.u32 s2, %10, f2;\n\t"
        "addc.cc.u32 s3, %11, 0;\n\t"
        "addc.cc.u32 s4, %12, 0;\n\t"
        "addc.cc.u32 s5, %13, 0;\n\t"
        "addc.cc.u32 s6, %14, 0;\n\t"
        "addc.cc.u32 s7, %15, 0;\n\t"
        "addc.u32    c2, 0,   0;\n\t"
        "add.cc.u32  u0, s0,  977;\n\t"
        "addc.cc.u32 u1, s1,  1;\n\t"
        "addc.cc.u32 u2, s2,  0;\n\t"
        "addc.cc.u32 u3, s3,  0;\n\t"
        "addc.cc.u32 u4, s4,  0;\n\t"
        "addc.cc.u32 u5, s5,  0;\n\t"
        "addc.cc.u32 u6, s6,  0;\n\t"
        "addc.cc.u32 u7, s7,  0;\n\t"
        "addc.u32    c3, 0,   0;\n\t"
        "or.b32      use_u, c2, c3;\n\t"
        "setp.ne.u32 p, use_u, 0;\n\t"
        "selp.u32    %0, u0, s0, p;\n\t"
        "selp.u32    %1, u1, s1, p;\n\t"
        "selp.u32    %2, u2, s2, p;\n\t"
        "selp.u32    %3, u3, s3, p;\n\t"
        "selp.u32    %4, u4, s4, p;\n\t"
        "selp.u32    %5, u5, s5, p;\n\t"
        "selp.u32    %6, u6, s6, p;\n\t"
        "selp.u32    %7, u7, s7, p; }"
        : "=r"(out->limbs[0]), "=r"(out->limbs[1]), "=r"(out->limbs[2]), "=r"(out->limbs[3]),
          "=r"(out->limbs[4]), "=r"(out->limbs[5]), "=r"(out->limbs[6]), "=r"(out->limbs[7])
        : "r"(rr.limbs[0]), "r"(rr.limbs[1]), "r"(rr.limbs[2]), "r"(rr.limbs[3]),
          "r"(rr.limbs[4]), "r"(rr.limbs[5]), "r"(rr.limbs[6]), "r"(rr.limbs[7]),
          "r"(e0), "r"(e1));
#else
    uint256_t rr;
    uint64_t carry = 0;
#if defined(__CUDA_ARCH__) && KRACKPOT_REDUCE_SCHEDULE == 1
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        rr.limbs[i] = a[i];
        carry = reduce_first_limb(&rr.limbs[i],a[i+8],i ? a[i+7] : 0,(uint32_t)carry);
    }
#else
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        uint64_t sum = (uint64_t)a[i] + (uint64_t)a[i+8]*977u + carry;
        if (i) sum += a[i+7];
        rr.limbs[i] = (uint32_t)sum;
        carry = sum >> 32;
    }
#endif
    uint64_t e = (uint64_t)a[15] + carry;
#if KRACKPOT_REDUCE_SCHEDULE == 2
    reduce_finish(rr,e,out);
#elif KRACKPOT_REDUCE_COMPACT
    /* e <= B + 977, so e * (B + 977) <= B^2 + 1954*B + 977^2 < 2*B^2.
     * Fold 2 adds (f0, f1, f2) into rr giving (s, c2) with c2 in {0, 1}.
     * When c2 == 1, s < B^2 + 1955*B << p, so s + c cannot overflow B^8 or
     * reach p. Thus adding c once and selecting on (c2 | c3) is canonical for
     * every 512-bit input without a fourth fold or branchy u256_geq. */
    uint32_t e0 = (uint32_t)e;
    uint32_t e1 = (uint32_t)(e >> 32);
    uint64_t p0 = (uint64_t)e0 * 977u;
    uint32_t f0 = (uint32_t)p0;
    uint64_t m1 = (p0 >> 32) + e0 + (uint64_t)e1 * 977u;
    uint32_t f1 = (uint32_t)m1;
    uint32_t f2 = (uint32_t)(m1 >> 32) + e1;
#if defined(__CUDA_ARCH__)
    asm("{ .reg .u32 s<8>, u<8>, c2, c3, use_u;\n\t"
        ".reg .pred p;\n\t"
        "add.cc.u32  s0, %8,  %16;\n\t"
        "addc.cc.u32 s1, %9,  %17;\n\t"
        "addc.cc.u32 s2, %10, %18;\n\t"
        "addc.cc.u32 s3, %11, 0;\n\t"
        "addc.cc.u32 s4, %12, 0;\n\t"
        "addc.cc.u32 s5, %13, 0;\n\t"
        "addc.cc.u32 s6, %14, 0;\n\t"
        "addc.cc.u32 s7, %15, 0;\n\t"
        "addc.u32    c2, 0,   0;\n\t"
        "add.cc.u32  u0, s0,  977;\n\t"
        "addc.cc.u32 u1, s1,  1;\n\t"
        "addc.cc.u32 u2, s2,  0;\n\t"
        "addc.cc.u32 u3, s3,  0;\n\t"
        "addc.cc.u32 u4, s4,  0;\n\t"
        "addc.cc.u32 u5, s5,  0;\n\t"
        "addc.cc.u32 u6, s6,  0;\n\t"
        "addc.cc.u32 u7, s7,  0;\n\t"
        "addc.u32    c3, 0,   0;\n\t"
        "or.b32      use_u, c2, c3;\n\t"
        "setp.ne.u32 p, use_u, 0;\n\t"
        "selp.u32    %0, u0, s0, p;\n\t"
        "selp.u32    %1, u1, s1, p;\n\t"
        "selp.u32    %2, u2, s2, p;\n\t"
        "selp.u32    %3, u3, s3, p;\n\t"
        "selp.u32    %4, u4, s4, p;\n\t"
        "selp.u32    %5, u5, s5, p;\n\t"
        "selp.u32    %6, u6, s6, p;\n\t"
        "selp.u32    %7, u7, s7, p; }"
        : "=r"(out->limbs[0]), "=r"(out->limbs[1]), "=r"(out->limbs[2]), "=r"(out->limbs[3]),
          "=r"(out->limbs[4]), "=r"(out->limbs[5]), "=r"(out->limbs[6]), "=r"(out->limbs[7])
        : "r"(rr.limbs[0]), "r"(rr.limbs[1]), "r"(rr.limbs[2]), "r"(rr.limbs[3]),
          "r"(rr.limbs[4]), "r"(rr.limbs[5]), "r"(rr.limbs[6]), "r"(rr.limbs[7]),
          "r"(f0), "r"(f1), "r"(f2));
#else
    uint256_t s, u;
    uint64_t c2 = (uint64_t)rr.limbs[0] + f0; s.limbs[0] = (uint32_t)c2; c2 >>= 32;
    c2 += (uint64_t)rr.limbs[1] + f1; s.limbs[1] = (uint32_t)c2; c2 >>= 32;
    c2 += (uint64_t)rr.limbs[2] + f2; s.limbs[2] = (uint32_t)c2; c2 >>= 32;
    for (int i = 3; i < 8; i++) { c2 += rr.limbs[i]; s.limbs[i] = (uint32_t)c2; c2 >>= 32; }
    uint64_t c3 = (uint64_t)s.limbs[0] + 977u; u.limbs[0] = (uint32_t)c3; c3 >>= 32;
    c3 += (uint64_t)s.limbs[1] + 1u; u.limbs[1] = (uint32_t)c3; c3 >>= 32;
    for (int i = 2; i < 8; i++) { c3 += s.limbs[i]; u.limbs[i] = (uint32_t)c3; c3 >>= 32; }
    *out = (c2 | c3) ? u : s;
#endif
#else
    /* e*977 fits 42 bits. e*B is added in the following limb. */
    carry = e*977u;
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        if (i == 1) carry += e;
        carry += rr.limbs[i];
        rr.limbs[i] = (uint32_t)carry;
        carry >>= 32;
    }
    #pragma unroll
    for (int fold = 0; fold < 2; fold++) {
        e = carry;
        carry *= 977u;
        #pragma unroll
        for (int i = 0; i < 8; i++) {
            if (i == 1) carry += e;
            carry += rr.limbs[i];
            rr.limbs[i] = (uint32_t)carry;
            carry >>= 32;
        }
    }
    uint256_t p = p256_value();
    if (u256_geq(&rr, &p)) {
        uint32_t borrow;
        u256_sub_raw(&rr, &p, out, &borrow);
    } else *out = rr;
#endif
#endif /* KRACKPOT_REDUCE_PTX */
#else
    const uint32_t C = 977u;
    uint32_t r[8];
    uint32_t r8, r9;

    #pragma unroll
    for (int i = 0; i < 8; i++) r[i] = a[i];

    /* Fold 1a: r += hi * 977. */
    {
        uint64_t carry = 0;
        for (int i = 0; i < 8; i++) {
            uint64_t prod = (uint64_t)a[i + 8] * C;
            uint64_t s = (uint64_t)r[i] + (prod & 0xFFFFFFFFu) + carry;
            r[i] = (uint32_t)s;
            carry = (prod >> 32) + (s >> 32);
        }
        r8 = (uint32_t)carry;
    }

    /* Fold 1b: r += hi << 32. */
    {
        uint64_t carry = 0;
        for (int i = 0; i < 7; i++) {
            uint64_t s = (uint64_t)r[i + 1] + a[i + 8] + carry;
            r[i + 1] = (uint32_t)s;
            carry = s >> 32;
        }
        uint64_t s = (uint64_t)r8 + a[15] + carry;
        r8 = (uint32_t)s;
        r9 = (uint32_t)(s >> 32);
    }

    /* Fold 2: e = r8 + r9*2^32; r += e*977 + e*2^32. */
    {
        uint64_t p977 = (uint64_t)r8 * C;
        uint32_t t0 = (uint32_t)p977;
        uint32_t u1 = (uint32_t)(p977 >> 32) + r8;
        uint32_t uc = (u1 < (uint32_t)(p977 >> 32)) ? 1u : 0u;
        uint32_t t1 = u1 + r9 * C;
        uint32_t tc = (t1 < u1) ? 1u : 0u;
        uint32_t t2 = r9 + uc + tc;

        uint64_t c = 0;
        c += (uint64_t)r[0] + t0; r[0] = (uint32_t)c; c >>= 32;
        c += (uint64_t)r[1] + t1; r[1] = (uint32_t)c; c >>= 32;
        c += (uint64_t)r[2] + t2; r[2] = (uint32_t)c; c >>= 32;
        c += r[3]; r[3] = (uint32_t)c; c >>= 32;
        c += r[4]; r[4] = (uint32_t)c; c >>= 32;
        c += r[5]; r[5] = (uint32_t)c; c >>= 32;
        c += r[6]; r[6] = (uint32_t)c; c >>= 32;
        c += r[7]; r[7] = (uint32_t)c; c >>= 32;
        uint32_t c3 = (uint32_t)c;

        /* Fold 3. */
        uint64_t p3 = (uint64_t)c3 * C;
        t0 = (uint32_t)p3;
        t1 = (uint32_t)(p3 >> 32) + c3;
        t2 = 0;
        c = 0;
        c += (uint64_t)r[0] + t0; r[0] = (uint32_t)c; c >>= 32;
        c += (uint64_t)r[1] + t1; r[1] = (uint32_t)c; c >>= 32;
        c += (uint64_t)r[2] + t2; r[2] = (uint32_t)c; c >>= 32;
        c += r[3]; r[3] = (uint32_t)c; c >>= 32;
        c += r[4]; r[4] = (uint32_t)c; c >>= 32;
        c += r[5]; r[5] = (uint32_t)c; c >>= 32;
        c += r[6]; r[6] = (uint32_t)c; c >>= 32;
        c += r[7]; r[7] = (uint32_t)c; c >>= 32;
        uint32_t c4 = (uint32_t)c;

        /* Fold 4: carry is provably zero after this. */
        p3 = (uint64_t)c4 * C;
        t0 = (uint32_t)p3;
        t1 = (uint32_t)(p3 >> 32) + c4;
        c = 0;
        c += (uint64_t)r[0] + t0; r[0] = (uint32_t)c; c >>= 32;
        c += (uint64_t)r[1] + t1; r[1] = (uint32_t)c; c >>= 32;
        c += r[2]; r[2] = (uint32_t)c; c >>= 32;
        c += r[3]; r[3] = (uint32_t)c; c >>= 32;
        c += r[4]; r[4] = (uint32_t)c; c >>= 32;
        c += r[5]; r[5] = (uint32_t)c; c >>= 32;
        c += r[6]; r[6] = (uint32_t)c; c >>= 32;
        c += r[7]; r[7] = (uint32_t)c; c >>= 32;
    }

    uint256_t rr;
    #pragma unroll
    for (int i = 0; i < 8; i++) rr.limbs[i] = r[i];

    uint256_t p = p256_value();
    if (u256_geq(&rr, &p)) {
        uint32_t borrow;
        u256_sub_raw(&rr, &p, out, &borrow);
    } else {
        *out = rr;
    }
#endif
}

#if KRACKPOT_LAZY_MOD || KRACKPOT_INV_SAFEGCD
/* Canonicalize a in [0, 2^256 - 1] to [0, p - 1]. */
static __device__ __forceinline__ void fp_canon(const uint256_t *a, uint256_t *r) {
#if defined(__CUDA_ARCH__)
    asm("{ .reg .u32 u<8>, c;\n\t"
        ".reg .pred p;\n\t"
        "add.cc.u32  u0, %8,  977;\n\t"
        "addc.cc.u32 u1, %9,  1;\n\t"
        "addc.cc.u32 u2, %10, 0;\n\t"
        "addc.cc.u32 u3, %11, 0;\n\t"
        "addc.cc.u32 u4, %12, 0;\n\t"
        "addc.cc.u32 u5, %13, 0;\n\t"
        "addc.cc.u32 u6, %14, 0;\n\t"
        "addc.cc.u32 u7, %15, 0;\n\t"
        "addc.u32    c,  0,   0;\n\t"
        "setp.ne.u32 p,  c,   0;\n\t"
        "selp.u32    %0, u0, %8,  p;\n\t"
        "selp.u32    %1, u1, %9,  p;\n\t"
        "selp.u32    %2, u2, %10, p;\n\t"
        "selp.u32    %3, u3, %11, p;\n\t"
        "selp.u32    %4, u4, %12, p;\n\t"
        "selp.u32    %5, u5, %13, p;\n\t"
        "selp.u32    %6, u6, %14, p;\n\t"
        "selp.u32    %7, u7, %15, p; }"
        : "=r"(r->limbs[0]), "=r"(r->limbs[1]), "=r"(r->limbs[2]), "=r"(r->limbs[3]),
          "=r"(r->limbs[4]), "=r"(r->limbs[5]), "=r"(r->limbs[6]), "=r"(r->limbs[7])
        : "r"(a->limbs[0]), "r"(a->limbs[1]), "r"(a->limbs[2]), "r"(a->limbs[3]),
          "r"(a->limbs[4]), "r"(a->limbs[5]), "r"(a->limbs[6]), "r"(a->limbs[7]));
#else
    uint256_t p = p256_value();
    if (u256_geq(a, &p)) {
        uint32_t borrow;
        u256_sub_raw(a, &p, r, &borrow);
    } else {
        *r = *a;
    }
#endif
}
#endif

#if KRACKPOT_LAZY_MOD
/* Reduce a 512-bit value modulo p into [0, 2^256 - 1] (non-canonical).
 * Proof: after Fold 2, c2 in {0, 1}. If c2 == 1 then s < 2^65, so adding
 * c2*(2^32 + 977) touches only s0..s2 and can never carry past s2. */
static __device__ __forceinline__ void mod_p_256(const uint32_t a[16], uint256_t *out) {
#if defined(__CUDA_ARCH__) && KRACKPOT_REDUCE_PTX
    uint256_t rr;
    uint32_t e0, e1;
    asm("{ .reg .u32 t<8>, c0, r0, r1;\n\t"
        "mad.lo.cc.u32  t0, %18, 977, %10;\n\t"
        "madc.lo.cc.u32 t1, %19, 977, %11;\n\t"
        "madc.lo.cc.u32 t2, %20, 977, %12;\n\t"
        "madc.lo.cc.u32 t3, %21, 977, %13;\n\t"
        "madc.lo.cc.u32 t4, %22, 977, %14;\n\t"
        "madc.lo.cc.u32 t5, %23, 977, %15;\n\t"
        "madc.lo.cc.u32 t6, %24, 977, %16;\n\t"
        "madc.lo.cc.u32 t7, %25, 977, %17;\n\t"
        "addc.u32       c0, 0,   0;\n\t"
        "mad.hi.cc.u32  t1, %18, 977, t1;\n\t"
        "madc.hi.cc.u32 t2, %19, 977, t2;\n\t"
        "madc.hi.cc.u32 t3, %20, 977, t3;\n\t"
        "madc.hi.cc.u32 t4, %21, 977, t4;\n\t"
        "madc.hi.cc.u32 t5, %22, 977, t5;\n\t"
        "madc.hi.cc.u32 t6, %23, 977, t6;\n\t"
        "madc.hi.cc.u32 t7, %24, 977, t7;\n\t"
        "madc.hi.u32    r0, %25, 977, c0;\n\t"
        "add.cc.u32     t1, t1,  %18;\n\t"
        "addc.cc.u32    t2, t2,  %19;\n\t"
        "addc.cc.u32    t3, t3,  %20;\n\t"
        "addc.cc.u32    t4, t4,  %21;\n\t"
        "addc.cc.u32    t5, t5,  %22;\n\t"
        "addc.cc.u32    t6, t6,  %23;\n\t"
        "addc.cc.u32    t7, t7,  %24;\n\t"
        "addc.cc.u32    r0, r0,  %25;\n\t"
        "addc.u32       r1, 0,   0;\n\t"
        "mov.b32 %0, t0; mov.b32 %1, t1; mov.b32 %2, t2; mov.b32 %3, t3;\n\t"
        "mov.b32 %4, t4; mov.b32 %5, t5; mov.b32 %6, t6; mov.b32 %7, t7;\n\t"
        "mov.b32 %8, r0; mov.b32 %9, r1; }"
        : "=r"(rr.limbs[0]), "=r"(rr.limbs[1]), "=r"(rr.limbs[2]), "=r"(rr.limbs[3]),
          "=r"(rr.limbs[4]), "=r"(rr.limbs[5]), "=r"(rr.limbs[6]), "=r"(rr.limbs[7]),
          "=r"(e0), "=r"(e1)
        : "r"(a[0]), "r"(a[1]), "r"(a[2]), "r"(a[3]),
          "r"(a[4]), "r"(a[5]), "r"(a[6]), "r"(a[7]),
          "r"(a[8]), "r"(a[9]), "r"(a[10]), "r"(a[11]),
          "r"(a[12]), "r"(a[13]), "r"(a[14]), "r"(a[15]));
    asm("{ .reg .u32 f0, f1, f2, t, s<8>, c2, k0;\n\t"
        "mul.lo.u32  f0, %16, 977;\n\t"
        "mul.hi.u32  t,  %16, 977;\n\t"
        "mad.lo.u32  f1, %17, 977, t;\n\t"
        "add.cc.u32  f1, f1,  %16;\n\t"
        "addc.u32    f2, %17, 0;\n\t"
        "add.cc.u32  s0, %8,  f0;\n\t"
        "addc.cc.u32 s1, %9,  f1;\n\t"
        "addc.cc.u32 s2, %10, f2;\n\t"
        "addc.cc.u32 s3, %11, 0;\n\t"
        "addc.cc.u32 s4, %12, 0;\n\t"
        "addc.cc.u32 s5, %13, 0;\n\t"
        "addc.cc.u32 s6, %14, 0;\n\t"
        "addc.cc.u32 s7, %15, 0;\n\t"
        "addc.u32    c2, 0,   0;\n\t"
        "mul.lo.u32  k0, c2,  977;\n\t"
        "add.cc.u32  s0, s0,  k0;\n\t"
        "addc.cc.u32 s1, s1,  c2;\n\t"
        "addc.u32    s2, s2,  0;\n\t"
        "mov.b32 %0, s0; mov.b32 %1, s1; mov.b32 %2, s2; mov.b32 %3, s3;\n\t"
        "mov.b32 %4, s4; mov.b32 %5, s5; mov.b32 %6, s6; mov.b32 %7, s7; }"
        : "=r"(out->limbs[0]), "=r"(out->limbs[1]), "=r"(out->limbs[2]), "=r"(out->limbs[3]),
          "=r"(out->limbs[4]), "=r"(out->limbs[5]), "=r"(out->limbs[6]), "=r"(out->limbs[7])
        : "r"(rr.limbs[0]), "r"(rr.limbs[1]), "r"(rr.limbs[2]), "r"(rr.limbs[3]),
          "r"(rr.limbs[4]), "r"(rr.limbs[5]), "r"(rr.limbs[6]), "r"(rr.limbs[7]),
          "r"(e0), "r"(e1));
#else
    uint256_t rr;
    uint64_t carry = 0;
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        uint64_t sum = (uint64_t)a[i] + (uint64_t)a[i+8]*977u + carry;
        if (i) sum += a[i+7];
        rr.limbs[i] = (uint32_t)sum;
        carry = sum >> 32;
    }
    uint64_t e = (uint64_t)a[15] + carry;
    uint32_t e0 = (uint32_t)e;
    uint32_t e1 = (uint32_t)(e >> 32);
    uint64_t p0 = (uint64_t)e0 * 977u;
    uint32_t f0 = (uint32_t)p0;
    uint64_t m1 = (p0 >> 32) + e0 + (uint64_t)e1 * 977u;
    uint32_t f1 = (uint32_t)m1;
    uint32_t f2 = (uint32_t)(m1 >> 32) + e1;
#if defined(__CUDA_ARCH__)
    asm("{ .reg .u32 s<8>, c2, k0;\n\t"
        "add.cc.u32  s0, %8,  %16;\n\t"
        "addc.cc.u32 s1, %9,  %17;\n\t"
        "addc.cc.u32 s2, %10, %18;\n\t"
        "addc.cc.u32 s3, %11, 0;\n\t"
        "addc.cc.u32 s4, %12, 0;\n\t"
        "addc.cc.u32 s5, %13, 0;\n\t"
        "addc.cc.u32 s6, %14, 0;\n\t"
        "addc.cc.u32 s7, %15, 0;\n\t"
        "addc.u32    c2, 0,   0;\n\t"
        "mul.lo.u32  k0, c2,  977;\n\t"
        "add.cc.u32  s0, s0,  k0;\n\t"
        "addc.cc.u32 s1, s1,  c2;\n\t"
        "addc.u32    s2, s2,  0;\n\t"
        "mov.b32 %0, s0; mov.b32 %1, s1; mov.b32 %2, s2; mov.b32 %3, s3;\n\t"
        "mov.b32 %4, s4; mov.b32 %5, s5; mov.b32 %6, s6; mov.b32 %7, s7; }"
        : "=r"(out->limbs[0]), "=r"(out->limbs[1]), "=r"(out->limbs[2]), "=r"(out->limbs[3]),
          "=r"(out->limbs[4]), "=r"(out->limbs[5]), "=r"(out->limbs[6]), "=r"(out->limbs[7])
        : "r"(rr.limbs[0]), "r"(rr.limbs[1]), "r"(rr.limbs[2]), "r"(rr.limbs[3]),
          "r"(rr.limbs[4]), "r"(rr.limbs[5]), "r"(rr.limbs[6]), "r"(rr.limbs[7]),
          "r"(f0), "r"(f1), "r"(f2));
#else
    uint64_t c2 = (uint64_t)rr.limbs[0] + f0; out->limbs[0] = (uint32_t)c2; c2 >>= 32;
    c2 += (uint64_t)rr.limbs[1] + f1; out->limbs[1] = (uint32_t)c2; c2 >>= 32;
    c2 += (uint64_t)rr.limbs[2] + f2; out->limbs[2] = (uint32_t)c2; c2 >>= 32;
    for (int i = 3; i < 8; i++) { c2 += rr.limbs[i]; out->limbs[i] = (uint32_t)c2; c2 >>= 32; }
    if (c2) {
        uint64_t k = (uint64_t)out->limbs[0] + 977u; out->limbs[0] = (uint32_t)k; k >>= 32;
        k += (uint64_t)out->limbs[1] + 1u; out->limbs[1] = (uint32_t)k; k >>= 32;
        out->limbs[2] += (uint32_t)k;
    }
#endif
#endif
}

static __device__ __forceinline__ void fp_mul_lazy(const uint256_t *a, const uint256_t *b, uint256_t *r) {
    uint32_t prod[16];
    u256_mul(a, b, prod);
    mod_p_256(prod, r);
}

static __device__ __forceinline__ void fp_sqr_lazy(const uint256_t *a, uint256_t *r) {
    uint32_t prod[16];
    u256_square(a, prod);
    mod_p_256(prod, r);
}
#endif

static __device__ void fp_mul(const uint256_t *a, const uint256_t *b, uint256_t *r) {
#if KRACKPOT_REDUCE_SCHEDULE == 2
    uint256_t low;
    uint64_t excess = mul_fold_columns(a,b,low.limbs);
    reduce_finish(low,excess,r);
#else
    uint32_t prod[16];
    u256_mul(a, b, prod);
    mod_p(prod, r);
#endif
}

#if defined(__CUDACC__) && defined(KRACKPOT_SQUARE_PTX) && KRACKPOT_SQUARE_PTX == 2
static __device__ __noinline__ void fp_sqr(const uint256_t *a, uint256_t *r) {
    uint32_t product[16];
    u256_square(a, product);
    mod_p(product, r);
}
#elif defined(__CUDACC__) && defined(KRACKPOT_SQUARE_PTX) && KRACKPOT_SQUARE_PTX == 1
static __device__ void fp_sqr(const uint256_t *a, uint256_t *r) {
    uint32_t product[16];
    u256_square(a, product);
    mod_p(product, r);
}
#else
static __device__ __forceinline__ void fp_sqr(const uint256_t *a, uint256_t *r) {
#if (defined(KRACKPOT_SPECIALIZED_SQUARE) && KRACKPOT_SPECIALIZED_SQUARE) || (defined(KRACKPOT_SQUARE_PTX) && KRACKPOT_SQUARE_PTX == 3)
    uint32_t product[16];
    u256_square(a,product);
    mod_p(product,r);
#else
    fp_mul(a, a, r);
#endif
}
#endif

#if KRACKPOT_INV_SAFEGCD
/*
 * Variable-time 30-bit Bernstein-Yang safegcd modular inverse modulo
 * p = 2^256 - 2^32 - 977, using fixed 9 signed 30-bit register limbs and
 * sparse-p reduction (P = 2^16*2^240 - 4*2^30 - 977: zero p multiplies on
 * limbs 2..7).
 */
typedef struct {
    int32_t u, v, q, r;
} safegcd_trans_t;

static __device__ __forceinline__ int32_t safegcd_divsteps30_var(
    int32_t eta, uint32_t f0, uint32_t g0, safegcd_trans_t *t) {
    int32_t u = 1, v = 0, q = 0, r = 1;
    uint32_t f = f0, g = g0;
    int i = 30;
    for (;;) {
        int zeros;
        if (g == 0u) {
            zeros = i;
        } else {
#if defined(__CUDA_ARCH__)
            int ctz = __ffs((int)g) - 1;
#else
            int ctz = __builtin_ctz(g);
#endif
            zeros = ctz < i ? ctz : i;
        }
        g >>= zeros;
        u = (int32_t)((uint32_t)u << zeros);
        v = (int32_t)((uint32_t)v << zeros);
        eta -= zeros;
        i -= zeros;
        if (i == 0) break;
        if (eta < 0) {
            eta = -eta;
            uint32_t tmp_fg = f; f = g; g = (uint32_t)(-(int32_t)tmp_fg);
            int32_t tmp_uq = u; u = q; q = -tmp_uq;
            int32_t tmp_vr = v; v = r; r = -tmp_vr;
        }
        int limit = (eta + 1 < i) ? (eta + 1) : i;
        int shift = limit < 6 ? limit : 6;
        uint32_t mask = (1u << shift) - 1u;
        uint32_t finv = (f * (2u - f * f)) & 0x3fu;
        uint32_t wu = ((uint32_t)(-(int32_t)g) * finv) & mask;
        int32_t w = (wu > (1u << (shift - 1))) ? (int32_t)(wu - (1u << shift)) : (int32_t)wu;
        g = g + f * (uint32_t)w;
        q += u * w;
        r += v * w;
    }
    t->u = u; t->v = v; t->q = q; t->r = r;
    return eta;
}

#if defined(__CUDACC__)
static __device__ __noinline__
#else
static __device__
#endif
void fp_inv(const uint256_t *a, uint256_t *out) {
    constexpr int32_t M30 = 0x3fffffff;
    constexpr uint32_t MODINV30 = 0x2ddacacfu;

    uint256_t in;
    fp_canon(a, &in);
    if (u256_is_zero(&in)) {
        *out = in;
        return;
    }

    int32_t d[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    int32_t e[9] = {1, 0, 0, 0, 0, 0, 0, 0, 0};
    int32_t f[9] = {
        0x3ffffc2f, 0x3ffffffb, 0x3fffffff, 0x3fffffff,
        0x3fffffff, 0x3fffffff, 0x3fffffff, 0x3fffffff, 0x0000ffff
    };
    int32_t g[9];
    g[0] = (int32_t)(in.limbs[0] & (uint32_t)M30);
    g[1] = (int32_t)(((in.limbs[0] >> 30) | (in.limbs[1] << 2)) & (uint32_t)M30);
    g[2] = (int32_t)(((in.limbs[1] >> 28) | (in.limbs[2] << 4)) & (uint32_t)M30);
    g[3] = (int32_t)(((in.limbs[2] >> 26) | (in.limbs[3] << 6)) & (uint32_t)M30);
    g[4] = (int32_t)(((in.limbs[3] >> 24) | (in.limbs[4] << 8)) & (uint32_t)M30);
    g[5] = (int32_t)(((in.limbs[4] >> 22) | (in.limbs[5] << 10)) & (uint32_t)M30);
    g[6] = (int32_t)(((in.limbs[5] >> 20) | (in.limbs[6] << 12)) & (uint32_t)M30);
    g[7] = (int32_t)(((in.limbs[6] >> 18) | (in.limbs[7] << 14)) & (uint32_t)M30);
    g[8] = (int32_t)(in.limbs[7] >> 16);

    int32_t eta = -1;
    for (;;) {
        safegcd_trans_t t;
        eta = safegcd_divsteps30_var(eta, (uint32_t)f[0], (uint32_t)g[0], &t);
        int64_t u = t.u, v = t.v, q = t.q, r = t.r;

        /* Update (d, e) mod p with sparse p = 2^16*2^240 - 4*2^30 - 977. */
        int32_t sd = d[8] >> 31;
        int32_t se = e[8] >> 31;
        int64_t md = (int64_t)(t.u & sd) + (int64_t)(t.v & se);
        int64_t me = (int64_t)(t.q & sd) + (int64_t)(t.r & se);
        int64_t cd = u * d[0] + v * e[0];
        int64_t ce = q * d[0] + r * e[0];
        md -= (int64_t)((MODINV30 * (uint32_t)cd + (uint32_t)md) & (uint32_t)M30);
        me -= (int64_t)((MODINV30 * (uint32_t)ce + (uint32_t)me) & (uint32_t)M30);
        cd -= 977 * md;
        ce -= 977 * me;
        cd >>= 30;
        ce >>= 30;

        int32_t nd[9], ne[9];
        cd += u * d[1] + v * e[1] - 4 * md;
        ce += q * d[1] + r * e[1] - 4 * me;
        nd[0] = (int32_t)cd & M30; ne[0] = (int32_t)ce & M30;
        cd >>= 30; ce >>= 30;
        #pragma unroll
        for (int k = 2; k < 8; k++) {
            cd += u * d[k] + v * e[k];
            ce += q * d[k] + r * e[k];
            nd[k - 1] = (int32_t)cd & M30;
            ne[k - 1] = (int32_t)ce & M30;
            cd >>= 30; ce >>= 30;
        }
        cd += u * d[8] + v * e[8] + (md << 16);
        ce += q * d[8] + r * e[8] + (me << 16);
        nd[7] = (int32_t)cd & M30; ne[7] = (int32_t)ce & M30;
        nd[8] = (int32_t)(cd >> 30); ne[8] = (int32_t)(ce >> 30);
        #pragma unroll
        for (int k = 0; k < 9; k++) { d[k] = nd[k]; e[k] = ne[k]; }

        /* Update (f, g) >> 30. */
        int64_t cf = u * f[0] + v * g[0];
        int64_t cg = q * f[0] + r * g[0];
        cf >>= 30; cg >>= 30;
        int32_t nf[9], ng[9];
        #pragma unroll
        for (int k = 1; k < 9; k++) {
            cf += u * f[k] + v * g[k];
            cg += q * f[k] + r * g[k];
            nf[k - 1] = (int32_t)cf & M30;
            ng[k - 1] = (int32_t)cg & M30;
            cf >>= 30; cg >>= 30;
        }
        nf[8] = (int32_t)cf;
        ng[8] = (int32_t)cg;
        #pragma unroll
        for (int k = 0; k < 9; k++) { f[k] = nf[k]; g[k] = ng[k]; }

        if ((g[0] | g[1] | g[2] | g[3] | g[4] | g[5] | g[6] | g[7] | g[8]) == 0) {
            break;
        }
    }

    /* Normalize d using f[8] sign into canonical [0, p - 1]. */
    if (f[8] < 0) {
        #pragma unroll
        for (int k = 0; k < 9; k++) d[k] = -d[k];
    }
    int64_t cc = 0;
    #pragma unroll
    for (int k = 0; k < 8; k++) {
        cc += d[k];
        d[k] = (int32_t)cc & M30;
        cc >>= 30;
    }
    d[8] += (int32_t)cc;

    #pragma unroll
    for (int pass = 0; pass < 2; pass++) {
        if (d[8] < 0) {
            int64_t c = (int64_t)d[0] + 0x3ffffc2f; d[0] = (int32_t)c & M30; c >>= 30;
            c += (int64_t)d[1] + 0x3ffffffb; d[1] = (int32_t)c & M30; c >>= 30;
            #pragma unroll
            for (int k = 2; k < 8; k++) {
                c += (int64_t)d[k] + M30; d[k] = (int32_t)c & M30; c >>= 30;
            }
            d[8] += 0x0000ffff + (int32_t)c;
        }
    }

    uint32_t top_carry = (uint32_t)d[8] >> 16;
    uint32_t d8_lo = (uint32_t)d[8] & 0xffffu;
    uint256_t raw;
    raw.limbs[0] = (uint32_t)d[0] | ((uint32_t)d[1] << 30);
    raw.limbs[1] = ((uint32_t)d[1] >> 2) | ((uint32_t)d[2] << 28);
    raw.limbs[2] = ((uint32_t)d[2] >> 4) | ((uint32_t)d[3] << 26);
    raw.limbs[3] = ((uint32_t)d[3] >> 6) | ((uint32_t)d[4] << 24);
    raw.limbs[4] = ((uint32_t)d[4] >> 8) | ((uint32_t)d[5] << 22);
    raw.limbs[5] = ((uint32_t)d[5] >> 10) | ((uint32_t)d[6] << 20);
    raw.limbs[6] = ((uint32_t)d[6] >> 12) | ((uint32_t)d[7] << 18);
    raw.limbs[7] = ((uint32_t)d[7] >> 14) | (d8_lo << 16);
    if (top_carry) {
        uint256_t cval = {{977u, 1u, 0u, 0u, 0u, 0u, 0u, 0u}};
        uint32_t ign;
        u256_add_raw(&raw, &cval, out, &ign);
    } else {
        fp_canon(&raw, out);
    }
}
#else
static __device__ void fp_sqr_n(uint256_t *a, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
#if KRACKPOT_LAZY_MOD
        fp_sqr_lazy(a, a);
#else
        fp_sqr(a, a);
#endif
    }
}

/*
 * a^(p-2) via the 15-step addition chain used by libsecp256k1's field
 * inverse.  Verified against p-2 with big-integer arithmetic.
 */
#if defined(__CUDACC__) && KRACKPOT_INVERSE_NOINLINE
static __device__ __noinline__
#else
static __device__
#endif
void fp_inv(const uint256_t *a, uint256_t *r) {
    static const uint32_t N[15] = {1, 1, 3, 3, 2, 11, 22, 44, 88, 44, 3, 23, 5, 3, 2};
#if KRACKPOT_INVERSE_COMPACT
    // Step 5 reads slot 3 for the last time before storing its replacement.
    static const uint32_t M[15] = {0, 0, 2, 2, 1, 3, 3, 4, 5, 4, 2, 3, 0, 1, 0};
    static const uint32_t ST[15] = {1, 2, 6, 6, 3, 3, 4, 5, 6, 6, 6, 6, 6, 6, 6};
    uint256_t v[6];
#else
    static const uint32_t M[15] = {0, 0, 2, 2, 1, 3, 4, 5, 6, 5, 2, 4, 0, 1, 0};
    static const uint32_t ST[15] = {1, 2, 7, 7, 3, 4, 5, 6, 7, 7, 7, 7, 7, 7, 7};
    uint256_t v[7];
#endif
    v[0] = *a;
    uint256_t t = *a;

    for (int i = 0; i < 15; i++) {
        fp_sqr_n(&t, N[i]);
#if KRACKPOT_LAZY_MOD
        fp_mul_lazy(&t, &v[M[i]], &t);
#else
        fp_mul(&t, &v[M[i]], &t);
#endif
        if (ST[i] < sizeof(v) / sizeof(v[0])) v[ST[i]] = t;
    }
#if KRACKPOT_LAZY_MOD
    fp_canon(&t, r);
#else
    *r = t;
#endif
}
#endif /* KRACKPOT_INV_SAFEGCD */

static __device__ __forceinline__ void fp_dbl(const uint256_t *a, uint256_t *r) {
    fp_add(a, a, r);
}

static __device__ __forceinline__ void fp_tri(const uint256_t *a, uint256_t *r) {
    uint256_t t;
    fp_add(a, a, &t);
    fp_add(&t, a, r);
}

#endif /* UINT256_DEVICE_H */
