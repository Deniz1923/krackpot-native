#ifndef TIMER_H
#define TIMER_H
#include <time.h>

class Timer {
public:
    Timer();
    void Start();
    double Elapsed();
};
#endif
