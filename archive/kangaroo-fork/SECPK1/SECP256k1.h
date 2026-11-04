#ifndef SECP256K1_H
#define SECP256K1_H

#include <stdint.h>
#include <string>

class Int;
class Point;
class IntGroup;

class SECP256K1 {
public:
    SECP256K1();
    ~SECP256K1();
    bool ComputePublicKey(const Int* pk, Point* PR);
    bool CheckPoint(const Point* P, const Point* target);
};

#endif
