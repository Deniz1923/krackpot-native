#include "search_kernel.h"

#include <cuda_runtime.h>

#include "uint256.h"
#include "secp256k1.h"

#if !KRACKPOT_SPLIT_KERNELS
#include "sha256.h"
#include "ripemd160.h"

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

#if KRACKPOT_RIPEMD_EARLY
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
#if KRACKPOT_RIPEMD_EARLY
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
    #pragma unroll
    for (int i = 0; i < 5; i++) diff |= pkh[i] ^ target_pkh[i];

    if (diff == 0) {
        uint32_t idx = atomicAdd(found_count, 1u);
        if (idx < MAX_HITS) {
            results[idx * 2] = thread_id;
            results[idx * 2 + 1] = key_offset;
        }
    }
#endif
}

static __global__ void search_kernel(const uint256_t *base_x,
                                     const uint256_t *base_y,
                                     const uint32_t *target_pkh,
                                     uint32_t keys_per_thread,
                                     uint32_t valid_keys,
                                     const uint256_t *offset_table_x,
                                     const uint256_t *offset_table_y,
                                     const uint256_t *kg_table_x,
                                     const uint256_t *kg_table_y,
                                     uint32_t *found_count,
                                     uint32_t *results) {
    uint32_t t = blockIdx.x * blockDim.x + threadIdx.x;
    uint32_t S = search_thread_keys(valid_keys,keys_per_thread,t);
    if (S == 0) return;

    /* start = base + (t*S)*G by walking the bits of t. */
    jacobian_point_t R = point_infinity();
    #pragma unroll
    for (int b = 0; b < OFFSET_TABLE_BITS; b++) {
        if ((t >> b) & 1u) {
            point_add_mixed(&R, &offset_table_x[b], &offset_table_y[b], &R);
        }
    }
    point_add_mixed(&R, base_x, base_y, &R);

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

    for (; c - BATCH_HALF < S; c += BATCH_KEYS) {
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

        if (c < S) check_point(t, c, &px, &py, target_pkh, found_count, results);

        #if KRACKPOT_POINT_SHARED
        uint256_t neg_py;
        fp_neg(&py, &neg_py);
        #endif
        for (int i = 0; i < BATCH_HALF; i++) {
            const uint256_t *inv = &A[i];
            const uint256_t *gx = &kg_table_x[i];
            const uint256_t *gy = &kg_table_y[i];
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
                    fp_mul(&num, inv, &lam);
                    #if KRACKPOT_POINT_SHARED
                    affine_add_with_sum(&px, &py, &sum_x, &lam, &x3, &y3);
                    #else
                    affine_add_with_lambda(&px, &py, gx, &lam, &x3, &y3);
                    #endif
                    check_point(t, offset, &x3, &y3, target_pkh,
                                found_count, results);
                }
            }
        }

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

    /* start = base + (t*keys_per_thread)*G by walking the bits of t. */
    jacobian_point_t R = point_infinity();
    #pragma unroll
    for (int b = 0; b < OFFSET_TABLE_BITS; b++) {
        if ((t >> b) & 1u) {
            point_add_mixed(&R, &offset_table_x[b], &offset_table_y[b], &R);
        }
    }
    point_add_mixed(&R, base_x, base_y, &R);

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
