#ifndef SHA256_H
#define SHA256_H

#include <stdint.h>

#ifndef KRACKPOT_SHA_VARIANT
#define KRACKPOT_SHA_VARIANT 0
#endif
#if KRACKPOT_SHA_VARIANT < 0 || KRACKPOT_SHA_VARIANT > 2
#error Unsupported SHA variant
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

// Exactly 33 message bytes, packed big-endian into nine words.
// The ninth word contains the final message byte in its high eight bits.
__device__ void sha256_pubkey33_expanded(const uint32_t w[9], uint32_t out[8]) {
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
    #pragma unroll
    for (int i = 16; i < 64; i++) {
        W[i] = W[i-16] + sha256_gamma0(W[i-15]) + W[i-7] + sha256_gamma1(W[i-2]);
    }
    
    // Initial state
    uint32_t a = 0x6a09e667, b = 0xbb67ae85, c = 0x3c6ef372, d = 0xa54ff53a;
    uint32_t e = 0x510e527f, f = 0x9b05688c, g = 0x1f83d9ab, h = 0x5be0cd19;
    
    // 64 rounds
    #pragma unroll
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = sha256_sigma1(e);
        uint32_t ch = sha256_ch(e, f, g);
        uint32_t t1 = h + S1 + ch + SHA256_K[i] + W[i];
        uint32_t S0 = sha256_sigma0(a);
        uint32_t maj = sha256_maj(a, b, c);
        uint32_t t2 = S0 + maj;
        
        h = g; g = f; f = e;
        e = d + t1;
        d = c; c = b; b = a;
        a = t1 + t2;
    }
    
    out[0] = 0x6a09e667 + a;
    out[1] = 0xbb67ae85 + b;
    out[2] = 0x3c6ef372 + c;
    out[3] = 0xa54ff53a + d;
    out[4] = 0x510e527f + e;
    out[5] = 0x9b05688c + f;
    out[6] = 0x1f83d9ab + g;
    out[7] = 0x5be0cd19 + h;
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
