#include "GPUEngine.h"
#include <cuda_runtime.h>

GPUEngine::GPUEngine() {}
GPUEngine::~GPUEngine() {}

bool GPUEngine::Initialize() {
    return true;
}

bool GPUEngine::SetParams(const void* params, int size) {
    return true;
}

std::vector<ITEM> GPUEngine::Launch(const void* input, int grid) {
    std::vector<ITEM> result;
    return result;
}

bool GPUEngine::CheckDevice() {
    return true;
}
