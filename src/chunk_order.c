#include "chunk_order.h"
#include "hash_cpu.h"
#include <string.h>

int chunk_order_init(chunk_order_t *o,__uint128_t start,__uint128_t end,
                     unsigned chunk_bits,const unsigned char seed[32]) {
    if(start>end || end==~(__uint128_t)0 || chunk_bits<1 || chunk_bits>40)return -1;
    __uint128_t count=((end-start)>>chunk_bits)+1;
    if(count>((__uint128_t)1<<62))return -1;
    memset(o,0,sizeof(*o));o->start=start;o->end=end;o->chunk_bits=chunk_bits;
    o->count=(uint64_t)count;o->domain=1;
    unsigned bits=0;
    while(o->domain<o->count){o->domain<<=1;bits++;}
    if(bits&1){o->domain<<=1;bits++;}
    o->half_bits=bits/2;memcpy(o->seed,seed,32);
    return 0;
}

static uint64_t round_function(const chunk_order_t *o,unsigned round,uint64_t right) {
    unsigned char input[42],hash[32];memcpy(input,o->seed,32);
    input[32]=(unsigned char)o->half_bits;input[33]=(unsigned char)round;
    for(unsigned j=0;j<8;j++)input[34+j]=(unsigned char)(right>>(8*(7-j)));
    sha256_cpu(input,sizeof(input),hash);
    uint64_t value=0;for(unsigned j=0;j<8;j++)value=(value<<8)|hash[j];
    return value&((UINT64_C(1)<<o->half_bits)-1);
}

uint64_t chunk_order_permute(const chunk_order_t *o,uint64_t index) {
    if(!o->half_bits)return 0;
    uint64_t mask=(UINT64_C(1)<<o->half_bits)-1;
    uint64_t left=index>>o->half_bits,right=index&mask;
    for(unsigned round=0;round<8;round++){
        uint64_t next=left^round_function(o,round,right);left=right;right=next;
    }
    return (left<<o->half_bits)|right;
}

uint64_t chunk_order_inverse(const chunk_order_t *o,uint64_t id) {
    if(!o->half_bits)return 0;
    uint64_t mask=(UINT64_C(1)<<o->half_bits)-1;
    uint64_t left=id>>o->half_bits,right=id&mask;
    for(unsigned round=8;round>0;round--){
        uint64_t previous=right^round_function(o,round-1,left);right=left;left=previous;
    }
    return (left<<o->half_bits)|right;
}

int chunk_order_bounds(const chunk_order_t *o,uint64_t id,__uint128_t *start,__uint128_t *end) {
    if(id>=o->count)return -1;
    *start=o->start+((__uint128_t)id<<o->chunk_bits);
    __uint128_t remaining=o->end-*start;
    uint64_t size=UINT64_C(1)<<o->chunk_bits;
    *end=remaining<size-1?o->end:*start+size-1;
    return 0;
}
