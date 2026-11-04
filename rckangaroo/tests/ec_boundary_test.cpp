#include "Ec.h"
#include <stdexcept>
#include <iostream>
static void check(bool v){if(!v)throw std::runtime_error("EC boundary failed");}
int main(){
 InitEc();EcPoint g,two,zero;
 check(g.SetHexStr("0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798"));
 check(two.SetHexStr("02c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5"));
 auto result=Ec::AddPoints(g,g);check(result.IsEqual(two));
 auto neg=g;neg.y.NegModP();result=Ec::AddPoints(g,neg);check(result.x.IsZero()&&result.y.IsZero());
 result=Ec::AddPoints(zero,g);check(result.IsEqual(g));
 result=Ec::AddPoints(g,zero);check(result.IsEqual(g));
 DeInitEc();std::cout<<"point doubling, identity and inverse boundary cases passed\n";
}
