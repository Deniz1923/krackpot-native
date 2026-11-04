#ifndef RANDOM_H
#define RANDOM_H
#include <stdint.h>

class Random {
public:
    Random();
    uint32_t GetRandom32();
};
#endif
