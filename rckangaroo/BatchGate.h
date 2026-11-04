// Workers may change persistent state only between Wait() and the next Wait().
// GPL-3.0, see LICENSE.TXT.
#pragma once
#include <atomic>
#include <chrono>
#include <thread>
class BatchGate {
 static void Yield(){std::this_thread::sleep_for(std::chrono::milliseconds(1));}
public:
 std::atomic<bool> StopFlag{false}, PauseRequested{true}, Paused{false};
 bool Wait(){
  if(PauseRequested){
   Paused=true;
   while(PauseRequested && !StopFlag)Yield();
   Paused=false;
  }
  return !StopFlag;
 }
 void Resume(){PauseRequested=false;while(Paused)Yield();}
};
