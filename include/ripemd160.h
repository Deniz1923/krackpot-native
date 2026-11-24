#ifndef RIPEMD160_H
#define RIPEMD160_H

#include <stdint.h>

#ifndef KRACKPOT_RIPEMD_SCHEDULE
#define KRACKPOT_RIPEMD_SCHEDULE 0
#endif
#if KRACKPOT_RIPEMD_SCHEDULE < 0 || KRACKPOT_RIPEMD_SCHEDULE > 4
#error Unsupported RIPEMD schedule
#endif

#ifndef KRACKPOT_HASH_FMA
#define KRACKPOT_HASH_FMA 0
#endif
#if KRACKPOT_HASH_FMA < 0 || KRACKPOT_HASH_FMA > 4
#error Unsupported KRACKPOT_HASH_FMA value
#endif

#ifndef KP_FMA_HELPERS_DEFINED
#define KP_FMA_HELPERS_DEFINED
#if defined(__CUDA_ARCH__) && KRACKPOT_HASH_FMA
static __device__ __forceinline__ uint32_t kp_fma_one(void) {
    return (blockDim.x != 0u) ? 1u : 0u;
}
static __device__ __forceinline__ uint32_t kp_fma_add(uint32_t a, uint32_t b, uint32_t one) {
    uint32_t d;
    asm("mad.lo.u32 %0, %1, %2, %3;" : "=r"(d) : "r"(a), "r"(one), "r"(b));
    return d;
}
static __device__ __forceinline__ uint32_t kp_fma_shr(uint32_t x, uint32_t n) {
    uint32_t d;
    asm("mul.hi.u32 %0, %1, %2;" : "=r"(d) : "r"(x), "r"(1u << (32u - n)));
    return d;
}
static __device__ __forceinline__ uint32_t kp_fma_rotr(uint32_t x, uint32_t n, uint32_t one) {
    uint32_t d;
    asm("{ .reg .u64 p; .reg .u32 lo, hi;\n\t"
        "mul.wide.u32 p, %1, %2;\n\t"
        "mov.b64 {lo, hi}, p;\n\t"
        "mad.lo.u32 %0, lo, %3, hi; }"
        : "=r"(d) : "r"(x), "r"(1u << (32u - n)), "r"(one));
    return d;
}
static __device__ __forceinline__ uint32_t kp_fma_rotl(uint32_t x, uint32_t n, uint32_t one) {
    uint32_t d;
    asm("{ .reg .u64 p; .reg .u32 lo, hi;\n\t"
        "mul.wide.u32 p, %1, %2;\n\t"
        "mov.b64 {lo, hi}, p;\n\t"
        "mad.lo.u32 %0, lo, %3, hi; }"
        : "=r"(d) : "r"(x), "r"(1u << n), "r"(one));
    return d;
}
#else
static __device__ __forceinline__ uint32_t kp_fma_one(void) { return 1u; }
static __device__ __forceinline__ uint32_t kp_fma_add(uint32_t a, uint32_t b, uint32_t one) { return a * one + b; }
static __device__ __forceinline__ uint32_t kp_fma_shr(uint32_t x, uint32_t n) { return x >> n; }
static __device__ __forceinline__ uint32_t kp_fma_rotr(uint32_t x, uint32_t n, uint32_t one) { (void)one; return (x >> n) | (x << (32u - n)); }
static __device__ __forceinline__ uint32_t kp_fma_rotl(uint32_t x, uint32_t n, uint32_t one) { (void)one; return (x << n) | (x >> (32u - n)); }
#endif
#endif

#if defined(KRACKPOT_RIPEMD_UNROLL) && KRACKPOT_RIPEMD_UNROLL == 4
#define KRACKPOT_RM_ROUNDS _Pragma("unroll 4")
#else
#define KRACKPOT_RM_ROUNDS _Pragma("unroll")
#endif

// RIPEMD-160 constants (device-visible; this header is CUDA-only)
__device__ __constant__ uint32_t RM_K_L[5] = {
    0x00000000, 0x5A827999, 0x6ED9EBA1, 0x8F1BBCDC, 0xA953FD4E
};
__device__ __constant__ uint32_t RM_K_R[5] = {
    0x50A28BE6, 0x5C4DD124, 0x6D703EF3, 0x7A6D76E9, 0x00000000
};
__device__ __constant__ uint32_t RM_R_L[80] = {
     0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
     7,  4, 13,  1, 10,  6, 15,  3, 12,  0,  9,  5,  2, 14, 11,  8,
     3, 10, 14,  4,  9, 15,  8,  1,  2,  7,  0,  6, 13, 11,  5, 12,
     1,  9, 11, 10,  0,  8, 12,  4, 13,  3,  7, 15, 14,  5,  6,  2,
     4,  0,  5,  9,  7, 12,  2, 10, 14,  1,  3,  8, 11,  6, 15, 13
};
__device__ __constant__ uint32_t RM_R_R[80] = {
     5, 14,  7,  0,  9,  2, 11,  4, 13,  6, 15,  8,  1, 10,  3, 12,
     6, 11,  3,  7,  0, 13,  5, 10, 14, 15,  8, 12,  4,  9,  1,  2,
    15,  5,  1,  3,  7, 14,  6,  9, 11,  8, 12,  2, 10,  0,  4, 13,
     8,  6,  4,  1,  3, 11, 15,  0,  5, 12,  2, 13,  9,  7, 10, 14,
    12, 15, 10,  4,  1,  5,  8,  7,  6,  2, 13, 14,  0,  3,  9, 11
};
__device__ __constant__ uint32_t RM_S_L[80] = {
    11, 14, 15, 12,  5,  8,  7,  9, 11, 13, 14, 15,  6,  7,  9,  8,
     7,  6,  8, 13, 11,  9,  7, 15,  7, 12, 15,  9, 11,  7, 13, 12,
    11, 13,  6,  7, 14,  9, 13, 15, 14,  8, 13,  6,  5, 12,  7,  5,
    11, 12, 14, 15, 14, 15,  9,  8,  9, 14,  5,  6,  8,  6,  5, 12,
     9, 15,  5, 11,  6,  8, 13, 12,  5, 12, 13, 14, 11,  8,  5,  6
};
__device__ __constant__ uint32_t RM_S_R[80] = {
     8,  9,  9, 11, 13, 15, 15,  5,  7,  7,  8, 11, 14, 14, 12,  6,
     9, 13, 15,  7, 12,  8,  9, 11,  7,  7, 12,  7,  6, 15, 13, 11,
     9,  7, 15, 11,  8,  6,  6, 14, 12, 13,  5, 14, 13, 13,  7,  5,
    15,  5,  8, 11, 14, 14,  6, 14,  6,  9, 12,  9, 12,  5, 15,  8,
     8,  5, 12,  9, 12,  5, 14,  6,  8, 13,  6,  5, 15, 13, 11, 11
};

__device__ __forceinline__ uint32_t rotl32(uint32_t x, uint32_t n) {
    return (x << n) | (x >> (32 - n));
}

__device__ __forceinline__ uint32_t rmF(uint32_t j, uint32_t x, uint32_t y, uint32_t z) {
    if (j < 16) return x ^ y ^ z;
    if (j < 32) return (x & y) | (~x & z);
    if (j < 48) return (x | ~y) ^ z;
    if (j < 64) return (x & z) | (y & ~z);
    return x ^ (y | ~z);
}

#if KRACKPOT_RIPEMD_SCHEDULE >= 2
__device__ __forceinline__ uint32_t rm_var_word(uint32_t idx,
    uint32_t x0, uint32_t x1, uint32_t x2, uint32_t x3,
    uint32_t x4, uint32_t x5, uint32_t x6, uint32_t x7) {
    switch (idx) {
        case 0: return x0; case 1: return x1; case 2: return x2; case 3: return x3;
        case 4: return x4; case 5: return x5; case 6: return x6; case 7: return x7;
        default: return 0u;
    }
}

__device__ __forceinline__ constexpr uint32_t rm_const_k(uint32_t k, uint32_t idx) {
    return k + (idx == 8u ? 0x80u : idx == 14u ? 256u : 0u);
}
#endif

// RIPEMD-160 of 32-byte SHA-256 output (packed LE into 8 words)
#if defined(__CUDACC__) && KRACKPOT_RIPEMD_NOINLINE
__device__ __noinline__
#else
__device__
#endif
void ripemd160_sha32(const uint32_t m[8], uint32_t out[5]) {
#if KRACKPOT_RIPEMD_SCHEDULE >= 2
    constexpr uint32_t KL[5] = {0u, 0x5A827999u, 0x6ED9EBA1u, 0x8F1BBCDCu, 0xA953FD4Eu};
    constexpr uint32_t KR[5] = {0x50A28BE6u, 0x5C4DD124u, 0x6D703EF3u, 0x7A6D76E9u, 0u};
    constexpr uint32_t RL[80] = {
         0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
         7,  4, 13,  1, 10,  6, 15,  3, 12,  0,  9,  5,  2, 14, 11,  8,
         3, 10, 14,  4,  9, 15,  8,  1,  2,  7,  0,  6, 13, 11,  5, 12,
         1,  9, 11, 10,  0,  8, 12,  4, 13,  3,  7, 15, 14,  5,  6,  2,
         4,  0,  5,  9,  7, 12,  2, 10, 14,  1,  3,  8, 11,  6, 15, 13
    };
    constexpr uint32_t RR[80] = {
         5, 14,  7,  0,  9,  2, 11,  4, 13,  6, 15,  8,  1, 10,  3, 12,
         6, 11,  3,  7,  0, 13,  5, 10, 14, 15,  8, 12,  4,  9,  1,  2,
        15,  5,  1,  3,  7, 14,  6,  9, 11,  8, 12,  2, 10,  0,  4, 13,
         8,  6,  4,  1,  3, 11, 15,  0,  5, 12,  2, 13,  9,  7, 10, 14,
        12, 15, 10,  4,  1,  5,  8,  7,  6,  2, 13, 14,  0,  3,  9, 11
    };
    constexpr uint32_t SL[80] = {
        11, 14, 15, 12,  5,  8,  7,  9, 11, 13, 14, 15,  6,  7,  9,  8,
         7,  6,  8, 13, 11,  9,  7, 15,  7, 12, 15,  9, 11,  7, 13, 12,
        11, 13,  6,  7, 14,  9, 13, 15, 14,  8, 13,  6,  5, 12,  7,  5,
        11, 12, 14, 15, 14, 15,  9,  8,  9, 14,  5,  6,  8,  6,  5, 12,
         9, 15,  5, 11,  6,  8, 13, 12,  5, 12, 13, 14, 11,  8,  5,  6
    };
    constexpr uint32_t SR[80] = {
         8,  9,  9, 11, 13, 15, 15,  5,  7,  7,  8, 11, 14, 14, 12,  6,
         9, 13, 15,  7, 12,  8,  9, 11,  7,  7, 12,  7,  6, 15, 13, 11,
         9,  7, 15, 11,  8,  6,  6, 14, 12, 13,  5, 14, 13, 13,  7,  5,
        15,  5,  8, 11, 14, 14,  6, 14,  6,  9, 12,  9, 12,  5, 15,  8,
         8,  5, 12,  9, 12,  5, 14,  6,  8, 13,  6,  5, 15, 13, 11, 11
    };

    uint32_t x0 = m[0], x1 = m[1], x2 = m[2], x3 = m[3];
    uint32_t x4 = m[4], x5 = m[5], x6 = m[6], x7 = m[7];

    uint32_t A = 0x67452301u, B = 0xEFCDAB89u, C = 0x98BADCFEu, D = 0x10325476u, E = 0xC3D2E1F0u;
    uint32_t Ap = A, Bp = B, Cp = C, Dp = D, Ep = E;

    #if KRACKPOT_RIPEMD_SCHEDULE == 2
    #pragma unroll
    for (int j = 0; j < 80; j++) {
        uint32_t fl = rmF(j, B, C, D);
        uint32_t wl = rm_var_word(RL[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kl = rm_const_k(KL[j / 16], RL[j]);
        uint32_t T = rotl32(A + fl + wl + kl, SL[j]) + E;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;

        uint32_t fr = rmF(79 - j, Bp, Cp, Dp);
        uint32_t wr = rm_var_word(RR[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kr = rm_const_k(KR[j / 16], RR[j]);
        uint32_t Tp = rotl32(Ap + fr + wr + kr, SR[j]) + Ep;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }
    #elif KRACKPOT_RIPEMD_SCHEDULE == 3
    #if KRACKPOT_HASH_FMA
    uint32_t fma_one = kp_fma_one();
    #pragma unroll
    for (int j = 0; j < 80; j++) {
        uint32_t wl = rm_var_word(RL[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t wr = rm_var_word(RR[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kl = rm_const_k(KL[j / 16], RL[j]);
        uint32_t kr = rm_const_k(KR[j / 16], RR[j]);
        uint32_t fl = rmF(j, B, C, D);
        uint32_t fr = rmF(79 - j, Bp, Cp, Dp);
        #if KRACKPOT_HASH_FMA == 2 || KRACKPOT_HASH_FMA == 4
        uint32_t sl = (RL[j] < 8u) ? kp_fma_add(wl, fl, fma_one) : fl;
        uint32_t akl = (kl != 0u) ? kp_fma_add(A, kl, fma_one) : A;
        uint32_t sum_l = kp_fma_add(akl, sl, fma_one);
        uint32_t sr = (RR[j] < 8u) ? kp_fma_add(wr, fr, fma_one) : fr;
        uint32_t akr = (kr != 0u) ? kp_fma_add(Ap, kr, fma_one) : Ap;
        uint32_t sum_r = kp_fma_add(akr, sr, fma_one);
        #else
        uint32_t sum_l = (RL[j] < 8u && kl != 0u)
            ? kp_fma_add(A + wl + fl, kl, fma_one)
            : ((A + kl) + (wl + fl));
        uint32_t sum_r = (RR[j] < 8u && kr != 0u)
            ? kp_fma_add(Ap + wr + fr, kr, fma_one)
            : ((Ap + kr) + (wr + fr));
        #endif
        uint32_t T = kp_fma_add(rotl32(sum_l, SL[j]), E, fma_one);
        uint32_t Tp = kp_fma_add(rotl32(sum_r, SR[j]), Ep, fma_one);
        #if KRACKPOT_HASH_FMA >= 3
        A = E; E = D; D = kp_fma_rotl(C, 10u, fma_one); C = B; B = T;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
        #else
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
        #endif
    }
    #else
    #pragma unroll
    for (int j = 0; j < 80; j++) {
        uint32_t wl = rm_var_word(RL[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t wr = rm_var_word(RR[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kl = rm_const_k(KL[j / 16], RL[j]);
        uint32_t kr = rm_const_k(KR[j / 16], RR[j]);
        uint32_t fl = rmF(j, B, C, D);
        uint32_t fr = rmF(79 - j, Bp, Cp, Dp);
        uint32_t sum_l = (A + kl) + (wl + fl);
        uint32_t sum_r = (Ap + kr) + (wr + fr);
        uint32_t T = rotl32(sum_l, SL[j]) + E;
        uint32_t Tp = rotl32(sum_r, SR[j]) + Ep;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }
    #endif
    #else /* KRACKPOT_RIPEMD_SCHEDULE == 4: sequential lanes for lower register pressure */
    #pragma unroll
    for (int j = 0; j < 80; j++) {
        uint32_t fl = rmF(j, B, C, D);
        uint32_t wl = rm_var_word(RL[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kl = rm_const_k(KL[j / 16], RL[j]);
        uint32_t T = rotl32(A + fl + wl + kl, SL[j]) + E;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
    }
    #pragma unroll
    for (int j = 0; j < 80; j++) {
        uint32_t fr = rmF(79 - j, Bp, Cp, Dp);
        uint32_t wr = rm_var_word(RR[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kr = rm_const_k(KR[j / 16], RR[j]);
        uint32_t Tp = rotl32(Ap + fr + wr + kr, SR[j]) + Ep;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }
    #endif

    out[0] = 0xEFCDAB89u + C + Dp;
    out[1] = 0x98BADCFEu + D + Ep;
    out[2] = 0x10325476u + E + Ap;
    out[3] = 0xC3D2E1F0u + A + Bp;
    out[4] = 0x67452301u + B + Cp;
#else
    uint32_t X[16];
    
    // Load 8 words (32 bytes) - already little-endian
    #pragma unroll
    for (int i = 0; i < 8; i++) X[i] = m[i];
    
    // Padding: 0x80, zeros, length=256 bits
    X[8] = 0x80;
    #pragma unroll
    for (int i = 9; i < 14; i++) X[i] = 0;
    X[14] = 256;
    X[15] = 0;
    
    uint32_t A = 0x67452301, B = 0xEFCDAB89, C = 0x98BADCFE, D = 0x10325476, E = 0xC3D2E1F0;
    uint32_t Ap = A, Bp = B, Cp = C, Dp = D, Ep = E;
    uint32_t T, Tp;

    #if KRACKPOT_RIPEMD_SCHEDULE
    constexpr uint32_t KL[5]={0u,0x5a827999u,0x6ed9eba1u,0x8f1bbcdcu,0xa953fd4eu};
    constexpr uint32_t KR[5]={0x50a28be6u,0x5c4dd124u,0x6d703ef3u,0x7a6d76e9u,0u};
    KRACKPOT_RM_ROUNDS
    for (int j = 0; j < 80; j++) {
        uint32_t left = A + (X[RM_R_L[j]] + KL[j/16]);
        uint32_t right = Ap + (X[RM_R_R[j]] + KR[j/16]);
        T = rotl32(left + rmF(j,B,C,D), RM_S_L[j]) + E;
        Tp = rotl32(right + rmF(79-j,Bp,Cp,Dp), RM_S_R[j]) + Ep;
        A = E; E = D; D = rotl32(C,10); C = B; B = T;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp,10); Cp = Bp; Bp = Tp;
    }
    #else
    
    // Round 1: j=0..15
    // Left: f1 = x^y^z, K=0; Right: f5 = x^(y|~z), K=0x50A28BE6
    KRACKPOT_RM_ROUNDS
    for (int j = 0; j < 16; j++) {
        T = rotl32(A + (B ^ C ^ D) + X[RM_R_L[j]], RM_S_L[j]) + E;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
        
        Tp = rotl32(Ap + (Bp ^ (Cp | ~Dp)) + X[RM_R_R[j]] + 0x50A28BE6, RM_S_R[j]) + Ep;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }
    
    // Round 2: j=16..31
    // Left: f2 = (x&y)|(~x&z), K=0x5A827999; Right: f4 = (x&z)|(y&~z), K=0x5C4DD124
    KRACKPOT_RM_ROUNDS
    for (int j = 16; j < 32; j++) {
        T = rotl32(A + ((B & C) | (~B & D)) + X[RM_R_L[j]] + 0x5A827999, RM_S_L[j]) + E;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
        
        Tp = rotl32(Ap + ((Bp & Dp) | (Cp & ~Dp)) + X[RM_R_R[j]] + 0x5C4DD124, RM_S_R[j]) + Ep;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }
    
    // Round 3: j=32..47
    // Both sides f3 = (x|~y)^z
    KRACKPOT_RM_ROUNDS
    for (int j = 32; j < 48; j++) {
        T = rotl32(A + ((B | ~C) ^ D) + X[RM_R_L[j]] + 0x6ED9EBA1, RM_S_L[j]) + E;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
        
        Tp = rotl32(Ap + ((Bp | ~Cp) ^ Dp) + X[RM_R_R[j]] + 0x6D703EF3, RM_S_R[j]) + Ep;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }
    
    // Round 4: j=48..63
    // Left: f4, K=0x8F1BBCDC; Right: f2, K=0x7A6D76E9
    KRACKPOT_RM_ROUNDS
    for (int j = 48; j < 64; j++) {
        T = rotl32(A + ((B & D) | (C & ~D)) + X[RM_R_L[j]] + 0x8F1BBCDC, RM_S_L[j]) + E;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
        
        Tp = rotl32(Ap + ((Bp & Cp) | (~Bp & Dp)) + X[RM_R_R[j]] + 0x7A6D76E9, RM_S_R[j]) + Ep;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }
    
    // Round 5: j=64..79
    // Left: f5, K=0xA953FD4E; Right: f1, K=0
    KRACKPOT_RM_ROUNDS
    for (int j = 64; j < 80; j++) {
        T = rotl32(A + (B ^ (C | ~D)) + X[RM_R_L[j]] + 0xA953FD4E, RM_S_L[j]) + E;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
        
        Tp = rotl32(Ap + (Bp ^ Cp ^ Dp) + X[RM_R_R[j]], RM_S_R[j]) + Ep;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }
    
    #endif
    // Finalization (state rotated by 1)
    out[0] = 0xEFCDAB89 + C + Dp;
    out[1] = 0x98BADCFE + D + Ep;
    out[2] = 0x10325476 + E + Ap;
    out[3] = 0xC3D2E1F0 + A + Bp;
    out[4] = 0x67452301 + B + Cp;
#endif
}

#if KRACKPOT_RIPEMD_SCHEDULE >= 2
/* Exact RIPEMD-160 target match with early rejection on out[2].
 * After right round 75 and left round 76, E_80 = rotl32(B_77, 10) and
 * Ap_80 = rotl32(Bp_76, 10), so out[2] = 0x10325476 + E_80 + Ap_80 is exact.
 * Non-matching keys (1 - 2^-32) skip the final 7 half-rounds and 4 words;
 * any 32-bit match finishes all 80 rounds and checks all five output words. */
__device__ __forceinline__ int ripemd160_sha32_match(const uint32_t m[8],
                                                     const uint32_t target[5]) {
    constexpr uint32_t KL[5] = {0u, 0x5A827999u, 0x6ED9EBA1u, 0x8F1BBCDCu, 0xA953FD4Eu};
    constexpr uint32_t KR[5] = {0x50A28BE6u, 0x5C4DD124u, 0x6D703EF3u, 0x7A6D76E9u, 0u};
    constexpr uint32_t RL[80] = {
         0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
         7,  4, 13,  1, 10,  6, 15,  3, 12,  0,  9,  5,  2, 14, 11,  8,
         3, 10, 14,  4,  9, 15,  8,  1,  2,  7,  0,  6, 13, 11,  5, 12,
         1,  9, 11, 10,  0,  8, 12,  4, 13,  3,  7, 15, 14,  5,  6,  2,
         4,  0,  5,  9,  7, 12,  2, 10, 14,  1,  3,  8, 11,  6, 15, 13
    };
    constexpr uint32_t RR[80] = {
         5, 14,  7,  0,  9,  2, 11,  4, 13,  6, 15,  8,  1, 10,  3, 12,
         6, 11,  3,  7,  0, 13,  5, 10, 14, 15,  8, 12,  4,  9,  1,  2,
        15,  5,  1,  3,  7, 14,  6,  9, 11,  8, 12,  2, 10,  0,  4, 13,
         8,  6,  4,  1,  3, 11, 15,  0,  5, 12,  2, 13,  9,  7, 10, 14,
        12, 15, 10,  4,  1,  5,  8,  7,  6,  2, 13, 14,  0,  3,  9, 11
    };
    constexpr uint32_t SL[80] = {
        11, 14, 15, 12,  5,  8,  7,  9, 11, 13, 14, 15,  6,  7,  9,  8,
         7,  6,  8, 13, 11,  9,  7, 15,  7, 12, 15,  9, 11,  7, 13, 12,
        11, 13,  6,  7, 14,  9, 13, 15, 14,  8, 13,  6,  5, 12,  7,  5,
        11, 12, 14, 15, 14, 15,  9,  8,  9, 14,  5,  6,  8,  6,  5, 12,
         9, 15,  5, 11,  6,  8, 13, 12,  5, 12, 13, 14, 11,  8,  5,  6
    };
    constexpr uint32_t SR[80] = {
         8,  9,  9, 11, 13, 15, 15,  5,  7,  7,  8, 11, 14, 14, 12,  6,
         9, 13, 15,  7, 12,  8,  9, 11,  7,  7, 12,  7,  6, 15, 13, 11,
         9,  7, 15, 11,  8,  6,  6, 14, 12, 13,  5, 14, 13, 13,  7,  5,
        15,  5,  8, 11, 14, 14,  6, 14,  6,  9, 12,  9, 12,  5, 15,  8,
         8,  5, 12,  9, 12,  5, 14,  6,  8, 13,  6,  5, 15, 13, 11, 11
    };

    uint32_t x0 = m[0], x1 = m[1], x2 = m[2], x3 = m[3];
    uint32_t x4 = m[4], x5 = m[5], x6 = m[6], x7 = m[7];

    uint32_t A = 0x67452301u, B = 0xEFCDAB89u, C = 0x98BADCFEu, D = 0x10325476u, E = 0xC3D2E1F0u;
    uint32_t Ap = A, Bp = B, Cp = C, Dp = D, Ep = E;

    #pragma unroll
    for (int j = 0; j < 76; j++) {
        uint32_t wl = rm_var_word(RL[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t wr = rm_var_word(RR[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kl = rm_const_k(KL[j / 16], RL[j]);
        uint32_t kr = rm_const_k(KR[j / 16], RR[j]);
        uint32_t fl = rmF(j, B, C, D);
        uint32_t fr = rmF(79 - j, Bp, Cp, Dp);
        uint32_t T = rotl32((A + kl) + (wl + fl), SL[j]) + E;
        uint32_t Tp = rotl32((Ap + kr) + (wr + fr), SR[j]) + Ep;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }

    /* Left round 76 completes B_77 -> E_80 = rotl32(B_77, 10). */
    {
        constexpr int j = 76;
        uint32_t wl = rm_var_word(RL[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kl = rm_const_k(KL[j / 16], RL[j]);
        uint32_t T = rotl32((A + kl) + (wl + rmF(j, B, C, D)), SL[j]) + E;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
    }

    uint32_t out2 = 0x10325476u + rotl32(B, 10) + rotl32(Bp, 10);
    if (out2 != target[2]) return 0;

    /* Rare 1-in-2^32 continuation: finish right round 76 and rounds 77..79. */
    {
        constexpr int j = 76;
        uint32_t wr = rm_var_word(RR[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kr = rm_const_k(KR[j / 16], RR[j]);
        uint32_t Tp = rotl32((Ap + kr) + (wr + rmF(79 - j, Bp, Cp, Dp)), SR[j]) + Ep;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }
    #pragma unroll
    for (int j = 77; j < 80; j++) {
        uint32_t wl = rm_var_word(RL[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t wr = rm_var_word(RR[j], x0, x1, x2, x3, x4, x5, x6, x7);
        uint32_t kl = rm_const_k(KL[j / 16], RL[j]);
        uint32_t kr = rm_const_k(KR[j / 16], RR[j]);
        uint32_t T = rotl32((A + kl) + (wl + rmF(j, B, C, D)), SL[j]) + E;
        uint32_t Tp = rotl32((Ap + kr) + (wr + rmF(79 - j, Bp, Cp, Dp)), SR[j]) + Ep;
        A = E; E = D; D = rotl32(C, 10); C = B; B = T;
        Ap = Ep; Ep = Dp; Dp = rotl32(Cp, 10); Cp = Bp; Bp = Tp;
    }

    uint32_t diff = ((0xEFCDAB89u + C + Dp) ^ target[0]) |
                    ((0x98BADCFEu + D + Ep) ^ target[1]) |
                    ((0x10325476u + E + Ap) ^ target[2]) |
                    ((0xC3D2E1F0u + A + Bp) ^ target[3]) |
                    ((0x67452301u + B + Cp) ^ target[4]);
    return diff == 0u;
}
#endif

#endif // RIPEMD160_H
