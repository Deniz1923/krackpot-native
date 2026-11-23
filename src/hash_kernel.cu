#include "search_kernel.h"

#include <cuda_runtime.h>

#include "uint256.h"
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
    w[0] = (prefix << 24) | ((x->limbs[7] >> 8) & 0x00ffffffu);
    #pragma unroll
    for (int i = 1; i < 8; i++) {
        uint32_t hi = (x->limbs[8 - i] & 0xffu) << 24;
        uint32_t lo24 = (x->limbs[7 - i] >> 8) & 0x00ffffffu;
        w[i] = hi | lo24;
    }
    w[8] = (x->limbs[0] & 0xffu) << 24;
}

static __global__ void hash_pubkey_kernel(const uint4 * __restrict__ buf_x_lo,
                                          const uint4 * __restrict__ buf_x_hi,
                                          const uint32_t * __restrict__ buf_parity,
                                          const uint32_t * __restrict__ target_pkh,
                                          uint32_t tile_thread_start,
                                          uint32_t tile_threads,
                                          uint32_t keys_per_thread,
                                          uint32_t valid_keys,
                                          uint32_t * __restrict__ found_count,
                                          uint32_t * __restrict__ results) {
    uint32_t local_t = blockIdx.x * blockDim.x + threadIdx.x;
    if (local_t >= tile_threads) return;

    uint32_t global_t = tile_thread_start + local_t;
    uint32_t S = search_thread_keys(valid_keys, keys_per_thread, global_t);
    uint32_t k_base = blockIdx.y * (uint32_t)HASH_KEYS_PER_THREAD;
    if (k_base >= S) return;

    uint32_t lane_bit = local_t & 31u;

    #if HASH_KEYS_PER_THREAD > 1
    #pragma unroll 1
    for (uint32_t dk = 0; dk < (uint32_t)HASH_KEYS_PER_THREAD; dk++) {
        uint32_t key_offset = k_base + dk;
        if (key_offset >= S) break;
    #else
    {
        uint32_t key_offset = k_base;
    #endif
        size_t slot = split_buffer_slot(key_offset, tile_threads, local_t);
        uint4 lo = __ldcs(&buf_x_lo[slot]);
        uint4 hi = __ldcs(&buf_x_hi[slot]);
        uint32_t parity = (buf_parity[slot >> 5] >> lane_bit) & 1u;
        uint32_t prefix = parity ? 0x03u : 0x02u;

        uint256_t x;
        x.limbs[0] = lo.x; x.limbs[1] = lo.y; x.limbs[2] = lo.z; x.limbs[3] = lo.w;
        x.limbs[4] = hi.x; x.limbs[5] = hi.y; x.limbs[6] = hi.z; x.limbs[7] = hi.w;

        uint32_t w[9];
        uint32_t sha[8];
        uint32_t rm_in[8];
        uint32_t pkh[5];

        pubkey_to_sha_input(&x, prefix, w);
        sha256_pubkey33(w, sha);
        #pragma unroll
        for (int i = 0; i < 8; i++) rm_in[i] = bswap32_dev(sha[i]);
        ripemd160_sha32(rm_in, pkh);

        uint32_t diff = 0u;
        #pragma unroll
        for (int i = 0; i < 5; i++) diff |= pkh[i] ^ target_pkh[i];

        if (diff == 0u) {
            uint32_t idx = atomicAdd(found_count, 1u);
            if (idx < MAX_HITS) {
                results[idx * 2] = global_t;
                results[idx * 2 + 1] = key_offset;
            }
        }
    }
}

extern "C" int launch_hash_kernel(const split_pubkey_buffer_t *buf,
                                  const uint32_t *d_target_pkh,
                                  uint32_t keys_per_thread,
                                  uint32_t tile_thread_start,
                                  uint32_t tile_threads,
                                  uint32_t tile_max_k,
                                  uint32_t valid_keys,
                                  uint32_t *d_found_count,
                                  uint32_t *d_results) {
    if (tile_threads == 0u || tile_max_k == 0u) return 0;
    uint32_t grid_x = (tile_threads + (uint32_t)HASH_BLOCK_SIZE - 1u) / (uint32_t)HASH_BLOCK_SIZE;
    uint32_t grid_y = (tile_max_k + (uint32_t)HASH_KEYS_PER_THREAD - 1u) / (uint32_t)HASH_KEYS_PER_THREAD;
    dim3 grid(grid_x, grid_y, 1u);
    hash_pubkey_kernel<<<grid, HASH_BLOCK_SIZE>>>(
        (const uint4 *)buf->d_x_lo, (const uint4 *)buf->d_x_hi, buf->d_parity,
        d_target_pkh, tile_thread_start, tile_threads, keys_per_thread,
        valid_keys, d_found_count, d_results);
    return (int)cudaGetLastError();
}
