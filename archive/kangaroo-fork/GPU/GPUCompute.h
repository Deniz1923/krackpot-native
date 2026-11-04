#ifndef GPUCOMPUTE_H
#define GPUCOMPUTE_H

#include <stdint.h>

extern void ComputeKangaroos(uint64_t* kangaroos, uint32_t maxFound,
                            uint32_t* found, uint64_t dpMask);

#endif
