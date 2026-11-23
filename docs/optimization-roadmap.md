# Optimization roadmap

The current launcher build uses SM89, a 96-register cap, 64 threads per block,
an inversion batch half-size of 128, and four batches per thread. It combines
a separate device hash function, fused reduction, and PTX column multiplication.
The PTX multiplier won all four confirmation pairs with a 16.30% median gain
and reached 1.05–1.14 billion keys/s in short synthetic trials. The production
preset and rebuild instructions are in the [range and tuning guide](krackpot-native-ranges.md).
The earlier separate-hash and fused-reduction promotions remain documented in
their dated reports. [PTX results](multiplication-ptx-experiments-2026-11-15.md)

**Latest completed experiment: split curve generation and hashing (item 18).**
All six split-kernel configurations (varying curve/hash register caps, hash
block sizes, rolling SHA, and hash keys-per-thread with a bounded 32.125 B/key
coalesced buffer) passed expanded GPU correctness and cross-build shuffled
checkpoint continuation, but lost both ABBA screening pairs against the
promoted single-kernel build (median −5.00% to −15.87%). Production was
retained. See the [split-kernel experiment report](split-kernel-experiments-2026-11-23.md).
Inspection of the isolated hash kernel's SASS also identified 160 `LDL`
local-memory loads per hash in `ripemd160_sha32` caused by `__constant__`
index tables (`RM_R_L`/`RM_R_R`) preventing register promotion of `X[16]`—a
concrete next candidate for the single-kernel build.

| # | Proposal | Purpose and decision gate |
| --- | --- | --- |
| 1 | Profile the promoted kernel | Complete for the [PTX production build](arithmetic-experiments.md#hardware-counters-for-the-ptx-production-build). Hashing accounts for about 60% of instructions and field arithmetic for 37%. The 64-Mi-key hardware captures point to math-pipeline throttle and dependency wait. DRAM throughput was 27.41% of peak. |
| 2 | Temperature control for normal searches | Adaptive gaps/dispatch length, AC handling, telemetry-failure stop and graceful checkpointing. Experiment guards do not currently protect normal searches. |
| 3 | Sustainable throughput measurements | Measure keys searched under a controlled thermal limit, beyond two-second peaks. Do not change hardware clock, fan or power settings. |
| 4 | Reproducible optimized build preset | The `production-sm89` preset and `--fresh` recreate the promoted settings without inheriting experiment flags. `build.sh` still builds the standard configuration in `build/`. |
| 5 | Benchmark confidence and efficiency | Reports now show paired gain spread, temperatures, and sampled SM clocks and power. Larger repeat sets and statistical uncertainty for close outcomes remain open. See [report interpretation](optimization-suite.md#gpu-run-order-and-decision-rules). |
| 6 | Broader independent math tests | CPU checks passed across four arithmetic flag combinations; matching GPU field/curve, square/inverse, hash and pipeline checks passed for all three experiment builds. See [arithmetic batch](arithmetic-experiments.md). |
| 7 | Full-batch and partial-tail specialization | Remove unnecessary boundary checks from complete batches while retaining exact clipping at range/exclusion boundaries. Require independent no-overrun and checkpoint tests. |
| 8 | Finer function boundaries | Completed [SHA/RIPEMD/inversion boundary batch](function-boundary-experiments-2026-11-08.md): all passed correctness; separate SHA and RIPEMD lost screening, and inversion failed confirmation (median−1.39%). Production retained. Point-setup boundaries remain untested. |
| 9 | Retune geometry around the winner | Completed a bounded [fused-reduction geometry batch](geometry-experiments-2026-11-08.md): caps80/112 and batches2/8 passed correctness, but none consistently beat cap96/four batches. Production retained. Other geometry combinations remain untested. |
| 10 | Share paired point-calculation work | Completed [shared coordinate sum and negative-centre candidate](paired-point-experiment-2026-11-15.md). Independent paired oracles and GPU pipeline passed; screening was effectively tied/+1.21% (median+0.60%), below the confirmation gate. Production retained. More substantial paired formulas remain untested. |
| 11 | Targeted integer intrinsics/PTX | Completed [three multiplication carry-chain candidates](multiplication-ptx-experiments-2026-11-15.md). PTX column accumulation passed expanded GPU oracles, won all four confirmation pairs (median+16.30%) and passed cross-build checkpoint continuation. Promoted into the launcher’s production executable; other instruction targets remain unexplored. |
| 12 | Modular-reduction scheduling | [Explicit PTX carries and folding during multiplication](arithmetic-experiments.md#reduction-after-ptx-column-multiplication) passed the independent oracles. Median screening gains were −4.01% and +0.53% respectively, so neither advanced to confirmation. |
| 13 | Inversion temporary lifetimes | [Reused one 32-byte slot](arithmetic-experiments.md#inversion-slot-reuse-and-dispatch-alignment). Correctness passed, stack fell by 32 bytes, and median screening gain was +0.42%. Dependency-chain changes remain open. |
| 14 | Windowed thread-point initialization | Precompute larger steps to replace some per-thread bit-by-bit mixed additions. Account for table construction and real end-to-end cost. |
| 15 | Table placement and alias information | Test constant/read-only tables and justified restricted pointers. Measure address/load instruction and register costs; old profiles do not show DRAM saturation. |
| 16 | Dispatch size/alignment | [Compared 260,536,320 keys per launch with the current cap](arithmetic-experiments.md#inversion-slot-reuse-and-dispatch-alignment). Four paired synthetic runs yielded +0.02% median with mixed results. Other launch sizes remain untested. |
| 17 | Reuse point state across dispatches | Bounded ephemeral cache within contiguous work; invalidate it for changed positions, geometry or device state. Ordinary saved key positions must still reconstruct everything after restart. |
| 18 | Separate curve and hash kernels | Completed [split-kernel batch](split-kernel-experiments-2026-11-23.md): coalesced 32.125 B/key bounded buffer and six per-stage register/block variants passed GPU oracles, tile-boundary/exact-tail checks and cross-build checkpoint resume, but lost ABBA screening (median −5.00% to −15.87%). Production retained; option stays off by default. |
| 19 | Cooperative arithmetic/inversion | Research warp-cooperative alternatives. Fewer scalar operations do not automatically mean fewer SIMD instructions; synchronization and underused lanes can lose performance. |
| 20 | Durable private solution-file saving | Checked writes, private permissions, atomic replacement, file/directory fsync and failure reporting. Retain recoverable search progress if output fails. |
| 21 | Previous-good checkpoint generation | Recover from a corrupt newest file using a validated older generation. Preserve policy/seed identity and make any replay explicit. No silent restart from zero. |

## Measurements already completed

Do not blindly repeat the losing implementations: fully unrolled rolling SHA,
chunked rolling SHA, RIPEMD unroll4, compact multiplication, block128 and the
tested register alternatives were measured. Cap80 and cap128 were inconsistent;
cap112 and compact multiplication were slower. Compiler-selected registers won
against the old baseline but lost directly to the promoted separate hash.
Their combination also lost directly to separate hash alone. A first symmetric
Comba square was correct but slower; its source option remains off.

The [new hash scheduling batch](hash-scheduling-experiments-2026-11-15.md) tested
pre-added SHA constants, explicit SHA PTX rounds and paired RIPEMD scheduling
against the promoted PTX multiplier. All passed expanded independent hash
checks; none qualified. SHA PTX's screening gain failed confirmation (median
+0.30%, two winning and two losing pairs). Production was retained.

The CPU checkpoint audit found and fixed completed-dispatch loss on graceful
stop and checkpoint symlink aliases. It exercised600 randomized cases,
266,799 simulated batches and26,230 save/crash restarts. A later independent
linear-span CPU emulator caught and fixed the block128 self-test's hardcoded
67-key expectation. These are regression infrastructure, not performance gains.

## Historical plan for the November 4 profile

1. Restore a verified Nsight CLI locally; keep downloads/binaries outside Git.
2. Record all promoted build flags and binary identity. Build an isolated
   optimized `-lineinfo` diagnostic variant; compare GPU instructions/resources
   and constants with production before attributing its results to production.
3. Use single synthetic known-key dispatches in private working directories,
   verified AC power, cooldown<=55°C and device-clamped cutoff<=85°C. Monitor
   the profiler's entire process group and competing CUDA clients.
4. Collect focused aggregate counters and source attribution separately to
   limit replay/patching overhead. Investigate hardware-counter permissions
   without changing driver configuration. Never interpret instrumented runtime
   as normal search speed.
5. Export readable evidence and summarize source hot spots, instruction mix,
   stalls, confidence/limitations and the next justified experiment. Preserve
   all raw reports locally. If access is blocked, identify the exact missing
   permission and finish every independently available measurement.
6. Run relevant CPU checks, verify production/checkpoint preservation, review
   tooling changes and commit documentation/results. Do not implement later
   optimization ideas during profiling.

Reference methodology: [NVIDIA profiling guide](https://docs.nvidia.com/nsight-compute/ProfilingGuide/)
and [CUDA best practices](https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/index.html).

The November 4 profile identified integer computation as the leading focus at that stage. Independent
instruction attribution found about47% field arithmetic and50.5% hashes;
broader math oracles followed by targeted carry/reduction and hash scheduling
are better supported than a broad memory rewrite. The fresh report explains
why instruction counts, stall samples and runtime are different quantities.
