/* Bitmap oracle independent of the persisted cursor/permutation representation. */
#include "schedule.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint64_t random_state=1728;
static unsigned random_value(void){
    random_state^=random_state<<13;random_state^=random_state>>7;random_state^=random_state<<17;
    return (unsigned)random_state;
}
int main(int argc,char **argv){
    unsigned trials=60;
    if(argc==2 && strcmp(argv[1],"--full")==0)trials=600;
    else if(argc!=1){fprintf(stderr,"Usage: test_checkpoint_model [--full]\n");return 2;}
    char dir[]="/tmp/krackpot-checkpoint-model-XXXXXX";assert(mkdtemp(dir));
    char path[256],lock[280];snprintf(path,sizeof(path),"%s/state",dir);
    unsigned long batches=0,restarts=0;
    for(unsigned trial=0;trial<trials;trial++){
        unsigned length=1+random_value()%5000,bits=1+random_value()%10,prefix=random_value()%(length+1);
        __uint128_t base=((__uint128_t)1<<70)+(random_value()%1000);
        unsigned char seen[5000]={0},durable[5000]={0},excluded[5000]={0};
        for(unsigned i=0;i<prefix;i++)seen[i]=durable[i]=1;
        for(unsigned i=0;i<length;i++)excluded[i]=(trial%23==0 || random_value()%5==0);
        excluded_range_t ranges[5000];coverage_t coverage={.ranges=ranges};
        for(unsigned i=0;i<length;i++)if(excluded[i]){
            unsigned first=i;while(i+1<length && excluded[i+1])i++;
            ranges[coverage.count++]=(excluded_range_t){base+first,base+i};
        }
        unsigned char policy[32];assert(coverage_digest(&coverage,policy)==0);
        progress_t p;assert(progress_open_policy(&p,path,base,base+length-1,policy)==0);
        p.next=base+prefix;p.shuffle_enabled=1;p.chunk_bits=bits;
        for(unsigned i=0;i<32;i++)p.shuffle_seed[i]=(unsigned char)random_value();
        assert(progress_save(&p)==0);
        unsigned steps=0;
        for(;;){
            int mode=random_value()%2;uint32_t limit=1+random_value()%97;scheduled_work_t work;
            int available=schedule_next(&p,&coverage,mode,limit,&work);assert(available>=0);
            if(!available)break;
            if(available==SCHEDULE_YIELD)continue;
            if(steps%13==6){
                /* Failed dispatch: asking again before advance must retry it. */
                scheduled_work_t retry;assert(schedule_next(&p,&coverage,mode,limit,&retry)==1);
                assert(retry.start==work.start && retry.count==work.count);
            }
            for(unsigned j=0;j<work.count;j++){
                unsigned key=(unsigned)(work.start-base)+j;
                assert(key<length && !seen[key] && !excluded[key]);seen[key]=1;
            }
            assert(schedule_advance(&p,mode,work.count)==0);batches++;
            __uint128_t total;assert(schedule_count_tested(&p,&coverage,base+prefix,&total)==0);
            unsigned expected=0;for(unsigned i=0;i<length;i++)expected+=seen[i];assert(total==expected);
            assert(++steps<length*4+100);
            if(steps%17==0){
                assert(progress_save(&p)==0);memcpy(durable,seen,length);
                progress_close(&p);assert(progress_open_policy(&p,path,base,base+length-1,policy)==0);restarts++;
            }else if(steps%23==0){
                /* Crash: only unsaved work may repeat; persisted work may not. */
                progress_close(&p);memcpy(seen,durable,length);
                assert(progress_open_policy(&p,path,base,base+length-1,policy)==0);restarts++;
            }
        }
        for(unsigned i=0;i<length;i++)assert(seen[i] || excluded[i]);
        assert(progress_save(&p)==0);progress_close(&p);
        assert(progress_open_policy(&p,path,base,base+length-1,policy)==0);
        scheduled_work_t work;assert(schedule_next(&p,&coverage,random_value()%2,31,&work)==0);
        progress_close(&p);unlink(path);
    }
    snprintf(lock,sizeof(lock),"%s.lock",path);unlink(lock);assert(rmdir(dir)==0);
    printf("%u bitmap-oracle checkpoint walks: %lu batches, %lu save/crash restarts; no missed or repeated committed keys\n",trials,batches,restarts);
    return 0;
}
