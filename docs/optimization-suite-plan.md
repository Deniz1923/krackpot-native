# Offline preparation for AC-powered optimization experiments

User authorization: prepare all candidates and tests now; no GPU work while
unplugged. Execute changes inline; retain the existing production binary and
search state. This is an experiment suite, not a promised speedup.

Approach: isolated CMake builds, rather than editing/replacing the working
build. Use the existing thermal monitor and synthetic known-key benchmark.
Prefer a bounded set of profile-driven experiments over an exhaustive Cartesian
product. No root, profiler, GPU queries, or GPU tests are needed for preparation.

- [x] Add opt-in rolling SHA-256 (fully unrolled and 16-round chunks), hash
  no-inline, RIPEMD unroll-4, compact field multiplication, and block-size knobs.
  Defaults must preserve existing behavior. Independently test actual hash
  headers against Python hashlib, including both compression stages.
- [x] Add an explicitly opt-in CUDA hash-vector test; compile it and the existing
  arithmetic test into each isolated candidate. CTest remains CPU-only.
- [x] Prepare baseline plus ten single-change candidates: two SHA schedules,
  hash no-inline, RIPEMD unroll-4, compact multiplication, block128, and register
  caps80/112/128/compiler-choice. Keep H128/G4/generic-square fixed.
- [x] Implement CPU-only prepare/plan modes and an AC-required run mode. Verify
  source and executable hashes/configurations before running; abort on source
  changes, lost/unknown AC power, bad telemetry, competing CUDA work, or heat.
  Enforce >=10s idle, <=55C starts, <=85C device-clamped cutoff, 2s bursts.
- [x] Implement GPU stage (execution deferred): independent hash/arithmetic vectors and native
  known-key/exact-tail checks before balanced ABBA screening of every candidate.
  Confirm contenders using ABBAABBA against baseline with larger dispatches.
  Prepare/test a combination of winning independent source flags, if useful;
  do not mix incompatible SHA/register/block alternatives.
- [x] Implement cross-build shuffled checkpoint resume checks for measured winners using
  isolated test state and preserve any genuine solution. Never auto-promote.
  Persist each measurement, temperatures, clocks, AC status and binary identity.
- [x] CPU regressions: AC detection and removal during a running CPU child,
  no-GPU plan/build modes, stale build rejection, pairing/decision logic,
  arithmetic/hash oracle checks and existing checkpoint/CLI tests. Review and
  document the final one-command workflow.

Tradeoffs: these builds cost CPU time and disk space now; the later GPU run may
take tens of minutes because cooldown is deliberate. An absent/unknown AC sensor
fails closed. No experiment modifies clock, power, fan or driver settings.

Validation ledger: all eleven isolated configurations compiled and passed their
native CPU known-answer tests; all twelve baseline CTest groups passed. All six
hash combinations passed 7,704 independent message checks. Eight suite-control
CPU tests cover AC removal, competing-client cleanup, stale preparation,
balanced qualification, the full fake-device workflow, rejected-action retry,
combination selection, and checkpoint routing. Review findings about mid-run
competition checks, caching rejected measurements and vector register caps were
fixed and re-reviewed. At initial preparation the production binary SHA-256 was
`c5196c8b8d3977b35eed97a79f50a639d0491ff94f267f15bc1c2d8b21c964a7`.
No NVIDIA queries or GPU workloads were run during preparation. Real GPU
correctness, performance and cross-build continuation remain pending AC power.

The later [checkpoint audit](checkpoint-audit.md) fixed two host-side edge cases,
rebuilt both normal binaries and refreshed this suite's isolated builds.
