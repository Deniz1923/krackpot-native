#ifndef KRACKPOT_CHUNK_ORDER_H
#define KRACKPOT_CHUNK_ORDER_H
#include <stdint.h>

#define DEFAULT_CHUNK_BITS 32
typedef struct {
    __uint128_t start,end;
    uint64_t count,domain;
    unsigned chunk_bits,half_bits;
    unsigned char seed[32];
} chunk_order_t;

int chunk_order_init(chunk_order_t *order,__uint128_t start,__uint128_t end,
                     unsigned chunk_bits,const unsigned char seed[32]);
uint64_t chunk_order_permute(const chunk_order_t *order,uint64_t index);
uint64_t chunk_order_inverse(const chunk_order_t *order,uint64_t id);
int chunk_order_bounds(const chunk_order_t *order,uint64_t id,__uint128_t *start,__uint128_t *end);
#endif
