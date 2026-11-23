# Promoted kernel profile, 2026-11-04

Status: roadmap item1 complete. This profiles the promoted separate-hash,
cap96/H128/G4/block64/generic-square implementation. It supersedes the earlier
inlined-hash measurements in [kernel-profiling.md](kernel-profiling.md).
Items2–21 in the [roadmap](optimization-roadmap.md) remain deferred.

## What was measured

Production executable SHA-256:
`139dae265fe8a22c2991226530b5387e7282fdad8c158a1e927f407fc573af35`.
The isolated `build-profile-winner` executable adds `-lineinfo` and has SHA-256
`7cc0c42338dcee194408a4701fce4b043e40527895f64f5d9886ba49bf06af60`.
Every allocated GPU ELF section, including instructions and constant data,
matches production exactly. Only diagnostic metadata differs in the GPU image.
The production executable was not rebuilt or replaced for these measurements.

| Capture under `runs/profiles/` | Workload | Purpose | Passes | Sampled peak |
| --- | --- | --- | ---: | ---: |
| `20261104T130159.387812Z` | 64Mi keys, 1,021 blocks | Basic compute/memory/occupancy | 8 | 69°C |
| `20261104T130212.067044Z` | 64Mi keys, 1,021 blocks | Scheduler and aggregate stalls | 19 | 70°C |
| `20261104T130228.828771Z` | 4Mi keys, 64 blocks | Instructions and source-correlated warp samples | 3 | 54°C |
| `20261104T130004.520171Z` | 4Mi keys, 64 blocks | Independent software-only instruction-count control | 1 | 52°C |

Each capture validated exactly one synthetic dispatch and its independently
known hit. Nsight replayed that dispatch to collect metrics. No search progress
was advanced. All captures required AC power, no competing CUDA client, at
least10s idle and core temperature<=55°C before starting. The cutoff was85°C,
below the device's87°C target. Clock/cache control was disabled, and no driver,
clock, power, voltage, fan or reset setting was changed.

The driver still restricts hardware counters to administrators. The first
unprivileged sampled attempt failed with `ERR_NVGPUCTRPERM`; software-only
instruction instrumentation succeeded without root. The user then ran the
guarded administrator bundle. Raw results and original localized exports are
retained. `counters-c.csv` files were re-exported on CPU in C locale; future
controller runs force C locale for repeatable parsing.

## Fresh aggregate findings

| Metric | Promoted kernel |
| --- | ---: |
| SM/compute throughput, basic capture | 70.12% of sustained peak |
| DRAM throughput | 20.91% of sustained peak |
| L2 throughput | 16.73% of sustained peak |
| Theoretical / achieved occupancy | 41.67% / 37.43% |
| Registers per thread / stack | 96 / 4,576 bytes |
| Scheduler cycles issuing an instruction | 58.37% |
| Eligible warps per scheduler | 1.60 |
| Measured local/shared spilling requests | 0 / 0 |

The ALU was the most heavily utilized pipeline,70.37% in the separate stall
capture. Dynamic warp-state ratios were:

| State | Average cycles per issued instruction |
| --- | ---: |
| Math-pipeline throttle | 1.717 |
| Fixed-latency dependency wait | 1.182 |
| No instruction available | 1.163 |
| Dispatch stall | 0.647 |
| Long scoreboard, L1TEX memory dependency | 0.160 |

These are ratios, not percentages of wall time. `not_selected` was1.744: those
warps were ready but another warp was selected, so it is not a true execution
stall. The measured kernel remains compute/instruction focused; DRAM bandwidth
is not saturated. No-instruction waits suggest instruction delivery is worth
investigating, but do not prove instruction-cache misses are the bottleneck.
Zero reported spilling does not mean the local inversion array or stack is free.

The basic capture's kernel duration was70.14ms and the stall capture reported
57.99ms. Their different replay conditions and free-running clocks make them
unsuitable for deriving a speedup. The earlier8.76% gain comes from balanced
benchmarks, not these profiling durations. The profiler's synthetic wall rates
include replay/instrumentation and are not normal search rates.

## Exact instruction attribution

Nsight's source view lists inline aliases: one machine PC can occur under
multiple source lines. Naively adding rows would report831,596,529 instructions.
Deduplicating6,559 aliases gives48,104 unique PCs and **696,140,255 dynamic warp
instructions**, exactly matching the raw launch counter. The software control
independently produced the same instruction total. Both source-file sets and
compiler-inline callsite groups preserve that total.

| Unambiguous source-file attribution | Instruction share |
| --- | ---: |
| `uint256_device.h`: field arithmetic | 46.78% |
| `ripemd160.h` | 25.27% |
| `sha256.h` | 25.25% |
| `search_kernel.cu`: direct instructions | 1.55% |
| Shared/other mappings | 1.14% |

The analyzer also joins every PC to `nvdisasm --print-line-info-inline` output.
The binary has one GPU text section; instruction count, section-relative PC
offsets and base opcodes must all match before the join is accepted. Together
with the separately verified binary equivalence, this recovers these additive
**outermost compiler inline sites**:

| Site in `src/search_kernel.cu` | Instruction share |
| --- | ---: |
| SHA call, line45 | 25.27% |
| RIPEMD call, line49 | 25.29% |
| Affine point construction, line159 | 18.45% |
| Slope multiplication, line158 | 7.21% |
| Batch inversion, line124 | 6.67% |
| Forward product construction, line120 | 3.68% |
| Backward inverse propagation, lines127/129 together | 6.76% |
| Initial point inversion, line105 | 1.66% |

These are instruction shares, not runtime shares. Outermost compiler inline
frames do not dynamically reconstruct the caller of the separate hash function.
Lower-level source-line memberships can overlap and must not be summed. The
largest line membership is the multiplication accumulation at
`uint256_device.h:122`, associated with about25.60% of unique instructions.

The dynamic base-opcode mix is32.42% IADD3,25.86% IMAD,19.85% SHF and9.73% LOP3.
Local loads contribute3.27%, comparisons(ISETP)0.79%, and branches(BRA)0.49%.
Rotates and Boolean expressions already compile into SHF/LOP3 instructions;
changing to an intrinsic without inspecting the resulting code is unlikely to
be useful. Carry/multiply scheduling is a more concrete arithmetic hypothesis.

## Sampling limits

The source capture collected512,173 warp-state samples, including284,229
not-issued samples, with no reported dropped bytes or buffer overflow. It used
4Mi keys to bound software instrumentation cost. That grid contains only64
blocks versus1,021 in the aggregate captures: its occupancy and contention are
different. Do not equate its per-PC sampling mix with the full-grid stall mix or
call it the percentage of normal runtime. Compiler line attribution also
distributes optimized instructions imperfectly across source statements.

One profile per mode is evidence for prioritization, not a statistical causal
comparison against the old kernel or a sustained thermal measurement. Memory
and hotspot temperatures were unavailable; the recorded temperatures are
sampled GPU core values. No proposed optimization is claimed to have succeeded.

## Next experiments supported by this evidence

1. Add broader independent multiplication/reduction/curve oracles(item6), then
   prototype carry/multiply and reduction scheduling(items11/12). These affect
   arithmetic across point construction and inversions, not only one loop.
2. Investigate selected hash scheduling/function-boundary changes(item8).
   Hashes account for about half the instructions. The prior rolling-SHA
   variants already lost; they should not simply be repeated unchanged.
3. Try inversion temporary-lifetime work(item13) and selected geometry around
   the new boundary(item9), with the same correctness/benchmark gates.
4. Keep runtime temperature control(item2) a high practical priority. Lower
   initial priority for full/tail specialization(item7): branches/comparisons
   are a small direct instruction share, although layout effects could matter.
5. Do not begin a memory-layout rewrite, split-kernel design or cooperative
   inversion solely because the stack is large. Current full-grid evidence
   does not show DRAM saturation or dominant memory-dependency stalls.

## Reproduce and inspect

This is a historical separate-hash profile. For the current PTX build, see the
[PTX production profile](arithmetic-experiments.md#hardware-counters-for-the-ptx-production-build).
To reproduce this older configuration, use the sources at `19c4a9b` with
SM89, Release, cap96, H128/G4, block64, and `KRACKPOT_HASH_NOINLINE=ON`.
Leave the other experiments at that revision's defaults. Use
`-B build-profile-winner`, `-DCMAKE_CUDA_FLAGS=-lineinfo`, and
`-DBUILD_TESTING=OFF`.
Verify allocated GPU sections against production before attributing results.
The verified profiler is locally installed under the ignored `.local-tools/`
directory; it is not a system-package or driver change.

```bash
sudo python3 tools/profile_kernel.py \
  --ncu .local-tools/nsight-compute/root/usr/bin/ncu \
  --binary build-profile-winner/krackpot_native --analysis all --allow-gpu

python3 tools/analyze_profile.py SOURCE/source.csv --raw SOURCE/counters.csv \
  --output SOURCE/analysis.json
```

For inline callsites, extract the diagnostic cubin with `cuobjdump --extract-elf
all`, generate `nvdisasm --print-line-info-inline` output, and pass its path via
`--inline-sass`. The helper rejects unsupported multi-text-section layouts or
PC/opcode mismatches rather than guessing. Hardware source sampling needs sudo;
`--analysis software` collects instruction counts without restricted counters.

Consolidated local evidence: `runs/profiles/promoted-20261104-summary.json`.
Each capture directory contains its raw `.ncu-repz`, JSON provenance, readable
details and CSV exports. The source directory also contains deduplicated
`analysis.json` and `code-equivalence.json`; the diagnostic directory retains
`source-inline.sass`. Raw reports, downloads, generated builds and checkpoint
data remain outside Git. Production identity and checkpoint modification times
confirm that profiling did not modify the search session.
