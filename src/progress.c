#include "progress.h"
#include "chunk_order.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/random.h>
#include <unistd.h>

static uint64_t checksum(uint64_t a, uint64_t b, uint64_t c, uint64_t d,
                         uint64_t e, uint64_t f) {
    uint64_t v = UINT64_C(14695981039346656037);
    uint64_t words[] = {a,b,c,d,e,f};
    for (int i = 0; i < 6; i++) for (int j = 0; j < 8; j++) {
        v ^= (words[i] >> (8*j)) & 255;
        v *= UINT64_C(1099511628211);
    }
    return v;
}

void progress_close(progress_t *p) {
    if (p->lock_fd >= 0) close(p->lock_fd);
    p->lock_fd = -1;
}

static int has_policy(const unsigned char policy[32]) {
    unsigned sum=0;for(unsigned i=0;i<32;i++)sum|=policy[i];return sum!=0;
}
static uint64_t bind_policy(uint64_t value,const unsigned char policy[32]) {
    for(unsigned i=0;i<32;i++){value^=policy[i];value*=UINT64_C(1099511628211);}return value;
}
static uint64_t bind_shuffle(uint64_t value,const progress_t *p) {
    value=bind_policy(value,p->shuffle_seed);
    uint64_t words[]={3,p->chunk_bits,p->shuffle_index,p->shuffle_offset};
    for(unsigned i=0;i<4;i++)for(unsigned j=0;j<8;j++){
        value^=(words[i]>>(8*j))&255;value*=UINT64_C(1099511628211);
    }
    return value;
}
static int decode_hex(const char *hex,unsigned char out[32]) {
    if(strlen(hex)!=64)return -1;
    for(unsigned i=0;i<32;i++){
        unsigned byte=0;
        for(unsigned j=0;j<2;j++){
            unsigned char c=(unsigned char)hex[2*i+j];unsigned n;
            if(c>='0' && c<='9')n=c-'0';else if(c>='a' && c<='f')n=c-'a'+10;else return -1;
            byte=(byte<<4)|n;
        }
        out[i]=(unsigned char)byte;
    }
    return 0;
}
static int valid_shuffle(const progress_t *p) {
    chunk_order_t order;
    if(chunk_order_init(&order,p->start,p->end,p->chunk_bits,p->shuffle_seed)!=0 || p->shuffle_index>order.domain)return 0;
    if(p->shuffle_index==order.domain)return p->shuffle_offset==0;
    uint64_t id=chunk_order_permute(&order,p->shuffle_index);
    if(id>=order.count)return p->shuffle_offset==0;
    __uint128_t start,end;
    if(chunk_order_bounds(&order,id,&start,&end)!=0)return 0;
    return p->shuffle_offset<=end-start+1;
}
int progress_enable_shuffle(progress_t *p,unsigned chunk_bits) {
    if(p->shuffle_enabled)return p->chunk_bits==chunk_bits && valid_shuffle(p)?0:-1;
    chunk_order_t order;unsigned char seed[32];size_t used=0;
    memset(seed,0,sizeof(seed));
    if(chunk_order_init(&order,p->start,p->end,chunk_bits,seed)!=0)return -1;
    while(used<sizeof(seed)){
        ssize_t n=getrandom(seed+used,sizeof(seed)-used,0);
        if(n<0 && errno==EINTR)continue;
        if(n<=0){fprintf(stderr,"Cannot obtain OS entropy for shuffled chunks\n");return -1;}
        used+=(size_t)n;
    }
    p->chunk_bits=chunk_bits;memcpy(p->shuffle_seed,seed,32);
    p->shuffle_index=0;p->shuffle_offset=0;p->shuffle_enabled=1;
    return 1;
}
static int progress_open_internal(progress_t *p, const char *path, __uint128_t start,
                                  __uint128_t end, const unsigned char policy[32], int require_existing);
int progress_open(progress_t *p, const char *path, __uint128_t start, __uint128_t end) {
    unsigned char policy[32]={0};return progress_open_policy(p,path,start,end,policy);
}
int progress_open_existing(progress_t *p,const char *path,__uint128_t start,__uint128_t end) {
    unsigned char policy[32]={0};return progress_open_internal(p,path,start,end,policy,1);
}
int progress_open_policy(progress_t *p, const char *path, __uint128_t start, __uint128_t end, const unsigned char policy[32]) {
    return progress_open_internal(p,path,start,end,policy,0);
}
static int progress_open_internal(progress_t *p, const char *path, __uint128_t start,
                                  __uint128_t end, const unsigned char policy[32], int require_existing) {
    memset(p, 0, sizeof(*p)); p->lock_fd = -1;
    if (start > end || end == ~(__uint128_t)0 || strlen(path) + 6 >= sizeof(p->path)) return -1;
    memcpy(p->policy,policy,32);
    strcpy(p->path, path); p->start = start; p->end = end; p->next = start;
    char lockpath[PATH_MAX]; snprintf(lockpath, sizeof(lockpath), "%s.lock", path);
    p->lock_fd = open(lockpath, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (p->lock_fd < 0 || flock(p->lock_fd, LOCK_EX | LOCK_NB) != 0) {
        fprintf(stderr, "Cannot lock progress file %s: %s\n", path, strerror(errno));
        progress_close(p); return -1;
    }
    /* Lock and data must name one regular checkpoint. Following a final
     * symlink would lock its alias but replace that alias on save, splitting
     * history into two independent files. Nonblocking open also rejects FIFOs
     * without hanging before the regular-file check. */
    int data_fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (data_fd<0) {
        if (errno == ENOENT && !require_existing) return 0;
        fprintf(stderr, "Cannot read progress file %s: %s\n", path, strerror(errno));
        progress_close(p); return -1;
    }
    struct stat data_stat;
    if(fstat(data_fd,&data_stat)!=0 || !S_ISREG(data_stat.st_mode)){
        fprintf(stderr,"Progress file must be a regular file: %s\n",path);
        close(data_fd);progress_close(p);return -1;
    }
    FILE *f=fdopen(data_fd,"r");
    if(!f){close(data_fd);progress_close(p);return -1;}
    char version[64];unsigned char saved_policy[32]={0};int valid=1,version2=0,version3=0;
    if(!fgets(version,sizeof(version),f))valid=0;
    else if(strcmp(version,"KRACKPOT_PROGRESS_V2\n")==0 || strcmp(version,"KRACKPOT_PROGRESS_V3\n")==0) {
        version2=1;version3=strcmp(version,"KRACKPOT_PROGRESS_V3\n")==0;char hex[66];
        if(!fgets(hex,sizeof(hex),f) || strlen(hex)!=65 || hex[64]!='\n')valid=0;
        else for(unsigned i=0;i<32;i++) {
            unsigned byte=0;char pair[3]={hex[2*i],hex[2*i+1],0};char *endptr=NULL;
            if(!((pair[0]>='0'&&pair[0]<='9')||(pair[0]>='a'&&pair[0]<='f')) || !((pair[1]>='0'&&pair[1]<='9')||(pair[1]>='a'&&pair[1]<='f'))){valid=0;break;}
            byte=strtoul(pair,&endptr,16);saved_policy[i]=(unsigned char)byte;
        }
    } else if(strcmp(version,"KRACKPOT_PROGRESS_V1\n")!=0)valid=0;
    uint64_t a=0,b=0,c=0,d=0,e=0,g=0,h=0; char extra;
    int n=0;char seed_hex[65]={0};
    if(valid && version3){
        n=fscanf(f,"%16" SCNx64 "%16" SCNx64 "\n%16" SCNx64 "%16" SCNx64 "\n%16" SCNx64 "%16" SCNx64
                 "\n%64[0-9a-f]\n%2u\n%16" SCNx64 "\n%16" SCNx64 "\n%16" SCNx64 " %c",
                 &a,&b,&c,&d,&e,&g,seed_hex,&p->chunk_bits,&p->shuffle_index,&p->shuffle_offset,&h,&extra);
        p->shuffle_enabled=1;
        if(decode_hex(seed_hex,p->shuffle_seed)!=0)valid=0;
    }else if(valid)n=fscanf(f, "%16" SCNx64 "%16" SCNx64 "\n%16" SCNx64 "%16" SCNx64 "\n%16" SCNx64 "%16" SCNx64 "\n%16" SCNx64 " %c", &a,&b,&c,&d,&e,&g,&h,&extra);
    int ioerr = ferror(f); fclose(f);
    __uint128_t saved_start = ((__uint128_t)a << 64) | b;
    __uint128_t saved_end = ((__uint128_t)c << 64) | d;
    __uint128_t next = ((__uint128_t)e << 64) | g;
    uint64_t expected=checksum(a,b,c,d,e,g);if(version2)expected=bind_policy(expected,saved_policy);
    if(version3)expected=bind_shuffle(expected,p);
    if (!valid || n != (version3?11:7) || ioerr || memcmp(saved_policy,policy,32)!=0 || expected != h || saved_start != start || saved_end != end || next < start || next > end + 1 || (version3 && !valid_shuffle(p))) {
        fprintf(stderr, "Invalid or mismatched progress file: %s\n", path);
        progress_close(p); return -1;
    }
    p->next = next; return 0;
}

int progress_import_full(const char *source, const char *target, __uint128_t start,
                         __uint128_t end, const unsigned char policy[32], __uint128_t *next) {
    if (!has_policy(policy) || strcmp(source,target)==0) {
        fprintf(stderr,"Progress import requires distinct files and a nonempty destination exclusion policy\n");
        return -1;
    }
    unsigned char full_policy[32]={0};
    progress_t from,to;
    if (progress_open_internal(&from,source,start,end,full_policy,1)!=0) return -1;
    if(from.shuffle_enabled){
        fprintf(stderr,"A shuffled source cannot be imported as sequential full-range progress\n");
        progress_close(&from);return -1;
    }
    if (progress_open_policy(&to,target,start,end,policy)!=0) {
        progress_close(&from);return -1;
    }
    int result=0;
    if (from.next>to.next) {
        to.next=from.next;
        if (progress_save(&to)!=0) {
            fprintf(stderr,"Cannot save imported progress: %s\n",strerror(errno));result=-1;
        } else result=1;
    }
    if (result>=0 && next) *next=to.next;
    progress_close(&to);progress_close(&from);
    return result;
}

int progress_advance(progress_t *p, uint64_t checked) {
    if (!checked || p->next > p->end) return -1;
    __uint128_t remaining = p->end - p->next + 1;
    p->next += checked < remaining ? checked : remaining;
    return 0;
}

int progress_save(const progress_t *p) {
    if(p->next<p->start || p->next>p->end+1 || (p->shuffle_enabled && !valid_shuffle(p)))return -1;
    char tmp[PATH_MAX];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp.XXXXXX", p->path) >= (int)sizeof(tmp)) return -1;
    int fd = mkstemp(tmp);
    if (fd < 0) return -1;
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); unlink(tmp); return -1; }
    uint64_t a = p->start >> 64, b = p->start, c = p->end >> 64, d = p->end, e = p->next >> 64, g = p->next;
    int version2=has_policy(p->policy)||p->shuffle_enabled;
    int ok=fprintf(f,"KRACKPOT_PROGRESS_V%d\n",p->shuffle_enabled?3:version2?2:1)>0;
    if(version2){for(unsigned i=0;i<32;i++)if(fprintf(f,"%02x",p->policy[i])!=2)ok=0;if(fputc('\n',f)==EOF)ok=0;}
    uint64_t sum=checksum(a,b,c,d,e,g);if(version2)sum=bind_policy(sum,p->policy);
    if(fprintf(f, "%016" PRIx64 "%016" PRIx64 "\n%016" PRIx64 "%016" PRIx64 "\n%016" PRIx64 "%016" PRIx64 "\n", a,b,c,d,e,g)<=0)ok=0;
    if(p->shuffle_enabled){
        sum=bind_shuffle(sum,p);
        for(unsigned i=0;i<32;i++)if(fprintf(f,"%02x",p->shuffle_seed[i])!=2)ok=0;
        if(fprintf(f,"\n%u\n%016" PRIx64 "\n%016" PRIx64 "\n",p->chunk_bits,p->shuffle_index,p->shuffle_offset)<=0)ok=0;
    }
    if(fprintf(f,"%016" PRIx64 "\n",sum)<=0)ok=0;
    if (fflush(f) || fsync(fd)) ok = 0;
    if (fclose(f)) ok = 0;
    if (!ok || rename(tmp, p->path)) { unlink(tmp); return -1; }
    char dir[PATH_MAX]; strcpy(dir, p->path);
    char *slash = strrchr(dir, '/');
    if (!slash) strcpy(dir, ".");
    else if (slash == dir) slash[1] = '\0';
    else *slash = '\0';
    int dirfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd < 0) return -1;
    int result = fsync(dirfd); close(dirfd); return result;
}
