#include "utils.h"
#include "Ec.h"
#include "Checkpoint.h"
#include <memory>
#include <stdexcept>
#include <iostream>
#include <filesystem>
static void check(bool value){if(!value)throw std::runtime_error("test failed");}
int main(){
 char name[]="/tmp/rck-db-XXXXXX";check(mkdtemp(name));std::string path=std::string(name)+"/state";
 auto db=std::make_unique<TFastBase>();
 unsigned char tame[35]={1,2,3,4}, wild[35]={254,253,252,5};
 tame[12]=17;tame[34]=0;wild[12]=99;wild[34]=1;
 db->AddDataBlock(tame);db->AddDataBlock(wild);
 SetRndSeed(123);EcInt v;v.RndBits(80);std::string rng=SaveRandomState();
 EcInt want;want.RndBits(80);
 {SnapshotWriter w(path);db->SaveSnapshot(w);w.text(rng);w.finish();}
 db->Clear();check(db->GetBlockCnt()==0);
 {SnapshotReader r(path);db->LoadSnapshot(r);RestoreRandomState(r.text(10000));r.finish();}
 check(db->GetBlockCnt()==2);
 check(memcmp(db->FindDataBlock(tame),tame+3,32)==0);
 check(memcmp(db->FindDataBlock(wild),wild+3,32)==0);
 v.RndBits(80);check(v.IsEqual(want));
 {SnapshotWriter w(path);w.u64(2);w.bytes(tame,35);w.bytes(tame,35);w.finish();}
 bool rejected=false;try{SnapshotReader r(path);db->LoadSnapshot(r);}catch(const std::exception&){rejected=true;}
 check(rejected);
 {SnapshotWriter w(path);w.u64(1);tame[34]=9;w.bytes(tame,35);w.finish();}
 rejected=false;try{SnapshotReader r(path);db->LoadSnapshot(r);}catch(const std::exception&){rejected=true;}
 check(rejected);
 std::filesystem::remove_all(name);
 std::cout<<"full tame/wild DP database and RNG continuation passed\n";
}
