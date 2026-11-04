#include "BatchGate.h"
#include <atomic>
#include <stdexcept>
#include <thread>
#include <iostream>
int main(){
 BatchGate gate;std::atomic<unsigned> completed{0};
 std::thread worker([&]{while(gate.Wait()){++completed;}});
 auto wait=[&](auto predicate){auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);while(!predicate()){if(std::chrono::steady_clock::now()>until)std::terminate();std::this_thread::yield();}};
 wait([&]{return gate.Paused.load();});
 if(completed!=0)throw std::runtime_error("initial gate did not pause");
 for(int i=0;i<100;i++){
  auto before=completed.load();gate.Resume();wait([&]{return completed>before;});
  gate.PauseRequested=true;wait([&]{return gate.Paused.load();});
  auto snapshot=completed.load();std::this_thread::sleep_for(std::chrono::milliseconds(1));
  if(completed!=snapshot)throw std::runtime_error("batch advanced during snapshot");
 }
 gate.StopFlag=true;worker.join();std::cout<<"100 pause/drain/resume boundaries passed\n";
}
