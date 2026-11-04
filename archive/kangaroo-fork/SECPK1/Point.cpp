#include "Point.h"

Point::Point() {
    for (int i = 0; i < 8; i++) { x.limbs[i] = 0; y.limbs[i] = 0; z.limbs[i] = 0; }
}

bool Point::equals(const Point& other) const {
    for (int i = 0; i < 8; i++) {
        if (x.limbs[i] != other.x.limbs[i] || y.limbs[i] != other.y.limbs[i]) return false;
    }
    return true;
}

bool Point::IsInfinity() const {
    int v = 0;
    for (int i = 0; i < 8; i++) v |= z.limbs[i];
    return v == 0;
}
