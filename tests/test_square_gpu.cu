#include <cuda_runtime.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "uint256_device.h"

struct vector_t {uint32_t input[8],raw[16],field[8],inverse[8];};
struct result_t {uint32_t raw[16],field[8],alias[8],inverse[8];};
static_assert(sizeof(vector_t)==160,"vector layout");

__global__ void square_vectors(const vector_t *input,result_t *output,unsigned count) {
    unsigned i=blockIdx.x*blockDim.x+threadIdx.x;if(i>=count)return;
    uint256_t a,r;
    for(unsigned j=0;j<8;j++)a.limbs[j]=input[i].input[j];
    u256_square(&a,output[i].raw);
    fp_sqr(&a,&r);for(unsigned j=0;j<8;j++)output[i].field[j]=r.limbs[j];
    uint256_t inplace=a;fp_sqr(&inplace,&inplace);
    for(unsigned j=0;j<8;j++)output[i].alias[j]=inplace.limbs[j];
    fp_inv(&a,&r);for(unsigned j=0;j<8;j++)output[i].inverse[j]=r.limbs[j];
}

int main(int argc,char **argv) {
    if(argc!=3 || std::strcmp(argv[1],"--allow-gpu")){
        std::fprintf(stderr,"Usage: test_square_gpu --allow-gpu vectors.bin\n");return 2;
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
    if(error==cudaSuccess){
        square_vectors<<<(count+127)/128,128>>>(device_in,device_out,count);
        error=cudaGetLastError();
    }
    if(error==cudaSuccess)error=cudaDeviceSynchronize();
    if(error==cudaSuccess)error=cudaMemcpy(output.data(),device_out,count*sizeof(result_t),cudaMemcpyDeviceToHost);
    if(device_in)cudaFree(device_in);if(device_out)cudaFree(device_out);
    if(error!=cudaSuccess){std::fprintf(stderr,"CUDA: %s\n",cudaGetErrorString(error));return 1;}
    for(unsigned i=0;i<count;i++){
        if(std::memcmp(input[i].raw,output[i].raw,64) || std::memcmp(input[i].field,output[i].field,32) ||
           std::memcmp(input[i].field,output[i].alias,32) || std::memcmp(input[i].inverse,output[i].inverse,32)){
            std::fprintf(stderr,"GPU arithmetic mismatch at vector %u\n",i);return 1;
        }
    }
    std::printf("GPU arithmetic: %u raw/field/in-place squares and inverses match independent integer vectors\n",count);
    return 0;
}
