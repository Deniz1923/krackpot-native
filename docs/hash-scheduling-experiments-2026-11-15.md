# Hash scheduling around the PTX multiplication winner

This batch tests new SHA-256 and RIPEMD-160 dependency schedules against the
promoted PTX column multiplier. Every build retains `KRACKPOT_MUL_PTX=3`, fused
reduction, the separate hash wrapper, cap96/H128/four batches/block64, generic
squaring, expanded SHA and RIPEMD unroll16. Production and real search state
remain unchanged during the experiment.

| Candidate | Only changed option | Change |
| --- | --- | --- |
| sha-preadd | `KRACKPOT_SHA_SCHEDULE=1` | Pre-add all round constants after message expansion, then group the state-dependent sum |
| sha-ptx | `KRACKPOT_SHA_SCHEDULE=2` | Pre-added constants plus explicit PTX rounds, interleaving the two independent sigma paths |
| ripemd-paired | `KRACKPOT_RIPEMD_SCHEDULE=1` | Prepare both lanes' message/constant sums, calculate both results, then advance both states |

The schedules default to0. New SHA schedules require expanded SHA; CMake and
the header reject mixing them with old rolling variants. The RIPEMD candidate
uses compile-time phase constants to avoid adding device constant-table loads.
No old rolling schedule, reduced unroll factor or function boundary is retried.

## Correctness and code-generation gates

`tests/test_hash_variants.py` checks11 CPU configurations against hashlib:
the original six, the three new schedules, and both SHA schedules combined
with paired RIPEMD. This is14,124 SHA-256/HASH160 message checks. It also checks
the truth-table constants used for SHA choice, majority and three-input XOR.
CPU SHA schedule2 uses a portable equivalent; these checks do not execute PTX.

The explicit SHA assembly uses scoped temporary registers and consumes all
inputs before writing either output. Its rotations and logic were checked
against NVIDIA's [PTX instruction reference](https://docs.nvidia.com/cuda/parallel-thread-execution/).
The algorithm, fixed message padding, byte order, initial state and digest
formats remain unchanged. All arithmetic is unsigned32-bit modular arithmetic.

The GPU batch expands the hash oracle to16,644 independently generated
SHA-256/HASH160 vectors: both compressed-key prefixes, zero/all-one payloads,
individual bit patterns and16,384 deterministic random messages. Each candidate
also runs20,808 square/inverse vectors,13,576 independent field/curve vectors
and the native known-key/exact-tail pipeline test. All correctness gates must
pass before any benchmark comparison.

```sh
python3 tools/optimization_suite.py --batch hash-scheduling --prepare
python3 tools/optimization_suite.py --batch hash-scheduling --run --allow-gpu
```

Preparation uses isolated `build-suite-hash-scheduling-*` directories, CPU
crypto self-tests and CTest, and freezes source/binary/vector identities in
`runs/hash-scheduling-suite/prepared.json`. The GPU controller retains verified
AC, exclusive compute-process ownership, at least10 seconds idle and<=55°C
between actions, and a device-clamped cutoff<=85°C. It screens in two-second
ABBA bursts and confirms consistent promising candidates with ABBAABBA.
Qualification requires four positive confirmation pairs and median gain>2%.
An independently qualifying SHA and RIPEMD change may be combined, but the
combination must pass correctness and beat both baseline and the best
individual. Winners also require baseline/candidate/baseline checkpoint
continuation in private state. No automatic production promotion.

## CPU checks and full-build inspection

All19 CPU CTest groups passed, including14,124 independent hash message checks
across11 configurations and the new batch-isolation regression. Every solver
also passed its CPU crypto self-test. Final CUDA code differs for all three
candidates; the pre-added schedule has the same static instruction count as
baseline but different instructions/order.

| Build | Registers | Stack bytes | Static SASS instructions |
| --- | ---: | ---: | ---: |
| Baseline | 88 | 4480 | 34384 |
| SHA pre-add | 88 | 4480 | 34384 |
| SHA PTX | 88 | 4480 | 34392 |
| RIPEMD paired | 88 | 4480 | 34304 |

These are whole-kernel static code/resource counts, not dynamic instruction
counts or measured runtime percentages. During preparation the RIPEMD phase
constants were changed to compile-time values; the source-identity guard rejected
the earlier preparation, and all builds/checks were regenerated before GPU use.

## Guarded GPU results

Completed report:
`runs/hash-scheduling-suite/run-20261115T134255.348764Z/report.json`.
The run completed36 validated actions without errors, with verified AC and
sampled peak76.04°C. Every build passed16,644 independent GPU hash vectors,
20,808 square/inverse vectors,13,576 field/curve vectors and the native
known-key/exact-tail pipeline self-test.

| Candidate | Screening paired gains | Screening median | Outcome |
| --- | --- | ---: | --- |
| SHA pre-add | −0.60%, +5.03% | +2.21% | Mixed; did not advance |
| SHA PTX | +3.72%, +5.34% | +4.53% | Advanced to confirmation |
| RIPEMD paired | +2.04%, −0.02% | +1.01% | One gain and a near tie; did not advance |

SHA PTX's four confirmation gains were+5.84%, −3.13%, +3.72% and−4.09%, with
median+0.30%. Two pairs won and two lost, so the screening gain did not reproduce
consistently. RIPEMD's second screening pair differed by only0.19 Mkeys/s
(1068.42 versus1068.61), which provides no evidence of a meaningful regression
or gain. The existing decision gates were retained: no candidate qualified.

No combined build or checkpoint continuation search was needed because no
change qualified. Keep production's PTX column multiplier, fused reduction,
separate hash wrapper and existing cap96/H128/four-batch/block64 geometry, with
both new hash scheduling options at0. The production executable, calibration
and both real search checkpoints retained their SHA256 identities. No hardware
settings were changed. Raw reports, vectors and build output remain outside Git.

These results reject promotion from this run; they do not establish that every
alternative hash schedule is slower. The short-burst timing variation is large
enough to require confirmation before treating small screening gains as real.
