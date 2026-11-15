#include <cuda_runtime.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "field_vectors.h"
struct field_result {uint32_t words[104];};
__global__ void field_vectors(const field_vector *input,field_result *output,unsigned count){
    unsigned i=blockIdx.x*blockDim.x+threadIdx.x;
    if(i<count)evaluate_field(input+i,output[i].words);
}

int main(int argc,char **argv) {
    if(argc!=3 || std::strcmp(argv[1],"--allow-gpu")){
        std::fprintf(stderr,"Usage: test_field_gpu --allow-gpu vectors.bin\n");return 2;
    }
    FILE *file=std::fopen(argv[2],"rb");if(!file)return 2;
    uint32_t count=0;
    if(std::fread(&count,4,1,file)!=1 || count<1 || count>65536){std::fclose(file);return 2;}
    std::vector<field_vector> input(count);std::vector<field_result> output(count);
    bool valid=std::fread(input.data(),sizeof(field_vector),count,file)==count && std::fgetc(file)==EOF && !std::ferror(file);
    std::fclose(file);if(!valid)return 2;
    for(const auto &v:input)if(v.kind>2)return 2;
    field_vector *device_in=nullptr;field_result *device_out=nullptr;
    cudaError_t error=cudaMalloc(&device_in,count*sizeof(field_vector));
    if(error==cudaSuccess)error=cudaMalloc(&device_out,count*sizeof(field_result));
    if(error==cudaSuccess)error=cudaMemcpy(device_in,input.data(),count*sizeof(field_vector),cudaMemcpyHostToDevice);
    if(error==cudaSuccess){
        field_vectors<<<(count+127)/128,128>>>(device_in,device_out,count);
        error=cudaGetLastError();
    }
    if(error==cudaSuccess)error=cudaDeviceSynchronize();
    if(error==cudaSuccess)error=cudaMemcpy(output.data(),device_out,count*sizeof(field_result),cudaMemcpyDeviceToHost);
    if(device_in)cudaFree(device_in);if(device_out)cudaFree(device_out);
    if(error!=cudaSuccess){std::fprintf(stderr,"CUDA: %s\n",cudaGetErrorString(error));return 1;}
    for(unsigned i=0;i<count;i++){
        if(std::memcmp(input[i].expected,output[i].words,sizeof(output[i].words))){
            std::fprintf(stderr,"GPU field/curve mismatch at vector %u (kind %u)\n",i,input[i].kind);return 1;
        }
    }
    std::printf("GPU field vectors: %u independent field/curve vectors passed\n",count);
    return 0;
}
