#include "search_kernel.h"

#include <cuda_runtime.h>

#include "uint256.h"
#include "secp256k1.h"

#if !KRACKPOT_SPLIT_KERNELS
#include "sha256.h"
#include "ripemd160.h"

#if KRACKPOT_TABLE_PLACEMENT == 2
static __constant__ uint256_t c_kg_x[KG_ENTRIES];
static __constant__ uint256_t c_kg_y[KG_ENTRIES];
static __constant__ uint256_t c_offset_x[OFFSET_TABLE_ENTRIES];
static __constant__ uint256_t c_offset_y[OFFSET_TABLE_ENTRIES];
static __constant__ uint32_t  c_target_pkh[5];
#endif

#if KRACKPOT_TABLE_PLACEMENT == 1
static __device__ __forceinline__ uint256_t load_u256_ldg(const uint256_t * __restrict__ p) {
    const uint4 *v = (const uint4 *)p;
    uint4 lo = __ldg(v);
    uint4 hi = __ldg(v + 1);
    uint256_t out;
    out.limbs[0] = lo.x; out.limbs[1] = lo.y; out.limbs[2] = lo.z; out.limbs[3] = lo.w;
    out.limbs[4] = hi.x; out.limbs[5] = hi.y; out.limbs[6] = hi.z; out.limbs[7] = hi.w;
    return out;
}
#endif

static __device__ __forceinline__ uint32_t bswap32_dev(uint32_t x) {
    return ((x >> 24) & 0x000000ffu) |
           ((x >> 8)  & 0x0000ff00u) |
           ((x << 8)  & 0x00ff0000u) |
           ((x << 24) & 0xff000000u);
}

/* The 33-byte compressed pubkey as nine big-endian words (prefix first). */
static __device__ __forceinline__ void pubkey_to_sha_input(const uint256_t *x,
                                                           uint32_t prefix,
                                                           uint32_t w[9]) {
#if defined(__CUDA_ARCH__) && KRACKPOT_PACK_PRMT
    w[0] = __byte_perm(x->limbs[7], prefix, 0x4321u);
    #pragma unroll
    for (int i = 1; i < 8; i++) {
        w[i] = __byte_perm(x->limbs[7 - i], x->limbs[8 - i], 0x4321u);
    }
    w[8] = x->limbs[0] << 24;
#else
    w[0] = (prefix << 24) | ((x->limbs[7] >> 8) & 0x00ffffffu);
    #pragma unroll
    for (int i = 1; i < 8; i++) {
        uint32_t hi = (x->limbs[8 - i] & 0xffu) << 24;
        uint32_t lo24 = (x->limbs[7 - i] >> 8) & 0x00ffffffu;
        w[i] = hi | lo24;
    }
    w[8] = (x->limbs[0] & 0xffu) << 24;
#endif
}

#if KRACKPOT_HASH_REG_ABI
#if KRACKPOT_TABLE_PLACEMENT == 2
static __device__ __noinline__ uint32_t hash_match_reg(
    uint32_t x0, uint32_t x1, uint32_t x2, uint32_t x3,
    uint32_t x4, uint32_t x5, uint32_t x6, uint32_t x7,
    uint32_t y_lsb) {
    uint256_t x;
    x.limbs[0] = x0; x.limbs[1] = x1; x.limbs[2] = x2; x.limbs[3] = x3;
    x.limbs[4] = x4; x.limbs[5] = x5; x.limbs[6] = x6; x.limbs[7] = x7;
    uint32_t prefix = (y_lsb & 1u) ? 0x03u : 0x02u;
    uint32_t w[9];
    uint32_t sha[8];
    uint32_t rm_in[8];
    uint32_t pkh[5];

    pubkey_to_sha_input(&x, prefix, w);
    sha256_pubkey33(w, sha);

    #pragma unroll
    for (int i = 0; i < 8; i++) rm_in[i] = bswap32_dev(sha[i]);
    ripemd160_sha32(rm_in, pkh);

    uint32_t diff = 0;
    #pragma unroll
    for (int i = 0; i < 5; i++) diff |= pkh[i] ^ c_target_pkh[i];
    return diff;
}
#else
static __device__ __noinline__ uint32_t hash_match_reg(
    uint32_t x0, uint32_t x1, uint32_t x2, uint32_t x3,
    uint32_t x4, uint32_t x5, uint32_t x6, uint32_t x7,
    uint32_t y_lsb,
    uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, uint32_t t4) {
    uint256_t x;
    x.limbs[0] = x0; x.limbs[1] = x1; x.limbs[2] = x2; x.limbs[3] = x3;
    x.limbs[4] = x4; x.limbs[5] = x5; x.limbs[6] = x6; x.limbs[7] = x7;
    uint32_t prefix = (y_lsb & 1u) ? 0x03u : 0x02u;
    uint32_t w[9];
    uint32_t sha[8];
    uint32_t rm_in[8];
    uint32_t pkh[5];

    pubkey_to_sha_input(&x, prefix, w);
    sha256_pubkey33(w, sha);

    #pragma unroll
    for (int i = 0; i < 8; i++) rm_in[i] = bswap32_dev(sha[i]);
    ripemd160_sha32(rm_in, pkh);

    return (pkh[0] ^ t0) | (pkh[1] ^ t1) | (pkh[2] ^ t2) | (pkh[3] ^ t3) | (pkh[4] ^ t4);
}
#endif
#elif KRACKPOT_RIPEMD_EARLY
/* Early-exit HASH160 match against target_pkh (returns 1 on exact 160-bit hit). */
#if KRACKPOT_HASH_NOINLINE
static __device__ __noinline__ int hash_match_affine(const uint256_t *x,
#else
static __device__ __forceinline__ int hash_match_affine(const uint256_t *x,
#endif
                                                        const uint256_t *y,
                                                        const uint32_t *target_pkh) {
    uint32_t prefix = (y->limbs[0] & 1u) ? 0x03u : 0x02u;
    uint32_t w[9];
    uint32_t sha[8];
    uint32_t rm_in[8];

    pubkey_to_sha_input(x, prefix, w);
    sha256_pubkey33(w, sha);

    #pragma unroll
    for (int i = 0; i < 8; i++) rm_in[i] = bswap32_dev(sha[i]);
    return ripemd160_sha32_match(rm_in, target_pkh);
}
#else
/* HASH160 of the compressed encoding of an affine point. */
#if KRACKPOT_HASH_NOINLINE
static __device__ __noinline__ void hash_affine(const uint256_t *x,
#else
static __device__ __forceinline__ void hash_affine(const uint256_t *x,
#endif
                                                   const uint256_t *y,
                                                   uint32_t pkh[5]) {
    uint32_t prefix = (y->limbs[0] & 1u) ? 0x03u : 0x02u;
    uint32_t w[9];
    uint32_t sha[8];
    uint32_t rm_in[8];

    pubkey_to_sha_input(x, prefix, w);
    sha256_pubkey33(w, sha);

    #pragma unroll
    for (int i = 0; i < 8; i++) rm_in[i] = bswap32_dev(sha[i]);
    ripemd160_sha32(rm_in, pkh);
}
#endif

static __device__ __forceinline__ void check_point(uint32_t thread_id,
                                                   uint32_t key_offset,
                                                   const uint256_t *x,
                                                   const uint256_t *y,
                                                   const uint32_t *target_pkh,
                                                   uint32_t *found_count,
                                                   uint32_t *results) {
#if KRACKPOT_HASH_REG_ABI
    #if KRACKPOT_TABLE_PLACEMENT == 2
    (void)target_pkh;
    uint32_t diff = hash_match_reg(
        x->limbs[0], x->limbs[1], x->limbs[2], x->limbs[3],
        x->limbs[4], x->limbs[5], x->limbs[6], x->limbs[7],
        y->limbs[0]);
    #else
    uint32_t diff = hash_match_reg(
        x->limbs[0], x->limbs[1], x->limbs[2], x->limbs[3],
        x->limbs[4], x->limbs[5], x->limbs[6], x->limbs[7],
        y->limbs[0],
        target_pkh[0], target_pkh[1], target_pkh[2], target_pkh[3], target_pkh[4]);
    #endif
    if (diff == 0u) {
        uint32_t idx = atomicAdd(found_count, 1u);
        if (idx < MAX_HITS) {
            results[idx * 2] = thread_id;
            results[idx * 2 + 1] = key_offset;
        }
    }
#elif KRACKPOT_RIPEMD_EARLY
    if (hash_match_affine(x, y, target_pkh)) {
        uint32_t idx = atomicAdd(found_count, 1u);
        if (idx < MAX_HITS) {
            results[idx * 2] = thread_id;
            results[idx * 2 + 1] = key_offset;
        }
    }
#else
    uint32_t pkh[5];
    hash_affine(x, y, pkh);

    uint32_t diff = 0;
    #if KRACKPOT_TABLE_PLACEMENT == 2
    (void)target_pkh;
    #pragma unroll
    for (int i = 0; i < 5; i++) diff |= pkh[i] ^ c_target_pkh[i];
    #else
    #pragma unroll
    for (int i = 0; i < 5; i++) diff |= pkh[i] ^ target_pkh[i];
    #endif

    if (diff == 0) {
        uint32_t idx = atomicAdd(found_count, 1u);
        if (idx < MAX_HITS) {
            results[idx * 2] = thread_id;
            results[idx * 2 + 1] = key_offset;
        }
    }
#endif
}

#if KRACKPOT_TABLE_PLACEMENT == 2 || KRACKPOT_TABLE_PLACEMENT == 1
#define KP_RESTRICT __restrict__
#else
#define KP_RESTRICT
#endif

static __global__ void search_kernel(const uint256_t * KP_RESTRICT base_x,
                                     const uint256_t * KP_RESTRICT base_y,
                                     const uint32_t * KP_RESTRICT target_pkh,
                                     uint32_t keys_per_thread,
                                     uint32_t valid_keys,
                                     const uint256_t * KP_RESTRICT offset_table_x,
                                     const uint256_t * KP_RESTRICT offset_table_y,
                                     const uint256_t * KP_RESTRICT kg_table_x,
                                     const uint256_t * KP_RESTRICT kg_table_y,
                                     uint32_t * KP_RESTRICT found_count,
                                     uint32_t * KP_RESTRICT results) {
    uint32_t t = blockIdx.x * blockDim.x + threadIdx.x;
    uint32_t S = search_thread_keys(valid_keys,keys_per_thread,t);
    if (S == 0) return;

#if KRACKPOT_TABLE_PLACEMENT == 1
    uint32_t tpkh_reg[5];
    #pragma unroll
    for (int i = 0; i < 5; i++) tpkh_reg[i] = __ldg(&target_pkh[i]);
    const uint32_t *tpkh_ptr = tpkh_reg;
#elif KRACKPOT_TABLE_PLACEMENT == 2
    (void)target_pkh;
    (void)offset_table_x;
    (void)offset_table_y;
    (void)kg_table_x;
    (void)kg_table_y;
    const uint32_t *tpkh_ptr = NULL;
#else
    const uint32_t *tpkh_ptr = target_pkh;
#endif

#if KRACKPOT_WINDOWED_INIT
    /* start = base + (t*S)*G via 4-bit windowed offset table. */
    jacobian_point_t R;
    R.x = *base_x;
    R.y = *base_y;
    R.z.limbs[0] = 1u;
    #pragma unroll
    for (int i = 1; i < 8; i++) R.z.limbs[i] = 0u;

    #pragma unroll 1
    for (int w = 0; w < OFFSET_WINDOWS; w++) {
        uint32_t mask = (w == OFFSET_WINDOWS - 1 && OFFSET_WINDOW_REM_BITS)
                            ? ((1u << OFFSET_WINDOW_REM_BITS) - 1u)
                            : ((1u << OFFSET_WINDOW_BITS) - 1u);
        uint32_t d = (t >> (w * OFFSET_WINDOW_BITS)) & mask;
        if (d != 0u) {
            uint32_t idx = (uint32_t)(w * ((1 << OFFSET_WINDOW_BITS) - 1)) + (d - 1u);
            #if KRACKPOT_TABLE_PLACEMENT == 2
            point_add_mixed(&R, &c_offset_x[idx], &c_offset_y[idx], &R);
            #elif KRACKPOT_TABLE_PLACEMENT == 1
            uint256_t ox = load_u256_ldg(&offset_table_x[idx]);
            uint256_t oy = load_u256_ldg(&offset_table_y[idx]);
            point_add_mixed(&R, &ox, &oy, &R);
            #else
            point_add_mixed(&R, &offset_table_x[idx], &offset_table_y[idx], &R);
            #endif
        }
    }
#else
    /* start = base + (t*S)*G by walking the bits of t. */
    jacobian_point_t R = point_infinity();
    #pragma unroll
    for (int b = 0; b < OFFSET_TABLE_BITS; b++) {
        if ((t >> b) & 1u) {
            #if KRACKPOT_TABLE_PLACEMENT == 2
            point_add_mixed(&R, &c_offset_x[b], &c_offset_y[b], &R);
            #else
            point_add_mixed(&R, &offset_table_x[b], &offset_table_y[b], &R);
            #endif
        }
    }
    point_add_mixed(&R, base_x, base_y, &R);
#endif

    /* First centre: start + BATCH_HALF*G. */
#if KRACKPOT_TABLE_PLACEMENT == 2
    point_add_mixed(&R, &c_kg_x[BATCH_HALF - 1],
                    &c_kg_y[BATCH_HALF - 1], &R);
#elif KRACKPOT_TABLE_PLACEMENT == 1
    {
        uint256_t cx = load_u256_ldg(&kg_table_x[BATCH_HALF - 1]);
        uint256_t cy = load_u256_ldg(&kg_table_y[BATCH_HALF - 1]);
        point_add_mixed(&R, &cx, &cy, &R);
    }
#else
    point_add_mixed(&R, &kg_table_x[BATCH_HALF - 1],
                    &kg_table_y[BATCH_HALF - 1], &R);
#endif

    uint256_t z_inv, z_inv_sq, z_inv_cu, px, py;
    fp_inv(&R.z, &z_inv);
    fp_sqr(&z_inv, &z_inv_sq);
    fp_mul(&z_inv_sq, &z_inv, &z_inv_cu);
    fp_mul(&R.x, &z_inv_sq, &px);
    fp_mul(&R.y, &z_inv_cu, &py);

    /* Running products of dx_i on the way forward, inverses on the way back. */
    uint256_t A[KG_ENTRIES];
    uint32_t c = BATCH_HALF;

#if KRACKPOT_LAZY_MOD
#define KP_FP_MUL_LAZY fp_mul_lazy
#else
#define KP_FP_MUL_LAZY fp_mul
#endif

    for (; c - BATCH_HALF < S; c += BATCH_KEYS) {
        uint256_t dx;
#if KRACKPOT_TABLE_PLACEMENT == 2
        fp_sub(&c_kg_x[0], &px, &A[0]);
        for (int i = 1; i < KG_ENTRIES; i++) {
            fp_sub(&c_kg_x[i], &px, &dx);
            KP_FP_MUL_LAZY(&A[i - 1], &dx, &A[i]);
        }
#elif KRACKPOT_TABLE_PLACEMENT == 1
        {
            uint256_t k0 = load_u256_ldg(&kg_table_x[0]);
            fp_sub(&k0, &px, &A[0]);
        }
        for (int i = 1; i < KG_ENTRIES; i++) {
            uint256_t ki = load_u256_ldg(&kg_table_x[i]);
            fp_sub(&ki, &px, &dx);
            KP_FP_MUL_LAZY(&A[i - 1], &dx, &A[i]);
        }
#else
        fp_sub(&kg_table_x[0], &px, &A[0]);
        for (int i = 1; i < KG_ENTRIES; i++) {
            fp_sub(&kg_table_x[i], &px, &dx);
            KP_FP_MUL_LAZY(&A[i - 1], &dx, &A[i]);
        }
#endif

        uint256_t u;
        fp_inv(&A[KG_ENTRIES - 1], &u);
        for (int i = KG_ENTRIES - 1; i > 0; i--) {
            uint256_t inv_i;
            KP_FP_MUL_LAZY(&u, &A[i - 1], &inv_i);
#if KRACKPOT_TABLE_PLACEMENT == 2
            fp_sub(&c_kg_x[i], &px, &dx);
#elif KRACKPOT_TABLE_PLACEMENT == 1
            uint256_t ki = load_u256_ldg(&kg_table_x[i]);
            fp_sub(&ki, &px, &dx);
#else
            fp_sub(&kg_table_x[i], &px, &dx);
#endif
            KP_FP_MUL_LAZY(&u, &dx, &u);
            A[i] = inv_i;
        }
        A[0] = u;

#if KRACKPOT_FULL_BATCH_FAST
        if (c + BATCH_HALF < S) {
            check_point(t, c, &px, &py, tpkh_ptr, found_count, results);
            for (int i = 0; i < BATCH_HALF; i++) {
                const uint256_t *inv = &A[i];
                #if KRACKPOT_TABLE_PLACEMENT == 2
                const uint256_t *gx = &c_kg_x[i];
                const uint256_t *gy = &c_kg_y[i];
                #elif KRACKPOT_TABLE_PLACEMENT == 1
                uint256_t gx_v = load_u256_ldg(&kg_table_x[i]);
                uint256_t gy_v = load_u256_ldg(&kg_table_y[i]);
                const uint256_t *gx = &gx_v;
                const uint256_t *gy = &gy_v;
                #else
                const uint256_t *gx = &kg_table_x[i];
                const uint256_t *gy = &kg_table_y[i];
                #endif

                for (int s = 0; s < 2; s++) {
                    uint256_t num, lam, x3, y3;
                    uint32_t offset;
                    if (s == 0) {
                        fp_sub(gy, &py, &num);
                        offset = c + 1u + (uint32_t)i;
                    } else {
                        uint256_t neg_gy;
                        fp_neg(gy, &neg_gy);
                        fp_sub(&neg_gy, &py, &num);
                        offset = c - 1u - (uint32_t)i;
                    }
                    KP_FP_MUL_LAZY(&num, inv, &lam);
                    affine_add_with_lambda(&px, &py, gx, &lam, &x3, &y3);
                    check_point(t, offset, &x3, &y3, tpkh_ptr,
                                found_count, results);
                }
            }
        } else {
            if (c < S) check_point(t, c, &px, &py, tpkh_ptr, found_count, results);
            for (int i = 0; i < BATCH_HALF; i++) {
                const uint256_t *inv = &A[i];
                #if KRACKPOT_TABLE_PLACEMENT == 2
                const uint256_t *gx = &c_kg_x[i];
                const uint256_t *gy = &c_kg_y[i];
                #elif KRACKPOT_TABLE_PLACEMENT == 1
                uint256_t gx_v = load_u256_ldg(&kg_table_x[i]);
                uint256_t gy_v = load_u256_ldg(&kg_table_y[i]);
                const uint256_t *gx = &gx_v;
                const uint256_t *gy = &gy_v;
                #else
                const uint256_t *gx = &kg_table_x[i];
                const uint256_t *gy = &kg_table_y[i];
                #endif

                for (int s = 0; s < 2; s++) {
                    uint256_t num;
                    uint32_t offset;
                    if (s == 0) {
                        fp_sub(gy, &py, &num);
                        offset = c + 1u + (uint32_t)i;
                    } else {
                        uint256_t neg_gy;
                        fp_neg(gy, &neg_gy);
                        fp_sub(&neg_gy, &py, &num);
                        offset = c - 1u - (uint32_t)i;
                    }

                    if (offset < S) {
                        uint256_t lam, x3, y3;
                        fp_mul(&num, inv, &lam);
                        affine_add_with_lambda(&px, &py, gx, &lam, &x3, &y3);
                        check_point(t, offset, &x3, &y3, tpkh_ptr,
                                    found_count, results);
                    }
                }
            }
        }
#else
        if (c < S) check_point(t, c, &px, &py, tpkh_ptr, found_count, results);

        #if KRACKPOT_POINT_SHARED
        uint256_t neg_py;
        fp_neg(&py, &neg_py);
        #endif
        for (int i = 0; i < BATCH_HALF; i++) {
            const uint256_t *inv = &A[i];
            #if KRACKPOT_TABLE_PLACEMENT == 2
            const uint256_t *gx = &c_kg_x[i];
            const uint256_t *gy = &c_kg_y[i];
            #elif KRACKPOT_TABLE_PLACEMENT == 1
            uint256_t gx_v = load_u256_ldg(&kg_table_x[i]);
            uint256_t gy_v = load_u256_ldg(&kg_table_y[i]);
            const uint256_t *gx = &gx_v;
            const uint256_t *gy = &gy_v;
            #else
            const uint256_t *gx = &kg_table_x[i];
            const uint256_t *gy = &kg_table_y[i];
            #endif
            uint256_t sum_x;
            fp_add(&px, gx, &sum_x);

            for (int s = 0; s < 2; s++) {
                uint256_t num;
                uint32_t offset;
                if (s == 0) {
                    fp_sub(gy, &py, &num);
                    offset = c + 1u + (uint32_t)i;
                } else {
                    #if KRACKPOT_POINT_SHARED
                    fp_sub(&neg_py, gy, &num);
                    #else
                    uint256_t neg_gy;
                    fp_neg(gy, &neg_gy);
                    fp_sub(&neg_gy, &py, &num);
                    #endif
                    offset = c - 1u - (uint32_t)i;
                }

                if (offset < S) {
                    uint256_t lam, x3, y3;
                    KP_FP_MUL_LAZY(&num, inv, &lam);
                    #if KRACKPOT_POINT_SHARED
                    affine_add_with_sum(&px, &py, &sum_x, &lam, &x3, &y3);
                    #else
                    affine_add_with_lambda(&px, &py, gx, &lam, &x3, &y3);
                    #endif
                    check_point(t, offset, &x3, &y3, tpkh_ptr,
                                found_count, results);
                }
            }
        }
#endif

#if KRACKPOT_FULL_BATCH_FAST
        if (c + BATCH_KEYS - BATCH_HALF < S) {
#endif
        /* Advance the centre by BATCH_KEYS*G using the step entry's inverse. */
#if KRACKPOT_TABLE_PLACEMENT == 2
        const uint256_t *gs_x = &c_kg_x[KG_ENTRIES - 1];
        const uint256_t *gs_y = &c_kg_y[KG_ENTRIES - 1];
#elif KRACKPOT_TABLE_PLACEMENT == 1
        uint256_t gsx_v = load_u256_ldg(&kg_table_x[KG_ENTRIES - 1]);
        uint256_t gsy_v = load_u256_ldg(&kg_table_y[KG_ENTRIES - 1]);
        const uint256_t *gs_x = &gsx_v;
        const uint256_t *gs_y = &gsy_v;
#else
        const uint256_t *gs_x = &kg_table_x[KG_ENTRIES - 1];
        const uint256_t *gs_y = &kg_table_y[KG_ENTRIES - 1];
#endif
        uint256_t ls, xs, ys, sum_x;
        fp_sub(gs_y, &py, &ls);
        KP_FP_MUL_LAZY(&ls, &A[KG_ENTRIES - 1], &ls);
        fp_add(&px, gs_x, &sum_x);
        fp_sqr(&ls, &xs);
        fp_sub(&xs, &sum_x, &xs);
        fp_sub(&px, &xs, &ys);
        fp_mul(&ls, &ys, &ys);
        fp_sub(&ys, &py, &ys);
        px = xs;
        py = ys;
#if KRACKPOT_FULL_BATCH_FAST
        }
#endif
    }
}

extern "C" int launch_search_kernel(const uint256_t *d_base_x,
                                    const uint256_t *d_base_y,
                                    const uint32_t *d_target_pkh,
                                    uint32_t keys_per_thread,
                                    const uint256_t *d_offset_table_x,
                                    const uint256_t *d_offset_table_y,
                                    const uint256_t *d_kg_table_x,
                                    const uint256_t *d_kg_table_y,
                                    uint32_t *d_found_count,
                                    uint32_t *d_results,
                                    uint32_t workgroups,
                                    uint32_t valid_keys) {
#if KRACKPOT_TABLE_PLACEMENT == 2
    cudaError_t cerr;
    cerr = cudaMemcpyToSymbolAsync(c_kg_x, d_kg_table_x,
                                   KG_ENTRIES * sizeof(uint256_t), 0,
                                   cudaMemcpyDeviceToDevice, 0);
    if (cerr != cudaSuccess) return (int)cerr;
    cerr = cudaMemcpyToSymbolAsync(c_kg_y, d_kg_table_y,
                                   KG_ENTRIES * sizeof(uint256_t), 0,
                                   cudaMemcpyDeviceToDevice, 0);
    if (cerr != cudaSuccess) return (int)cerr;
    cerr = cudaMemcpyToSymbolAsync(c_offset_x, d_offset_table_x,
                                   OFFSET_TABLE_ENTRIES * sizeof(uint256_t), 0,
                                   cudaMemcpyDeviceToDevice, 0);
    if (cerr != cudaSuccess) return (int)cerr;
    cerr = cudaMemcpyToSymbolAsync(c_offset_y, d_offset_table_y,
                                   OFFSET_TABLE_ENTRIES * sizeof(uint256_t), 0,
                                   cudaMemcpyDeviceToDevice, 0);
    if (cerr != cudaSuccess) return (int)cerr;
    cerr = cudaMemcpyToSymbolAsync(c_target_pkh, d_target_pkh,
                                   5 * sizeof(uint32_t), 0,
                                   cudaMemcpyDeviceToDevice, 0);
    if (cerr != cudaSuccess) return (int)cerr;
#endif
    search_kernel<<<workgroups, WORKGROUP_SIZE>>>(
        d_base_x, d_base_y, d_target_pkh, keys_per_thread, valid_keys,
        d_offset_table_x, d_offset_table_y,
        d_kg_table_x, d_kg_table_y,
        d_found_count, d_results);
    return (int)cudaGetLastError();
}

#else /* KRACKPOT_SPLIT_KERNELS */

static __device__ __forceinline__ void store_x(uint4 * __restrict__ x_lo,
                                               uint4 * __restrict__ x_hi,
                                               size_t slot,
                                               const uint256_t *x) {
    uint4 lo = make_uint4(x->limbs[0], x->limbs[1], x->limbs[2], x->limbs[3]);
    uint4 hi = make_uint4(x->limbs[4], x->limbs[5], x->limbs[6], x->limbs[7]);
    __stcs(&x_lo[slot], lo);
    __stcs(&x_hi[slot], hi);
}

static __global__ void curve_kernel(const uint256_t * __restrict__ base_x,
                                    const uint256_t * __restrict__ base_y,
                                    uint32_t keys_per_thread,
                                    uint32_t valid_keys,
                                    uint32_t tile_thread_start,
                                    uint32_t tile_threads,
                                    const uint256_t * __restrict__ offset_table_x,
                                    const uint256_t * __restrict__ offset_table_y,
                                    const uint256_t * __restrict__ kg_table_x,
                                    const uint256_t * __restrict__ kg_table_y,
                                    uint4 * __restrict__ buf_x_lo,
                                    uint4 * __restrict__ buf_x_hi,
                                    uint32_t * __restrict__ buf_parity) {
    uint32_t local_t = blockIdx.x * blockDim.x + threadIdx.x;
    uint32_t t = tile_thread_start + local_t;
    uint32_t S = search_thread_keys(valid_keys, keys_per_thread, t);

    /* S is monotonically non-increasing in t, so lane 0 holds the warp max.
     * Keeping a partially active final warp converged lets every __ballot_sync
     * use the full warp mask safely on SM 7.0+ independent thread scheduling. */
    uint32_t max_S = __shfl_sync(0xffffffffu, S, 0);
    if (max_S == 0u) return;

    uint32_t lane = threadIdx.x & 31u;

#if KRACKPOT_WINDOWED_INIT
    /* start = base + (t*keys_per_thread)*G via 4-bit windowed offset table. */
    jacobian_point_t R;
    R.x = *base_x;
    R.y = *base_y;
    R.z.limbs[0] = 1u;
    #pragma unroll
    for (int i = 1; i < 8; i++) R.z.limbs[i] = 0u;
    #pragma unroll 1
    for (int w = 0; w < OFFSET_WINDOWS; w++) {
        uint32_t mask = (w == OFFSET_WINDOWS - 1 && OFFSET_WINDOW_REM_BITS)
                            ? ((1u << OFFSET_WINDOW_REM_BITS) - 1u)
                            : ((1u << OFFSET_WINDOW_BITS) - 1u);
        uint32_t d = (t >> (w * OFFSET_WINDOW_BITS)) & mask;
        if (d != 0u) {
            uint32_t idx = (uint32_t)(w * ((1 << OFFSET_WINDOW_BITS) - 1)) + (d - 1u);
            point_add_mixed(&R, &offset_table_x[idx], &offset_table_y[idx], &R);
        }
    }
#else
    /* start = base + (t*keys_per_thread)*G by walking the bits of t. */
    jacobian_point_t R = point_infinity();
    #pragma unroll
    for (int b = 0; b < OFFSET_TABLE_BITS; b++) {
        if ((t >> b) & 1u) {
            point_add_mixed(&R, &offset_table_x[b], &offset_table_y[b], &R);
        }
    }
    point_add_mixed(&R, base_x, base_y, &R);
#endif

    /* First centre: start + BATCH_HALF*G. */
    point_add_mixed(&R, &kg_table_x[BATCH_HALF - 1],
                    &kg_table_y[BATCH_HALF - 1], &R);

    uint256_t z_inv, z_inv_sq, z_inv_cu, px, py;
    fp_inv(&R.z, &z_inv);
    fp_sqr(&z_inv, &z_inv_sq);
    fp_mul(&z_inv_sq, &z_inv, &z_inv_cu);
    fp_mul(&R.x, &z_inv_sq, &px);
    fp_mul(&R.y, &z_inv_cu, &py);

    /* Running products of dx_i on the way forward, inverses on the way back. */
    uint256_t A[KG_ENTRIES];
    uint32_t c = BATCH_HALF;

    for (; c - BATCH_HALF < max_S; c += BATCH_KEYS) {
        uint256_t dx;
        fp_sub(&kg_table_x[0], &px, &A[0]);
        for (int i = 1; i < KG_ENTRIES; i++) {
            fp_sub(&kg_table_x[i], &px, &dx);
            fp_mul(&A[i - 1], &dx, &A[i]);
        }

        uint256_t u;
        fp_inv(&A[KG_ENTRIES - 1], &u);
        for (int i = KG_ENTRIES - 1; i > 0; i--) {
            uint256_t inv_i;
            fp_mul(&u, &A[i - 1], &inv_i);
            fp_sub(&kg_table_x[i], &px, &dx);
            fp_mul(&u, &dx, &u);
            A[i] = inv_i;
        }
        A[0] = u;

        if (c < max_S) {
            size_t slot = split_buffer_slot(c, tile_threads, local_t);
            uint32_t pbit = 0u;
            if (c < S) {
                store_x(buf_x_lo, buf_x_hi, slot, &px);
                pbit = py.limbs[0] & 1u;
            }
            uint32_t bits = __ballot_sync(0xffffffffu, pbit);
            if (lane == 0u) buf_parity[slot >> 5] = bits;
        }

        #if KRACKPOT_POINT_SHARED
        uint256_t neg_py;
        fp_neg(&py, &neg_py);
        #endif
        for (int i = 0; i < BATCH_HALF; i++) {
            const uint256_t *inv = &A[i];
            const uint256_t *gx = &kg_table_x[i];
            const uint256_t *gy = &kg_table_y[i];
            #if KRACKPOT_POINT_SHARED
            uint256_t sum_x;
            fp_add(&px, gx, &sum_x);
            #endif

            for (int s = 0; s < 2; s++) {
                uint32_t offset = (s == 0) ? (c + 1u + (uint32_t)i) : (c - 1u - (uint32_t)i);
                if (offset < max_S) {
                    size_t slot = split_buffer_slot(offset, tile_threads, local_t);
                    uint32_t pbit = 0u;
                    if (offset < S) {
                        uint256_t num;
                        if (s == 0) {
                            fp_sub(gy, &py, &num);
                        } else {
                            #if KRACKPOT_POINT_SHARED
                            fp_sub(&neg_py, gy, &num);
                            #else
                            uint256_t neg_gy;
                            fp_neg(gy, &neg_gy);
                            fp_sub(&neg_gy, &py, &num);
                            #endif
                        }
                        uint256_t lam, x3, y3;
                        fp_mul(&num, inv, &lam);
                        #if KRACKPOT_POINT_SHARED
                        affine_add_with_sum(&px, &py, &sum_x, &lam, &x3, &y3);
                        #else
                        affine_add_with_lambda(&px, &py, gx, &lam, &x3, &y3);
                        #endif
                        store_x(buf_x_lo, buf_x_hi, slot, &x3);
                        pbit = y3.limbs[0] & 1u;
                    }
                    uint32_t bits = __ballot_sync(0xffffffffu, pbit);
                    if (lane == 0u) buf_parity[slot >> 5] = bits;
                }
            }
        }

        if (c + BATCH_KEYS - BATCH_HALF < max_S) {
            /* Advance the centre by BATCH_KEYS*G using the step entry's inverse. */
            const uint256_t *gs_x = &kg_table_x[KG_ENTRIES - 1];
            const uint256_t *gs_y = &kg_table_y[KG_ENTRIES - 1];
            uint256_t ls, xs, ys, sum_x;
            fp_sub(gs_y, &py, &ls);
            fp_mul(&ls, &A[KG_ENTRIES - 1], &ls);
            fp_add(&px, gs_x, &sum_x);
            fp_sqr(&ls, &xs);
            fp_sub(&xs, &sum_x, &xs);
            fp_sub(&px, &xs, &ys);
            fp_mul(&ls, &ys, &ys);
            fp_sub(&ys, &py, &ys);
            px = xs;
            py = ys;
        }
    }
}

extern "C" int launch_curve_kernel(const uint256_t *d_base_x,
                                   const uint256_t *d_base_y,
                                   uint32_t keys_per_thread,
                                   const uint256_t *d_offset_table_x,
                                   const uint256_t *d_offset_table_y,
                                   const uint256_t *d_kg_table_x,
                                   const uint256_t *d_kg_table_y,
                                   const split_pubkey_buffer_t *buf,
                                   uint32_t tile_workgroups,
                                   uint32_t tile_thread_start,
                                   uint32_t valid_keys) {
    uint32_t tile_threads = tile_workgroups * WORKGROUP_SIZE;
    curve_kernel<<<tile_workgroups, WORKGROUP_SIZE>>>(
        d_base_x, d_base_y, keys_per_thread, valid_keys,
        tile_thread_start, tile_threads,
        d_offset_table_x, d_offset_table_y,
        d_kg_table_x, d_kg_table_y,
        (uint4 *)buf->d_x_lo, (uint4 *)buf->d_x_hi, buf->d_parity);
    return (int)cudaGetLastError();
}

#endif /* KRACKPOT_SPLIT_KERNELS */
