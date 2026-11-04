# CUDA optimization investigation, 2026-11-03

The current search reaches roughly 800 Mkeys/s in the user's real searches. The prior balanced register comparison favored cap96 by about 1.95%. This investigation did not run any GPU workload, modify solver sources, replace build binaries or touch checkpoints. Temporary compiler experiments are under `/tmp/krackpot-opt-audit-hrsfk6uw/`.

## Compiler evidence

Compiled the existing search kernel for SM89, optimization O3, fast math, register cap96, varying the inversion batch half-size in copied headers only. The copies derive nominal keys per thread as twice the resulting batch size, matching the existing default relationship. Every kernel object compiled successfully.

| Batch half-size | Keys per inversion batch | Private product array | Kernel stack frame | Spill stores / loads |
| --- | --- | --- | --- | --- |
| 32 | 65 | 1,056 bytes | 1,456 bytes | 4 / 4 bytes |
| 64 | 129 | 2,080 bytes | 2,480 bytes | 4 / 4 bytes |
| 128, current | 257 | 4,128 bytes | 4,528 bytes | 4 / 4 bytes |
| 256 | 513 | 8,224 bytes | 8,624 bytes | 4 / 4 bytes |

All use 96 registers. This establishes a large adjustable per-thread workspace; it does not establish a runtime speedup or a memory-bandwidth bottleneck. Private local arrays are separate from the small compiler-reported spill traffic. Smaller batches increase inversion/setup overhead per tested key. Their speed must be measured, not inferred from the smaller stack.

## Priorities

1. **Tune work per thread together with inversion batch size.** The current thread processes two 257-key batches, after deriving its initial point through mixed Jacobian additions and a field inversion. Testing four/eight batches per thread can amortize that setup without changing the private-array size. Compare batch half-sizes64/128 and batches-per-thread2/4/8, with cap96 as the baseline. More work per thread reduces thread count for a dispatch and may change hardware utilization. Each candidate needs known-key and exact-tail correctness checks before any throughput result is accepted.
2. **Specialized field squaring.** `fp_sqr` currently delegates to `fp_mul(a,a)`, whose source uses a generic8x8 limb multiplication. A square-specific implementation can exploit symmetric cross-products (36 distinct products versus64 source-level products), although carry/reduction work and compiler optimization determine the actual instruction savings. Inversions call many squarings, so this is worth investigating after measuring the first group. Requires independent big-integer differential tests, aliasing/carry-boundary cases, and GPU known-answer tests. No speedup is claimed yet.
3. **Hash register liveness and arithmetic instruction selection.** Inspect the generated SHA-256 schedule and field multiply/reduction assembly, then compare a rolling message schedule or carry-chain implementation if profiling supports it. The existing96-register kernel already has only4-byte spill stores/loads, so increasing the register cap blindly is not justified.
4. **Host overhead is a secondary target.** The loop still has a1ms sleep and synchronous base-coordinate uploads/readback. The sleep alone is about0.4% of a250ms dispatch. Host timing is needed before considering asynchronous pipelines/graphs, which complicate stop/save and failure handling. There is no evidence here of a large host-side speedup.

The current synthetic benchmark validates an independently derived hit every dispatch, but uses fixed4-million-key batches and a fixed base point. Production uses much larger calibrated dispatches and a changing base point. Candidate comparisons should include representative search-sized dispatches in isolated temporary sessions, repeat alternating candidate/baseline order, and record power/temperature. GPU execution requires separate explicit permission; preserve the existing baseline and checkpoints while testing.

NVIDIA's [CUDA Best Practices Guide](https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/index.html#local-memory) documents the private-array/local-memory and register-pressure tradeoffs. Compiler reports are available in each temporary variant's `compiler.txt` and the combined `results.json`.

## Authorized temperature-limited trials

The user authorized experiments while asking to limit heat. `tools/tune_kernel.py` builds six isolated cap96 configurations: half-size64/128 crossed with2/4/8 batches per thread. Full GPU known-key/tail self-tests precede measurement. Measurements use64-million-key synthetic dispatches in2-second bursts, with at least10seconds idle and a return to55C before every child. Candidate order reverses on the second round; a promising winner gets a separate ABBA confirmation against the baseline. No clocks, voltage, fan settings or power limits are changed; real search state is never opened by these test children.

An initial conservative65C cutoff aborted the third correctness run when a sampled reading returned67C. The controller stopped the child and ended that trial sequence; no throughput results were obtained. The report is `runs/benchmarks/thermal-tuning-20261103T182745Z/report.json`. The user then clarified that65C was too conservative. The device's NVIDIA report gives87C as its target temperature, so the resumed trials use85C rather than95C. Runtime cutoff is clamped to two degrees below the reported absolute target/max operating temperature; unavailable specifications retain the65C fallback. Relative T.Limit fields are not treated as absolute temperatures.

Temperature is sampled approximately every0.2seconds, with a1-second timeout per query. The cutoff is a sampled software stop threshold and can overshoot between readings; it is not a guaranteed maximum junction/hotspot temperature. This laptop does not expose a memory temperature in the NVIDIA report. Telemetry failure, overheating, child timeout, Ctrl+C and controller SIGTERM stop/reap the controller's own child and preserve a partial report. CPU regressions cover hot-start prevention, failed sensors, temperature cutoff and controller termination without running GPU workloads.

## Results and selected configuration

The resumed report is `runs/benchmarks/thermal-tuning-20261103T183238Z/report.json`. Every candidate passed its generalized GPU known-key and exact-tail suite. All measured bursts and correctness runs peaked at or below76C.

| Half-size | Batches/thread | Median Mkeys/s, two screening passes |
| --- | --- | --- |
|128|2, prior cap96 baseline|809.80|
|128|4, selected|862.52|
|128|8|830.69|
|64|2|673.40|
|64|4|743.34|
|64|8|789.00|

The selected geometry improved screening throughput by6.51%. The separate ABBA confirmation gave paired gains7.89% and15.67%; the latter baseline's sampled busy clock fell to about1838MHz, versus about1920MHz for its candidate. Report a conservative approximately6–8% improvement rather than attributing the full outlier to the kernel. Memory savings alone did not win: all half-size64 variants were slower than the baseline.

`tools/verify_kernel_resume.py` then resumed a temporary shuffled checkpoint from the baseline geometry into the selected geometry, verifying the same seed, saved position and exact committed-work delta. Both2-second runs completed, peak73C; details are in the adjacent `resume-verification.json`. Real search checkpoints were not used by these tests.

Promote only the local build-reg96 cache to half-size128/four batches per thread, retaining cap96 and the original64-register/two-batch build. Future builds can reproduce the selection with `-DKRACKPOT_BATCH_HALF=128 -DKRACKPOT_BATCHES_PER_THREAD=4 -DKRACKPOT_MAX_REGISTERS=96`. No launcher command or checkpoint format changes are needed. A faster full-utilization kernel can still heat the laptop continuously; these trials do not establish its steady-state temperature.
