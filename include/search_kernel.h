#ifndef SEARCH_KERNEL_H
#define SEARCH_KERNEL_H

#include <stdint.h>

#include "uint256.h"

/* Search parameters, matching Krackpot's WGSL layout. */
#ifndef BATCH_HALF
#define BATCH_HALF 128
#endif
#ifndef BATCHES_PER_THREAD
#define BATCHES_PER_THREAD 2
#endif
#define BATCH_KEYS (2 * BATCH_HALF + 1) /* 257 */
#define KG_ENTRIES (BATCH_HALF + 1)     /* 129 */
#define OFFSET_TABLE_BITS 22
#ifndef KRACKPOT_TABLE_PLACEMENT
#define KRACKPOT_TABLE_PLACEMENT 0
#endif
#ifndef KRACKPOT_FULL_BATCH_FAST
#define KRACKPOT_FULL_BATCH_FAST 0
#endif
#ifndef KRACKPOT_HASH_REG_ABI
#define KRACKPOT_HASH_REG_ABI 0
#endif
#ifndef KRACKPOT_WINDOWED_INIT
#define KRACKPOT_WINDOWED_INIT 0
#endif
#define OFFSET_WINDOW_BITS 4
#define OFFSET_WINDOWS ((OFFSET_TABLE_BITS + OFFSET_WINDOW_BITS - 1) / OFFSET_WINDOW_BITS)
#define OFFSET_WINDOW_FULL_COUNT (OFFSET_TABLE_BITS / OFFSET_WINDOW_BITS)
#define OFFSET_WINDOW_REM_BITS (OFFSET_TABLE_BITS % OFFSET_WINDOW_BITS)
#define OFFSET_WINDOW_ENTRIES \
    (OFFSET_WINDOW_FULL_COUNT * ((1 << OFFSET_WINDOW_BITS) - 1) + \
     (OFFSET_WINDOW_REM_BITS ? ((1 << OFFSET_WINDOW_REM_BITS) - 1) : 0))
#if KRACKPOT_WINDOWED_INIT
#define OFFSET_TABLE_ENTRIES OFFSET_WINDOW_ENTRIES
#else
#define OFFSET_TABLE_ENTRIES OFFSET_TABLE_BITS
#endif
#ifndef WORKGROUP_SIZE
#define WORKGROUP_SIZE 64
#endif
#define KEYS_PER_THREAD (BATCHES_PER_THREAD * BATCH_KEYS)
#define MAX_HITS 16

#ifndef KRACKPOT_SPLIT_KERNELS
#define KRACKPOT_SPLIT_KERNELS 0
#endif
#ifndef SPLIT_BUFFER_KEYS
#define SPLIT_BUFFER_KEYS 33554432u /* 32 Mi keys (~1.004 GiB coalesced buffer) */
#endif
#ifndef HASH_BLOCK_SIZE
#define HASH_BLOCK_SIZE 128
#endif
#ifndef HASH_KEYS_PER_THREAD
#define HASH_KEYS_PER_THREAD 1
#endif

#define OUTPUT_BYTES (4 + MAX_HITS * 8) /* count + (thread_id, key_offset) pairs */

typedef struct {
    void *d_x_lo;       /* capacity * 16 bytes: limbs[0..3] (uint4) */
    void *d_x_hi;       /* capacity * 16 bytes: limbs[4..7] (uint4) */
    uint32_t *d_parity; /* (capacity / 32) * 4 bytes: bit-packed y parity */
    uint32_t capacity;  /* key capacity (multiple of 32) */
} split_pubkey_buffer_t;

typedef struct {
    uint32_t wg_start;
    uint32_t wg_count;
    uint32_t thread_start;
    uint32_t thread_count;
} split_tile_t;

#ifdef __CUDACC__
__host__ __device__
#endif
static inline uint32_t search_thread_keys(uint32_t requested, uint32_t stride, uint32_t thread) {
    uint64_t offset=(uint64_t)stride*thread;
    if(offset>=requested)return 0;
    uint32_t left=requested-(uint32_t)offset;
    return left<stride?left:stride;
}

static inline uint32_t split_max_tile_workgroups(uint32_t buffer_keys,
                                                 uint32_t workgroup_size,
                                                 uint32_t keys_per_thread) {
    uint64_t keys_per_wg = (uint64_t)workgroup_size * keys_per_thread;
    if (keys_per_wg == 0 || buffer_keys < keys_per_wg) return 0;
    uint64_t max_wg = (uint64_t)buffer_keys / keys_per_wg;
    return max_wg > UINT32_MAX ? UINT32_MAX : (uint32_t)max_wg;
}

static inline uint32_t split_tile_count(uint32_t workgroups,
                                        uint32_t buffer_keys,
                                        uint32_t workgroup_size,
                                        uint32_t keys_per_thread) {
    if (workgroups == 0) return 0;
    uint32_t max_wg = split_max_tile_workgroups(buffer_keys, workgroup_size, keys_per_thread);
    if (max_wg == 0) return 0;
    return (workgroups + max_wg - 1u) / max_wg;
}

static inline split_tile_t split_tile_at(uint32_t workgroups,
                                         uint32_t tile_count,
                                         uint32_t tile_index,
                                         uint32_t workgroup_size) {
    uint32_t base_wg = workgroups / tile_count;
    uint32_t extra = workgroups % tile_count;
    uint32_t wg_start = tile_index * base_wg + (tile_index < extra ? tile_index : extra);
    uint32_t wg_count = base_wg + (tile_index < extra ? 1u : 0u);
    split_tile_t tile;
    tile.wg_start = wg_start;
    tile.wg_count = wg_count;
    tile.thread_start = wg_start * workgroup_size;
    tile.thread_count = wg_count * workgroup_size;
    return tile;
}

#ifdef __CUDACC__
__host__ __device__
#endif
static inline size_t split_buffer_slot(uint32_t key_offset,
                                       uint32_t tile_threads,
                                       uint32_t local_thread) {
    return (size_t)key_offset * tile_threads + local_thread;
}

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Launch the search kernel on the default stream.
 *
 * Returns 0 on a successful launch, otherwise the CUDA error code from the
 * launch.  Asynchronous execution failures are reported by the caller's
 * subsequent cudaEventSynchronize()/cudaGetLastError().
 */
int launch_search_kernel(const uint256_t *d_base_x,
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
                         uint32_t valid_keys);

/*
 * Split-pipeline stage 1: generate compressed public keys for one tile into
 * the bounded buffer on the default stream.
 */
int launch_curve_kernel(const uint256_t *d_base_x,
                        const uint256_t *d_base_y,
                        uint32_t keys_per_thread,
                        const uint256_t *d_offset_table_x,
                        const uint256_t *d_offset_table_y,
                        const uint256_t *d_kg_table_x,
                        const uint256_t *d_kg_table_y,
                        const split_pubkey_buffer_t *buf,
                        uint32_t tile_workgroups,
                        uint32_t tile_thread_start,
                        uint32_t valid_keys);

/*
 * Split-pipeline stage 2: hash compressed public keys for one tile from the
 * bounded buffer and record any target matches with exact (thread_id, offset).
 */
int launch_hash_kernel(const split_pubkey_buffer_t *buf,
                       const uint32_t *d_target_pkh,
                       uint32_t keys_per_thread,
                       uint32_t tile_thread_start,
                       uint32_t tile_threads,
                       uint32_t tile_max_k,
                       uint32_t valid_keys,
                       uint32_t *d_found_count,
                       uint32_t *d_results);

#ifdef __cplusplus
}
#endif

#endif /* SEARCH_KERNEL_H */
