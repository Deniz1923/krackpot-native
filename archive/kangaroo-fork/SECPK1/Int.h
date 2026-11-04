#ifndef INT_H
#define INT_H

#include <stdint.h>
#include <string>
#include "uint256.h"

class Int {
public:
    uint256_t value;
    Int();
    Int(uint32_t v);
    Int(const uint32_t* hex32, int len);
    std::string GetBase16() const;
    bool operator==(const Int& other) const;
    bool operator!=(const Int& other) const;
};

#endif
