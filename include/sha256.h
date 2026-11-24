#ifndef SHA256_H
#define SHA256_H

#include <stdint.h>

#ifndef KRACKPOT_SHA_VARIANT
#define KRACKPOT_SHA_VARIANT 0
#endif
#if KRACKPOT_SHA_VARIANT < 0 || KRACKPOT_SHA_VARIANT > 2
#error Unsupported SHA variant
#endif

#ifndef KRACKPOT_SHA_SCHEDULE
#define KRACKPOT_SHA_SCHEDULE 0
#endif
#if KRACKPOT_SHA_SCHEDULE < 0 || KRACKPOT_SHA_SCHEDULE > 3 || (KRACKPOT_SHA_SCHEDULE && KRACKPOT_SHA_VARIANT)
#error Unsupported SHA schedule configuration
#endif

// SHA-256 constants (device-visible; this header is CUDA-only)
__device__ __constant__ uint32_t SHA256_K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5,
    0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
    0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
    0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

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

__device__ __forceinline__ uint32_t rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32 - n));
}

__device__ __forceinline__ uint32_t sha256_ch(uint32_t x, uint32_t y, uint32_t z) {
    return (x & y) ^ (~x & z);
}

__device__ __forceinline__ uint32_t sha256_maj(uint32_t x, uint32_t y, uint32_t z) {
    return (x & y) ^ (x & z) ^ (y & z);
}

__device__ __forceinline__ uint32_t sha256_sigma0(uint32_t x) {
    return rotr32(x, 2) ^ rotr32(x, 13) ^ rotr32(x, 22);
}

__device__ __forceinline__ uint32_t sha256_sigma1(uint32_t x) {
    return rotr32(x, 6) ^ rotr32(x, 11) ^ rotr32(x, 25);
}

__device__ __forceinline__ uint32_t sha256_gamma0(uint32_t x) {
    return rotr32(x, 7) ^ rotr32(x, 18) ^ (x >> 3);
}

__device__ __forceinline__ uint32_t sha256_gamma1(uint32_t x) {
    return rotr32(x, 17) ^ rotr32(x, 19) ^ (x >> 10);
}

#if KRACKPOT_HASH_FMA
__device__ __forceinline__ uint32_t sha256_sigma0_fma(uint32_t x, uint32_t one) {
#if KRACKPOT_HASH_FMA >= 3
    return rotr32(x, 2) ^ rotr32(x, 13) ^ kp_fma_rotr(x, 22, one);
#else
    (void)one;
    return sha256_sigma0(x);
#endif
}

__device__ __forceinline__ uint32_t sha256_sigma1_fma(uint32_t x, uint32_t one) {
#if KRACKPOT_HASH_FMA >= 3
    return rotr32(x, 6) ^ rotr32(x, 11) ^ kp_fma_rotr(x, 25, one);
#else
    (void)one;
    return sha256_sigma1(x);
#endif
}

__device__ __forceinline__ uint32_t sha256_gamma0_fma(uint32_t x, uint32_t one) {
#if KRACKPOT_HASH_FMA == 3
    return rotr32(x, 7) ^ kp_fma_rotr(x, 18, one) ^ kp_fma_shr(x, 3);
#else
    (void)one;
    return rotr32(x, 7) ^ rotr32(x, 18) ^ kp_fma_shr(x, 3);
#endif
}

__device__ __forceinline__ uint32_t sha256_gamma1_fma(uint32_t x, uint32_t one) {
#if KRACKPOT_HASH_FMA == 3
    return rotr32(x, 17) ^ kp_fma_rotr(x, 19, one) ^ kp_fma_shr(x, 10);
#else
    (void)one;
    return rotr32(x, 17) ^ rotr32(x, 19) ^ kp_fma_shr(x, 10);
#endif
}
#endif

// Exactly 33 message bytes, packed big-endian into nine words.
// The ninth word contains the final message byte in its high eight bits.
__device__ void sha256_pubkey33_expanded(const uint32_t w[9], uint32_t out[8]) {
#if KRACKPOT_SHA_SCHEDULE == 3
    constexpr uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    constexpr uint32_t G0_264 = ((264u >> 7) | (264u << 25)) ^ ((264u >> 18) | (264u << 14)) ^ (264u >> 3);
    constexpr uint32_t G1_264 = ((264u >> 17) | (264u << 15)) ^ ((264u >> 19) | (264u << 13)) ^ (264u >> 10);

    uint32_t W[64];
    #pragma unroll
    for (int i = 0; i < 8; i++) W[i] = w[i];
    W[8] = (w[8] & 0xFF000000u) | 0x00800000u;
    #pragma unroll
    for (int i = 9; i < 15; i++) W[i] = 0u;
    W[15] = 264u;

    /* Fold known zeros (W[9..14] = 0) and length word (W[15] = 264) in W[16..31]. */
    W[16] = W[0] + sha256_gamma0(W[1]);
    W[17] = W[1] + sha256_gamma0(W[2]) + G1_264;
    #pragma unroll
    for (int i = 18; i < 22; i++) {
        W[i] = W[i - 16] + sha256_gamma0(W[i - 15]) + sha256_gamma1(W[i - 2]);
    }
    W[22] = W[6] + sha256_gamma0(W[7]) + 264u + sha256_gamma1(W[20]);
    W[23] = W[7] + sha256_gamma0(W[8]) + W[16] + sha256_gamma1(W[21]);
    W[24] = W[8] + W[17] + sha256_gamma1(W[22]);
    #pragma unroll
    for (int i = 25; i < 30; i++) {
        W[i] = W[i - 7] + sha256_gamma1(W[i - 2]);
    }
    W[30] = G0_264 + W[23] + sha256_gamma1(W[28]);
    W[31] = 264u + sha256_gamma0(W[16]) + W[24] + sha256_gamma1(W[29]);
    #pragma unroll
    for (int i = 32; i < 64; i++) {
        W[i] = W[i - 16] + sha256_gamma0(W[i - 15]) + W[i - 7] + sha256_gamma1(W[i - 2]);
    }

    /* Fold round 0 directly against the constant IV. */
    constexpr uint32_t R0_T1_BASE = 0x5be0cd19u +
        (((0x510e527fu >> 6) | (0x510e527fu << 26)) ^
         ((0x510e527fu >> 11) | (0x510e527fu << 21)) ^
         ((0x510e527fu >> 25) | (0x510e527fu << 7))) +
        ((0x510e527fu & 0x9b05688cu) ^ (~0x510e527fu & 0x1f83d9abu)) +
        K[0];
    constexpr uint32_t R0_T2 =
        (((0x6a09e667u >> 2) | (0x6a09e667u << 30)) ^
         ((0x6a09e667u >> 13) | (0x6a09e667u << 19)) ^
         ((0x6a09e667u >> 22) | (0x6a09e667u << 10))) +
        ((0x6a09e667u & 0xbb67ae85u) ^ (0x6a09e667u & 0x3c6ef372u) ^ (0xbb67ae85u & 0x3c6ef372u));

    uint32_t t1_0 = R0_T1_BASE + W[0];
    uint32_t a = t1_0 + R0_T2;
    uint32_t b = 0x6a09e667u, c = 0xbb67ae85u, d = 0x3c6ef372u;
    uint32_t e = 0xa54ff53au + t1_0;
    uint32_t f = 0x510e527fu, g = 0x9b05688cu, h = 0x1f83d9abu;

    #pragma unroll
    for (int i = 1; i < 64; i++) {
        uint32_t S1 = sha256_sigma1(e);
        uint32_t ch = sha256_ch(e, f, g);
        uint32_t t1;
        if (i >= 9 && i <= 14) {
            t1 = h + S1 + ch + K[i];
        } else if (i == 15) {
            t1 = h + S1 + ch + (K[15] + 264u);
        } else {
            t1 = h + S1 + ch + K[i] + W[i];
        }
        uint32_t S0 = sha256_sigma0(a);
        uint32_t maj = sha256_maj(a, b, c);
        uint32_t t2 = S0 + maj;

        h = g; g = f; f = e;
        e = d + t1;
        d = c; c = b; b = a;
        a = t1 + t2;
    }

    out[0] = 0x6a09e667u + a;
    out[1] = 0xbb67ae85u + b;
    out[2] = 0x3c6ef372u + c;
    out[3] = 0xa54ff53au + d;
    out[4] = 0x510e527fu + e;
    out[5] = 0x9b05688cu + f;
    out[6] = 0x1f83d9abu + g;
    out[7] = 0x5be0cd19u + h;
#else
    uint32_t W[64];
    
    // Load first 8 words
    #pragma unroll
    for (int i = 0; i < 8; i++) W[i] = w[i];
    
    // Word 8: prefix byte in top 8 bits + 0x80 padding
    W[8] = (w[8] & 0xFF000000) | 0x00800000;
    
    // Words 9-14: zeros
    #pragma unroll
    for (int i = 9; i < 15; i++) W[i] = 0;
    
    // Word 15: length = 264 bits
    W[15] = 264;
    
    // Message schedule
    #if KRACKPOT_HASH_FMA
    uint32_t fma_one = kp_fma_one();
    #pragma unroll
    for (int i = 16; i < 64; i++) {
        uint32_t g0 = (i >= 24 && i <= 29) ? 0u : sha256_gamma0_fma(W[i-15], fma_one);
        uint32_t g1 = (i == 16) ? 0u : sha256_gamma1_fma(W[i-2], fma_one);
        #if KRACKPOT_HASH_FMA == 2 || KRACKPOT_HASH_FMA == 4
        if (i >= 32) {
            W[i] = kp_fma_add(kp_fma_add(W[i-16], g0, fma_one),
                              kp_fma_add(W[i-7], g1, fma_one), fma_one);
        } else if (i >= 18) {
            W[i] = kp_fma_add(W[i-16] + g0 + W[i-7], g1, fma_one);
        } else {
            W[i] = W[i-16] + g0 + W[i-7] + g1;
        }
        #else
        if (i >= 18) {
            W[i] = kp_fma_add(W[i-16] + g0 + W[i-7], g1, fma_one);
        } else {
            W[i] = W[i-16] + g0 + W[i-7] + g1;
        }
        #endif
    }
    #else
    #pragma unroll
    for (int i = 16; i < 64; i++) {
        W[i] = W[i-16] + sha256_gamma0(W[i-15]) + W[i-7] + sha256_gamma1(W[i-2]);
    }
    #endif
    #if KRACKPOT_SHA_SCHEDULE
    #pragma unroll
    for (int i = 0; i < 64; i++) W[i] += SHA256_K[i];
    #endif
    
    // Initial state
    uint32_t a = 0x6a09e667, b = 0xbb67ae85, c = 0x3c6ef372, d = 0xa54ff53a;
    uint32_t e = 0x510e527f, f = 0x9b05688c, g = 0x1f83d9ab, h = 0x5be0cd19;
    
    // 64 rounds
    #pragma unroll
    for (int i = 0; i < 64; i++) {
        #if defined(__CUDA_ARCH__) && KRACKPOT_SHA_SCHEDULE == 2
        uint32_t next_a, next_e;
        /* Interleave the independent sigma paths; consume inputs before outputs. */
        asm("{ .reg .u32 x0,x1,x2,x3,x4,x5,s0,s1,ch,maj,p,q,r;\n\t"
            "shf.r.wrap.b32 x0, %2, %2, 2;\n\t"
            "shf.r.wrap.b32 x1, %6, %6, 6;\n\t"
            "shf.r.wrap.b32 x2, %2, %2, 13;\n\t"
            "shf.r.wrap.b32 x3, %6, %6, 11;\n\t"
            "shf.r.wrap.b32 x4, %2, %2, 22;\n\t"
            "shf.r.wrap.b32 x5, %6, %6, 25;\n\t"
            "lop3.b32 s0, x0,x2,x4, 0x96;\n\t"
            "lop3.b32 s1, x1,x3,x5, 0x96;\n\t"
            "lop3.b32 ch, %6,%7,%8, 0xca;\n\t"
            "lop3.b32 maj, %2,%3,%4, 0xe8;\n\t"
            "add.u32 p, %9,%10; add.u32 q, s1,ch;\n\t"
            "add.u32 p, p,q; add.u32 q, s0,maj;\n\t"
            "add.u32 r, %5,p; add.u32 p, p,q;\n\t"
            "mov.b32 %0,p; mov.b32 %1,r; }"
            : "=r"(next_a), "=r"(next_e)
            : "r"(a), "r"(b), "r"(c), "r"(d), "r"(e), "r"(f), "r"(g), "r"(h), "r"(W[i]));
        h=g; g=f; f=e; e=next_e; d=c; c=b; b=a; a=next_a;
        #elif KRACKPOT_HASH_FMA
        if (i == 0) {
            uint32_t S1 = sha256_sigma1(e);
            uint32_t ch = sha256_ch(e, f, g);
            uint32_t t1 = h + S1 + ch + SHA256_K[0] + W[0];
            uint32_t S0 = sha256_sigma0(a);
            uint32_t maj = sha256_maj(a, b, c);
            uint32_t t2 = S0 + maj;
            h = g; g = f; f = e;
            e = kp_fma_add(d, t1, fma_one);
            d = c; c = b; b = a;
            a = kp_fma_add(t1, t2, fma_one);
        } else {
            uint32_t S1 = sha256_sigma1_fma(e, fma_one);
            uint32_t ch = sha256_ch(e, f, g);
            #if KRACKPOT_HASH_FMA == 2 || KRACKPOT_HASH_FMA == 4
            uint32_t wk = (i >= 9 && i <= 14) ? SHA256_K[i]
                        : (i == 15) ? (SHA256_K[15] + 264u)
                        : kp_fma_add(W[i], SHA256_K[i], fma_one);
            uint32_t t1 = kp_fma_add(kp_fma_add(h, wk, fma_one),
                                     kp_fma_add(S1, ch, fma_one), fma_one);
            uint32_t S0 = sha256_sigma0_fma(a, fma_one);
            uint32_t maj = sha256_maj(a, b, c);
            uint32_t t2 = kp_fma_add(S0, maj, fma_one);
            h = g; g = f; f = e;
            e = kp_fma_add(d, t1, fma_one);
            d = c; c = b; b = a;
            a = kp_fma_add(t1, t2, fma_one);
            #else
            uint32_t t1 = h + S1 + ch + SHA256_K[i] + W[i];
            uint32_t S0 = sha256_sigma0_fma(a, fma_one);
            uint32_t maj = sha256_maj(a, b, c);
            uint32_t t2 = S0 + maj;
            h = g; g = f; f = e;
            e = kp_fma_add(d, t1, fma_one);
            d = c; c = b; b = a;
            a = t1 + t2;
            #endif
        }
        #else
        uint32_t S1 = sha256_sigma1(e);
        uint32_t ch = sha256_ch(e, f, g);
        #if KRACKPOT_SHA_SCHEDULE
        uint32_t t1 = (h + W[i]) + (S1 + ch);
        #else
        uint32_t t1 = h + S1 + ch + SHA256_K[i] + W[i];
        #endif
        uint32_t S0 = sha256_sigma0(a);
        uint32_t maj = sha256_maj(a, b, c);
        uint32_t t2 = S0 + maj;
        
        h = g; g = f; f = e;
        e = d + t1;
        d = c; c = b; b = a;
        a = t1 + t2;
        #endif
    }
    
    #if KRACKPOT_HASH_FMA
    out[0] = kp_fma_add(a, 0x6a09e667u, fma_one);
    out[1] = kp_fma_add(b, 0xbb67ae85u, fma_one);
    out[2] = kp_fma_add(c, 0x3c6ef372u, fma_one);
    out[3] = kp_fma_add(d, 0xa54ff53au, fma_one);
    out[4] = kp_fma_add(e, 0x510e527fu, fma_one);
    out[5] = kp_fma_add(f, 0x9b05688cu, fma_one);
    out[6] = kp_fma_add(g, 0x1f83d9abu, fma_one);
    out[7] = kp_fma_add(h, 0x5be0cd19u, fma_one);
    #else
    out[0] = 0x6a09e667 + a;
    out[1] = 0xbb67ae85 + b;
    out[2] = 0x3c6ef372 + c;
    out[3] = 0xa54ff53a + d;
    out[4] = 0x510e527f + e;
    out[5] = 0x9b05688c + f;
    out[6] = 0x1f83d9ab + g;
    out[7] = 0x5be0cd19 + h;
    #endif
#endif
}

// Fuse expansion and compression; each schedule word is overwritten only
// after its final use. Variant 2 keeps four 16-round chunks as a loop, with
// constant ring indexes inside each unrolled chunk.
__device__ void sha256_pubkey33_rolling(const uint32_t w[9],uint32_t out[8]) {
    uint32_t W[16];
    #pragma unroll
    for(int i=0;i<8;i++)W[i]=w[i];
    W[8]=(w[8]&0xff000000u)|0x00800000u;
    #pragma unroll
    for(int i=9;i<15;i++)W[i]=0;
    W[15]=264;
    uint32_t a=0x6a09e667,b=0xbb67ae85,c=0x3c6ef372,d=0xa54ff53a;
    uint32_t e=0x510e527f,f=0x9b05688c,g=0x1f83d9ab,h=0x5be0cd19;
    #if KRACKPOT_SHA_VARIANT == 2
    #pragma unroll 1
    #else
    #pragma unroll
    #endif
    for(int base=0;base<64;base+=16){
        #pragma unroll
        for(int j=0;j<16;j++){
            if(base)W[j]+=sha256_gamma0(W[(j+1)&15])+W[(j+9)&15]+sha256_gamma1(W[(j+14)&15]);
            uint32_t t1=h+sha256_sigma1(e)+sha256_ch(e,f,g)+SHA256_K[base+j]+W[j];
            uint32_t t2=sha256_sigma0(a)+sha256_maj(a,b,c);
            h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
        }
    }
    out[0]=0x6a09e667u+a;out[1]=0xbb67ae85u+b;
    out[2]=0x3c6ef372u+c;out[3]=0xa54ff53au+d;
    out[4]=0x510e527fu+e;out[5]=0x9b05688cu+f;
    out[6]=0x1f83d9abu+g;out[7]=0x5be0cd19u+h;
}

#if defined(__CUDACC__) && KRACKPOT_SHA_NOINLINE
__device__ __noinline__
#else
__device__
#endif
void sha256_pubkey33(const uint32_t w[9],uint32_t out[8]) {
    #if KRACKPOT_SHA_VARIANT == 0
    sha256_pubkey33_expanded(w,out);
    #else
    sha256_pubkey33_rolling(w,out);
    #endif
}

#endif // SHA256_H
