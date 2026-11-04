#ifndef KRACKPOT_SCHEDULE_H
#define KRACKPOT_SCHEDULE_H
#include "progress.h"
#include "coverage.h"
typedef struct {
    __uint128_t start,excluded,saved;
    uint32_t count;
} scheduled_work_t;
/* Return control after a bounded scan so stop/save requests remain responsive. */
#define SCHEDULE_YIELD 2
int schedule_next(progress_t *p,const coverage_t *coverage,int shuffled,uint32_t limit,scheduled_work_t *work);
int schedule_advance(progress_t *p,int shuffled,uint32_t count);
int schedule_count_tested(const progress_t *p,const coverage_t *coverage,__uint128_t full_next,__uint128_t *total);
void count_decimal(__uint128_t value,char out[40]);
#endif
