// Persistent buffers at an RCKangaroo v4 A/B/C batch boundary (GPL-3.0).
#pragma once
#include "Checkpoint.h"
#include <array>
#include <stdexcept>
struct WalkLayout {
 uint64_t device, blocks, mp, turbo, capability, kangs;
 std::array<uint64_t,5> sizes() const {
  if(!blocks || blocks>256 || mp<blocks || mp>256 || turbo>1 || kangs!=blocks*256*24)
   throw std::runtime_error("invalid or incompatible GPU walk geometry");
  return {kangs*96,kangs*32,kangs*10*8,mp*256*8,kangs*10*64};
 }
 void write(SnapshotWriter& w) const {sizes();w.u64(device);w.u64(blocks);w.u64(mp);w.u64(turbo);w.u64(capability);w.u64(kangs);}
 void match(SnapshotReader& r) const {
  sizes();if(r.u64()!=device || r.u64()!=blocks || r.u64()!=mp || r.u64()!=turbo || r.u64()!=capability || r.u64()!=kangs)
   throw std::runtime_error("checkpoint GPU geometry/kernel mismatch");
 }
};
