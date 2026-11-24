#include "coordinator.h"

#include <cuda_runtime.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(__linux__)
#include <sys/random.h>
#endif

#include "progress.h"
#include "schedule.h"
#include "chunk_order.h"
#include <inttypes.h>
#include "coverage.h"
#include "hash_cpu.h"
#include "secp256k1_cpu.h"

#define TARGET_ADDRESS "1PWo3JeB9jrGwfHDNpdGK54CRas7fsVzXU"
#define CALIBRATION_FILE "calibration.bin"
#define MAX_TABLE_CACHE 8
#define PROGRESS_FILE "search-progress.dat"
#define PROGRESS_SAVE_SECONDS 10.0

static const uint256_t RANGE_START = {
    .limbs = {0, 0, 0x00000040u, 0, 0, 0, 0, 0}
};

static const uint256_t RANGE_END = {
    .limbs = {0xffffffffu, 0xffffffffu, 0x0000007fu, 0, 0, 0, 0, 0}
};

/* LE u32 view of 00 f6 f5 43 ... b8 (the decoded target P2PKH hash). */
static const uint32_t TARGET_PKH[5] = {
    0x1d43f5f6u, 0xb1f7bb25u, 0x9add8a2eu, 0x5c47e3f5u, 0xb8a5a044u
};

static const uint8_t TARGET_PKH_BYTES[20] = {
    0xf6, 0xf5, 0x43, 0x1d, 0x25, 0xbb, 0xf7, 0xb1, 0x2e, 0x8a,
    0xdd, 0x9a, 0xf5, 0xe3, 0x47, 0x5c, 0x44, 0xa0, 0xa5, 0xb8
};

typedef struct {
    uint32_t stride;
    uint256_t *d_x;
    uint256_t *d_y;
} offset_entry_t;

typedef struct {
    uint32_t count;
    found_key_t hits[MAX_HITS];
} dispatch_result_t;

struct coordinator_s {
    int device_id;
    struct cudaDeviceProp prop;

    uint256_t *d_base_x;
    uint256_t *d_base_y;
    uint32_t *d_target_pkh;
    uint256_t *d_kg_x;
    uint256_t *d_kg_y;
    uint32_t *d_output;
    uint8_t *h_output;
#if KRACKPOT_SPLIT_KERNELS
    split_pubkey_buffer_t split_buf;
#endif

    offset_entry_t tables[MAX_TABLE_CACHE];
    int table_count;

    uint32_t keys_per_dispatch;
    cudaEvent_t start_event,stop_event;
    uint32_t uploaded_target[5];
    bool target_uploaded;
    __uint128_t range_start,range_end;
    const coverage_t* coverage;
    const char* progress_path;
    bool shuffled;
    const char *count_source;
    uint64_t total_checked;

    double samples_t0[32];
    double samples_t1[32];
    uint64_t samples_keys[32];
    int sample_count;
    int sample_head;

    int consecutive_losses;

    progress_callback_t on_progress;
    hit_callback_t on_hit;
    device_lost_callback_t on_device_lost;
    void *user_data;

    volatile bool running;
    volatile bool stop_requested;
};

/* ------------------------------------------------------------------ */
/* Time / random                                                      */
/* ------------------------------------------------------------------ */

static double now_seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* ------------------------------------------------------------------ */
/* Small host helpers                                                 */
/* ------------------------------------------------------------------ */

static void u256_from_u128(__uint128_t v, uint256_t *out) {
    for (int i = 0; i < 4; i++) {
        out->limbs[i] = (uint32_t)(v >> (32 * i));
    }
    for (int i = 4; i < 8; i++) out->limbs[i] = 0;
}

static void priv_to_bytes_be(const uint256_t *priv, uint8_t out[32]) {
    for (int limb = 7; limb >= 0; limb--) {
        uint32_t v = priv->limbs[limb];
        int base = (7 - limb) * 4;
        out[base] = (uint8_t)(v >> 24);
        out[base + 1] = (uint8_t)(v >> 16);
        out[base + 2] = (uint8_t)(v >> 8);
        out[base + 3] = (uint8_t)v;
    }
}

static int compute_priv_pkh(const uint256_t *priv, uint8_t pkh[20],
                            char *address, size_t address_len) {
    uint256_t x, y;
    if (scalar_mul_cpu(priv, &x, &y) != 0) return -1;
    hash160_pubkey(&x, &y, pkh);
    if (address && base58check_p2pkh(pkh, address, address_len) != 0) return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Device allocation / recovery                                       */
/* ------------------------------------------------------------------ */

static void forget_device_pointers(coordinator_t *coord) {
    coord->start_event=NULL;coord->stop_event=NULL;coord->target_uploaded=false;
    coord->d_base_x = NULL;
    coord->d_base_y = NULL;
    coord->d_target_pkh = NULL;
    coord->d_kg_x = NULL;
    coord->d_kg_y = NULL;
    coord->d_output = NULL;
#if KRACKPOT_SPLIT_KERNELS
    coord->split_buf.d_x_lo = NULL;
    coord->split_buf.d_x_hi = NULL;
    coord->split_buf.d_parity = NULL;
    coord->split_buf.capacity = 0;
#endif
    coord->table_count = 0;
}

static void release_device(coordinator_t *coord) {
    if(coord->start_event)cudaEventDestroy(coord->start_event);
    if(coord->stop_event)cudaEventDestroy(coord->stop_event);
    if (coord->d_base_x) cudaFree(coord->d_base_x);
    if (coord->d_base_y) cudaFree(coord->d_base_y);
    if (coord->d_target_pkh) cudaFree(coord->d_target_pkh);
    if (coord->d_kg_x) cudaFree(coord->d_kg_x);
    if (coord->d_kg_y) cudaFree(coord->d_kg_y);
    if (coord->d_output) cudaFree(coord->d_output);
#if KRACKPOT_SPLIT_KERNELS
    if (coord->split_buf.d_x_lo) cudaFree(coord->split_buf.d_x_lo);
    if (coord->split_buf.d_x_hi) cudaFree(coord->split_buf.d_x_hi);
    if (coord->split_buf.d_parity) cudaFree(coord->split_buf.d_parity);
#endif

    for (int i = 0; i < coord->table_count; i++) {
        if (coord->tables[i].d_x) cudaFree(coord->tables[i].d_x);
        if (coord->tables[i].d_y) cudaFree(coord->tables[i].d_y);
    }
    forget_device_pointers(coord);
}

static int build_and_upload_kg(coordinator_t *coord) {
    uint256_t *kg_x = (uint256_t *)malloc(KG_ENTRIES * sizeof(uint256_t));
    uint256_t *kg_y = (uint256_t *)malloc(KG_ENTRIES * sizeof(uint256_t));
    if (!kg_x || !kg_y) {
        free(kg_x);
        free(kg_y);
        return -1;
    }

    if (build_kg_table_cpu(kg_x, kg_y, BATCH_HALF) != 0) {
        fprintf(stderr, "Failed to build kG table on CPU\n");
        free(kg_x);
        free(kg_y);
        return -1;
    }

    cudaError_t err = cudaMemcpy(coord->d_kg_x, kg_x,
                                 KG_ENTRIES * sizeof(uint256_t),
                                 cudaMemcpyHostToDevice);
    if (err == cudaSuccess) {
        err = cudaMemcpy(coord->d_kg_y, kg_y,
                         KG_ENTRIES * sizeof(uint256_t),
                         cudaMemcpyHostToDevice);
    }
    free(kg_x);
    free(kg_y);

    if (err != cudaSuccess) {
        fprintf(stderr, "Failed to upload kG table: %s\n", cudaGetErrorString(err));
        return -1;
    }
    return 0;
}

static int alloc_device(coordinator_t *coord) {
    cudaError_t err;

    err = cudaMalloc((void **)&coord->d_base_x, sizeof(uint256_t));
    if (err != cudaSuccess) goto fail;
    err = cudaMalloc((void **)&coord->d_base_y, sizeof(uint256_t));
    if (err != cudaSuccess) goto fail;
    err = cudaMalloc((void **)&coord->d_target_pkh, 5 * sizeof(uint32_t));
    if (err != cudaSuccess) goto fail;
    err = cudaMalloc((void **)&coord->d_kg_x, KG_ENTRIES * sizeof(uint256_t));
    if (err != cudaSuccess) goto fail;
    err = cudaMalloc((void **)&coord->d_kg_y, KG_ENTRIES * sizeof(uint256_t));
    if (err != cudaSuccess) goto fail;
    err = cudaMalloc((void **)&coord->d_output, OUTPUT_BYTES);
    if (err != cudaSuccess) goto fail;
#if KRACKPOT_SPLIT_KERNELS
    {
        size_t vec_bytes = (size_t)SPLIT_BUFFER_KEYS * 16u;
        size_t parity_bytes = ((size_t)SPLIT_BUFFER_KEYS / 32u) * sizeof(uint32_t);
        err = cudaMalloc(&coord->split_buf.d_x_lo, vec_bytes);
        if (err != cudaSuccess) goto fail;
        err = cudaMalloc(&coord->split_buf.d_x_hi, vec_bytes);
        if (err != cudaSuccess) goto fail;
        err = cudaMalloc((void **)&coord->split_buf.d_parity, parity_bytes);
        if (err != cudaSuccess) goto fail;
        coord->split_buf.capacity = SPLIT_BUFFER_KEYS;
    }
#endif

    err=cudaEventCreate(&coord->start_event);if(err!=cudaSuccess)goto fail;
    err=cudaEventCreate(&coord->stop_event);if(err!=cudaSuccess)goto fail;
    if (build_and_upload_kg(coord) != 0) goto fail;
    return 0;

fail:
    if (err != cudaSuccess) {
        fprintf(stderr, "Device allocation failed: %s\n", cudaGetErrorString(err));
    }
    release_device(coord);
    return -1;
}

static int recover_device(coordinator_t *coord) {
    for (int attempt = 0; attempt < MAX_RECOVERY_ATTEMPTS; attempt++) {
        if (coord->stop_requested) return -1;

        cudaDeviceSynchronize();
        cudaDeviceReset();
        forget_device_pointers(coord);

        if (cudaSetDevice(coord->device_id) == cudaSuccess &&
            cudaGetDeviceProperties(&coord->prop, coord->device_id) == cudaSuccess &&
            alloc_device(coord) == 0) {
            return 0;
        }
        usleep(1000 * 1000);
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Offset-table cache                                                 */
/* ------------------------------------------------------------------ */

static offset_entry_t *ensure_offset_table(coordinator_t *coord, uint32_t stride) {
    for (int i = 0; i < coord->table_count; i++) {
        if (coord->tables[i].stride == stride) return &coord->tables[i];
    }

    if (coord->table_count >= MAX_TABLE_CACHE) {
        cudaFree(coord->tables[0].d_x);
        cudaFree(coord->tables[0].d_y);
        memmove(&coord->tables[0], &coord->tables[1],
                (size_t)(coord->table_count - 1) * sizeof(coord->tables[0]));
        coord->table_count--;
    }

    uint256_t *hx = (uint256_t *)malloc(OFFSET_TABLE_ENTRIES * sizeof(uint256_t));
    uint256_t *hy = (uint256_t *)malloc(OFFSET_TABLE_ENTRIES * sizeof(uint256_t));
    if (!hx || !hy) {
        free(hx);
        free(hy);
        return NULL;
    }

#if KRACKPOT_WINDOWED_INIT
    if (build_windowed_offset_table_cpu(hx, hy, stride, OFFSET_TABLE_BITS,
                                        OFFSET_WINDOW_BITS) != 0) {
#else
    if (build_offset_table_cpu(hx, hy, stride, OFFSET_TABLE_BITS) != 0) {
#endif
        fprintf(stderr, "Failed to build offset table for stride %u\n", stride);
        free(hx);
        free(hy);
        return NULL;
    }

    offset_entry_t *e = &coord->tables[coord->table_count];
    e->stride = stride;
    e->d_x = NULL;
    e->d_y = NULL;

    cudaError_t err = cudaMalloc((void **)&e->d_x,
                                 OFFSET_TABLE_ENTRIES * sizeof(uint256_t));
    if (err == cudaSuccess) {
        err = cudaMalloc((void **)&e->d_y,
                         OFFSET_TABLE_ENTRIES * sizeof(uint256_t));
    }
    if (err == cudaSuccess) {
        err = cudaMemcpy(e->d_x, hx, OFFSET_TABLE_ENTRIES * sizeof(uint256_t),
                         cudaMemcpyHostToDevice);
    }
    if (err == cudaSuccess) {
        err = cudaMemcpy(e->d_y, hy, OFFSET_TABLE_ENTRIES * sizeof(uint256_t),
                         cudaMemcpyHostToDevice);
    }
    free(hx);
    free(hy);

    if (err != cudaSuccess) {
        fprintf(stderr, "Failed to upload offset table: %s\n", cudaGetErrorString(err));
        if (e->d_x) cudaFree(e->d_x);
        if (e->d_y) cudaFree(e->d_y);
        return NULL;
    }

    coord->table_count++;
    return e;
}

/* ------------------------------------------------------------------ */
/* Partition / calibration                                            */
/* ------------------------------------------------------------------ */

static int partition(uint32_t desired_keys, partition_t *out) {
    uint32_t keys_per_thread = KEYS_PER_THREAD;
    uint32_t denom = WORKGROUP_SIZE * KEYS_PER_THREAD;
    uint32_t workgroups = (desired_keys + denom - 1) / denom;
    if (workgroups == 0) workgroups = 1;

    if ((uint64_t)workgroups * WORKGROUP_SIZE > (1ull << OFFSET_TABLE_BITS)) {
        fprintf(stderr, "Dispatch needs %u threads, above the 2^%d offset-table bound\n",
                workgroups * WORKGROUP_SIZE, OFFSET_TABLE_BITS);
        return -1;
    }

    if (workgroups == 1) {
        keys_per_thread = (desired_keys + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE;
        if (keys_per_thread == 0) keys_per_thread = 1;
        if (keys_per_thread > KEYS_PER_THREAD) keys_per_thread = KEYS_PER_THREAD;
    }

    out->workgroups = workgroups;
    out->keys_per_thread = keys_per_thread;
    return 0;
}

static void record_sample(coordinator_t *coord, double t1, double elapsed_ms,
                          uint64_t keys) {
    coord->samples_t0[coord->sample_head] = t1 - elapsed_ms / 1000.0;
    coord->samples_t1[coord->sample_head] = t1;
    coord->samples_keys[coord->sample_head] = keys;
    coord->sample_head = (coord->sample_head + 1) % 32;
    if (coord->sample_count < 32) coord->sample_count++;
}

static double current_rate(coordinator_t *coord, double now) {
    if (coord->sample_count == 0) return 0.0;

    double cutoff = now - RATE_WINDOW_MS / 1000.0;
    uint64_t total_keys = 0;
    double total_seconds = 0.0;

    for (int i = 0; i < coord->sample_count; i++) {
        int idx = (coord->sample_head - 1 - i + 32) % 32;
        if (coord->samples_t1[idx] < cutoff) break;
        total_keys += coord->samples_keys[idx];
        total_seconds += coord->samples_t1[idx] - coord->samples_t0[idx];
    }
    return total_seconds > 0.0 ? (double)total_keys / total_seconds : 0.0;
}

static void recalibrate(coordinator_t *coord, double elapsed_ms) {
    uint32_t next = coord->keys_per_dispatch;

    if (elapsed_ms > MAX_DISPATCH_MS) {
        next = next / 2;
        if (next < MIN_DISPATCH_KEYS) next = MIN_DISPATCH_KEYS;
    } else if (elapsed_ms < MIN_DISPATCH_MS) {
        next = next * 2;
        if (next > MAX_KEYS_PER_DISPATCH) next = MAX_KEYS_PER_DISPATCH;
    } else if (elapsed_ms < TARGET_DISPATCH_MS) {
        next = next + next / 4;
        if (next > MAX_KEYS_PER_DISPATCH) next = MAX_KEYS_PER_DISPATCH;
    }

    if (next != coord->keys_per_dispatch) {
        coord->keys_per_dispatch = next;
        printf("\nRecalibrated: %u keys/dispatch (%.1f ms)\n", next, elapsed_ms);
    }
}

static void load_calibration(coordinator_t *coord) {
    FILE *f = fopen(CALIBRATION_FILE, "rb");
    if (!f) return;
    uint32_t saved = 0;
    if (fread(&saved, sizeof(saved), 1, f) == 1 &&
        saved > 0 && saved <= MAX_KEYS_PER_DISPATCH) {
        coord->keys_per_dispatch = saved;
        printf("Loaded calibration: %u keys/dispatch\n", saved);
    }
    fclose(f);
}

static void save_calibration(const coordinator_t *coord) {
    FILE *f = fopen(CALIBRATION_FILE, "wb");
    if (!f) return;
    fwrite(&coord->keys_per_dispatch, sizeof(coord->keys_per_dispatch), 1, f);
    fclose(f);
}

/* ------------------------------------------------------------------ */
/* Dispatch                                                           */
/* ------------------------------------------------------------------ */

static int run_dispatch(coordinator_t *coord,
                        const uint256_t *base_x,
                        const uint256_t *base_y,
                        const uint32_t target_pkh[5],
                        uint32_t desired_keys,
                        dispatch_result_t *result,
                        partition_t *part_out,
                        uint32_t *stride_out,
                        double *elapsed_ms) {
    result->count = 0;
    *elapsed_ms = 0.0;

    partition_t part;
    if (partition(desired_keys, &part) != 0) return -1;
    *part_out = part;
    *stride_out = part.keys_per_thread;

    offset_entry_t *table = ensure_offset_table(coord, part.keys_per_thread);
    if (!table) return -1;

    cudaEvent_t start_event = coord->start_event;
    cudaEvent_t stop_event = coord->stop_event;
    cudaError_t err = cudaSuccess;

    err = cudaMemcpy(coord->d_base_x, base_x, sizeof(uint256_t), cudaMemcpyHostToDevice);
    if (err != cudaSuccess) goto fail;
    err = cudaMemcpy(coord->d_base_y, base_y, sizeof(uint256_t), cudaMemcpyHostToDevice);
    if (err != cudaSuccess) goto fail;
    if(!coord->target_uploaded || memcmp(coord->uploaded_target,target_pkh,sizeof(coord->uploaded_target))!=0){
        err = cudaMemcpy(coord->d_target_pkh, target_pkh, 5 * sizeof(uint32_t),cudaMemcpyHostToDevice);
        if(err!=cudaSuccess)goto fail;
        memcpy(coord->uploaded_target,target_pkh,sizeof(coord->uploaded_target));coord->target_uploaded=true;
    }
    err = cudaMemset(coord->d_output, 0, OUTPUT_BYTES);
    if (err != cudaSuccess) goto fail;

    err = cudaEventRecord(start_event, 0);
    if (err != cudaSuccess) goto fail;

#if KRACKPOT_SPLIT_KERNELS
    {
        uint32_t tiles = split_tile_count(part.workgroups, coord->split_buf.capacity,
                                          WORKGROUP_SIZE, part.keys_per_thread);
        if (tiles == 0u) {
            fprintf(stderr, "Split buffer capacity (%u) is smaller than one workgroup (%u keys)\n",
                    coord->split_buf.capacity, WORKGROUP_SIZE * part.keys_per_thread);
            goto fail;
        }
        for (uint32_t ti = 0; ti < tiles; ti++) {
            split_tile_t tile = split_tile_at(part.workgroups, tiles, ti, WORKGROUP_SIZE);
            uint32_t tile_max_k = search_thread_keys(desired_keys, part.keys_per_thread,
                                                     tile.thread_start);
            if (tile_max_k == 0u) continue;
            int launch_err = launch_curve_kernel(
                coord->d_base_x, coord->d_base_y, part.keys_per_thread,
                table->d_x, table->d_y, coord->d_kg_x, coord->d_kg_y,
                &coord->split_buf, tile.wg_count, tile.thread_start, desired_keys);
            if (launch_err != 0) {
                err = (cudaError_t)launch_err;
                goto fail;
            }
            launch_err = launch_hash_kernel(
                &coord->split_buf, coord->d_target_pkh, part.keys_per_thread,
                tile.thread_start, tile.thread_count, tile_max_k, desired_keys,
                coord->d_output, coord->d_output + 1);
            if (launch_err != 0) {
                err = (cudaError_t)launch_err;
                goto fail;
            }
        }
    }
#else
    {
        int launch_err = launch_search_kernel(
            coord->d_base_x, coord->d_base_y, coord->d_target_pkh,
            part.keys_per_thread, table->d_x, table->d_y,
            coord->d_kg_x, coord->d_kg_y,
            coord->d_output, coord->d_output + 1, part.workgroups, desired_keys);
        if (launch_err != 0) {
            err = (cudaError_t)launch_err;
            goto fail;
        }
    }
#endif

    err = cudaEventRecord(stop_event, 0);
    if (err != cudaSuccess) goto fail;
    err = cudaEventSynchronize(stop_event);
    if (err != cudaSuccess) goto fail;
    err = cudaGetLastError();
    if (err != cudaSuccess) goto fail;

    {
        float ms = 0.0f;
        err = cudaEventElapsedTime(&ms, start_event, stop_event);
        if (err != cudaSuccess) goto fail;
        *elapsed_ms = (double)ms;
    }

    err = cudaMemcpy(coord->h_output, coord->d_output, OUTPUT_BYTES,
                     cudaMemcpyDeviceToHost);
    if (err != cudaSuccess) goto fail;

    {
        uint32_t count = 0;
        memcpy(&count, coord->h_output, sizeof(count));
        if (count > MAX_HITS) count = MAX_HITS;
        result->count = count;
        for (uint32_t i = 0; i < count; i++) {
            memcpy(&result->hits[i].thread_id, coord->h_output + 4 + i * 8, 4);
            memcpy(&result->hits[i].key_offset, coord->h_output + 4 + i * 8 + 4, 4);
        }
    }

    return 0;

fail:
    fprintf(stderr, "Dispatch failed: %s\n", cudaGetErrorString(err));
    return -1;
}

/* ------------------------------------------------------------------ */
/* Init / cleanup / callbacks                                         */
/* ------------------------------------------------------------------ */

int coordinator_init(coordinator_t **coord_out, int device_id) {
    coordinator_t *coord = (coordinator_t *)calloc(1, sizeof(*coord));
    if (!coord) return -1;

    coord->device_id = device_id;
    cudaError_t err = cudaSetDevice(device_id);
    if (err != cudaSuccess) {
        fprintf(stderr, "Failed to set device %d: %s\n", device_id, cudaGetErrorString(err));
        free(coord);
        return -1;
    }
    err = cudaGetDeviceProperties(&coord->prop, device_id);
    if (err != cudaSuccess) {
        fprintf(stderr, "Failed to get device properties: %s\n", cudaGetErrorString(err));
        free(coord);
        return -1;
    }

    /* The GPU matches TARGET_PKH words; make sure they still describe the
     * address this program advertises and verifies. */
    {
        uint32_t words[5];
        char address[64];
        pkh_to_words(TARGET_PKH_BYTES, words);
        if (memcmp(words, TARGET_PKH, sizeof(words)) != 0 ||
            base58check_p2pkh(TARGET_PKH_BYTES, address, sizeof(address)) != 0 ||
            strcmp(address, TARGET_ADDRESS) != 0) {
            fprintf(stderr,
                    "Target constants are inconsistent (pkh encodes to %s, expected %s)\n",
                    address, TARGET_ADDRESS);
            free(coord);
            return -1;
        }
    }

    coord->h_output = (uint8_t *)malloc(OUTPUT_BYTES);
    if (!coord->h_output) {
        fprintf(stderr, "Failed to allocate host output buffer\n");
        free(coord);
        return -1;
    }

    if (alloc_device(coord) != 0) {
        free(coord->h_output);
        free(coord);
        return -1;
    }

    coord->range_start=(__uint128_t)1<<70;
    coord->range_end=((__uint128_t)1<<71)-1;
    coord->progress_path=PROGRESS_FILE;
    coord->keys_per_dispatch = DEFAULT_DISPATCH_KEYS;
    load_calibration(coord);

    printf("Using GPU: %s (CC %d.%d, %d SMs, %zu MB)\n",
           coord->prop.name, coord->prop.major, coord->prop.minor,
           coord->prop.multiProcessorCount,
           coord->prop.totalGlobalMem / (1024 * 1024));

    *coord_out = coord;
    return 0;
}

void coordinator_cleanup(coordinator_t *coord) {
    if (!coord) return;
    save_calibration(coord);
    release_device(coord);
    free(coord->h_output);
    free(coord);
}

void coordinator_set_callbacks(coordinator_t *coord,
                               progress_callback_t on_progress,
                               hit_callback_t on_hit,
                               device_lost_callback_t on_device_lost,
                               void *user_data) {
    coord->on_progress = on_progress;
    coord->on_hit = on_hit;
    coord->on_device_lost = on_device_lost;
    coord->user_data = user_data;
}

const char *coordinator_device_name(const coordinator_t *coord) {
    return coord ? coord->prop.name : "";
}

void coordinator_stop(coordinator_t *coord) {
    if (!coord) return;
    /* Let an in-flight successful dispatch validate and commit before leaving
     * the loop. running=false is reserved for a hit or validation failure. */
    coord->stop_requested = true;
}

/* ------------------------------------------------------------------ */
/* Main search loop                                                   */
/* ------------------------------------------------------------------ */

void coordinator_configure_search(coordinator_t* coord,__uint128_t start,__uint128_t end,const coverage_t* coverage,const char* path){
    coord->range_start=start;coord->range_end=end;coord->coverage=coverage;coord->progress_path=path;
}
void coordinator_configure_order(coordinator_t* coord,bool shuffled){coord->shuffled=shuffled;}
void coordinator_configure_count_source(coordinator_t* coord,const char *path){coord->count_source=path;}
int coordinator_start(coordinator_t *coord) {
    coord->running = true;
    coord->stop_requested = false;
    coord->total_checked = 0;
    coord->consecutive_losses = 0;
    coord->sample_count = 0;
    coord->sample_head = 0;

    double last_report = now_seconds();

    printf("Starting search for Puzzle 71...\n");
    printf("Target: %s\n", TARGET_ADDRESS);
    printf("Range: 0x400000000000000000 - 0x7FFFFFFFFFFFFFFFFF\n");
    printf("Initial dispatch: %u keys\n", coord->keys_per_dispatch);

    const __uint128_t range_start=coord->range_start,range_end=coord->range_end;
    coverage_t empty={0};const coverage_t* coverage=coord->coverage?coord->coverage:&empty;
    unsigned char policy[32];if(coverage_digest(coverage,policy)!=0)return 1;
    progress_t progress;
    if (progress_open_policy(&progress, coord->progress_path, range_start, range_end,policy) != 0) return 1;
    if(coord->shuffled){
        int enabled=progress_enable_shuffle(&progress,DEFAULT_CHUNK_BITS);
        if(enabled<0 || (enabled && progress_save(&progress)!=0)){
            fprintf(stderr,"Cannot initialize/persist shuffled chunk history\n");progress_close(&progress);return 1;
        }
        printf("Shuffled chunks: 2^%u keys each; saved permutation position %" PRIu64 ", offset %" PRIu64 "\n",
               progress.chunk_bits,progress.shuffle_index,progress.shuffle_offset);
    }else printf("Sequential order; saved shuffled work, if any, is retained.\n");
    int status = 0;
    __uint128_t full_next=range_start,cumulative_start;
    if(coord->count_source && coverage->count){
        progress_t source;
        if(progress_open_existing(&source,coord->count_source,range_start,range_end)!=0){
            fprintf(stderr,"Cannot validate cumulative-count source\n");progress_close(&progress);return 1;
        }
        full_next=source.next;
        int invalid=source.shuffle_enabled;
        progress_close(&source);
        if(invalid){fprintf(stderr,"Cumulative-count source must be sequential\n");progress_close(&progress);return 1;}
    }
    if(schedule_count_tested(&progress,coverage,full_next,&cumulative_start)!=0){
        fprintf(stderr,"Cannot reconstruct cumulative tested count\n");progress_close(&progress);return 1;
    }
    char cumulative_text[40];count_decimal(cumulative_start,cumulative_text);
    printf("Tried in previous sessions: %s keys (excludes untested pool claims)\n",cumulative_text);
    double last_save = now_seconds();
    char resume_hex[65];
    uint256_t resume_key;
    u256_from_u128(progress.next, &resume_key);
    u256_to_hex(&resume_key, resume_hex, sizeof(resume_hex));
    printf("Progress file: %s; %s: 0x%s\n", coord->progress_path,
           coord->shuffled?"sequential saved prefix ends at":"next key",resume_hex);
    double wall_boundary=now_seconds();

    while (coord->running && !coord->stop_requested) {
        scheduled_work_t work;
        int available=schedule_next(&progress,coverage,coord->shuffled,coord->keys_per_dispatch,&work);
        if(available<0){status=1;break;}
        if(work.excluded)printf("\nSkipped %.0Lf keys from the explicitly supplied exclusion policy\n",(long double)work.excluded);
        if(work.saved)printf("\nSkipped %.0Lf keys covered by saved progress\n",(long double)work.saved);
        if(!available)break;
        if(available==SCHEDULE_YIELD){
            if(now_seconds()-last_save>=PROGRESS_SAVE_SECONDS){
                if(progress_save(&progress)!=0){status=1;break;}
                last_save=now_seconds();
            }
            continue;
        }
        uint32_t requested=work.count;
        uint256_t chunk_start;
        u256_from_u128(work.start, &chunk_start);

        uint256_t base_x, base_y;
        if (scalar_mul_cpu(&chunk_start, &base_x, &base_y) != 0) {
            fprintf(stderr, "CPU scalar multiplication failed for next key\n");
            status = 1;
            break;
        }
        if(coord->stop_requested)break;

        dispatch_result_t result;
        partition_t part;
        uint32_t stride;
        double elapsed_ms;
        if (run_dispatch(coord, &base_x, &base_y, TARGET_PKH,
                         requested, &result, &part,
                         &stride, &elapsed_ms) != 0) {
            coord->consecutive_losses++;
            uint32_t shrunk = coord->keys_per_dispatch / 8;
            if (shrunk < MIN_DISPATCH_KEYS) shrunk = MIN_DISPATCH_KEYS;
            coord->keys_per_dispatch = shrunk;

            if (coord->consecutive_losses > MAX_RECOVERY_ATTEMPTS) {
                if (coord->on_device_lost) {
                    coord->on_device_lost(false, "watchdog",
                                          coord->consecutive_losses,
                                          MAX_RECOVERY_ATTEMPTS,
                                          coord->user_data);
                }
                status = 1;
                break;
            }

            if (coord->on_device_lost) {
                coord->on_device_lost(true, "recovering",
                                      coord->consecutive_losses,
                                      MAX_RECOVERY_ATTEMPTS,
                                      coord->user_data);
            }

            if (recover_device(coord) != 0) {
                if (coord->on_device_lost) {
                    coord->on_device_lost(false, "recovery failed",
                                          coord->consecutive_losses,
                                          MAX_RECOVERY_ATTEMPTS,
                                          coord->user_data);
                }
                status = 1;
                break;
            }
            continue;
        }

        coord->consecutive_losses = 0;

        for (uint32_t i = 0; i < result.count; i++) {
            uint32_t thread_id = result.hits[i].thread_id;
            uint32_t key_offset = result.hits[i].key_offset;

            uint256_t priv;
            reconstruct_privkey(&chunk_start, stride, thread_id, key_offset, &priv);

            if (!privkey_in_range(&priv, &RANGE_START, &RANGE_END)) continue;

            uint8_t pkh[20];
            char address[64];
            if (compute_priv_pkh(&priv, pkh, address, sizeof(address)) != 0) {
                fprintf(stderr, "GPU hit could not be verified; stopping without advancing progress\n");
                status = 1; coord->running = false; break;
            }
            if (memcmp(pkh, TARGET_PKH_BYTES, sizeof(pkh)) != 0 ||
                strcmp(address, TARGET_ADDRESS) != 0) {
                char priv_hex[65];
                u256_to_hex(&priv, priv_hex, sizeof(priv_hex));
                fprintf(stderr,
                        "REJECTED a GPU hit: CPU re-derivation disagrees "
                        "(thread=%u offset=%u stride=%u priv=0x%s pkh=%02x%02x...)\n",
                        thread_id, key_offset, stride, priv_hex, pkh[0], pkh[1]);
                status = 1; coord->running = false; break;
            }

            char priv_hex[65];
            u256_to_hex(&priv, priv_hex, sizeof(priv_hex));

            printf("\n*** HIT FOUND ***\n");
            printf("Private key: 0x%s\n", priv_hex);
            printf("Address: %s\n", address);
            printf("Verified on CPU: YES\n");

            if (coord->on_hit) {
                uint8_t priv_bytes[32];
                priv_to_bytes_be(&priv, priv_bytes);
                coord->on_hit(priv_bytes, address, 1, coord->user_data);
            }

            coord->running = false;
            break;
        }

        if (!coord->running) break;

        uint64_t total_keys=requested;
        uint64_t covered=total_keys;
        if (schedule_advance(&progress,coord->shuffled,requested) != 0) {
            fprintf(stderr, "Failed to advance progress\n"); status = 1; break;
        }
        coord->total_checked += covered;

        double now = now_seconds();
        if (now - last_save >= PROGRESS_SAVE_SECONDS) {
            if (progress_save(&progress) != 0) {
                fprintf(stderr, "Failed to save search progress: %s\n", strerror(errno));
                status = 1; break;
            }
            last_save = now;
        }
        now=now_seconds();
        record_sample(coord, now, (now-wall_boundary)*1000.0, covered);
        wall_boundary=now;
        if(requested==coord->keys_per_dispatch)recalibrate(coord, elapsed_ms);

        if (now - last_report > 0.2) {
            double rate = current_rate(coord, now);
            if (coord->on_progress) {
                char chunk_hex[65];
                u256_to_hex(&chunk_start, chunk_hex, sizeof(chunk_hex));
                coord->on_progress(coord->total_checked, cumulative_start+coord->total_checked, rate,
                                   coord->keys_per_dispatch, chunk_hex,
                                   total_keys, coord->user_data);
            }
            last_report = now;
        }

        usleep(1000);
    }

    coord->running=false;
    if (progress_save(&progress) != 0) {
        fprintf(stderr, "Failed to save search progress: %s\n", strerror(errno));
        status = 1;
    }
    if (progress.next > progress.end) printf("\nEntire range completed.\n");
    progress_close(&progress);
    printf("\nSearch stopped. Total checked this session: %llu keys\n",
           (unsigned long long)coord->total_checked);
    return status;
}

/* ------------------------------------------------------------------ */
/* Synthetic GPU selftest                                             */
/* ------------------------------------------------------------------ */

static int gpu_test_case(coordinator_t *coord, const uint256_t *chunk,
                         const uint256_t *base_x, const uint256_t *base_y,
                         uint32_t desired_keys, uint32_t thread_id,
                         uint32_t key_offset,int expect_present) {
    partition_t expected_part;
    if (partition(desired_keys, &expected_part) != 0) return 1;

    uint256_t key;
    reconstruct_privkey(chunk, expected_part.keys_per_thread,
                        thread_id, key_offset, &key);

    uint256_t tx, ty;
    if (scalar_mul_cpu(&key, &tx, &ty) != 0) {
        fprintf(stderr, "GPU selftest: CPU scalar multiplication failed\n");
        return 1;
    }
    uint8_t pkh[20];
    uint32_t target[5];
    hash160_pubkey(&tx, &ty, pkh);
    pkh_to_words(pkh, target);

    printf("  S=%-3u t=%-5u off=%-3u ... ",
           expected_part.keys_per_thread, thread_id, key_offset);
    fflush(stdout);

    dispatch_result_t result;
    partition_t part;
    uint32_t stride;
    double elapsed_ms;
    if (run_dispatch(coord, base_x, base_y, target, desired_keys,
                     &result, &part, &stride, &elapsed_ms) != 0) {
        printf("DISPATCH ERROR\n");
        return 1;
    }

    int found = 0;
    for (uint32_t i = 0; i < result.count; i++) {
        uint256_t got;
        reconstruct_privkey(chunk, stride, result.hits[i].thread_id,
                            result.hits[i].key_offset, &got);
        if (memcmp(&got, &key, sizeof(got)) == 0) found = 1;
    }

    if (expect_present ? (found && result.count == 1) : (!found && result.count == 0)) {
        printf("ok (%u hit, %.1f ms)\n", result.count, elapsed_ms);
        return 0;
    }

    printf("FAIL (count=%u, expected %s)\n", result.count,expect_present?"one hit":"no hits");
    return 1;
}

int coordinator_selftest(int device_id) {
    coordinator_t *coord = NULL;
    if (coordinator_init(&coord, device_id) != 0) {
        fprintf(stderr, "GPU selftest: coordinator init failed\n");
        return 1;
    }

    printf("\nGPU pipeline selftest (chunk start 258)\n");

    uint256_t chunk, base_x, base_y;
    if (parse_hex_to_u256("102", &chunk) != 0 ||
        scalar_mul_cpu(&chunk, &base_x, &base_y) != 0) {
        fprintf(stderr, "GPU selftest: could not build chunk base pubkey\n");
        coordinator_cleanup(coord);
        return 1;
    }

    int fails = 0;
    const uint32_t desired_514 = WORKGROUP_SIZE * KEYS_PER_THREAD;
    const uint32_t desired_1 = WORKGROUP_SIZE;
    const uint32_t desired_129 = WORKGROUP_SIZE * (BATCH_HALF+1);
    const uint32_t desired_multi = 128u * WORKGROUP_SIZE * KEYS_PER_THREAD;

    /* Batch boundaries and ordinary offsets, S = 514. */
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_514, 0, 2, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_514, 0, BATCH_HALF+2, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_514, 0, KEYS_PER_THREAD-14, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_514, 0, KEYS_PER_THREAD-1, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_514, 1, 0, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_514, 1, 3, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_514, 37, BATCH_HALF, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_514, WORKGROUP_SIZE-1, 123, 1);

    /* The small-S path used by watchdog recovery. */
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_1, 0, 0, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_1, 42, 0, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_1, WORKGROUP_SIZE-1, 0, 1);

    /* S below BATCH_HALF but with the centre itself valid. */
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_129, WORKGROUP_SIZE-1, BATCH_HALF, 1);

    /* More than one workgroup, and a thread index needing offset-table bits above 6. */
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, desired_multi, 5000, KEYS_PER_THREAD-14, 1);

    /* Non-multiple dispatch: last thread has only one valid key. */
    const uint32_t tail_keys=WORKGROUP_SIZE+3;
    const uint32_t tail_thread=tail_keys/2; /* one block, two keys/thread */
    fails += gpu_test_case(coord,&chunk,&base_x,&base_y,tail_keys,tail_thread,0,1);
    fails += gpu_test_case(coord,&chunk,&base_x,&base_y,tail_keys,tail_thread,1,0);

    /* Mixed full-batch + partial-tail on the final thread (validates fast/tail transition). */
    const uint32_t mixed_keys = 2u * desired_514 - (BATCH_HALF + 1u);
    const uint32_t mixed_last_off = KEYS_PER_THREAD - (BATCH_HALF + 2u);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, mixed_keys, 2u * WORKGROUP_SIZE - 1u, mixed_last_off, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, mixed_keys, 2u * WORKGROUP_SIZE - 1u, mixed_last_off + 1u, 0);

    /* Single-key dispatch: exact exclusion boundary, no overrun into thread 1. */
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, 1, 0, 0, 1);
    fails += gpu_test_case(coord, &chunk, &base_x, &base_y, 1, 1, 0, 0);

    /* Real-range coordinates and the fully calibrated dispatch size. */
    printf("\nGPU pipeline selftest (chunk start 2^70)\n");
    uint256_t chunk_hi, base_hi_x, base_hi_y;
    if (parse_hex_to_u256("400000000000000000", &chunk_hi) != 0 ||
        scalar_mul_cpu(&chunk_hi, &base_hi_x, &base_hi_y) != 0) {
        fprintf(stderr, "GPU selftest: could not build high-chunk base pubkey\n");
        coordinator_cleanup(coord);
        return 1;
    }
    fails += gpu_test_case(coord, &chunk_hi, &base_hi_x, &base_hi_y,
                           desired_514, 0, 0, 1);
    fails += gpu_test_case(coord, &chunk_hi, &base_hi_x, &base_hi_y,
                           desired_514, 0, 2, 1);
    fails += gpu_test_case(coord, &chunk_hi, &base_hi_x, &base_hi_y,
                           MAX_KEYS_PER_DISPATCH, 0, 0, 1);
    {
        partition_t max_part;
        if (partition(MAX_KEYS_PER_DISPATCH, &max_part) == 0) {
            uint32_t tiles = split_tile_count(max_part.workgroups, SPLIT_BUFFER_KEYS,
                                              WORKGROUP_SIZE, max_part.keys_per_thread);
            if (tiles > 1u) {
                split_tile_t t0 = split_tile_at(max_part.workgroups, tiles, 0u, WORKGROUP_SIZE);
                split_tile_t t1 = split_tile_at(max_part.workgroups, tiles, 1u, WORKGROUP_SIZE);
                fails += gpu_test_case(coord, &chunk_hi, &base_hi_x, &base_hi_y,
                                       MAX_KEYS_PER_DISPATCH, t0.thread_count - 1u,
                                       max_part.keys_per_thread - 1u, 1);
                fails += gpu_test_case(coord, &chunk_hi, &base_hi_x, &base_hi_y,
                                       MAX_KEYS_PER_DISPATCH, t1.thread_start, 0u, 1);
            }
        }
    }
    fails += gpu_test_case(coord, &chunk_hi, &base_hi_x, &base_hi_y,
                           MAX_KEYS_PER_DISPATCH, (MAX_KEYS_PER_DISPATCH-1)/KEYS_PER_THREAD,
                           (MAX_KEYS_PER_DISPATCH-1)%KEYS_PER_THREAD, 1);
    fails += gpu_test_case(coord, &chunk_hi, &base_hi_x, &base_hi_y,
                           MAX_KEYS_PER_DISPATCH, MAX_KEYS_PER_DISPATCH/KEYS_PER_THREAD,
                           MAX_KEYS_PER_DISPATCH%KEYS_PER_THREAD, 0);

    coordinator_cleanup(coord);

    if (fails == 0) {
        printf("GPU pipeline selftest: all tests passed\n");
        return 0;
    }
    fprintf(stderr, "GPU pipeline selftest: %d failure(s)\n", fails);
    return 1;
}

/* A bounded synthetic pipeline benchmark; never advances the search cursor. */
int coordinator_benchmark(coordinator_t* coord,double seconds,uint32_t keys){
    if(!(seconds>0 && seconds<=30) || !keys || keys>MAX_KEYS_PER_DISPATCH)return 1;
    uint256_t chunk=RANGE_START,base_x,base_y,expected,tx,ty;
    chunk.limbs[0]=1;expected=chunk;expected.limbs[0]+=keys/2;
    if(scalar_mul_cpu(&chunk,&base_x,&base_y) || scalar_mul_cpu(&expected,&tx,&ty))return 1;
    unsigned char pkh[20];uint32_t target[5];hash160_pubkey(&tx,&ty,pkh);pkh_to_words(pkh,target);
    uint64_t checked=0;double begin=now_seconds();unsigned batches=0;
    while(now_seconds()-begin<seconds && !coord->stop_requested){
        dispatch_result_t result;partition_t part;uint32_t stride;double ms;
        if(run_dispatch(coord,&base_x,&base_y,target,keys,&result,&part,&stride,&ms))return 1;
        if(result.count!=1){fprintf(stderr,"Synthetic benchmark hit count mismatch\n");return 1;}
        uint256_t got;reconstruct_privkey(&chunk,stride,result.hits[0].thread_id,result.hits[0].key_offset,&got);
        if(memcmp(&got,&expected,sizeof(got))){fprintf(stderr,"Synthetic benchmark candidate mismatch\n");return 1;}
        checked+=keys;batches++;
    }
    if(!batches){fprintf(stderr,"Benchmark stopped before validating a batch\n");return 1;}
    double elapsed=now_seconds()-begin;
    printf("Synthetic benchmark: %u batches, %.3f seconds, %.2f Mkeys/s wall (including host transfers); no search progress advanced.\n",batches,elapsed,elapsed>0?checked/elapsed/1e6:0);
    return 0;
}
