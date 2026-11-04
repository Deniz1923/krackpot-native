#include "DpPolicy.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
static void check(bool ok){if(!ok)throw std::runtime_error("DP policy check failed");}
int main(){
 check(IsDistinguishedX(0,32));
 check(IsDistinguishedX(0x0000000080000000ULL,32));
 check(!IsDistinguishedX(0x0000000100000000ULL,32));
 check(IsDistinguishedX(0x0000000000000002ULL,33));
 check(!IsDistinguishedX(0x0000000000000001ULL,33));
 check(IsDistinguishedX(0x0000000010000000ULL,60));
 check(!IsDistinguishedX(0x0000000008000000ULL,60));
 check(!IsDistinguishedX(0,61));
 for(unsigned bits=14;bits<=32;bits++)for(uint64_t x:{0ULL,1ULL,0xffffffffULL,0x1234567800000000ULL,0x8000000000000000ULL}) {
  bool legacy=(((uint32_t)(x>>32))&((uint64_t(1)<<bits)-1))==0;
  check(IsDistinguishedX(x,bits)==legacy);
 }
 check(std::abs(WallOperationsPerSecond(0,150000000,3000)-50000000.0)<0.01);
 check(WallOperationsPerSecond(100,100,3000)==0);
 check(WallOperationsPerSecond(0,100,0)==0);
 check(std::abs(MeanDpIntervalSeconds(50000000,32)-85.89934592)<0.00001);
 auto plan=ChooseDp(139,6144,4096ULL*1024*1024,192ULL*1024*1024,60);
 check(plan.bits==44);
 check(plan.expected_ram_bytes<=4096.0*1024*1024);
 check(plan.expected_operations>9.6e20 && plan.expected_operations<9.7e20);
 auto previous=EstimateDp(139,6144,43,192ULL*1024*1024);
 check(previous.expected_ram_bytes>4096.0*1024*1024);
 bool rejected=false;try{ChooseDp(139,6144,4096ULL*1024*1024,192ULL*1024*1024,32);}catch(const std::exception&){rejected=true;}
 check(rejected);
 rejected=false;try{ChooseDp(139,6144,192ULL*1024*1024,192ULL*1024*1024,60);}catch(const std::exception&){rejected=true;}
 check(rejected);
 rejected=false;try{ChooseDp(32,6144,193ULL*1024*1024,192ULL*1024*1024,60);}catch(const std::exception&){rejected=true;}
 check(rejected);
 auto sparse=EstimateDp(32,6144,60,192ULL*1024*1024);
 check(sparse.expected_operations>=std::exp2(61.0));
 auto small=EstimateDp(32,6144,32,192ULL*1024*1024);
 check(small.expected_operations>1e6); // sparse DPs impose substantial overhead here
 std::cout<<"DP legacy compatibility, 60-bit boundaries and budget selection passed\n";
}
