// Local DP predicate and planning, GPL-3.0 (see LICENSE.TXT).
#pragma once
#include <cstdint>
#ifdef __CUDACC__
#define RCK_HOST_DEVICE __host__ __device__
#else
#define RCK_HOST_DEVICE
#endif
// x_top is the most significant 64-bit limb. Retain the legacy high-word
// low-bit mask first, then extend into the adjacent word for bits >32.
RCK_HOST_DEVICE inline bool IsDistinguishedX(uint64_t x_top,unsigned bits){
 if(bits<14 || bits>60)return false;
 if(bits<=32)return (((uint32_t)(x_top>>32))&((uint64_t(1)<<bits)-1))==0;
 return (x_top>>32)==0 && (((uint32_t)x_top)&((uint64_t(1)<<(bits-32))-1))==0;
}
#undef RCK_HOST_DEVICE
struct DpEstimate {
 unsigned bits;
 double expected_operations;
 double expected_records;
 double expected_ram_bytes;
 double overhead_factor;
 bool model_supported;
};
DpEstimate EstimateDp(unsigned range,uint64_t kangs,unsigned bits,uint64_t base_bytes);
DpEstimate ChooseDp(unsigned range,uint64_t kangs,uint64_t budget_bytes,uint64_t base_bytes,unsigned max_bits);

double WallOperationsPerSecond(__uint128_t before,__uint128_t after,uint64_t elapsed_ms);
double MeanDpIntervalSeconds(double operations_per_second,unsigned bits);
