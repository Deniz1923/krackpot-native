#include "search_kernel.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static void check_split_tiling(uint32_t valid_keys, uint32_t wg_size,
                               uint32_t stride, uint32_t buffer_keys) {
    uint32_t denom = wg_size * stride;
    uint32_t workgroups = (valid_keys + denom - 1u) / denom;
    if (workgroups == 0u) workgroups = 1u;
    uint32_t tiles = split_tile_count(workgroups, buffer_keys, wg_size, stride);
    assert(tiles >= 1u);

    uint32_t prev_wg_end = 0u;
    uint64_t total_valid = 0u;
    for (uint32_t ti = 0; ti < tiles; ti++) {
        split_tile_t tile = split_tile_at(workgroups, tiles, ti, wg_size);
        assert(tile.wg_start == prev_wg_end);
        assert(tile.wg_count >= 1u);
        assert(tile.thread_start == tile.wg_start * wg_size);
        assert(tile.thread_count == tile.wg_count * wg_size);
        assert((tile.thread_count % 32u) == 0u);
        assert((uint64_t)tile.thread_count * stride <= buffer_keys);
        prev_wg_end = tile.wg_start + tile.wg_count;

        uint32_t tile_max_k = search_thread_keys(valid_keys, stride, tile.thread_start);
        assert(tile_max_k <= stride);
        for (uint32_t lt = 0; lt < tile.thread_count; lt++) {
            uint32_t gt = tile.thread_start + lt;
            uint32_t S = search_thread_keys(valid_keys, stride, gt);
            assert(S <= tile_max_k);
            total_valid += S;
            if (S > 0u) {
                size_t first_slot = split_buffer_slot(0u, tile.thread_count, lt);
                size_t last_slot = split_buffer_slot(S - 1u, tile.thread_count, lt);
                assert(first_slot < buffer_keys);
                assert(last_slot < buffer_keys);
                assert((first_slot & 31u) == (lt & 31u));
                assert((last_slot & 31u) == (lt & 31u));
                assert((last_slot >> 5) < (buffer_keys / 32u));
            }
        }
    }
    assert(prev_wg_end == workgroups);
    assert(total_valid == valid_keys);
}

int main(void){
 assert(search_thread_keys(67,2,32)==2);
 assert(search_thread_keys(67,2,33)==1);
 assert(search_thread_keys(67,2,34)==0);
 for(unsigned desired=1;desired<=2000;desired++){
  unsigned stride=514,total=0;
  for(unsigned thread=0;thread<64;thread++)total+=search_thread_keys(desired,stride,thread);
  assert(total==desired);
 }
 /* Verify split-kernel tiling invariants across exact, odd, 1-key, and multi-tile cases. */
 assert(split_tile_count(1u, 1024u, 64u, 514u) == 0u);
 check_split_tiling(1u, 64u, 1u, 65792u);
 check_split_tiling(67u, 64u, 2u, 65792u);
 check_split_tiling(64u * 1028u, 64u, 1028u, 65792u);
 check_split_tiling(64u * 1028u + 1u, 64u, 1028u, 65792u);
 check_split_tiling(10u * 64u * 1028u + 777u, 64u, 1028u, 3u * 65792u);
 check_split_tiling(128u * 1028u * 7u + 13u, 128u, 1028u, 4u * 128u * 1028u);
 check_split_tiling(67108864u, 64u, 1028u, 33554432u);
 check_split_tiling(268435456u, 64u, 1028u, 33554432u);
 check_split_tiling(268435456u, 64u, 514u, 33554432u);
 puts("dispatch limits and split tiling cover exactly the requested keys without overrun");
}
