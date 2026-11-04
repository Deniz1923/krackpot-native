// Planning uses the upstream empirical K model, not a probability guarantee.
// GPL-3.0, see LICENSE.TXT.
#include "DpPolicy.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
DpEstimate EstimateDp(unsigned range,uint64_t kangs,unsigned bits,uint64_t base_bytes){
 if(range<32 || range>170 || !kangs || bits<14 || bits>60)throw std::invalid_argument("invalid DP planning parameters");
 double root=std::exp2(range/2.0), density=std::exp2((double)bits);
 double raw_dps_per_kang=1.15*root/(double(kangs)*density);
 bool supported=raw_dps_per_kang>=0.001;
 double dps_per_kang=std::max(0.001,raw_dps_per_kang);
 double k=1.15+(0.07+0.76/std::sqrt(dps_per_kang))/(1+0.30*dps_per_kang);
 // A fresh table needs at least two DP arrivals to detect any collision.
 // Outside the empirical model's floor this is only a work scale, not a
 // trustworthy mean; auto planning must not silently rely on it.
 double operations=std::max(k*root,2*density), records=operations/density;
 // Records use paged pools, one per first-byte prefix. Allow one page of
 // unused tail per occupied pool, in addition to payload and list capacity.
 double page_slack=std::min(256.0,std::ceil(records))*131072;
 return {bits,operations,records,double(base_bytes)+40*records+page_slack,operations/(1.15*root),supported};
}
DpEstimate ChooseDp(unsigned range,uint64_t kangs,uint64_t budget_bytes,uint64_t base_bytes,unsigned max_bits){
 if(budget_bytes<=base_bytes || max_bits<14 || max_bits>60)throw std::invalid_argument("DP budget must exceed the fixed prefix table");
 for(unsigned bits=14;bits<=max_bits;bits++){
  auto estimate=EstimateDp(range,kangs,bits,base_bytes);
  if(estimate.model_supported && estimate.expected_ram_bytes<=double(budget_bytes))return estimate;
 }
 throw std::runtime_error("No reliable DP memory estimate fits this budget and kernel range; try a larger budget, fewer blocks, or explicit -dp");
}

double WallOperationsPerSecond(__uint128_t before,__uint128_t after,uint64_t elapsed_ms){
 if(!elapsed_ms || after<before)return 0;
 return double((long double)(after-before)*1000/elapsed_ms);
}
double MeanDpIntervalSeconds(double operations_per_second,unsigned bits){
 if(bits<14 || bits>60 || !std::isfinite(operations_per_second) || operations_per_second<=0)return INFINITY;
 return std::exp2((double)bits)/operations_per_second;
}
