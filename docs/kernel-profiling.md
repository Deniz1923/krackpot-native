# Kernel profiling

This page preserves the initial setup and earlier inlined-hash measurements.
For the currently promoted separate-hash kernel, use the
[2026-11-04 profile and source attribution](promoted-kernel-profile-2026-11-04.md).
The local profiler now resides under `.local-tools/nsight-compute/`; the old
temporary path below may no longer exist.

The current production binary is the generic-square, four-batch, 96-register
build. The first basic counter profile has been collected; no additional
optimization has been selected from it yet.

Nsight Compute 2026.3.1 was extracted locally from the official Arch package.
The package SHA-256 was
`5646a255a2c9680886348fef7a415f6183b9d5fc44f5f3c0dd8f70158b66fbda`;
its detached signature verified against the configured pacman keyring.
No system package or driver configuration was changed. The extracted profiler
is under `/tmp/krackpot-ncu-profile/root/usr/bin/ncu`; this temporary installation
may disappear after a reboot.

The first actual attempt validated one synthetic 64-million-key dispatch, but
Nsight returned `ERR_NVGPUCTRPERM`: this driver has
`RmProfilingAdminOnly: 1`. No performance counters were collected. The attempt
is recorded in `runs/profiles/20261103T211608.025310Z/report.json`.
The subsequent unattended administrator attempt stopped before execution
because `sudo -n` required a password. Running the command interactively then
succeeded, as recorded in `runs/profiles/20261103T211918.153579Z/`.

That successful run initially produced a false failure in the controller: it
expected `.ncu-rep`, while this Nsight exports `.ncu-repz` by default. Both
nonempty formats are now accepted and regression-tested. The existing report
was imported successfully without GPU work, and its JSON status was corrected
while retaining the original validation error in `initial_validation_error`.
NVIDIA documents both formats in its [file format guide](https://docs.nvidia.com/nsight-compute/CustomizationGuide/index.html).

## First measured results

The successful run validated one synthetic dispatch across eight profiling
passes. Its sampled peak core temperature was 67°C. Readable `details.txt`,
`counters.csv`, and `analysis.json` were exported beside the binary report.

| Metric | Result |
| --- | --- |
| Kernel duration | 72.82 ms |
| Compute / SM throughput | 66.63% of sustained peak |
| ALU pipeline activity | 66.63% of sustained peak |
| DRAM throughput | 20.38% of sustained peak |
| L2 throughput | 47.66% of sustained peak |
| Registers per thread | 96 |
| Theoretical / achieved occupancy | 41.67% / 37.45% |
| Stack size | 4,528 bytes |

These suggest pursuing arithmetic/instruction scheduling before treating
external memory bandwidth as the primary limit. Registers limit theoretical
occupancy, but forcing fewer registers is not an established optimization:
the previous measured 64-register build was slower. A stack frame is not proof
of register spills. The basic report does not identify which function costs
the most or which warp stalls dominate. Scheduler and warp-stall counters are
the next useful measurement before changing SHA or field arithmetic.

The launch had only 2.84 waves per SM. Nsight's partial-wave warning is relevant
to this small synthetic dispatch, but its suggested speedup is a model estimate,
not a measured gain for normal, larger search dispatches. Clocks were not fixed;
one profile is not a controlled throughput comparison.

## Detailed stall profile

`runs/profiles/20261103T212255.257215Z/` contains the successful detailed
profile: 19 passes, one validated synthetic dispatch, sampled peak 59°C.
`details.txt`, `counters.csv`, and `analysis.json` were exported from the saved
report without GPU work.

| Warp state | Average cycles per issued instruction |
| --- | --- |
| Math pipeline throttle | 1.731 |
| Fixed-latency dependency wait | 1.493 |
| No instruction available | 1.062 |
| Dispatch stall | 0.622 |
| Long scoreboard: memory dependency | 0.283 |

These ratios are not percentages of wall-clock runtime. A separate
`not_selected` ratio of 1.637 counts eligible warps whose scheduler selected
another warp; it is not a true execution stall. Schedulers issued in 57.07% of
active cycles, averaging 1.50 eligible warps per scheduler. The ALU pipeline was
66.96% utilized. L1/TEX and L2 hit rates were 93.54% and 95.72%; measured local
and shared spilling requests were zero. Those counters do not establish that
the stack or local array accesses are free.

The evidence supports testing instruction count, instruction delivery and
dependency scheduling before rewriting memory storage. The no-instruction
signal can include fetch selection and instruction-cache misses; aggregate
counters alone cannot prove an instruction-cache bottleneck. See NVIDIA's
[warp-state definitions](https://docs.nvidia.com/nsight-compute/ProfilingGuide/).
The optional PC-sampling count was absent, so the report's missing-guidance
warning does not invalidate the available aggregate warp-state counters, but
we cannot attribute the waits to individual source lines.

The next recommended isolated experiment at that point was a fused, 16-word rolling SHA-256
schedule. The current implementation expands all 64 schedule words before
running compression rounds. Fusing expansion with compression may reduce live
temporaries or improve instruction scheduling. Compare emitted code and actual
whole-kernel speed; no improvement is established by this profile, and it does
not prove SHA-256 dominates curve arithmetic. Keep the selected production
binary until independent correctness checks and repeated thermal-controlled
benchmarks favor a candidate. Those SHA variants were subsequently tested and
rejected; the separate hash function was promoted. These paragraphs describe
the earlier analysis, not a recommendation to repeat the losing implementations.

## Running another measurement

From the project directory, stop any running solver and run this in your own
terminal, where sudo can request your password:

```bash
sudo /usr/bin/python3 tools/profile_kernel.py \
  --ncu /tmp/krackpot-ncu-profile/root/usr/bin/ncu --allow-gpu
```

The entire controller runs with permission to stop its own profiler and CUDA
children. It waits at least ten seconds and until the GPU core is at most 55°C.
Its cutoff is the smaller of 85°C and the reported device temperature limit
minus 2°C. It samples core telemetry approximately every 0.2 seconds, aborts on
missing telemetry, and limits the profiling subprocess to 45 seconds. A
dedicated process group allows it to terminate descendants even if the profiler
exits first. Cancellation is deferred during the TERM/KILL cleanup interval.
These controls do not guarantee a maximum temperature between samples and do
not measure hotspot or memory temperatures.

The run uses the synthetic known-key benchmark, an isolated working directory,
and one validated dispatch. Nsight may replay that dispatch several times for
counters. It collects the basic section set, with clock and cache control
disabled. It does not change power limits, fans, driver permissions, launchers,
or search checkpoints. Profiling throughput includes profiler overhead and
should not be compared with normal benchmark rates.

Each attempt writes a new private directory in `runs/profiles/`, with a JSON
report and, on success, `kernel.ncu-repz` or `kernel.ncu-rep`. Successful sudo runs return report
ownership to the invoking user. After inspecting the basic counters, a separate
short run with `--analysis stalls` can collect scheduler, warp-stall, memory and
compute sections. Do not infer a bottleneck from the failed permission attempt.

The normal search launcher still has no automatic temperature guard; this
controller protects profiling runs only.
