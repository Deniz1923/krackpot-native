#include "coverage.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(void){
 char name[]="/tmp/krackpot-coverage-XXXXXX";int fd=mkstemp(name);assert(fd>=0);FILE* f=fdopen(fd,"w");assert(f);
 fputs("# inclusive hex intervals\n6b 6d\n66 68\n68 6a\n",f);fclose(f);
 coverage_t c;assert(coverage_load(&c,name,100,119)==0);assert(c.count==1);
 __uint128_t cursor=100,start,skipped;uint32_t count;
 assert(coverage_next(&c,cursor,119,64,&start,&count,&skipped)==1 && start==100 && count==2 && skipped==0);
 cursor=start+count;
 assert(coverage_next(&c,cursor,119,64,&start,&count,&skipped)==1 && start==110 && count==10 && skipped==8);
 assert(coverage_next(&c,120,119,64,&start,&count,&skipped)==0);
 for(unsigned limit=1;limit<=64;limit++){
  unsigned visits[20]={0};__uint128_t current=100;
  while(coverage_next(&c,current,119,limit,&start,&count,&skipped)>0){
   assert(count>0 && count<=limit);
   for(unsigned i=0;i<count;i++){assert(start+i>=100 && start+i<=119);visits[(unsigned)(start+i-100)]++;}
   current=start+count;
  }
  for(unsigned i=0;i<20;i++)assert(visits[i]==((i>=2 && i<=9)?0:1));
 }
 unsigned char first[32];coverage_digest(&c,first);coverage_free(&c);
 f=fopen(name,"w");assert(f);fputs("66 6d\n",f);fclose(f);
 assert(coverage_load(&c,name,100,119)==0);unsigned char second[32];coverage_digest(&c,second);assert(memcmp(first,second,32)==0);coverage_free(&c);
 f=fopen(name,"w");assert(f);fputs("6d 66\n",f);fclose(f);assert(coverage_load(&c,name,100,119)!=0);
 f=fopen(name,"w");assert(f);fputs("66zz 6d\n",f);fclose(f);assert(coverage_load(&c,name,100,119)!=0);
 f=fopen(name,"w");assert(f);fputs("0 1000\n",f);fclose(f);assert(coverage_load(&c,name,100,119)!=0);
 __uint128_t parsed;assert(coverage_parse_hex("0x400000000000000000",&parsed)==0 && parsed==((__uint128_t)1<<70));assert(coverage_parse_hex("12junk",&parsed)!=0);
 unlink(name);puts("coverage merging, exact boundaries, stable manifest and strict validation passed");
}
