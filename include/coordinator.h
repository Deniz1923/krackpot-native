#ifndef COORDINATOR_H
#define COORDINATOR_H

#include <stdbool.h>
#include <stdint.h>

#include "search_kernel.h"
#include "uint256.h"
#include "coverage.h"

#define RATE_WINDOW_MS 5000
#define TARGET_DISPATCH_MS 250
#define MIN_DISPATCH_MS 50
#define MAX_DISPATCH_MS 500
#define MAX_KEYS_PER_DISPATCH (1u << 28)
#define MIN_DISPATCH_KEYS WORKGROUP_SIZE
#define DEFAULT_DISPATCH_KEYS (WORKGROUP_SIZE * KEYS_PER_THREAD)
#define MAX_RECOVERY_ATTEMPTS 4

typedef struct {
    uint32_t workgroups;
    uint32_t keys_per_thread;
} partition_t;

typedef struct {
    uint32_t thread_id;
    uint32_t key_offset;
} found_key_t;

typedef void (*progress_callback_t)(uint64_t total_checked, __uint128_t cumulative, double rate,
                                    uint32_t dispatch_keys,
                                    const char *chunk_start_hex,
                                    uint64_t chunk_span, void *user_data);
typedef void (*hit_callback_t)(const uint8_t privkey[32], const char *address,
                               int verified, void *user_data);
typedef void (*device_lost_callback_t)(bool recovering, const char *reason,
                                       uint32_t attempt, uint32_t of,
                                       void *user_data);

typedef struct coordinator_s coordinator_t;

int coordinator_init(coordinator_t **coord_out, int device_id);
void coordinator_cleanup(coordinator_t *coord);
void coordinator_set_callbacks(coordinator_t *coord,
                               progress_callback_t on_progress,
                               hit_callback_t on_hit,
                               device_lost_callback_t on_device_lost,
                               void *user_data);
void coordinator_configure_search(coordinator_t* coord,__uint128_t start,__uint128_t end,const coverage_t* coverage,const char* path);
void coordinator_configure_order(coordinator_t* coord,bool shuffled);
void coordinator_configure_count_source(coordinator_t* coord,const char *path);
int coordinator_start(coordinator_t *coord);
void coordinator_stop(coordinator_t *coord);
const char *coordinator_device_name(const coordinator_t *coord);

/* Run the synthetic GPU pipeline tests (requires a working CUDA device). */
int coordinator_selftest(int device_id);
int coordinator_benchmark(coordinator_t* coord,double seconds,uint32_t keys);

#endif /* COORDINATOR_H */
