#include "hash_cpu.h"

#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* SHA-256                                                            */
/* ------------------------------------------------------------------ */

static const uint32_t SHA256_K[64] = {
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

static inline uint32_t rotr32_cpu(uint32_t x, unsigned n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_compress(uint32_t st[8], const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               (uint32_t)block[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32_cpu(w[i - 15], 7) ^ rotr32_cpu(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32_cpu(w[i - 2], 17) ^ rotr32_cpu(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = st[0], b = st[1], c = st[2], d = st[3];
    uint32_t e = st[4], f = st[5], g = st[6], h = st[7];

    for (int i = 0; i < 64; i++) {
        uint32_t s1 = rotr32_cpu(e, 6) ^ rotr32_cpu(e, 11) ^ rotr32_cpu(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + ch + SHA256_K[i] + w[i];
        uint32_t s0 = rotr32_cpu(a, 2) ^ rotr32_cpu(a, 13) ^ rotr32_cpu(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    st[0] += a;
    st[1] += b;
    st[2] += c;
    st[3] += d;
    st[4] += e;
    st[5] += f;
    st[6] += g;
    st[7] += h;
}

void sha256_cpu(const uint8_t *data, size_t len, uint8_t out[32]) {
    uint32_t st[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    size_t full = len / 64;
    for (size_t i = 0; i < full; i++) sha256_compress(st, data + i * 64);

    uint8_t tail[128];
    size_t rem = len % 64;
    memset(tail, 0, sizeof(tail));
    if (rem) memcpy(tail, data + full * 64, rem);
    tail[rem] = 0x80;

    size_t tail_len = (rem < 56) ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8u;
    for (int i = 0; i < 8; i++) tail[tail_len - 1 - i] = (uint8_t)(bits >> (8 * i));

    sha256_compress(st, tail);
    if (tail_len == 128) sha256_compress(st, tail + 64);

    for (int i = 0; i < 8; i++) {
        out[i * 4] = (uint8_t)(st[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(st[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(st[i] >> 8);
        out[i * 4 + 3] = (uint8_t)st[i];
    }
}

/* ------------------------------------------------------------------ */
/* RIPEMD-160                                                         */
/* ------------------------------------------------------------------ */

static const uint8_t RM_R_L[80] = {
     0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
     7,  4, 13,  1, 10,  6, 15,  3, 12,  0,  9,  5,  2, 14, 11,  8,
     3, 10, 14,  4,  9, 15,  8,  1,  2,  7,  0,  6, 13, 11,  5, 12,
     1,  9, 11, 10,  0,  8, 12,  4, 13,  3,  7, 15, 14,  5,  6,  2,
     4,  0,  5,  9,  7, 12,  2, 10, 14,  1,  3,  8, 11,  6, 15, 13
};
static const uint8_t RM_R_R[80] = {
     5, 14,  7,  0,  9,  2, 11,  4, 13,  6, 15,  8,  1, 10,  3, 12,
     6, 11,  3,  7,  0, 13,  5, 10, 14, 15,  8, 12,  4,  9,  1,  2,
    15,  5,  1,  3,  7, 14,  6,  9, 11,  8, 12,  2, 10,  0,  4, 13,
     8,  6,  4,  1,  3, 11, 15,  0,  5, 12,  2, 13,  9,  7, 10, 14,
    12, 15, 10,  4,  1,  5,  8,  7,  6,  2, 13, 14,  0,  3,  9, 11
};
static const uint8_t RM_S_L[80] = {
    11, 14, 15, 12,  5,  8,  7,  9, 11, 13, 14, 15,  6,  7,  9,  8,
     7,  6,  8, 13, 11,  9,  7, 15,  7, 12, 15,  9, 11,  7, 13, 12,
    11, 13,  6,  7, 14,  9, 13, 15, 14,  8, 13,  6,  5, 12,  7,  5,
    11, 12, 14, 15, 14, 15,  9,  8,  9, 14,  5,  6,  8,  6,  5, 12,
     9, 15,  5, 11,  6,  8, 13, 12,  5, 12, 13, 14, 11,  8,  5,  6
};
static const uint8_t RM_S_R[80] = {
     8,  9,  9, 11, 13, 15, 15,  5,  7,  7,  8, 11, 14, 14, 12,  6,
     9, 13, 15,  7, 12,  8,  9, 11,  7,  7, 12,  7,  6, 15, 13, 11,
     9,  7, 15, 11,  8,  6,  6, 14, 12, 13,  5, 14, 13, 13,  7,  5,
    15,  5,  8, 11, 14, 14,  6, 14,  6,  9, 12,  9, 12,  5, 15,  8,
     8,  5, 12,  9, 12,  5, 14,  6,  8, 13,  6,  5, 15, 13, 11, 11
};

static inline uint32_t rotl32_cpu(uint32_t x, unsigned n) {
    return (x << n) | (x >> (32u - n));
}

static inline uint32_t rm_f(int j, uint32_t x, uint32_t y, uint32_t z) {
    if (j < 16) return x ^ y ^ z;
    if (j < 32) return (x & y) | (~x & z);
    if (j < 48) return (x | ~y) ^ z;
    if (j < 64) return (x & z) | (y & ~z);
    return x ^ (y | ~z);
}

static void ripemd160_compress(uint32_t st[5], const uint8_t block[64]) {
    uint32_t x[16];
    for (int i = 0; i < 16; i++) {
        x[i] = (uint32_t)block[i * 4] |
               ((uint32_t)block[i * 4 + 1] << 8) |
               ((uint32_t)block[i * 4 + 2] << 16) |
               ((uint32_t)block[i * 4 + 3] << 24);
    }

    static const uint32_t KL[5] = {
        0x00000000u, 0x5a827999u, 0x6ed9eba1u, 0x8f1bbcdcu, 0xa953fd4eu
    };
    static const uint32_t KR[5] = {
        0x50a28be6u, 0x5c4dd124u, 0x6d703ef3u, 0x7a6d76e9u, 0x00000000u
    };

    uint32_t al = st[0], bl = st[1], cl = st[2], dl = st[3], el = st[4];
    uint32_t ar = st[0], br = st[1], cr = st[2], dr = st[3], er = st[4];

    for (int j = 0; j < 80; j++) {
        uint32_t t = rotl32_cpu(al + rm_f(j, bl, cl, dl) + x[RM_R_L[j]] + KL[j >> 4],
                                RM_S_L[j]) + el;
        al = el;
        el = dl;
        dl = rotl32_cpu(cl, 10);
        cl = bl;
        bl = t;

        t = rotl32_cpu(ar + rm_f(79 - j, br, cr, dr) + x[RM_R_R[j]] + KR[j >> 4],
                       RM_S_R[j]) + er;
        ar = er;
        er = dr;
        dr = rotl32_cpu(cr, 10);
        cr = br;
        br = t;
    }

    uint32_t t = st[1] + cl + dr;
    st[1] = st[2] + dl + er;
    st[2] = st[3] + el + ar;
    st[3] = st[4] + al + br;
    st[4] = st[0] + bl + cr;
    st[0] = t;
}

void ripemd160_cpu(const uint8_t *data, size_t len, uint8_t out[20]) {
    uint32_t st[5] = {
        0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u, 0xc3d2e1f0u
    };

    size_t full = len / 64;
    for (size_t i = 0; i < full; i++) ripemd160_compress(st, data + i * 64);

    uint8_t tail[128];
    size_t rem = len % 64;
    memset(tail, 0, sizeof(tail));
    if (rem) memcpy(tail, data + full * 64, rem);
    tail[rem] = 0x80;

    size_t tail_len = (rem < 56) ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8u;
    for (int i = 0; i < 8; i++) tail[tail_len - 8 + i] = (uint8_t)(bits >> (8 * i));

    ripemd160_compress(st, tail);
    if (tail_len == 128) ripemd160_compress(st, tail + 64);

    for (int i = 0; i < 5; i++) {
        out[i * 4] = (uint8_t)st[i];
        out[i * 4 + 1] = (uint8_t)(st[i] >> 8);
        out[i * 4 + 2] = (uint8_t)(st[i] >> 16);
        out[i * 4 + 3] = (uint8_t)(st[i] >> 24);
    }
}

/* ------------------------------------------------------------------ */
/* Hash160 / Base58Check                                              */
/* ------------------------------------------------------------------ */

void hash160_pubkey(const uint256_t *x, const uint256_t *y, uint8_t out[20]) {
    uint8_t pub[33];
    pub[0] = (y->limbs[0] & 1u) ? 0x03u : 0x02u;
    for (int limb = 7; limb >= 0; limb--) {
        uint32_t v = x->limbs[limb];
        int base = (7 - limb) * 4 + 1;
        pub[base] = (uint8_t)(v >> 24);
        pub[base + 1] = (uint8_t)(v >> 16);
        pub[base + 2] = (uint8_t)(v >> 8);
        pub[base + 3] = (uint8_t)v;
    }

    uint8_t sha[32];
    sha256_cpu(pub, sizeof(pub), sha);
    ripemd160_cpu(sha, sizeof(sha), out);
}

void pkh_to_words(const uint8_t pkh[20], uint32_t words[5]) {
    for (int i = 0; i < 5; i++) {
        words[i] = (uint32_t)pkh[i * 4] |
                   ((uint32_t)pkh[i * 4 + 1] << 8) |
                   ((uint32_t)pkh[i * 4 + 2] << 16) |
                   ((uint32_t)pkh[i * 4 + 3] << 24);
    }
}

void words_to_pkh(const uint32_t words[5], uint8_t pkh[20]) {
    for (int i = 0; i < 5; i++) {
        pkh[i * 4] = (uint8_t)words[i];
        pkh[i * 4 + 1] = (uint8_t)(words[i] >> 8);
        pkh[i * 4 + 2] = (uint8_t)(words[i] >> 16);
        pkh[i * 4 + 3] = (uint8_t)(words[i] >> 24);
    }
}

static int base58check_encode(const uint8_t *payload, size_t payload_len,
                              char *out, size_t out_len) {
    static const char alphabet[] =
        "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";

    if (payload_len > 64) return -1;

    uint8_t buf[68];
    memcpy(buf, payload, payload_len);
    uint8_t h1[32], h2[32];
    sha256_cpu(payload, payload_len, h1);
    sha256_cpu(h1, sizeof(h1), h2);
    memcpy(buf + payload_len, h2, 4);
    size_t total = payload_len + 4;

    size_t zeros = 0;
    while (zeros < total && buf[zeros] == 0) zeros++;

    uint8_t digits[128];
    size_t ndigits = 0;
    for (size_t i = zeros; i < total; i++) {
        unsigned carry = buf[i];
        for (size_t j = 0; j < ndigits; j++) {
            carry += (unsigned)digits[j] * 256u;
            digits[j] = (uint8_t)(carry % 58u);
            carry /= 58u;
        }
        while (carry) {
            digits[ndigits++] = (uint8_t)(carry % 58u);
            carry /= 58u;
        }
    }

    size_t needed = zeros + ndigits + 1;
    if (out_len < needed) return -1;

    size_t pos = 0;
    for (size_t i = 0; i < zeros; i++) out[pos++] = '1';
    for (size_t i = ndigits; i > 0; i--) out[pos++] = alphabet[digits[i - 1]];
    out[pos] = '\0';
    return 0;
}

int base58check_p2pkh(const uint8_t pkh[20], char *out, size_t out_len) {
    uint8_t payload[21];
    payload[0] = 0x00;
    memcpy(payload + 1, pkh, 20);
    return base58check_encode(payload, sizeof(payload), out, out_len);
}

int base58check_wif(const uint8_t priv_be[32], char *out, size_t out_len) {
    uint8_t payload[34];
    payload[0] = 0x80;
    memcpy(payload + 1, priv_be, 32);
    payload[33] = 0x01; /* compressed pubkey */
    return base58check_encode(payload, sizeof(payload), out, out_len);
}

/* ------------------------------------------------------------------ */
/* Known-answer tests                                                 */
/* ------------------------------------------------------------------ */

static int hex_eq(const uint8_t *got, const char *want_hex, size_t len) {
    static const char hexdigits[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        char hi = hexdigits[got[i] >> 4];
        char lo = hexdigits[got[i] & 15];
        if (want_hex[i * 2] != hi || want_hex[i * 2 + 1] != lo) return 0;
    }
    return want_hex[len * 2] == '\0';
}

int hash_cpu_selftest(void) {
    int fails = 0;
    uint8_t digest[32];

    sha256_cpu((const uint8_t *)"", 0, digest);
    if (!hex_eq(digest, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", 32)) {
        fprintf(stderr, "hash selftest: SHA-256(empty) failed\n");
        fails++;
    }
    sha256_cpu((const uint8_t *)"abc", 3, digest);
    if (!hex_eq(digest, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 32)) {
        fprintf(stderr, "hash selftest: SHA-256(abc) failed\n");
        fails++;
    }

    uint8_t rmd[20];
    ripemd160_cpu((const uint8_t *)"", 0, rmd);
    if (!hex_eq(rmd, "9c1185a5c5e9fc54612808977ee8f548b2258d31", 20)) {
        fprintf(stderr, "hash selftest: RIPEMD-160(empty) failed\n");
        fails++;
    }
    ripemd160_cpu((const uint8_t *)"abc", 3, rmd);
    if (!hex_eq(rmd, "8eb208f7e05d987a9b044a8e98c6b087f15a0bfc", 20)) {
        fprintf(stderr, "hash selftest: RIPEMD-160(abc) failed\n");
        fails++;
    }

    static const uint8_t pkh1[20] = {
        0x75, 0x1e, 0x76, 0xe8, 0x19, 0x91, 0x96, 0xd4, 0x54, 0x94,
        0x1c, 0x45, 0xd1, 0xb3, 0xa3, 0x23, 0xf1, 0x43, 0x3b, 0xd6
    };
    char address[64];
    if (base58check_p2pkh(pkh1, address, sizeof(address)) != 0 ||
        strcmp(address, "1BgGZ9tcN4rm9KBzDn7KprQz87SZ26SAMH") != 0) {
        fprintf(stderr, "hash selftest: Base58Check address for key 1 failed (%s)\n", address);
        fails++;
    }

    static const uint8_t priv1[32] = {
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1
    };
    char wif[64];
    if (base58check_wif(priv1, wif, sizeof(wif)) != 0 ||
        strcmp(wif, "KwDiBf89QgGbjEhKnhXJuH7LrciVrZi3qYjgd9M7rFU73sVHnoWn") != 0) {
        fprintf(stderr, "hash selftest: WIF for key 1 failed (%s)\n", wif);
        fails++;
    }

    if (fails == 0) printf("hash_cpu: all known-answer tests passed\n");
    return fails == 0 ? 0 : -1;
}
