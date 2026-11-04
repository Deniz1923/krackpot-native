#include "coverage.h"
#include "hash_cpu.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int coverage_parse_hex(const char* text,__uint128_t* value){
 if(!text || !value)return -1;
 if(text[0]=='0' && (text[1]=='x' || text[1]=='X'))text+=2;
 size_t length=strlen(text);if(!length || length>32)return -1;
 __uint128_t n=0;
 for(size_t i=0;i<length;i++){
  unsigned char ch=(unsigned char)text[i];unsigned digit;
  if(ch>='0' && ch<='9')digit=ch-'0';
  else if(ch>='a' && ch<='f')digit=ch-'a'+10;
  else if(ch>='A' && ch<='F')digit=ch-'A'+10;
  else return -1;
  n=(n<<4)|digit;
 }
 *value=n;return 0;
}
void coverage_free(coverage_t* c){free(c->ranges);c->ranges=NULL;c->count=0;}
static int compare(const void* x,const void* y){
 const excluded_range_t* a=x;const excluded_range_t* b=y;
 if(a->start<b->start)return -1;
 if(a->start>b->start)return 1;
 return (a->end>b->end)-(a->end<b->end);
}
int coverage_load(coverage_t* c,const char* path,__uint128_t low,__uint128_t high){
 memset(c,0,sizeof(*c));if(low>high || high==~(__uint128_t)0)return -1;
 if(!path)return 0;
 FILE* file=fopen(path,"r");if(!file){perror(path);return -1;}
 char* line=NULL;size_t capacity=0;ssize_t length;int result=0;size_t number=0,allocated=0;
 while((length=getline(&line,&capacity,file))>=0){
  number++;if(length>4096){result=-1;break;}
  char* comment=strchr(line,'#');if(comment)*comment=0;
  char* cursor=line;while(isspace((unsigned char)*cursor))cursor++;
  if(!*cursor)continue;
  char* state=NULL;char* first=strtok_r(cursor," \t\r\n",&state);
  char* last=strtok_r(NULL," \t\r\n",&state);char* extra=strtok_r(NULL," \t\r\n",&state);
  excluded_range_t range;
  if(!first || !last || extra || coverage_parse_hex(first,&range.start) || coverage_parse_hex(last,&range.end) || range.start>range.end || range.start<low || range.end>high || c->count>=1000000){result=-1;break;}
  if(c->count==allocated){
   size_t next=allocated?allocated*2:256;
   if(next>1000000)next=1000000;
   void* mem=realloc(c->ranges,next*sizeof(*c->ranges));
   if(!mem){result=-1;break;}c->ranges=mem;allocated=next;
  }
  c->ranges[c->count++]=range;
 }
 if(ferror(file))result=-1;
 free(line);fclose(file);
 if(result){fprintf(stderr,"Invalid exclusion file %s near line %zu\n",path,number);coverage_free(c);return -1;}
 if(c->count>1)qsort(c->ranges,c->count,sizeof(*c->ranges),compare);
 size_t out=0;
 for(size_t i=0;i<c->count;i++){
  if(out && c->ranges[i].start<=c->ranges[out-1].end+1){
   if(c->ranges[i].end>c->ranges[out-1].end)c->ranges[out-1].end=c->ranges[i].end;
  }else c->ranges[out++]=c->ranges[i];
 }
 c->count=out;return 0;
}
int coverage_digest(const coverage_t* c,unsigned char digest[32]){
 memset(digest,0,32);if(!c->count)return 0;
 size_t size=c->count*32;unsigned char* bytes=malloc(size);
 // Count is bounded on import, but allocation failure must never silently
 // remove the policy. The caller has not started GPU work yet.
 if(!bytes){fprintf(stderr,"Cannot allocate exclusion digest buffer\n");return -1;}
 for(size_t i=0;i<c->count;i++)for(unsigned j=0;j<16;j++){
  bytes[32*i+j]=(unsigned char)(c->ranges[i].start>>(8*(15-j)));
  bytes[32*i+16+j]=(unsigned char)(c->ranges[i].end>>(8*(15-j)));
 }
 sha256_cpu(bytes,size,digest);free(bytes);return 0;
}
int coverage_next(const coverage_t* c,__uint128_t cursor,__uint128_t end,uint32_t limit,
                  __uint128_t* start,uint32_t* count,__uint128_t* skipped){
 *count=0;*skipped=0;*start=cursor;if(!limit)return -1;
 if(cursor>end)return 0;
 size_t lo=0,hi=c->count;
 while(lo<hi){size_t mid=lo+(hi-lo)/2;if(c->ranges[mid].end<cursor)lo=mid+1;else hi=mid;}
 if(lo<c->count && c->ranges[lo].start<=cursor){
  __uint128_t next=c->ranges[lo].end<end?c->ranges[lo].end+1:end+1;
  *skipped=next-cursor;cursor=next;lo++;
 }
 *start=cursor;if(cursor>end)return 0;
 __uint128_t available=end-cursor+1;
 if(lo<c->count && c->ranges[lo].start<=end && c->ranges[lo].start-cursor<available)available=c->ranges[lo].start-cursor;
 *count=available<limit?(uint32_t)available:limit;
 return 1;
}
