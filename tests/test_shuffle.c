#include "chunk_order.h"
#include "schedule.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void permutation_properties(void) {
    unsigned char seed[32]={0};
    for(unsigned bits=1;bits<=12;bits++)for(unsigned s=0;s<3;s++){
        seed[0]=(unsigned char)s;
        chunk_order_t order;
        assert(chunk_order_init(&order,0,((__uint128_t)1<<(bits+1))-1,1,seed)==0);
        unsigned char *seen=calloc(order.domain,1);assert(seen);
        for(uint64_t i=0;i<order.domain;i++){
            uint64_t id=chunk_order_permute(&order,i);
            assert(id<order.domain && !seen[id]);seen[id]=1;
            assert(chunk_order_inverse(&order,id)==i);
        }
        free(seen);
    }
    chunk_order_t full;
    assert(chunk_order_init(&full,(__uint128_t)1<<70,((__uint128_t)1<<71)-1,32,seed)==0);
    assert(full.count==(UINT64_C(1)<<38) && full.domain==full.count);
    for(uint64_t i=0;i<1000;i++)assert(chunk_order_inverse(&full,chunk_order_permute(&full,i))==i);
    assert(chunk_order_init(&full,10,9,32,seed)<0);
    assert(chunk_order_init(&full,0,100,0,seed)<0);
}

static void walk(int alternating,unsigned length,unsigned chunk_bits) {
    char dir[]="/tmp/krackpot-shuffle-XXXXXX";assert(mkdtemp(dir));
    char file[256],lock[280];snprintf(file,sizeof(file),"%s/progress",dir);
    const __uint128_t base=(__uint128_t)1<<70;
    unsigned char policy[32]={4};
    progress_t p;
    assert(progress_open_policy(&p,file,base,base+length-1,policy)==0);
    unsigned prefix=length<9?1:9;
    assert(progress_advance(&p,prefix)==0);
    assert(progress_save(&p)==0);progress_close(&p);
    assert(progress_open_policy(&p,file,base,base+length-1,policy)==0);
    assert(progress_enable_shuffle(&p,chunk_bits)==1);
    memset(p.shuffle_seed,0x42,32);
    excluded_range_t interval={base+length/3,base+length/2};
    coverage_t coverage={.ranges=&interval,.count=1};
    unsigned char *seen=calloc(length,1);assert(seen);
    for(unsigned i=0;i<prefix;i++)seen[i]=1;
    unsigned steps=0;int shuffled=1;
    for(;;){
        if(alternating)shuffled=(steps/3)%2;
        scheduled_work_t work;
        int available=schedule_next(&p,&coverage,shuffled,1+steps%19,&work);
        assert(available>=0);
        if(!available)break;
        assert(work.count>0 && work.start>=base && work.start+work.count<=base+length);
        for(unsigned j=0;j<work.count;j++){
            unsigned offset=(unsigned)(work.start-base)+j;
            assert(!seen[offset]);
            assert(base+offset<interval.start || base+offset>interval.end);
            seen[offset]=1;
        }
        assert(schedule_advance(&p,shuffled,work.count)==0);
        __uint128_t total;
        assert(schedule_count_tested(&p,&coverage,p.start+prefix,&total)==0);
        unsigned expected=0;for(unsigned k=0;k<length;k++)expected+=seen[k];
        assert(total==expected);
        assert(++steps<length+100);
        /* Persist and resume partial chunks, both traversal directions. */
        if(steps%2==0){
            uint64_t index=p.shuffle_index,offset=p.shuffle_offset;
            unsigned char seed[32];memcpy(seed,p.shuffle_seed,32);
            assert(progress_save(&p)==0);progress_close(&p);
            assert(progress_open_policy(&p,file,base,base+length-1,policy)==0);
            assert(p.shuffle_enabled && p.shuffle_index==index && p.shuffle_offset==offset);
            assert(memcmp(seed,p.shuffle_seed,32)==0);
            assert(progress_enable_shuffle(&p,chunk_bits)==0);
        }
    }
    for(unsigned i=0;i<length;i++)assert(seen[i] || (base+i>=interval.start && base+i<=interval.end));
    scheduled_work_t work;
    assert(schedule_next(&p,&coverage,!shuffled,7,&work)==0);
    assert(progress_save(&p)==0);progress_close(&p);
    free(seen);unlink(file);snprintf(lock,sizeof(lock),"%s.lock",file);unlink(lock);assert(rmdir(dir)==0);
}

static void fully_excluded(void) {
    progress_t p={.start=(__uint128_t)1<<70,.end=((__uint128_t)1<<71)-1};p.next=p.start;
    assert(progress_enable_shuffle(&p,32)==1);
    excluded_range_t all={p.start,p.end};coverage_t coverage={.ranges=&all,.count=1};
    scheduled_work_t work;
    assert(schedule_next(&p,&coverage,1,100,&work)==0);
    assert(p.next==p.end+1);
}

static void checkpoint_integrity(void) {
    char dir[]="/tmp/krackpot-shuffle-integrity-XXXXXX";assert(mkdtemp(dir));
    char file[256],lock[280];snprintf(file,sizeof(file),"%s/state",dir);
    progress_t p;
    assert(progress_open(&p,file,1000,1512)==0);
    assert(progress_advance(&p,7)==0 && progress_save(&p)==0);
    progress_close(&p);
    assert(progress_open(&p,file,1000,1512)==0 && p.next==1007 && !p.shuffle_enabled);
    assert(progress_enable_shuffle(&p,4)==1 && progress_save(&p)==0);
    unsigned char seed[32];memcpy(seed,p.shuffle_seed,32);
    scheduled_work_t work;coverage_t empty={0};
    assert(schedule_next(&p,&empty,1,1,&work)==1);
    __uint128_t candidate=work.start;
    assert(schedule_advance(&p,1,work.count)==0);
    /* An unsaved dispatch is repeated after a crash, using the same seed. */
    progress_close(&p);
    assert(progress_open(&p,file,1000,1512)==0 && p.next==1007);
    assert(memcmp(seed,p.shuffle_seed,32)==0);
    assert(schedule_next(&p,&empty,1,1,&work)==1 && work.start==candidate);
    assert(schedule_advance(&p,1,1)==0 && progress_save(&p)==0);
    chunk_order_t order;assert(chunk_order_init(&order,p.start,p.end,p.chunk_bits,p.shuffle_seed)==0);
    uint64_t saved_index=p.shuffle_index,saved_offset=p.shuffle_offset;
    p.shuffle_index=order.domain+1;assert(progress_save(&p)!=0);p.shuffle_index=saved_index;
    p.shuffle_offset=UINT64_MAX;assert(progress_save(&p)!=0);p.shuffle_offset=saved_offset;
    progress_close(&p);
    FILE *f=fopen(file,"r");assert(f);char original[2048];size_t size=fread(original,1,sizeof(original)-1,f);fclose(f);
    assert(size>0);original[size]=0;
    /* Corrupt each V3 field, preserving every other field/checksum. */
    for(unsigned line=1;line<=9;line++){
        char changed[2048];memcpy(changed,original,size+1);char *at=changed;
        for(unsigned i=0;i<line;i++){at=strchr(at,'\n');assert(at);at++;}
        assert(*at && *at!='\n');*at=*at=='0'?'1':'0';
        f=fopen(file,"w");assert(f);assert(fwrite(changed,1,size,f)==size);assert(fclose(f)==0);
        unsigned char policy[32]={0};assert(progress_open_policy(&p,file,1000,1512,policy)!=0);
    }
    f=fopen(file,"w");assert(f);assert(fwrite(original,1,size,f)==size);assert(fclose(f)==0);
    assert(progress_open(&p,file,1000,1512)==0 && p.shuffle_index==saved_index && p.shuffle_offset==saved_offset);
    progress_close(&p);unlink(file);snprintf(lock,sizeof(lock),"%s.lock",file);unlink(lock);assert(rmdir(dir)==0);
}

static void sparse_remaining_work(void) {
    progress_t p={.start=(__uint128_t)1<<70,.end=((__uint128_t)1<<71)-1};p.next=p.start;
    assert(progress_enable_shuffle(&p,32)==1);memset(p.shuffle_seed,0,32);
    p.next=p.end-(((__uint128_t)1<<32)-1);
    coverage_t empty={0};scheduled_work_t work;
    assert(schedule_next(&p,&empty,1,17,&work)==1 && work.start==p.next && work.count==17);
    assert(p.shuffle_index==UINT64_C(83000651753));
    __uint128_t counted;
    assert(schedule_count_tested(&p,&empty,p.start,&counted)==0 && counted==p.next-p.start);
    /* Same sparse work through exclusions, with no sequential prefix. */
    p.next=p.start;p.shuffle_index=0;p.shuffle_offset=0;
    excluded_range_t before_last={p.start,p.end-((__uint128_t)1<<32)};
    coverage_t excluded={.ranges=&before_last,.count=1};
    assert(schedule_next(&p,&excluded,1,17,&work)==1 && work.start==before_last.end+1);
    /* Opposite direction: all but the last shuffled slot already completed. */
    chunk_order_t order;assert(chunk_order_init(&order,p.start,p.end,32,p.shuffle_seed)==0);
    p.next=p.start;p.shuffle_index=order.domain-1;p.shuffle_offset=0;
    assert(schedule_next(&p,&empty,0,17,&work)==1 && work.count==17);
    assert(chunk_order_inverse(&order,(uint64_t)((work.start-p.start)>>32))==order.domain-1);
    /* A larger sparse suffix yields control rather than blocking indefinitely. */
    p.next=p.end-(((__uint128_t)129<<32)-1);p.shuffle_index=0;p.shuffle_offset=0;
    assert(schedule_next(&p,&empty,1,17,&work)==SCHEDULE_YIELD);
    assert(p.shuffle_index==4096 && work.count==0);
}

int main(void) {
    char decimal[40];count_decimal((__uint128_t)1<<70,decimal);
    assert(strcmp(decimal,"1180591620717411303424")==0);
    count_decimal(0,decimal);assert(strcmp(decimal,"0")==0);
    permutation_properties();
    for(unsigned n=3;n<=513;n+=17)for(unsigned b=1;b<=6;b++){
        walk(0,n,b);walk(1,n,b);
    }
    fully_excluded();
    checkpoint_integrity();
    sparse_remaining_work();
    puts("chunk permutation, exclusion, resume and mixed-order properties passed");
    return 0;
}
