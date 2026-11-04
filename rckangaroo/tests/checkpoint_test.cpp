#include "Checkpoint.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unistd.h>
static void check(bool value) { if (!value) throw std::runtime_error("test failed"); }
template<class F> void rejects(F f) { bool rejected=false; try { f(); } catch(const std::exception&) { rejected=true; } check(rejected); }
int main() {
 char name[]="/tmp/rck-checkpoint-XXXXXX"; check(mkdtemp(name));
 std::string path=std::string(name)+"/state";
 {
  CheckpointLock lock(path);
  rejects([&]{CheckpointLock other(path);});
  { SnapshotWriter w(path); w.u64(0xfedcba9876543210ULL); w.text("walk state"); w.counter(((__uint128_t)1<<85)+6144000); w.finish(); }
  { SnapshotReader r(path); check(r.u64()==0xfedcba9876543210ULL); check(r.text(20)=="walk state"); check(r.counter()==(((__uint128_t)1<<85)+6144000)); r.finish(); }
  { SnapshotWriter incomplete(path); incomplete.text("interrupted save"); }
  { SnapshotReader r(path); check(r.u64()==0xfedcba9876543210ULL); check(r.text(20)=="walk state"); check(r.counter()==(((__uint128_t)1<<85)+6144000)); r.finish(); }
  rejects([&]{SnapshotReader r(path); r.u64(); r.text(2);});
  std::fstream f(path,std::ios::in|std::ios::out|std::ios::binary); f.seekp(12); f.put('X'); f.close();
  rejects([&]{SnapshotReader r(path);});
  { SnapshotWriter w(path); w.text("new"); w.finish(); }
  std::filesystem::resize_file(path, 12);
  rejects([&]{SnapshotReader r(path);});
 }
 std::filesystem::remove_all(name);
 std::cout<<"checkpoint atomicity, integrity, bounds and locking passed\n";
}
