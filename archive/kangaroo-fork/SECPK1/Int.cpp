#include "Int.h"
#include <stdio.h>

Int::Int() {
    for (int i = 0; i < 8; i++) value.limbs[i] = 0;
}

Int::Int(uint32_t v) {
    for (int i = 0; i < 8; i++) value.limbs[i] = 0;
    value.limbs[0] = v;
}

Int::Int(const uint32_t* hex32, int len) {
    for (int i = 0; i < 8; i++) value.limbs[i] = 0;
    for (int i = 0; i < len && i < 8; i++) value.limbs[i] = hex32[i];
}

std::string Int::GetBase16() const {
    char buf[65];
    snprintf(buf, sizeof(buf), "%08x%08x%08x%08x%08x%08x%08x%08x",
        value.limbs[7], value.limbs[6], value.limbs[5], value.limbs[4],
        value.limbs[3], value.limbs[2], value.limbs[1], value.limbs[0]);
    return std::string(buf);
}

bool Int::operator==(const Int& other) const {
    for (int i = 0; i < 8; i++) if (value.limbs[i] != other.value.limbs[i]) return false;
    return true;
}

bool Int::operator!=(const Int& other) const {
    return !(*this == other);
}
