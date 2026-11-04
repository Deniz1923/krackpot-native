#include "search_kernel.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
int main(void){
 assert(search_thread_keys(67,2,32)==2);
 assert(search_thread_keys(67,2,33)==1);
 assert(search_thread_keys(67,2,34)==0);
 for(unsigned desired=1;desired<=2000;desired++){
  unsigned stride=514,total=0;
  for(unsigned thread=0;thread<64;thread++)total+=search_thread_keys(desired,stride,thread);
  assert(total==desired);
 }
 puts("dispatch limits cover exactly the requested keys without overrun");
}
