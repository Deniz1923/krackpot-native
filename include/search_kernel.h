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
#ifndef WORKGROUP_SIZE
#define WORKGROUP_SIZE 64
#endif
#define KEYS_PER_THREAD (BATCHES_PER_THREAD * BATCH_KEYS)
#define MAX_HITS 16

#define OUTPUT_BYTES (4 + MAX_HITS * 8) /* count + (thread_id, key_offset) pairs */

#ifdef __CUDACC__
__host__ __device__
#endif
static inline uint32_t search_thread_keys(uint32_t requested, uint32_t stride, uint32_t thread) {
    uint64_t offset=(uint64_t)stride*thread;
    if(offset>=requested)return 0;
    uint32_t left=requested-(uint32_t)offset;
    return left<stride?left:stride;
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

#ifdef __cplusplus
}
#endif

#endif /* SEARCH_KERNEL_H */
