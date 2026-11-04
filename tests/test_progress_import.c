#include "progress.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void) {
    char dir[]="/tmp/krackpot-import-XXXXXX";
    assert(mkdtemp(dir));
    char source[256],target[256],fresh[256],missing[256],lock[300];
    snprintf(source,sizeof(source),"%s/full",dir);
    snprintf(target,sizeof(target),"%s/excluded",dir);
    snprintf(fresh,sizeof(fresh),"%s/fresh",dir);
    snprintf(missing,sizeof(missing),"%s/missing",dir);
    unsigned char policy[32]={1},changed[32]={2},empty[32]={0};
    progress_t p;
    __uint128_t next=0;
    assert(progress_open(&p,source,100,199)==0);
    assert(progress_advance(&p,3)==0 && progress_save(&p)==0);
    progress_close(&p);
    assert(progress_import_full(source,target,100,199,policy,&next)==1 && next==103);
    assert(progress_open_policy(&p,target,100,199,policy)==0 && p.next==103);
    assert(progress_enable_shuffle(&p,2)==1);
    memset(p.shuffle_seed,0x5a,32);p.shuffle_index=1;p.shuffle_offset=0;
    assert(progress_save(&p)==0);
    assert(progress_advance(&p,2)==0 && progress_save(&p)==0);
    progress_close(&p);
    assert(progress_import_full(source,target,100,199,policy,&next)==0 && next==105);
    assert(progress_open(&p,source,100,199)==0 && p.next==103);
    assert(progress_advance(&p,4)==0 && progress_save(&p)==0);
    /* Do not import from an actively held full-range cursor. */
    assert(progress_import_full(source,target,100,199,policy,&next)<0);
    progress_close(&p);
    assert(progress_import_full(source,target,100,199,policy,&next)==1 && next==107);
    assert(progress_open_policy(&p,target,100,199,policy)==0 && p.next==107);
    assert(p.shuffle_enabled && p.shuffle_index==1 && p.shuffle_offset==0 && p.shuffle_seed[0]==0x5a);
    progress_close(&p);
    assert(progress_import_full(source,fresh,100,199,empty,&next)<0);
    assert(access(fresh,F_OK)!=0);
    /* Policy mismatch and reverse migration never bypass the existing checks. */
    assert(progress_import_full(source,target,100,199,changed,&next)<0);
    assert(progress_import_full(target,fresh,100,199,policy,&next)<0);
    assert(access(fresh,F_OK)!=0);
    assert(progress_import_full(source,fresh,100,198,policy,&next)<0);
    assert(access(fresh,F_OK)!=0);
    assert(progress_import_full(missing,fresh,100,199,policy,&next)<0);
    assert(access(missing,F_OK)!=0 && access(fresh,F_OK)!=0);
    assert(progress_import_full(source,source,100,199,policy,&next)<0);
    /* A held destination is not replaced. */
    assert(progress_open_policy(&p,target,100,199,policy)==0 && p.next==107);
    assert(progress_import_full(source,target,100,199,policy,&next)<0);
    progress_close(&p);
    assert(progress_open(&p,source,100,199)==0 && p.next==107);
    assert(progress_advance(&p,1000)==0 && p.next==200 && progress_save(&p)==0);
    progress_close(&p);
    assert(progress_import_full(source,target,100,199,policy,&next)==1 && next==200);
    assert(progress_open_policy(&p,target,100,199,policy)==0 && p.next==200);
    progress_close(&p);
    assert(progress_open(&p,source,100,199)==0);
    assert(progress_enable_shuffle(&p,2)==1 && progress_save(&p)==0);
    progress_close(&p);
    assert(progress_import_full(source,target,100,199,policy,&next)<0);
    FILE *f=fopen(source,"w");assert(f);fputs("corrupt\n",f);fclose(f);
    assert(progress_import_full(source,target,100,199,policy,&next)<0);
    assert(progress_open_policy(&p,target,100,199,policy)==0 && p.next==200);
    progress_close(&p);
    assert(progress_import_full(source,fresh,100,199,policy,&next)<0);
    assert(access(fresh,F_OK)!=0);
    const char *paths[]={source,target,fresh,missing};
    for(unsigned i=0;i<4;i++){
        unlink(paths[i]);snprintf(lock,sizeof(lock),"%s.lock",paths[i]);unlink(lock);
    }
    assert(rmdir(dir)==0);
    puts("one-way progress import tests passed");
    return 0;
}
