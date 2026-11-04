#include "GPUCompute.h"
#include "GPUMath.h"
#include <cuda_runtime.h>

__global__ void comp_kangaroos(uint64_t* kangaroos, uint32_t maxFound,
                               uint32_t* found, uint64_t dpMask) {
    // Minimal stub kernel using adapter arithmetic
    int idx = threadIdx.x + blockDim.x * blockIdx.x;
    if (idx >= maxFound) return;
    found[idx] = 0;
}

void ComputeKangaroos(uint64_t* kangaroos, uint32_t maxFound,
                      uint32_t* found, uint64_t dpMask) {
    // Stub: calls kernel
    comp_kangaroos<<<1, 1>>>(kangaroos, maxFound, found, dpMask);
}
