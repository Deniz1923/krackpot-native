#ifndef HASHTABLE_H
#define HASHTABLE_H

#include <stdint.h>
#include <vector>
#include <string>

/* 128-bit integers for DP format */
typedef struct {
    uint32_t low[4];
} int128_t;

struct DP {
    uint32_t kIdx;
    uint32_t h;
    int128_t x;
    int128_t d;
};

struct DPHEADER {
    uint32_t header;
    uint32_t nbDP;
    uint32_t threadId;
    uint32_t processId;
    uint32_t gpuId;
};

class HashTable {
public:
    HashTable();
    ~HashTable();
    int AddToTable(DP* dp, int nbDP);
    int Add(const DP* dp);
    bool FindDP(uint32_t h, int128_t x, int128_t d);
    void Clear();
    int GetDPCount() const;
};

#endif
