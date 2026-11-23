#include <cuda_runtime.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "sha256.h"
#include "ripemd160.h"

struct vector_t {uint32_t input[9],sha[8],rm[5];};
struct result_t {uint32_t sha[8],rm[5],early_ok;};
static_assert(sizeof(vector_t)==88,"hash vector layout");

__global__ void hash_vectors(const vector_t *input,result_t *output,unsigned count){
    unsigned i=blockIdx.x*blockDim.x+threadIdx.x;if(i>=count)return;
    uint32_t little[8];
    sha256_pubkey33(input[i].input,output[i].sha);
    for(int j=0;j<8;j++)little[j]=__byte_perm(output[i].sha[j],0,0x0123);
    ripemd160_sha32(little,output[i].rm);
    uint32_t ok=1u;
#if KRACKPOT_RIPEMD_SCHEDULE >= 2
    uint32_t tgt[5];
    for(int j=0;j<5;j++)tgt[j]=input[i].rm[j];
    if(!ripemd160_sha32_match(little,tgt))ok=0u;
    for(int flip=0;flip<5;flip++){
        tgt[flip]^=1u;
        if(ripemd160_sha32_match(little,tgt))ok=0u;
        tgt[flip]^=1u;
    }
#endif
    output[i].early_ok=ok;
}

int main(int argc,char **argv){
    if(argc!=3 || std::strcmp(argv[1],"--allow-gpu")){
        std::fprintf(stderr,"Usage: test_hash_gpu --allow-gpu vectors.bin\n");return 2;
    }
    FILE *file=std::fopen(argv[2],"rb");if(!file)return 2;
    uint32_t count=0;
    if(std::fread(&count,4,1,file)!=1 || count<1 || count>65536){std::fclose(file);return 2;}
    std::vector<vector_t> input(count);std::vector<result_t> output(count);
    bool valid=std::fread(input.data(),sizeof(vector_t),count,file)==count && std::fgetc(file)==EOF;
    std::fclose(file);if(!valid)return 2;
    vector_t *device_in=nullptr;result_t *device_out=nullptr;
    cudaError_t error=cudaMalloc(&device_in,count*sizeof(vector_t));
    if(error==cudaSuccess)error=cudaMalloc(&device_out,count*sizeof(result_t));
    if(error==cudaSuccess)error=cudaMemcpy(device_in,input.data(),count*sizeof(vector_t),cudaMemcpyHostToDevice);
    if(error==cudaSuccess){hash_vectors<<<(count+127)/128,128>>>(device_in,device_out,count);error=cudaGetLastError();}
    if(error==cudaSuccess)error=cudaDeviceSynchronize();
    if(error==cudaSuccess)error=cudaMemcpy(output.data(),device_out,count*sizeof(result_t),cudaMemcpyDeviceToHost);
    if(device_in)cudaFree(device_in);if(device_out)cudaFree(device_out);
    if(error!=cudaSuccess){std::fprintf(stderr,"CUDA: %s\n",cudaGetErrorString(error));return 1;}
    for(unsigned i=0;i<count;i++){
        for(int j=0;j<8;j++)if(__builtin_bswap32(output[i].sha[j])!=input[i].sha[j]){
            std::fprintf(stderr,"GPU SHA mismatch at %u\n",i);return 1;
        }
        if(std::memcmp(output[i].rm,input[i].rm,20)){std::fprintf(stderr,"GPU HASH160 mismatch at %u\n",i);return 1;}
        if(!output[i].early_ok){std::fprintf(stderr,"GPU RIPEMD early-match oracle failed at %u\n",i);return 1;}
    }
    std::printf("GPU hash vectors: %u SHA-256/HASH160 match independent hashlib\n",count);return 0;
}
