/* Exercise the actual coordinator with CPU memory in place of CUDA. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include "uint256.h"
static int capture_scalar(const uint256_t *,uint256_t *,uint256_t *);
#define scalar_mul_cpu capture_scalar
#include "../src/coordinator.c"
#undef scalar_mul_cpu
int scalar_mul_cpu(const uint256_t *,uint256_t *,uint256_t *);

static coordinator_t *active;
static int dispatch_error,invalid_hit,launches,emulate_selftest;
static uint256_t captured_key;
static int capture_scalar(const uint256_t *key,uint256_t *x,uint256_t *y){
    captured_key=*key;return scalar_mul_cpu(key,x,y);
}

cudaError_t cudaSetDevice(int n){(void)n;return 0;}
cudaError_t cudaGetDeviceProperties(struct cudaDeviceProp *p,int n){
    (void)n;memset(p,0,sizeof(*p));strcpy(p->name,"CPU-emulated device");return 0;
}
cudaError_t cudaMalloc(void **p,size_t n){*p=calloc(1,n);return *p?0:1;}
cudaError_t cudaFree(void *p){free(p);return 0;}
cudaError_t cudaMemcpy(void *a,const void *b,size_t n,int kind){(void)kind;memcpy(a,b,n);return 0;}
cudaError_t cudaMemset(void *p,int value,size_t n){memset(p,value,n);return 0;}
cudaError_t cudaEventCreate(cudaEvent_t *e){*e=(void *)1;return 0;}
cudaError_t cudaEventDestroy(cudaEvent_t e){(void)e;return 0;}
cudaError_t cudaEventRecord(cudaEvent_t e,int stream){(void)e;(void)stream;return 0;}
cudaError_t cudaEventSynchronize(cudaEvent_t e){(void)e;if(emulate_selftest)return 0;coordinator_stop(active);return dispatch_error;}
cudaError_t cudaEventElapsedTime(float *ms,cudaEvent_t a,cudaEvent_t b){(void)a;(void)b;*ms=250;return 0;}
cudaError_t cudaDeviceSynchronize(void){return 0;}
cudaError_t cudaDeviceReset(void){assert(!"unexpected recovery/reset in CPU test");return 1;}
cudaError_t cudaGetLastError(void){return 0;}
const char *cudaGetErrorString(cudaError_t e){(void)e;return "injected CPU dispatch failure";}
int launch_search_kernel(const uint256_t *a,const uint256_t *b,const uint32_t *target,
                         uint32_t stride,const uint256_t *ox,const uint256_t *oy,
                         const uint256_t *kx,const uint256_t *ky,uint32_t *count,uint32_t *results,
                         uint32_t groups,uint32_t valid){
    (void)a;(void)b;(void)target;(void)stride;(void)ox;(void)oy;
    (void)kx;(void)ky;(void)groups;(void)valid;
    if(emulate_selftest){
        __uint128_t key=0;
        for(int i=3;i>=0;i--)key=(key<<32)|captured_key.limbs[i];
        __uint128_t base=key>=((__uint128_t)1<<70)?((__uint128_t)1<<70):258;
        __uint128_t offset=key-base;
        *count=offset<valid?1:0;
        if(*count){results[0]=(uint32_t)(offset/stride);results[1]=(uint32_t)(offset%stride);}
        return 0;
    }
    launches++;*count=invalid_hit?1:0;results[0]=results[1]=0;return 0;
}

int main(void){
    char dir[]="/tmp/krackpot-coordinator-cpu-XXXXXX";assert(mkdtemp(dir));
    const __uint128_t start=(__uint128_t)1<<70;
    for(int shuffled=0;shuffled<=1;shuffled++)for(int mode=0;mode<3;mode++){
        char path[256],lock[280];snprintf(path,sizeof(path),"%s/state-%d-%d",dir,shuffled,mode);
        coordinator_t coord={0};uint256_t bx,by;uint32_t target[5],output[1+2*MAX_HITS]={0};
        uint8_t host[OUTPUT_BYTES];coord.d_base_x=&bx;coord.d_base_y=&by;
        coord.d_target_pkh=target;coord.d_output=output;coord.h_output=host;
        coord.tables[0].stride=1;coord.table_count=1;coord.keys_per_dispatch=64;
        coordinator_configure_search(&coord,start,start+1000,NULL,path);
        coordinator_configure_order(&coord,shuffled);active=&coord;
        dispatch_error=mode==1;invalid_hit=mode==2;launches=0;
        int result=coordinator_start(&coord);
        assert(launches==1);assert(result==(mode==0?0:1));
        assert(coord.total_checked==(mode==0?64:0));
        progress_t p;coverage_t empty={0};__uint128_t counted;
        assert(progress_open(&p,path,start,start+1000)==0);
        assert(schedule_count_tested(&p,&empty,start,&counted)==0);
        assert(counted==(mode==0?64:0));progress_close(&p);
        unlink(path);snprintf(lock,sizeof(lock),"%s.lock",path);unlink(lock);
    }
    /* Independently emulate a contiguous requested interval, rather than
     * reusing GPU thread/tail logic. This validates self-test expectations. */
    char previous[PATH_MAX];assert(getcwd(previous,sizeof(previous)));assert(chdir(dir)==0);
    emulate_selftest=1;assert(coordinator_selftest(0)==0);emulate_selftest=0;
    unlink("calibration.bin");assert(chdir(previous)==0);
    assert(rmdir(dir)==0);
    puts("CPU coordinator: graceful completed batches commit; failed/rejected batches do not");
    return 0;
}
