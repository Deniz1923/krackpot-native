# Sharing paired-point inputs

This batch compares one narrowly scoped candidate with the promoted PTX column
multiplier. All other settings remain fixed: separate hash wrapper, fused
reduction, cap96/H128/four batches/block64, generic squaring, original hash
schedules. The option `KRACKPOT_POINT_SHARED` defaults off.

## Change and algebra

For P=(px,py), Q=(gx,gy), the two affine slopes share inverse(gx−px):

- P+Q uses numerator gy−py.
- P−Q uses numerator −gy−py, equivalently (−py)−gy.
- Both coordinate calculations subtract the same field sum px+gx.

The candidate computes −py once for the current batch centre, rather than
negating gy separately for each negative point. It computes px+gx once per
pair and passes the sum into the affine construction for both signs. It does
not change multiplication count, batch inversion, point offsets, valid-key
checks, centre advancement or checkpoint state.

The new forced-inline `affine_add_with_sum` holds the existing coordinate
arithmetic. The original `affine_add_with_lambda` API remains as a wrapper that
computes its own sum. Inputs are read before output coordinates are assigned,
preserving supported in-place output aliases.

## Inspection and independent correctness

A CPU-only `-lineinfo` cubin and `nvdisasm --print-line-info-inline` inspection
found the coordinate sum inside the per-point helper in the baseline sign loop;
the unused source-level outer sum was not evidence of existing runtime reuse.
The negative numerator also contained the gy negation. Diagnostic disassembly
and cubins are local under `/tmp/krackpot-point-pairs/`.

After the helper refactor, the disabled-option diagnostic emitted exactly the
same ordered SASS instruction lines as the pre-change diagnostic baseline:
34,384 instructions. Enabled sharing emitted34,400. Static code size can rise
despite removing repeated dynamic operations, and shared values can increase
register lifetimes; a speedup is not assumed from source operation counts.

The independent Python affine-group oracle now includes316 paired-point cases,
testing both P+Q and P−Q with ordinary and aliased outputs. These add a new
vector kind while preserving the existing binary record layout and old kinds.
Inputs with equal x coordinates are excluded from this affine-only helper
test; the existing Jacobian edge cases remain tested separately. Every vector
answer comes from Python integers/group arithmetic, not the candidate.

The field suite now checks13,892 vectors in five CPU header configurations,
including the shared-input path. The GPU vector parser accepts the new kind;
both actual device paths must match all13,892 independent records. Hash,
square/inverse and native pipeline tests remain additional gates. The native
pipeline includes positive/negative offsets, exact tails, invalid offsets and
high Puzzle71 starts.

```sh
python3 tools/optimization_suite.py --batch point-pairs --prepare
python3 tools/optimization_suite.py --batch point-pairs --run --allow-gpu
```

Preparation uses isolated `build-suite-point-pairs-*` directories, all CPU
tests and frozen source/binary/vector identities in `runs/point-pairs-suite/`.
GPU tests require verified AC, no competing CUDA client, at least10 seconds idle
and<=55°C between actions, and cutoff<=85°C clamped to the device limit. The
controller uses two-second ABBA screening and ABBAABBA confirmation for
consistent promising candidates. Qualification requires four positive
confirmation pairs with median gain>2%, followed by baseline/candidate/baseline
checkpoint continuation in private state. Production and real search state are
preserved during the experiment.

## Results

All19 CPU CTest groups passed, including the independent13,892-vector field
suite in five configurations and the new batch-isolation regression. Both
isolated solver builds passed CPU crypto self-tests. Full-build inspection
reported:

| Build | Registers | Stack bytes | Static SASS instructions |
| --- | ---: | ---: | ---: |
| Baseline | 88 | 4480 | 34384 |
| Shared inputs | 96 | 4480 | 34400 |

The register cap was96 for both builds; the compiler used more registers for
the candidate. This supports the live-state tradeoff, but does not by itself
prove the cause of the measured performance result.

Completed GPU report:
`runs/point-pairs-suite/run-20261115T140330.971659Z/report.json`.
All12 actions completed without errors, with verified AC and sampled peak
73.04°C. Both builds passed1,284 independent hash vectors,20,808 square/inverse
vectors,13,892 field/curve vectors (including the316 new paired cases), and
native GPU known-key/exact-tail pipeline tests.

| ABBA run | Build | Mkeys/s |
| --- | --- | ---: |
| 1 | Baseline | 1092.89 |
| 2 | Shared inputs | 1092.80 |
| 3 | Shared inputs | 1069.08 |
| 4 | Baseline | 1056.28 |

Paired gains were−0.0082% and+1.2118%, with median+0.6018%. The first pair
is effectively tied and the median is below the1% screening threshold. The
candidate did not advance to confirmation, so no checkpoint continuation
search was run and nothing was promoted. This run provides no confirmed
throughput improvement; it does not establish that every paired formula is
slower. Multiplication-saving algebraic alternatives were not attempted.

Keep `KRACKPOT_POINT_SHARED=OFF`. The promoted production executable, root
calibration and both real search checkpoints retained identical SHA256
identities. No hardware settings were changed. The portable helper refactor
preserves the old API and baseline instruction stream, while retaining the
isolated candidate and independent tests for review. Raw reports, vectors and
build output remain outside Git.
