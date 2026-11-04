#include "Collision.h"
#include <stdexcept>
#include <iostream>
static void check(bool v){if(!v)throw std::runtime_error("collision recovery failed");}
int main(){
 InitEc();EcPoint generator;check(generator.SetHexStr("0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798"));
 EcInt a,b,out;a.Set(108);b.Set(107);
 check(RecoverCollision(generator,a,TAME,b,WILD,false,out));EcInt one;one.Set(1);check(out.IsEqual(one));
 a.Set(109);check(RecoverCollision(generator,a,WILD,b,WILD,false,out));check(out.IsEqual(one));
 a.Set(106);check(RecoverCollision(generator,a,TAME,b,WILD,false,out));check(out.IsEqual(one));
 a.Set(108);a.Neg();check(RecoverCollision(generator,a,TAME,b,WILD,true,out));check(out.IsEqual(one));
 a.Set(999);check(!RecoverCollision(generator,a,TAME,b,WILD,false,out));
 DeInitEc();std::cout<<"verified tame/wild, wild/wild, symmetry and false-collision rejection passed\n";
}
