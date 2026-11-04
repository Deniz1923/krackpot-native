#include "Random.h"
#include <cstdlib>
Random::Random() {}
uint32_t Random::GetRandom32() { return rand(); }
