#ifndef KRACKPOT_PROGRESS_H
#define KRACKPOT_PROGRESS_H

#include <stdint.h>
#include <limits.h>

typedef struct {
    __uint128_t start, end, next;
    int lock_fd;
    unsigned char policy[32];
    int shuffle_enabled;
    unsigned chunk_bits;
    unsigned char shuffle_seed[32];
    uint64_t shuffle_index,shuffle_offset;
    char path[PATH_MAX];
} progress_t;

int progress_open(progress_t *p, const char *path, __uint128_t start, __uint128_t end);
int progress_open_existing(progress_t *p,const char *path,__uint128_t start,__uint128_t end);
int progress_open_policy(progress_t *p, const char *path, __uint128_t start, __uint128_t end, const unsigned char policy[32]);
/* Import only an existing no-exclusion cursor with identical bounds into a
 * nonempty policy. Never rewrite the source or move the target backward.
 * Both files are locked. Returns 1 if advanced, 0 if unchanged, -1 on error. */
int progress_import_full(const char *source, const char *target, __uint128_t start,
                         __uint128_t end, const unsigned char policy[32], __uint128_t *next);
int progress_advance(progress_t *p, uint64_t checked);
/* Adds persistent chunk history; 1 newly enabled, 0 already enabled, -1 error. */
int progress_enable_shuffle(progress_t *p,unsigned chunk_bits);
int progress_save(const progress_t *p);
void progress_close(progress_t *p);
#endif
