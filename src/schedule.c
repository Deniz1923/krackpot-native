#include "schedule.h"
#include "chunk_order.h"
#include <string.h>

static __uint128_t eligible(const coverage_t *c,__uint128_t low,__uint128_t high) {
    if(low>high)return 0;
    __uint128_t n=high-low+1;
    for(size_t i=0;i<c->count;i++){
        if(c->ranges[i].end<low)continue;
        if(c->ranges[i].start>high)break;
        __uint128_t a=c->ranges[i].start>low?c->ranges[i].start:low;
        __uint128_t b=c->ranges[i].end<high?c->ranges[i].end:high;
        n-=b-a+1;
    }
    return n;
}
void count_decimal(__uint128_t value,char out[40]) {
    char reversed[40];unsigned n=0;
    do{reversed[n++]=(char)('0'+value%10);value/=10;}while(value);
    for(unsigned i=0;i<n;i++)out[i]=reversed[n-1-i];
    out[n]=0;
}
static int sparse_tested(const progress_t *p,const coverage_t *c,const chunk_order_t *o,__uint128_t *result) {
    uint64_t ids[128];unsigned used=0;__uint128_t cursor=p->next;
    while(cursor<=p->end){
        __uint128_t first,skipped,a,b;uint32_t count;
        int available=coverage_next(c,cursor,p->end,1,&first,&count,&skipped);
        if(available<0)return -1;
        if(!available)break;
        if(used==128)return 0;
        uint64_t id=(uint64_t)((first-p->start)>>p->chunk_bits);ids[used++]=id;
        chunk_order_bounds(o,id,&a,&b);cursor=b+1;
    }
    __uint128_t n=0;
    for(unsigned j=0;j<used;j++){
        uint64_t index=chunk_order_inverse(o,ids[j]);__uint128_t a,b;
        if(index>p->shuffle_index || (index==p->shuffle_index && !p->shuffle_offset))continue;
        chunk_order_bounds(o,ids[j],&a,&b);
        if(index==p->shuffle_index)b=a+p->shuffle_offset-1;
        if(a<p->next)a=p->next;
        n+=eligible(c,a,b);
    }
    *result=n;return 1;
}
int schedule_count_tested(const progress_t *p,const coverage_t *coverage,__uint128_t full_next,__uint128_t *total) {
    if(full_next<p->start || full_next>p->next || p->next>p->end+1)return -1;
    __uint128_t n=p->next>p->start?eligible(coverage,p->start,p->next-1):0;
    if(full_next>p->start)n+=(full_next-p->start)-eligible(coverage,p->start,full_next-1);
    if(p->shuffle_enabled && p->next<=p->end){
        chunk_order_t o;
        if(chunk_order_init(&o,p->start,p->end,p->chunk_bits,p->shuffle_seed)!=0 || p->shuffle_index>o.domain)return -1;
        __uint128_t sparse_total;
        int sparse=sparse_tested(p,coverage,&o,&sparse_total);
        if(sparse<0)return -1;
        if(sparse){*total=n+sparse_total;return 0;}
        int complement=p->shuffle_index>o.domain/2;
        __uint128_t random=0;
        uint64_t first=complement?p->shuffle_index:0,last=complement?o.domain:p->shuffle_index;
        for(uint64_t i=first;i<last;i++){
            uint64_t id=chunk_order_permute(&o,i);__uint128_t a,b;
            if(chunk_order_bounds(&o,id,&a,&b)!=0)continue;
            if(complement && i==p->shuffle_index)a+=p->shuffle_offset;
            if(a<p->next)a=p->next;
            random+=eligible(coverage,a,b);
        }
        if(complement)n+=eligible(coverage,p->next,p->end)-random;
        else{
            n+=random;
            if(p->shuffle_index<o.domain && p->shuffle_offset){
                uint64_t id=chunk_order_permute(&o,p->shuffle_index);__uint128_t a,b;
                if(chunk_order_bounds(&o,id,&a,&b)!=0)return -1;
                b=a+p->shuffle_offset-1;if(a<p->next)a=p->next;
                n+=eligible(coverage,a,b);
            }
        }
    }
    *total=n;return 0;
}

/* When exclusions/prefix leave few eligible chunks, use the inverse order to
 * jump directly to the next one. Enumerate chunk IDs, never individual keys. */
static int sparse_next(progress_t *p,const coverage_t *coverage,const chunk_order_t *order) {
    uint64_t ids[128];unsigned used=0;
    __uint128_t cursor=p->next;
    while(cursor<=p->end){
        __uint128_t first,skipped;uint32_t count;
        int available=coverage_next(coverage,cursor,p->end,1,&first,&count,&skipped);
        if(available<0)return -1;
        if(!available)break;
        if(used==128)return 0; /* Dense range: normal traversal is cheaper. */
        uint64_t id=(uint64_t)((first-p->start)>>p->chunk_bits);
        ids[used++]=id;
        __uint128_t start,end;chunk_order_bounds(order,id,&start,&end);cursor=end+1;
    }
    uint64_t best=order->domain;
    for(unsigned i=0;i<used;i++){
        uint64_t index=chunk_order_inverse(order,ids[i]);
        if(index<p->shuffle_index)continue;
        __uint128_t start,end,first,skipped;uint32_t count;
        chunk_order_bounds(order,ids[i],&start,&end);
        __uint128_t next=start+(index==p->shuffle_index?p->shuffle_offset:0);
        if(next<p->next)next=p->next;
        if(coverage_next(coverage,next,end,1,&first,&count,&skipped)>0 && index<best)best=index;
    }
    if(best!=p->shuffle_index){p->shuffle_index=best;p->shuffle_offset=0;}
    return 1;
}

static void sparse_sequential(progress_t *p,const coverage_t *coverage,const chunk_order_t *order,scheduled_work_t *work) {
    if(order->domain-p->shuffle_index>128)return;
    __uint128_t best=p->end+1;
    for(uint64_t index=p->shuffle_index;index<order->domain;index++){
        uint64_t id=chunk_order_permute(order,index);
        if(id>=order->count)continue;
        __uint128_t start,end,first,skipped;uint32_t count;
        chunk_order_bounds(order,id,&start,&end);
        __uint128_t next=start+(index==p->shuffle_index?p->shuffle_offset:0);
        if(next<p->next)next=p->next;
        if(coverage_next(coverage,next,end,1,&first,&count,&skipped)>0 && first<best)best=first;
    }
    work->saved+=best-p->next;p->next=best;
}

int schedule_next(progress_t *p,const coverage_t *coverage,int shuffled,uint32_t limit,scheduled_work_t *work) {
    memset(work,0,sizeof(*work));
    if(!limit || p->next<p->start || p->next>p->end+1 || (shuffled && !p->shuffle_enabled))return -1;
    chunk_order_t order;
    if(p->shuffle_enabled && chunk_order_init(&order,p->start,p->end,p->chunk_bits,p->shuffle_seed)!=0)return -1;
    /* Complete large fully excluded ranges without enumerating their chunks. */
    __uint128_t first,excluded;uint32_t count;
    int any=coverage_next(coverage,p->next,p->end,1,&first,&count,&excluded);
    if(any<0)return -1;
    if(!any || (p->shuffle_enabled && p->shuffle_index==order.domain)){
        work->excluded=excluded;p->next=p->end+1;
        if(p->shuffle_enabled){p->shuffle_index=order.domain;p->shuffle_offset=0;}
        return 0;
    }
    if(shuffled){
        int sparse=sparse_next(p,coverage,&order);if(sparse<0)return -1;
        unsigned scanned=0;
        while(p->shuffle_index<order.domain && scanned++<4096){
            uint64_t id=chunk_order_permute(&order,p->shuffle_index);
            if(id>=order.count){p->shuffle_index++;p->shuffle_offset=0;continue;}
            __uint128_t start,end;chunk_order_bounds(&order,id,&start,&end);
            __uint128_t cursor=start+p->shuffle_offset;
            if(cursor<p->next){
                __uint128_t next=p->next<end+1?p->next:end+1;
                work->saved+=next-cursor;cursor=next;p->shuffle_offset=(uint64_t)(cursor-start);
            }
            if(cursor>end){p->shuffle_index++;p->shuffle_offset=0;continue;}
            __uint128_t next,skipped;
            int available=coverage_next(coverage,cursor,end,limit,&next,&work->count,&skipped);
            if(available<0)return -1;
            work->excluded+=skipped;p->shuffle_offset=(uint64_t)(next-start);
            if(available){work->start=next;return 1;}
            p->shuffle_index++;p->shuffle_offset=0;
        }
        if(p->shuffle_index<order.domain)return SCHEDULE_YIELD;
        p->next=p->end+1;return 0;
    }
    if(p->shuffle_enabled)sparse_sequential(p,coverage,&order,work);
    unsigned scanned=0;
    while(p->next<=p->end && scanned++<4096){
        __uint128_t end=p->end;
        if(p->shuffle_enabled){
            uint64_t id=(uint64_t)((p->next-p->start)>>p->chunk_bits);
            __uint128_t start;chunk_order_bounds(&order,id,&start,&end);
            uint64_t index=chunk_order_inverse(&order,id);
            __uint128_t covered=start;
            if(index<p->shuffle_index)covered=end+1;
            else if(index==p->shuffle_index)covered=start+p->shuffle_offset;
            if(p->next<covered){work->saved+=covered-p->next;p->next=covered;continue;}
        }
        __uint128_t next,skipped;
        int available=coverage_next(coverage,p->next,end,limit,&next,&work->count,&skipped);
        if(available<0)return -1;
        work->excluded+=skipped;p->next=next;
        if(available){work->start=next;return 1;}
    }
    return p->next<=p->end?SCHEDULE_YIELD:0;
}

int schedule_advance(progress_t *p,int shuffled,uint32_t count) {
    if(!count)return -1;
    if(!shuffled)return progress_advance(p,count);
    chunk_order_t order;__uint128_t start,end;
    if(!p->shuffle_enabled || chunk_order_init(&order,p->start,p->end,p->chunk_bits,p->shuffle_seed)!=0 || p->shuffle_index>=order.domain)return -1;
    uint64_t id=chunk_order_permute(&order,p->shuffle_index);
    if(chunk_order_bounds(&order,id,&start,&end)!=0 || p->shuffle_offset>end-start+1 || count>end-start+1-p->shuffle_offset)return -1;
    p->shuffle_offset+=count;
    return 0;
}
