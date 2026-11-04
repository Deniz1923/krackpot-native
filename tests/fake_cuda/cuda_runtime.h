#ifndef KRACKPOT_TEST_FAKE_CUDA_H
#define KRACKPOT_TEST_FAKE_CUDA_H
/* CPU-only coordinator integration. No CUDA library is linked. */
#include <stddef.h>
typedef int cudaError_t;
typedef void *cudaEvent_t;
enum {cudaSuccess=0,cudaMemcpyHostToDevice=1,cudaMemcpyDeviceToHost=2};
struct cudaDeviceProp {char name[256];int major,minor,multiProcessorCount;size_t totalGlobalMem;};
cudaError_t cudaSetDevice(int);
cudaError_t cudaGetDeviceProperties(struct cudaDeviceProp *,int);
cudaError_t cudaMalloc(void **,size_t);
cudaError_t cudaFree(void *);
cudaError_t cudaMemcpy(void *,const void *,size_t,int);
cudaError_t cudaMemset(void *,int,size_t);
cudaError_t cudaEventCreate(cudaEvent_t *);
cudaError_t cudaEventDestroy(cudaEvent_t);
cudaError_t cudaEventRecord(cudaEvent_t,int);
cudaError_t cudaEventSynchronize(cudaEvent_t);
cudaError_t cudaEventElapsedTime(float *,cudaEvent_t,cudaEvent_t);
cudaError_t cudaDeviceSynchronize(void);
cudaError_t cudaDeviceReset(void);
cudaError_t cudaGetLastError(void);
const char *cudaGetErrorString(cudaError_t);
#endif
