#ifndef THREAD_H
#define THREAD_H

class Thread {
public:
    Thread();
    ~Thread();
    bool Create(void* (*func)(void*), void* arg);
    bool Join();
};
#endif
