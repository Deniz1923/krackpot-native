#include "Thread.h"
Thread::Thread() {}
Thread::~Thread() {}
bool Thread::Create(void* (*func)(void*), void* arg) { return true; }
bool Thread::Join() { return true; }
