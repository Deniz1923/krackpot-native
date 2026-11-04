#ifndef KRACKPOT_COVERAGE_H
#define KRACKPOT_COVERAGE_H
#include <stddef.h>
#include <stdint.h>
typedef struct { __uint128_t start,end; } excluded_range_t;
typedef struct { excluded_range_t* ranges;size_t count; } coverage_t;
int coverage_parse_hex(const char* text,__uint128_t* value);
int coverage_load(coverage_t* coverage,const char* path,__uint128_t low,__uint128_t high);
void coverage_free(coverage_t* coverage);
int coverage_digest(const coverage_t* coverage,unsigned char digest[32]);
int coverage_next(const coverage_t* coverage,__uint128_t cursor,__uint128_t end,uint32_t limit,
                  __uint128_t* start,uint32_t* count,__uint128_t* skipped);
#endif
