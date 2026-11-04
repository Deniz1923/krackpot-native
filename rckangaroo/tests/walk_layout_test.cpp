#include "WalkState.h"
#include <filesystem>
#include <stdexcept>
#include <iostream>
static void check(bool v){if(!v)throw std::runtime_error("test failed");}
int main(){
 WalkLayout layout{0,1,36,0,89,6144};
 auto sizes=layout.sizes();
 check(sizes==std::array<uint64_t,5>{589824,196608,491520,73728,3932160});
 char name[]="/tmp/rck-layout-XXXXXX";check(mkdtemp(name));std::string path=std::string(name)+"/state";
 {SnapshotWriter w(path);layout.write(w);w.finish();}
 {SnapshotReader r(path);layout.match(r);r.finish();}
 auto mismatch=layout;mismatch.turbo=1;bool rejected=false;
 try{SnapshotReader r(path);mismatch.match(r);}catch(const std::exception&){rejected=true;}
 check(rejected);mismatch=layout;mismatch.blocks=2;rejected=false;
 try{mismatch.sizes();}catch(const std::exception&){rejected=true;}
 check(rejected);std::filesystem::remove_all(name);
 std::cout<<"persistent buffer sizes and incompatible geometry rejection passed\n";
}
