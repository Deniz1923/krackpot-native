#ifndef GPUEENGINE_H
#define GPUEENGINE_H

#include <vector>
#include <stdint.h>

typedef struct {
    uint32_t low[4];
} int128_t;

struct ITEM {
    uint32_t kIdx;
    uint32_t h;
    int128_t x;
    int128_t d;
};

class GPUEngine {
public:
    GPUEngine();
    ~GPUEngine();
    bool Initialize();
    bool SetParams(const void* params, int size);
    std::vector<ITEM> Launch(const void* input, int grid);
    bool CheckDevice();
};

#endif
