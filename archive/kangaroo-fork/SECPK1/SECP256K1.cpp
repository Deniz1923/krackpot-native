#include "SECP256k1.h"
#include <string.h>

SECP256K1::SECP256K1() {}
SECP256K1::~SECP256K1() {}

bool SECP256K1::ComputePublicKey(const Int* pk, Point* PR) {
    // Stub: uses CPU arithmetic adapter
    return true;
}

bool SECP256K1::CheckPoint(const Point* P, const Point* target) {
    return true; // stub
}
