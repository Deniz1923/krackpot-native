# Optimization roadmap

The current launcher build uses SM89, a 96-register cap (21,176 static SASS
instructions, 4,416 B stack), 64 threads per block, an inversion batch half-size
of 128, and four batches per thread. It combines a separate device hash
function, fused + compact PTX modular reduction (`KRACKPOT_REDUCE_FUSED=ON`,
`KRACKPOT_REDUCE_COMPACT=ON`), PTX column multiplication (`KRACKPOT_MUL_PTX=3`),
PTX symmetric column squaring (`KRACKPOT_SQUARE_PTX=3`), PTX carry-chain field
add/sub (`KRACKPOT_ADD_PTX=ON`), `constexpr` interleaved RIPEMD-160 tables
(`KRACKPOT_RIPEMD_SCHEDULE=3`), and 30-bit Bernstein-Yang `safegcd` field
inversion (`KRACKPOT_INV_SAFEGCD=ON`). The `safegcd` promotion won all four
256 Mi confirmation pairs (+3.21% raw / +5.57% clock-normalized median) over the
`square-ptx` build and broke 1.40 Gkeys/s at up to 1,448.08 Mkeys/s in short
synthetic trials. The production preset and rebuild instructions are in the
[range and tuning guide](krackpot-native-ranges.md). The earlier separate-hash,
fused-reduction, [PTX multiply](multiplication-ptx-experiments-2026-11-15.md),
[`constexpr` RIPEMD-160](ripemd-const-experiments-2026-11-23.md),
[PTX field add/sub + compact reduction](field-ptx-experiments-2026-11-23.md),
[PTX symmetric squaring](square-ptx-experiments-2026-11-23.md), and
[`safegcd` / `int32-opt`](int32-opt-experiments-2026-11-24.md) promotions remain
documented in their dated reports.

**Latest completed experiment: `fma-offload` batch (`#31`: FMA-pipe offload for
SHA-256 & RIPEMD-160 via `KRACKPOT_HASH_FMA=1..4`).** All 5 builds passed
`20/20` GPU correctness checks (`16,644` hash + `20,808` inverse + `18,138`
field/curve + pipeline, peak `78.46°C`) with `measured_winners: []`. The
hardware dual-issue hypothesis was confirmed in silicon — `fma-all-add`
(`1.19:1` ALU:FMA in `hash_affine`) gained **`+5.54%` clock-normalized IPC**
(`+5.29%` to `+5.79%`) and `fma-shr-add` gained `+2.15%` confirmation median
clk-norm — **but the RTX 4070 Laptop GPU's 90 W TDP cap pulled SM clocks down
−135 to −172 MHz (−7.5%)** under `IMAD` + dual-pipe switching power, leaving
raw throughput at −2.43% (`fma-all-add`) and +0.13% (`fma-shr-add`). Promoted
`safegcd` (`H128/G4`, `cap96`, `block64`) is retained unchanged (`KRACKPOT_HASH_FMA=0`).
See the [fma-offload report](fma-offload-experiments-2026-11-25.md).

Previously closed without promotion: `safegcd-opt` follow-up batch (`lazy-mod`
and smaller `BATCH_HALF=64/32`; `safegcd` peaked at `1,462.05 Mkeys/s`, `half64`
won 4/4 raw pairs at `+1.54%` raw / `+0.77%` clk-norm, below the `> 2%` gate;
see [safegcd-opt report](safegcd-opt-experiments-2026-11-24.md)).

Previously promoted: dynamic INT32 batch (`#28`: Bernstein-Yang `safegcd`,
`KRACKPOT_INV_SAFEGCD=ON`, +3.21% raw / +5.57% clock-normalized median, up to
1,448.08–1,462.05 Mkeys/s; see
[int32-opt report](int32-opt-experiments-2026-11-24.md)).

Previously closed without promotion: kernel-side batch (`#7` full-batch fast
path, `#14` 4-bit windowed init, `#15` table placement & aliasing, register-ABI
hash; see [kernel-opt report](kernel-opt-experiments-2026-11-24.md)), PTX
geometry & register-cap re-sweep (`#9`, `geometry-ptx`; see
[geometry-ptx report](geometry-ptx-experiments-2026-11-24.md)), and hash-side
batch (`#23` SHA constant folding, `#24` RIPEMD-160 `out[2]` early-exit, `#27`
`PRMT` pubkey packing; see [hash-opt report](hash-opt-experiments-2026-11-23.md)).

Previously promoted: PTX symmetric column squaring (item 25, +3.03% median,
see [square-ptx report](square-ptx-experiments-2026-11-23.md)), PTX field
add/sub and compact reduction (item 26, +10.82% median, see
[field-ptx report](field-ptx-experiments-2026-11-23.md)), and `constexpr`
RIPEMD-160 tables (item 22, +9.83% median, see
[`constexpr` RIPEMD-160 report](ripemd-const-experiments-2026-11-23.md)).

| # | Proposal | Purpose and decision gate |
| --- | --- | --- |
| 1 | Profile the promoted kernel | Complete for both the [Nov 21 PTX build](arithmetic-experiments.md#hardware-counters-for-the-ptx-production-build) and the [Nov 25 `safegcd` build](safegcd-profile-2026-11-25.md). Dynamic warp instructions fell 28.0% (`586.3M -> 422.1M`, `3,182.7` thread-insns/key; SHA-256 41.65%, field/curve 33.44%, RIPEMD-160 21.98%). Hardware counters show the **ALU pipe is 78.51% saturated** (`2.531` cyc/issue `math_pipe_throttle`, capping IPC at `2.04/4.00`), while **FMA / FMAheavy sits 68.8%–84.4% idle** (`15.60%` / `31.20%`) and LSU is only `6.25%`. |
| 2 | Temperature control for normal searches | Adaptive gaps/dispatch length, AC handling, telemetry-failure stop and graceful checkpointing. Experiment guards do not currently protect normal searches. |
| 3 | Sustainable throughput measurements | Measure keys searched under a controlled thermal limit, beyond two-second peaks. Do not change hardware clock, fan or power settings. |
| 4 | Reproducible optimized build preset | The `production-sm89` preset and `--fresh` recreate the promoted settings without inheriting experiment flags. `build.sh` still builds the standard configuration in `build/`. |
| 5 | Benchmark confidence and efficiency | Reports now show paired gain spread, temperatures, and sampled SM clocks and power. Larger repeat sets and statistical uncertainty for close outcomes remain open. See [report interpretation](optimization-suite.md#gpu-run-order-and-decision-rules). |
| 6 | Broader independent math tests | CPU checks passed across four arithmetic flag combinations; matching GPU field/curve, square/inverse, hash and pipeline checks passed for all three experiment builds. See [arithmetic batch](arithmetic-experiments.md). |
| 7 | Full-batch and partial-tail specialization | Completed in [`kernel-opt` batch](kernel-opt-experiments-2026-11-24.md) (`KRACKPOT_FULL_BATCH_FAST`): passed expanded mixed full-batch/partial-tail GPU & CPU-emulator checks, removed 257 per-key tail checks/batch and dead final centre advance, but screening was +0.59% raw / −1.06% clock-normalized. Production retained; option defaults off. |
| 8 | Finer function boundaries | Completed [SHA/RIPEMD/inversion boundary batch](function-boundary-experiments-2026-11-08.md): all passed correctness; separate SHA and RIPEMD lost screening, and inversion failed confirmation (median−1.39%). Production retained. Point-setup boundaries remain untested. |
| 9 | Retune geometry around the winner | Completed [fused-reduction geometry batch](geometry-experiments-2026-11-08.md) and the full [21,040-SASS PTX geometry re-sweep](geometry-ptx-experiments-2026-11-24.md) (`reg80`/`reg128`/`reg0`, `half64`/`half256`, `batches2`/`batches8`, `block128`): all 9 builds passed GPU correctness (`36/36`), `reg128` failed confirmation (−0.34% raw / −1.08% clock-normalized), and no other variant beat `cap96 / H128 / G4 / block64` (up to 1,403.84 Mkeys/s). Production retained. |
| 10 | Share paired point-calculation work | Completed [shared coordinate sum and negative-centre candidate](paired-point-experiment-2026-11-15.md). Independent paired oracles and GPU pipeline passed; screening was effectively tied/+1.21% (median+0.60%), below the confirmation gate. Production retained. More substantial paired formulas remain untested. |
| 11 | Targeted integer intrinsics/PTX | Completed [three multiplication carry-chain candidates](multiplication-ptx-experiments-2026-11-15.md). PTX column accumulation passed expanded GPU oracles, won all four confirmation pairs (median+16.30%) and passed cross-build checkpoint continuation. Promoted into the launcher’s production executable; other instruction targets remain unexplored. |
| 12 | Modular-reduction scheduling | [Explicit PTX carries and folding during multiplication](arithmetic-experiments.md#reduction-after-ptx-column-multiplication) passed the independent oracles. Median screening gains were −4.01% and +0.53% respectively, so neither advanced to confirmation. |
| 13 | Inversion temporary lifetimes | [Reused one 32-byte slot](arithmetic-experiments.md#inversion-slot-reuse-and-dispatch-alignment). Correctness passed, stack fell by 32 bytes, and median screening gain was +0.42%. Dependency-chain changes remain open. |
| 14 | Windowed thread-point initialization | Completed in [`kernel-opt` batch](kernel-opt-experiments-2026-11-24.md) (`KRACKPOT_WINDOWED_INIT`): 4-bit 78-entry windowed table passed 22-bit CPU & GPU tests and shrank static SASS 35.8% (`21,040 -> 13,512`), but screening was −1.17% raw / −2.29% clock-normalized. Production retained; option defaults off. |
| 15 | Table placement and alias information | Completed in [`kernel-opt` batch](kernel-opt-experiments-2026-11-24.md) (`KRACKPOT_TABLE_PLACEMENT=1/2`): `restrict-hoist` (`-81 LDG`) confirmed flat (−0.04% raw / −1.70% clock-norm) and `const-tables` (`206 -> 38 LDG`, `-9 LDL / -8 STL`) screened −0.22% raw / −0.59% clock-norm. Production retained; option defaults off. |
| 16 | Dispatch size/alignment | [Compared 260,536,320 keys per launch with the current cap](arithmetic-experiments.md#inversion-slot-reuse-and-dispatch-alignment). Four paired synthetic runs yielded +0.02% median with mixed results. Other launch sizes remain untested. |
| 17 | Reuse point state across dispatches | Bounded ephemeral cache within contiguous work; invalidate it for changed positions, geometry or device state. Ordinary saved key positions must still reconstruct everything after restart. |
| 18 | Separate curve and hash kernels | Completed [split-kernel batch](split-kernel-experiments-2026-11-23.md): coalesced 32.125 B/key bounded buffer and six per-stage register/block variants passed GPU oracles, tile-boundary/exact-tail checks and cross-build checkpoint resume, but lost ABBA screening (median −5.00% to −15.87%). Production retained; option stays off by default. |
| 19 | Cooperative arithmetic/inversion | Research warp-cooperative alternatives. Fewer scalar operations do not automatically mean fewer SIMD instructions; synchronization and underused lanes can lose performance. |
| 20 | Durable private solution-file saving | Checked writes, private permissions, atomic replacement, file/directory fsync and failure reporting. Retain recoverable search progress if output fails. |
| 21 | Previous-good checkpoint generation | Recover from a corrupt newest file using a validated older generation. Preserve policy/seed identity and make any replay explicit. No silent restart from zero. |
| 22 | `constexpr` RIPEMD-160 tables and constant-word folding | Completed [`ripemd-const` batch](ripemd-const-experiments-2026-11-23.md): dropped 160 `LDL`, 160 `ULEA`, 80 `ULDC`, 64 stack bytes, and 2 regs. `const-interleaved` (`KRACKPOT_RIPEMD_SCHEDULE=3`) passed 16,644 GPU hash vectors, field/square/pipeline checks, and cross-build checkpoint resume, winning all four confirmation pairs (+9.83% median, up to 1,169.66 Mkeys/s). Promoted into `build-reg96` and `production-sm89`. |
| 23 | Compile-time SHA-256 constant folding for 33-byte pubkeys | Completed in [`hash-opt` batch](hash-opt-experiments-2026-11-23.md): `nvcc` already folded the constants in baseline (identical 21,040 SASS); screening was +0.79% median (−2.37%, +3.95%). Production retained. |
| 24 | RIPEMD-160 early-exit target check | Completed in [`hash-opt` + standalone `ripemd-early` runs](hash-opt-experiments-2026-11-23.md): passed 16,644 GPU exact/partial-match/early-reject checks, missed 4/4 in `hash-opt` (+3.26% median), and lost both ABBA pairs in a clean standalone re-test at matched clocks (−1.51% median: −1.21%, −1.81%). Production retained. |
| 25 | PTX symmetric column squaring (`fp_sqr`) | Completed [`square-ptx` batch](square-ptx-experiments-2026-11-23.md): `square-inline` (`KRACKPOT_SQUARE_PTX=3`) cut 937 `IMAD`, 528 `IADD3`, 16 stack bytes, and 1,136 SASS instructions (`22,176 -> 21,040`), passed 20,808 square/inverse + 56,139 field/curve GPU vectors and cross-build checkpoint resume, and won all four confirmation pairs (+3.03% median, +1.56% to +7.81%, up to 1,300.11 Mkeys/s). Promoted into `build-reg96` and `production-sm89`. |
| 26 | PTX carry-chain field add/sub and final reduction folds | Completed [`field-ptx` batch](field-ptx-experiments-2026-11-23.md): `both` (`KRACKPOT_ADD_PTX=ON` + `KRACKPOT_REDUCE_COMPACT=ON`) cut static SASS 34.3% (`33,744 -> 22,176`) and branches 96.8% (`1,203 -> 39`), passed 56,139 GPU field/curve/add/sub/neg vectors and cross-build checkpoint resume, and won all four confirmation pairs (+10.82% median, +7.93% to +13.46%, up to 1,248.37 Mkeys/s). Promoted into `build-reg96` and `production-sm89`. |
| 27 | `PRMT` (`__byte_perm`) compressed-pubkey packing | Completed in [`hash-opt` batch](hash-opt-experiments-2026-11-23.md): passed correctness, cut 14 `SHF` for 8 `PRMT`, but lost both screening pairs (−1.69% median: −0.79%, −2.60%). Production retained. |
| 28 | Bernstein-Yang `safegcd` field inverse, PTX Fold-1, and lazy `mod_p_256` | Completed in [`int32-opt` batch](int32-opt-experiments-2026-11-24.md): **`safegcd` (`KRACKPOT_INV_SAFEGCD=ON`) promoted** into `build-reg96` and `production-sm89` (4/4 pairs, +3.21% raw / **+5.57% clock-normalized**, up to **`1,448.08–1,462.05 Mkeys/s`**, passed 56,139 field + 20,808 inverse GPU vectors and cross-build shuffled V3 checkpoint resume). `reduce-ptx` (+0.32%) was flat; `lazy-mod` (+4.13% screen, +1.75% confirm) and follow-up `safegcd-opt` (`H64/H32`) did not qualify. |
| 29 | 1-level Karatsuba `u256_mul` (`128×128`) | Trade 25% of `IMAD.WIDE` (`64 -> 48`) for cheaper `IADD3`s if FMAheavy becomes limiting; note `#1` refresh showed `ALU` (`78.5%`) is currently far more saturated than `FMAheavy` (`31.2%`), so `#31` takes priority over Karatsuba. |
| 30 | 2-way interleaved `hash_affine` (`P+iG` / `P-iG`) | Interleave `+i` and `-i` SHA-256/RIPEMD-160 streams to test intra-thread ILP against the `1.521` cyc/issue fixed-latency wait stall without blowing `cap96`. |
| 31 | FMA / FP32-pipe offload to relieve the 78.5%-saturated ALU pipe | Completed [`fma-offload` batch](fma-offload-experiments-2026-11-25.md) (`KRACKPOT_HASH_FMA=1..4`): passed `20/20` GPU correctness (`16,644` hash vectors) with zero extra spills (`96` regs, `4,416 B` stack). Confirmed dual-pipe IPC gain in silicon (`fma-all-add` `1.19:1` ALU:FMA reached **+5.54% clock-normalized IPC**, `fma-shr-add` +2.15% confirm median), but the 90 W laptop GPU TDP cap clipped SM clocks by −135 to −172 MHz (−7.5%), yielding −2.43% raw (`fma-all-add`) and +0.13% raw (`fma-shr-add`). Production retained (`KRACKPOT_HASH_FMA=0`); opt-in flag kept for higher-TDP desktop GPUs. |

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
