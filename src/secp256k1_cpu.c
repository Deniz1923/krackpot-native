#include "secp256k1_cpu.h"

#include <stdio.h>
#include <string.h>

#include "hash_cpu.h"

/* ------------------------------------------------------------------ */
/* 256-bit and field arithmetic (8 x 32-bit limbs, little endian)     */
/* ------------------------------------------------------------------ */

static const uint256_t P256_CPU = {
    .limbs = {
        0xfffffc2fu, 0xfffffffeu, 0xffffffffu, 0xffffffffu,
        0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu
    }
};

static const uint256_t GX_CPU = {
    .limbs = {
        0x16f81798u, 0x59f2815bu, 0x2dce28d9u, 0x029bfcdbu,
        0xce870b07u, 0x55a06295u, 0xf9dcbbacu, 0x79be667eu
    }
};

static const uint256_t GY_CPU = {
    .limbs = {
        0xfb10d4b8u, 0x9c47d08fu, 0xa6855419u, 0xfd17b448u,
        0x0e1108a8u, 0x5da4fbfcu, 0x26a3c465u, 0x483ada77u
    }
};

static inline int u256_is_zero_cpu(const uint256_t *a) {
    uint32_t v = 0;
    for (int i = 0; i < 8; i++) v |= a->limbs[i];
    return v == 0;
}

static inline int u256_eq_cpu(const uint256_t *a, const uint256_t *b) {
    uint32_t v = 0;
    for (int i = 0; i < 8; i++) v |= a->limbs[i] ^ b->limbs[i];
    return v == 0;
}

static inline int u256_geq_cpu(const uint256_t *a, const uint256_t *b) {
    for (int i = 7; i >= 0; i--) {
        if (a->limbs[i] != b->limbs[i]) return a->limbs[i] > b->limbs[i];
    }
    return 1;
}

static inline void u256_add_raw_cpu(const uint256_t *a, const uint256_t *b,
                                    uint256_t *r, uint32_t *carry) {
    uint64_t c = 0;
    for (int i = 0; i < 8; i++) {
        uint64_t s = (uint64_t)a->limbs[i] + b->limbs[i] + c;
        r->limbs[i] = (uint32_t)s;
        c = s >> 32;
    }
    *carry = (uint32_t)c;
}

static inline void u256_sub_raw_cpu(const uint256_t *a, const uint256_t *b,
                                    uint256_t *r, uint32_t *borrow) {
    uint64_t b_w = 0;
    for (int i = 0; i < 8; i++) {
        uint64_t s = (uint64_t)a->limbs[i] - b->limbs[i] - b_w;
        r->limbs[i] = (uint32_t)s;
        b_w = (s >> 63) & 1u;
    }
    *borrow = (uint32_t)b_w;
}

static inline void fp_add_cpu(const uint256_t *a, const uint256_t *b, uint256_t *r) {
    uint256_t s;
    uint32_t carry, borrow;
    u256_add_raw_cpu(a, b, &s, &carry);
    if (carry || u256_geq_cpu(&s, &P256_CPU)) {
        u256_sub_raw_cpu(&s, &P256_CPU, r, &borrow);
    } else {
        *r = s;
    }
}

static inline void fp_sub_cpu(const uint256_t *a, const uint256_t *b, uint256_t *r) {
    uint256_t s;
    uint32_t borrow, carry;
    u256_sub_raw_cpu(a, b, &s, &borrow);
    if (borrow) {
        u256_add_raw_cpu(&s, &P256_CPU, r, &carry);
    } else {
        *r = s;
    }
}

static inline void fp_neg_cpu(const uint256_t *a, uint256_t *r) {
    if (u256_is_zero_cpu(a)) {
        *r = *a;
        return;
    }
    uint32_t borrow;
    u256_sub_raw_cpu(&P256_CPU, a, r, &borrow);
}

static void u256_mul_cpu(const uint256_t *a, const uint256_t *b, uint32_t r[16]) {
    for (int i = 0; i < 16; i++) r[i] = 0;
    for (int i = 0; i < 8; i++) {
        uint64_t carry = 0;
        for (int j = 0; j < 8; j++) {
            uint64_t sum = (uint64_t)a->limbs[i] * b->limbs[j] +
                           r[i + j] + carry;
            r[i + j] = (uint32_t)sum;
            carry = sum >> 32;
        }
        r[i + 8] = (uint32_t)carry;
    }
}

/* Reduce a 512-bit value modulo p using 2^256 = 2^32 + 977. */
static void mod_p_cpu(const uint32_t a[16], uint256_t *out) {
    const uint32_t C = 977u;
    uint32_t r[8];
    uint32_t r8, r9;

    for (int i = 0; i < 8; i++) r[i] = a[i];

    /* Fold 1a: r += high * 977. */
    {
        uint64_t carry = 0;
        for (int i = 0; i < 8; i++) {
            uint64_t prod = (uint64_t)a[i + 8] * C;
            uint64_t s = (uint64_t)r[i] + (uint32_t)prod + carry;
            r[i] = (uint32_t)s;
            carry = (prod >> 32) + (s >> 32);
        }
        r8 = (uint32_t)carry;
    }

    /* Fold 1b: r += high << 32. */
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
    for (int i = 0; i < 8; i++) rr.limbs[i] = r[i];

    if (u256_geq_cpu(&rr, &P256_CPU)) {
        uint32_t borrow;
        u256_sub_raw_cpu(&rr, &P256_CPU, out, &borrow);
    } else {
        *out = rr;
    }
}

static void fp_mul_cpu(const uint256_t *a, const uint256_t *b, uint256_t *r) {
    uint32_t prod[16];
    u256_mul_cpu(a, b, prod);
    mod_p_cpu(prod, r);
}

static inline void fp_sqr_cpu(const uint256_t *a, uint256_t *r) {
    fp_mul_cpu(a, a, r);
}

static void fp_sqr_n_cpu(uint256_t *a, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) fp_sqr_cpu(a, a);
}

static void fp_inv_cpu(const uint256_t *a, uint256_t *r) {
    static const uint32_t N[15] = {1, 1, 3, 3, 2, 11, 22, 44, 88, 44, 3, 23, 5, 3, 2};
    static const uint32_t M[15] = {0, 0, 2, 2, 1, 3, 4, 5, 6, 5, 2, 4, 0, 1, 0};
    static const uint32_t ST[15] = {1, 2, 7, 7, 3, 4, 5, 6, 7, 7, 7, 7, 7, 7, 7};

    uint256_t v[7];
    v[0] = *a;
    uint256_t t = *a;

    for (int i = 0; i < 15; i++) {
        fp_sqr_n_cpu(&t, N[i]);
        fp_mul_cpu(&t, &v[M[i]], &t);
        if (ST[i] < 7) v[ST[i]] = t;
    }
    *r = t;
}

/* ------------------------------------------------------------------ */
/* Point arithmetic                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    uint256_t x, y, z;
} jacobian_cpu_t;

static inline jacobian_cpu_t point_infinity_cpu(void) {
    jacobian_cpu_t p;
    for (int i = 0; i < 8; i++) {
        p.x.limbs[i] = 0;
        p.y.limbs[i] = 0;
        p.z.limbs[i] = 0;
    }
    return p;
}

static inline int is_infinity_cpu(const jacobian_cpu_t *p) {
    return u256_is_zero_cpu(&p->z);
}

static void point_double_cpu(const jacobian_cpu_t *p, jacobian_cpu_t *r) {
    if (is_infinity_cpu(p)) {
        *r = *p;
        return;
    }

    uint256_t y2, xy2, s, m, x3, y4, y8, y3, z3;

    fp_sqr_cpu(&p->y, &y2);
    fp_mul_cpu(&p->x, &y2, &xy2);
    fp_add_cpu(&xy2, &xy2, &xy2); /* 2XY^2 */
    fp_add_cpu(&xy2, &xy2, &s);   /* 4XY^2 */

    uint256_t x2;
    fp_sqr_cpu(&p->x, &x2);
    fp_add_cpu(&x2, &x2, &m);     /* 2X^2 */
    fp_add_cpu(&m, &x2, &m);      /* 3X^2 */

    fp_sqr_cpu(&m, &x3);
    fp_add_cpu(&s, &s, &y4);
    fp_sub_cpu(&x3, &y4, &x3);    /* M^2 - 2S */

    fp_sqr_cpu(&y2, &y4);         /* Y^4 */
    fp_add_cpu(&y4, &y4, &y4);
    fp_add_cpu(&y4, &y4, &y4);
    fp_add_cpu(&y4, &y4, &y8);    /* 8Y^4 */

    fp_sub_cpu(&s, &x3, &y3);
    fp_mul_cpu(&m, &y3, &y3);
    fp_sub_cpu(&y3, &y8, &y3);

    fp_mul_cpu(&p->y, &p->z, &z3);
    fp_add_cpu(&z3, &z3, &z3);    /* 2YZ */

    r->x = x3;
    r->y = y3;
    r->z = z3;
}

static void point_add_mixed_cpu(const jacobian_cpu_t *p1,
                                const uint256_t *qx, const uint256_t *qy,
                                jacobian_cpu_t *r) {
    if (is_infinity_cpu(p1)) {
        r->x = *qx;
        r->y = *qy;
        r->z = (uint256_t){{1, 0, 0, 0, 0, 0, 0, 0}};
        return;
    }

    uint256_t z1_sq, z1_cu, u1, u2, s1, s2, h, rr;
    uint256_t h_sq, h_cu, u1_h_sq, x3, y3, z3;

    fp_sqr_cpu(&p1->z, &z1_sq);
    fp_mul_cpu(&z1_sq, &p1->z, &z1_cu);

    u1 = p1->x;
    fp_mul_cpu(qx, &z1_sq, &u2);
    s1 = p1->y;
    fp_mul_cpu(qy, &z1_cu, &s2);

    if (u256_eq_cpu(&u1, &u2)) {
        if (u256_eq_cpu(&s1, &s2)) {
            point_double_cpu(p1, r);
            return;
        }
        *r = point_infinity_cpu();
        return;
    }

    fp_sub_cpu(&u2, &u1, &h);
    fp_sub_cpu(&s2, &s1, &rr);

    fp_sqr_cpu(&h, &h_sq);
    fp_mul_cpu(&h_sq, &h, &h_cu);
    fp_mul_cpu(&u1, &h_sq, &u1_h_sq);

    fp_sqr_cpu(&rr, &x3);
    uint256_t two_u1_h_sq;
    fp_add_cpu(&u1_h_sq, &u1_h_sq, &two_u1_h_sq);
    fp_sub_cpu(&x3, &h_cu, &x3);
    fp_sub_cpu(&x3, &two_u1_h_sq, &x3);

    fp_sub_cpu(&u1_h_sq, &x3, &y3);
    fp_mul_cpu(&rr, &y3, &y3);
    uint256_t s1_h_cu;
    fp_mul_cpu(&s1, &h_cu, &s1_h_cu);
    fp_sub_cpu(&y3, &s1_h_cu, &y3);

    fp_mul_cpu(&h, &p1->z, &z3);

    r->x = x3;
    r->y = y3;
    r->z = z3;
}

static void scalar_mul_g_cpu(const uint256_t *k, jacobian_cpu_t *r) {
    *r = point_infinity_cpu();
    for (int bit = 255; bit >= 0; bit--) {
        point_double_cpu(r, r);
        if ((k->limbs[bit >> 5] >> (bit & 31)) & 1u) {
            point_add_mixed_cpu(r, &GX_CPU, &GY_CPU, r);
        }
    }
}

static int jacobian_to_affine_cpu(const jacobian_cpu_t *p,
                                  uint256_t *x, uint256_t *y) {
    if (is_infinity_cpu(p)) {
        uint256_t zero;
        for (int i = 0; i < 8; i++) zero.limbs[i] = 0;
        *x = zero;
        *y = zero;
        return -1;
    }

    uint256_t z_inv, z_inv_sq, z_inv_cu;
    fp_inv_cpu(&p->z, &z_inv);
    fp_sqr_cpu(&z_inv, &z_inv_sq);
    fp_mul_cpu(&z_inv_sq, &z_inv, &z_inv_cu);
    fp_mul_cpu(&p->x, &z_inv_sq, x);
    fp_mul_cpu(&p->y, &z_inv_cu, y);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

int scalar_mul_cpu(const uint256_t *k, uint256_t *out_x, uint256_t *out_y) {
    jacobian_cpu_t r;
    scalar_mul_g_cpu(k, &r);
    return jacobian_to_affine_cpu(&r, out_x, out_y);
}

int build_kg_table_cpu(uint256_t *table_x, uint256_t *table_y, int half) {
    jacobian_cpu_t cur = point_infinity_cpu();

    for (int k = 1; k <= half; k++) {
        point_add_mixed_cpu(&cur, &GX_CPU, &GY_CPU, &cur);
        if (jacobian_to_affine_cpu(&cur, &table_x[k - 1], &table_y[k - 1]) != 0) {
            return -1;
        }
    }

    /* cur = half*G; continue to (2*half + 1)*G. */
    for (int k = half + 1; k <= 2 * half + 1; k++) {
        point_add_mixed_cpu(&cur, &GX_CPU, &GY_CPU, &cur);
    }
    return jacobian_to_affine_cpu(&cur, &table_x[half], &table_y[half]);
}

int build_offset_table_cpu(uint256_t *table_x, uint256_t *table_y,
                           uint32_t stride, int bits) {
    uint256_t scalar;
    for (int i = 0; i < 8; i++) scalar.limbs[i] = 0;
    scalar.limbs[0] = stride;

    jacobian_cpu_t cur;
    scalar_mul_g_cpu(&scalar, &cur);

    for (int k = 0; k < bits; k++) {
        if (jacobian_to_affine_cpu(&cur, &table_x[k], &table_y[k]) != 0) {
            return -1;
        }
        point_double_cpu(&cur, &cur);
    }
    return 0;
}

int build_windowed_offset_table_cpu(uint256_t *table_x, uint256_t *table_y,
                                    uint32_t stride, int bits, int window_bits) {
    if (bits <= 0 || window_bits <= 0 || window_bits > 8) return -1;

    uint256_t scalar;
    for (int i = 0; i < 8; i++) scalar.limbs[i] = 0;
    scalar.limbs[0] = stride;

    jacobian_cpu_t base_w;
    scalar_mul_g_cpu(&scalar, &base_w);

    int idx = 0;
    for (int bit = 0; bit < bits; bit += window_bits) {
        int rem = bits - bit;
        int wbits = rem < window_bits ? rem : window_bits;
        int max_d = (1 << wbits) - 1;

        uint256_t bx, by;
        if (jacobian_to_affine_cpu(&base_w, &bx, &by) != 0) return -1;

        jacobian_cpu_t acc = base_w;
        table_x[idx] = bx;
        table_y[idx] = by;
        idx++;

        for (int d = 2; d <= max_d; d++) {
            point_add_mixed_cpu(&acc, &bx, &by, &acc);
            if (jacobian_to_affine_cpu(&acc, &table_x[idx], &table_y[idx]) != 0) {
                return -1;
            }
            idx++;
        }

        if (bit + window_bits < bits) {
            for (int j = 0; j < window_bits; j++) {
                point_double_cpu(&base_w, &base_w);
            }
        }
    }
    return 0;
}

int privkey_in_range(const uint256_t *priv, const uint256_t *range_start,
                     const uint256_t *range_end) {
    return u256_geq_cpu(priv, range_start) && u256_geq_cpu(range_end, priv);
}

void reconstruct_privkey(const uint256_t *chunk_start, uint32_t stride,
                         uint32_t thread_id, uint32_t key_offset,
                         uint256_t *out_priv) {
    uint64_t add = (uint64_t)thread_id * stride + key_offset;
    uint64_t carry = add;
    for (int i = 0; i < 8; i++) {
        uint64_t sum = (uint64_t)chunk_start->limbs[i] + (carry & 0xffffffffu);
        out_priv->limbs[i] = (uint32_t)sum;
        carry = (sum >> 32) + (carry >> 32);
    }
}

/* ------------------------------------------------------------------ */
/* Known-answer tests                                                 */
/* ------------------------------------------------------------------ */

static int test_point(const char *k_hex, const char *x_hex, const char *y_hex,
                      const char *pkh_hex, const char *address) {
    uint256_t k, want_x, want_y, got_x, got_y;
    if (parse_hex_to_u256(k_hex, &k) != 0 ||
        parse_hex_to_u256(x_hex, &want_x) != 0 ||
        parse_hex_to_u256(y_hex, &want_y) != 0) {
        fprintf(stderr, "secp selftest: bad test vector for k=%s\n", k_hex);
        return 1;
    }

    if (scalar_mul_cpu(&k, &got_x, &got_y) != 0 ||
        !u256_eq_cpu(&got_x, &want_x) || !u256_eq_cpu(&got_y, &want_y)) {
        char gx[65], gy[65];
        u256_to_hex(&got_x, gx, sizeof(gx));
        u256_to_hex(&got_y, gy, sizeof(gy));
        fprintf(stderr, "secp selftest: k=%s wrong point\n  got x=%s y=%s\n", k_hex, gx, gy);
        return 1;
    }

    uint8_t pkh[20];
    hash160_pubkey(&got_x, &got_y, pkh);

    uint8_t want_pkh[20];
    for (int i = 0; i < 20; i++) {
        unsigned v = 0;
        if (sscanf(pkh_hex + i * 2, "%2x", &v) != 1) return 1;
        want_pkh[i] = (uint8_t)v;
    }
    if (memcmp(pkh, want_pkh, 20) != 0) {
        fprintf(stderr, "secp selftest: k=%s wrong hash160\n", k_hex);
        return 1;
    }

    char got_address[64];
    if (base58check_p2pkh(pkh, got_address, sizeof(got_address)) != 0 ||
        strcmp(got_address, address) != 0) {
        fprintf(stderr, "secp selftest: k=%s address mismatch: %s\n", k_hex, got_address);
        return 1;
    }
    return 0;
}

int secp256k1_cpu_selftest(void) {
    int fails = 0;

    fails += test_point(
        "1",
        "79be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798",
        "483ada7726a3c4655da4fbfc0e1108a8fd17b448a68554199c47d08ffb10d4b8",
        "751e76e8199196d454941c45d1b3a323f1433bd6",
        "1BgGZ9tcN4rm9KBzDn7KprQz87SZ26SAMH");
    fails += test_point(
        "2",
        "c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5",
        "1ae168fea63dc339a3c58419466ceaeef7f632653266d0e1236431a950cfe52a",
        "06afd46bcdfd22ef94ac122aa11f241244a37ecc",
        "1cMh228HTCiwS8ZsaakH8A8wze1JR5ZsP");
    fails += test_point(
        "3",
        "f9308a019258c31049344f85f89d5229b531c845836f99b08601f113bce036f9",
        "388f7b0f632de8140fe337e62a37f3566500a99934c2231b6cb9fd7584b8e672",
        "7dd65592d0ab2fe0d0257d571abf032cd9db93dc",
        "1CUNEBjYrCn2y1SdiUMohaKUi4wpP326Lb");
    fails += test_point(
        "102",
        "545f13c023715040ea7d7701363c4285552b572eda6a27a20f458aaa1bbf1433",
        "3074ac60fad0d25eab7cb0603361373f095140c110369125670105671ecf4c22",
        "6d3643b5a335b9b9b958bf521d1002000ea60376",
        "1AxTfGoMu82QKkXxXHXCBjnFZ9YGvMNDpg");
    fails += test_point(
        "104",
        "f27cddeea945ef4047108936b531bb68957e1dc74ca938084632645c569f8346",
        "48401d84e98487a2c7a234cb4ed191a3ee73b364bc6f882105f020b5823776ed",
        "6af5d82c00e5204acf260f4bd88d086c2ec38d2c",
        "1AkZ8uRg3FzJzBRtcMarQRMgBeeSEF3Ccq");
    /* High limbs: the low edge and the high edge of the Puzzle 71 range. */
    fails += test_point(
        "400000000000000001",
        "f1dd29af384f3e8a8f732e12a4954d3bc4efb436205f386a4a434aa7cb58b29b",
        "f9561afea3918a594b08014367bd4ba5eddaee7c51562529e78b71a64775b209",
        "455b36ce7ea25bd69aa04785e7689bcd286aceb4",
        "17KituLDhcEfYf17g3vGzgmz1iMzJp7hqb");
    fails += test_point(
        "7fffffffffffffffff",
        "58730f5f270ca87c2f791e44c38991bc65df9658c40a8db10338b157631c45fc",
        "8d4c67a250ada16dd3bfb24e56457aaecff13dd11c7341fde9b4e82762e0bd97",
        "8ed13061aa5c37e2d5aabccc7ad46c073d86d4c6",
        "1E29Ywragy42YrSDwyxuiQbFpk7d4N9ECQ");

    /* Reconstruction: chunk 258, stride 514, thread 37, offset 200 -> 19476 (0x4c14). */
    uint256_t chunk, want, got;
    parse_hex_to_u256("102", &chunk);
    parse_hex_to_u256("4c14", &want);
    reconstruct_privkey(&chunk, 514, 37, 200, &got);
    if (!u256_eq_cpu(&got, &want)) {
        fprintf(stderr, "secp selftest: reconstruct_privkey failed\n");
        fails++;
    }

    /* Reconstruction across high limbs: 2^70+1 + 522303*514 + 513. */
    parse_hex_to_u256("400000000000000001", &chunk);
    parse_hex_to_u256("400000000010007080", &want);
    reconstruct_privkey(&chunk, 514, 522303, 513, &got);
    if (!u256_eq_cpu(&got, &want)) {
        fprintf(stderr, "secp selftest: high-limb reconstruct_privkey failed\n");
        fails++;
    }

    /* Range boundaries: 2^70 and 2^71-1. */
    uint256_t start, end, below, above, last;
    parse_hex_to_u256("400000000000000000", &start);
    parse_hex_to_u256("7fffffffffffffffff", &end);
    parse_hex_to_u256("3fffffffffffffffff", &below);
    parse_hex_to_u256("800000000000000000", &above);
    last = end;
    if (!privkey_in_range(&start, &start, &end) ||
        !privkey_in_range(&last, &start, &end) ||
        privkey_in_range(&below, &start, &end) ||
        privkey_in_range(&above, &start, &end)) {
        fprintf(stderr, "secp selftest: range check failed\n");
        fails++;
    }

    /* Windowed offset table verification across 22-bit thread indices. */
    {
        const uint32_t wstride = 1028u;
        uint256_t wx[78], wy[78];
        if (build_windowed_offset_table_cpu(wx, wy, wstride, 22, 4) != 0) {
            fprintf(stderr, "secp selftest: build_windowed_offset_table_cpu failed\n");
            fails++;
        } else {
            const uint32_t tids[] = {
                1u, 15u, 16u, 17u, 255u, 256u, 5000u, 0x15a3c7u, 0x200000u, 0x3fffffu
            };
            for (size_t ti = 0; ti < sizeof(tids) / sizeof(tids[0]); ti++) {
                uint32_t t = tids[ti];
                jacobian_cpu_t acc = point_infinity_cpu();
                for (int w = 0; w < 6; w++) {
                    uint32_t mask = (w == 5) ? 0x3u : 0xfu;
                    uint32_t d = (t >> (w * 4)) & mask;
                    if (d != 0u) {
                        uint32_t idx = (uint32_t)(w * 15) + (d - 1u);
                        point_add_mixed_cpu(&acc, &wx[idx], &wy[idx], &acc);
                    }
                }
                uint256_t got_x, got_y, want_x, want_y, k_sc;
                for (int j = 0; j < 8; j++) k_sc.limbs[j] = 0;
                uint64_t prod = (uint64_t)t * wstride;
                k_sc.limbs[0] = (uint32_t)(prod & 0xffffffffu);
                k_sc.limbs[1] = (uint32_t)(prod >> 32);
                if (jacobian_to_affine_cpu(&acc, &got_x, &got_y) != 0 ||
                    scalar_mul_cpu(&k_sc, &want_x, &want_y) != 0 ||
                    !u256_eq_cpu(&got_x, &want_x) || !u256_eq_cpu(&got_y, &want_y)) {
                    fprintf(stderr, "secp selftest: windowed offset mismatch at t=0x%x\n", t);
                    fails++;
                    break;
                }
            }
        }
    }

    if (fails == 0) printf("secp256k1_cpu: all known-answer tests passed\n");
    return fails == 0 ? 0 : -1;
}
