# Field multiplication PTX experiments

This batch targets full256×256→512 multiplication and its carry chains. All
builds retain the promoted separate hash wrapper, fused reduction,
cap96/H128/four batches/block64 and generic squaring. Production and real
checkpoints are preserved. No driver, clock, fan, voltage or power changes.

| Candidate | `KRACKPOT_MUL_PTX` | Change |
| --- | ---: | --- |
| baseline | 0 | Existing compiler-generated64-bit schoolbook accumulation |
| product-carry | 1 | Explicit low/high multiply-add and carry addition per product |
| row-sweeps | 2 | Low-product carry sweep followed by a high-product carry sweep per row |
| column-carry | 3 |96-bit column accumulator using low/high multiply-add with carry |

The single numeric option defaults to0. CMake rejects values outside0–3 and
rejects PTX together with the old compact-loop or C++ column options. All GPU
test targets receive the same option as the solver. CPU header builds use the
original portable arithmetic; CPU tests do not claim to execute PTX. The GPU
oracles are therefore essential before considering any performance result.

## Why these candidates

The existing profile identified multiplication accumulation as a major source
of integer instructions. Inspection also found the compiler already emits
`IMAD.WIDE.U32`, combined with explicit carry preparation; merely using an
intrinsic is not automatically an improvement.

The product candidate changes the dependency order within the same schoolbook
loop. The two-sweep candidate propagates carries along the low halves of a
whole row, then accumulates its high halves. The PTX column candidate is a
different instruction implementation of column accumulation, not a rerun of
the previous losing C++ column implementation.

A CPU-compiled standalone CUDA probe loads both operands into local values,
calculates the full product, and stores16 limbs. All variants compiled forSM89
with cap96. Static SASS instruction counts, including loads/stores and launch
bookkeeping, were:

| Variant | Total static instructions | IMAD-family | IADD3-family |
| --- | ---: | ---: | ---: |
| Baseline | 240 | 95 | 82 |
| Product carry | 312 | 131 | 99 |
| Row sweeps | 320 | 136 | 117 |
| Column carry | 176 | 68 | 28 |

These counts are for the standalone probe, not dynamic instructions or solver
runtime. Register allocation, scheduling and code size can change when inlined
into curve arithmetic. All three candidates still require full-solver testing.
Probe sources, cubins and disassembly are local under
`/tmp/krackpot-mul-probe/`; solver disassembly/resource evidence is saved in the
isolated build directories.

## Carry and alias correctness

Each assembly block owns its complete carry-flag lifetime. Scoped temporary
registers hold results until all input operands have been consumed; outputs
are copied at the end. The assembly has no hidden memory access and does not
depend on a carry surviving a function call or another assembly block.

For the product candidate, with B=2^32, each accumulated value is at most
(B−1)²+2(B−1)=B²−1, so its high half fits one limb. For two sweeps, every
low-half/high-half limb addition includes at most one incoming carry. The
intermediate row sum fits its nine-limb output, so no unrecorded final carry
exists. The column accumulator is below2^68 because each column has at most
eight64-bit products plus the preceding column carry;96 bits suffice.

The raw product requires an output separate from its two inputs, as used by
the solver and tests. Field multiplication remains safe for left, right and
identical-input/output aliases because it reduces a separate16-limb product.

Instruction semantics and assembly constraints were checked against NVIDIA's
[extended-precision PTX instructions](https://docs.nvidia.com/cuda/parallel-thread-execution/#extended-precision-integer-arithmetic-instructions)
and [inline PTX guide](https://docs.nvidia.com/cuda/inline-ptx-assembly/index.html).

## Reproduce and decision gates

```sh
python3 tools/optimization_suite.py --batch mul-ptx --prepare
python3 tools/optimization_suite.py --batch mul-ptx --run --allow-gpu
```

Preparation uses isolated `build-suite-mul-ptx-*` directories and freezes source,
executable and expected-vector identities in `runs/mul-ptx-suite/prepared.json`.
It compiles and runs each solver's CPU crypto tests and the baseline's full CPU
CTest suite. This batch increases random multiplication pairs from12,000 to
60,000, yielding61,576 independent field/curve vectors. Those include unequal
operands, maximal limbs, carry chains, arbitrary512-bit reductions, aliasing,
and curve/inversion checks. The usual20,808 square/inverse and1,284 hash vectors
and native known-key/exact-tail pipeline tests remain additional GPU gates.

The GPU controller requires verified AC and no competing CUDA client, waits
at least10 seconds and for<=55°C between actions, and uses the existing
device-clamped cutoff<=85°C. All configurations must pass correctness before
two-second ABBA screening. Consistent gains above1% median advance to ABBAABBA
confirmation; promotion qualification requires all four pairs positive and
median gain>2%. Qualifiers must pass baseline/candidate/baseline shuffled
checkpoint continuation using private state. These three multipliers are
mutually exclusive alternatives, so no combination is meaningful. No automatic
production promotion.

## Full-build inspection and CPU verification

Every isolated solver passed its CPU crypto self-test. All19 CPU CTest groups
passed, including the PTX batch configuration regression and the existing
independent math, exact-dispatch and checkpoint checks. These validate portable
fallbacks and the controller; actual assembly correctness was checked on GPU.

| Full solver | Registers | Stack bytes | Static SASS instructions |
| --- | ---: | ---: | ---: |
| Baseline | 96 | 4480 | 44832 |
| Product carry | 96 | 4480 | 46328 |
| Row sweeps | 81 | 4480 | 49984 |
| Column carry | 88 | 4480 | 34384 |

The register cap remained96 for every build. The compiler chose to use fewer
registers in the last two; no GPU hardware register/clock setting was changed.
The winning column build has about23.3% fewer static SASS instructions than
baseline. That is code footprint, not a dynamic instruction count or runtime
percentage. The throughput comparison measures the complete resulting build,
including its changed register allocation and scheduling.

## Guarded GPU results

Completed report:
`runs/mul-ptx-suite/run-20261115T132111.721245Z/report.json`.
The run completed36 validated actions without errors, with verified AC and
sampled peak76.28°C. Every configuration passed1,284 independent hash vectors,
20,808 square/inverse vectors,61,576 field/curve vectors and the native GPU
known-key/exact-tail pipeline checks.

| Candidate | Screening paired gains | Median | Decision |
| --- | --- | ---: | --- |
| Product carry | −7.16%, +1.89% | −2.63% | Inconsistent; no confirmation |
| Row sweeps | −14.88%, −10.16% | −12.52% | Slower in both pairs |
| Column carry | +12.11%, +14.39% | +13.25% | Advanced to confirmation |

The column candidate's four confirmation gains were+20.81%, +15.55%, +8.66%
and+17.04%: all positive, with **median paired gain16.30%**. Its four measured
rates were1105.78,1122.29,1054.20 and1143.22 Mkeys/s, against baseline
915.27,971.26,970.22 and976.74 Mkeys/s in balanced ABBAABBA order. These are
short-burst wall-throughput measurements including host transfers, not a
sustained-throughput guarantee or a claimed speedup for another GPU.

Baseline → column candidate → baseline shuffled continuation passed. The
three runs committed1,581,795,904,2,147,483,648 and1,907,865,024 keys, with saved
seed/order and exact position/count increments validated in private scratch
state. No combination was built because all candidates change the same knob.

The frozen GPU-tested winner is
`build-suite-mul-ptx-column-carry/krackpot_native`, SHA256:

```text
f25d25f93bbbd5e6e1f3f773d8a32c6a67a4b93a1536d933db775b7e4c56b32c
```

Recommendation: promote `KRACKPOT_MUL_PTX=3` while retaining fused reduction,
the separate hash wrapper, cap96/H128/four batches/block64, generic squaring,
and the other experimental options off. Production, root calibration and both
real Puzzle71 checkpoints retained identical SHA256 identities throughout this
experiment. No automatic promotion occurred. Raw reports, expected vectors,
disassembly and binaries remain outside Git.

## Production promotion, 2026-11-15

Following the user's request to promote, the exact frozen GPU-tested column
executable above was atomically installed at `build-reg96/krackpot_native`.
Its SHA256 was verified before and after installation. The production CMake
cache was configured with the measured winner's complete settings, including
`KRACKPOT_MUL_PTX=3`, so future rebuilds retain that choice. Global defaults and
the explicit64-register reference remain unchanged.

The installed executable passed CPU crypto self-tests; the winner build's full
CPU CTest suite passed all19 groups. The launcher's dry run selects the promoted
executable and the same shared Puzzle71 checkpoint. Calibration and both real
checkpoint files retained their SHA256 identities. No GPU workloads were run
during promotion because the installed executable is byte-for-byte the one
already validated and benchmarked on GPU.

The previous production executable is preserved locally at
`runs/promotions/ptx-column-20261115/previous-krackpot_native`, with an ignored
promotion record beside it. Use `./run-krackpot.sh` as before; no checkpoint
conversion, reset or new run directory is needed. See the complete production
rebuild command in [range controls and tuning](krackpot-native-ranges.md).
