#ifndef POINT_H
#define POINT_H

#include <stdint.h>
#include "uint256.h"

class Point {
public:
    uint256_t x, y, z;
    Point();
    bool equals(const Point& other) const;
    bool IsInfinity() const;
};

#endif
