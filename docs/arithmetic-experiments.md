# Arithmetic experiment batch, 2026-11-08

This batch implements roadmap item6 and prepares two isolated experiments
motivated by the promoted kernel's integer instruction profile. It does not
automatically promote an optimization. The subsequent GPU run confirmed fused
reduction as a measured winner, followed by an authorized production promotion;
see the results below. Search checkpoints remain unchanged.

The comparison baseline is the promoted separate hash implementation: cap96,
H128/G4, block64, expanded SHA, RIPEMD unroll16, generic squaring and ordinary
multiplication/reduction. Global CMake defaults remain the original defaults.

| Candidate | Only difference from comparison baseline |
| --- | --- |
| `mul-column` | `KRACKPOT_MUL_COLUMN=ON`: column-wise full multiplication with a 96-bit accumulator |
| `reduce-fused` | `KRACKPOT_REDUCE_FUSED=ON`: combine the first reduction fold's two carry passes |

Both options default off. This is a full unequal-operand multiplier, distinct
from the previously measured symmetric square and compact-loop candidates.
It uses ordinary integer C++ so the CUDA compiler can schedule the operations;
no handwritten PTX or driver/hardware changes are involved.

## Arithmetic bounds

Write B=2^32, c=B+977, p=B^8−c. A multiplication column accumulates at most
eight products smaller than B² plus the preceding column's carry. The total
is below 2^68; a 64-bit low accumulator and 32-bit overflow counter suffice.
Each emitted limb removes the low 32 bits before advancing the column.

For reduction, split an arbitrary 512-bit input into L+B^8 H. The fused pass
computes L+977H+BH one limb at a time, with every sum below 980B. Its high
part e is at most B+977. Folding e*c adds less than 2^65 and leaves a carry
of at most one above bit255. Folding that carry adds c. If this overflows,
the wrapped value is below c, so the final carry fold is below 2c and cannot
overflow again. The result lies below B^8; one conditional subtraction of p
therefore produces the canonical residue. All bounds apply to arbitrary
512-bit inputs, not only products of canonical field elements.

## Independent correctness gate

`tests/test_field.py` uses Python integers for full products and modulo p,
and a separate affine curve group law for expected curve results. It compiles
the actual device headers for CPU execution in four configurations: baseline,
each individual option, and both together. Its 13,576 deterministic vectors
cover:

- Unequal operands, all-ones limbs, long carry chains, individual bits and
  seeded random 256-bit pairs.
- Arbitrary 512-bit reduction inputs, p multiples and their neighbors,
  including values near the maximum 512-bit input.
- Field multiplication with a separate output, left/right output aliases,
  and identical inputs/output for squaring.
- Jacobian doubling and mixed addition, separate and in place, infinity,
  equal/opposite points, random scalar multiples and nontrivial Z scaling.
- The search kernel's affine slope/addition helper, including output aliases.

There are 12,936 arithmetic and640 curve vectors. Each arithmetic vector
checks six outputs; each curve vector checks six outputs. Expected answers
never come from the candidate implementation. Curve comparisons normalize
to independent expected affine points; infinity is explicitly represented.

The same expected vectors are serialized for `test_field_gpu`. That executable
requires `--allow-gpu`, validates record counts, kinds and exact file length
before CUDA allocation, and compares every output word. It is built by CMake
but is deliberately absent from CTest. Existing square/inverse, hash, pipeline
and checkpoint tests remain additional gates.

## Reproduce and run later

CPU-only preparation (compiles CUDA, executes no GPU work):

```sh
python3 tools/optimization_suite.py --batch arithmetic --prepare
```

This creates three isolated `build-suite-arithmetic-*` directories, runs CPU
checks, and writes executable/vector/source SHA256 identities to
`runs/arithmetic-suite/prepared.json`. It does not rebuild `build-reg96`.
The old experiment matrix and its reports remain separate. Changing source
or a prepared artifact invalidates preparation rather than reusing stale tests.

Once GPU testing is authorized, with AC connected and other searches stopped:

```sh
python3 tools/optimization_suite.py --batch arithmetic --run --allow-gpu
```

The existing controller verifies AC throughout, waits at least10 seconds and
for <=55°C before each action, clamps cutoff to <=85°C and the device limit,
and monitors competing CUDA processes. All three builds must pass independent
field/curve, square/inverse, hash and pipeline correctness before comparisons.
Two-second ABBA screening is followed by ABBAABBA confirmation only for
consistent promising candidates. Confirmation requires all four pairs positive
and median gain >2%. If both changes qualify, their combination must pass
correctness and beat both baseline and the best individual candidate.
Qualifying candidates must also pass baseline/candidate/baseline checkpoint
continuation in private temporary state. No automatic production promotion.

Interrupted runs can resume with the saved report path:

```sh
python3 tools/optimization_suite.py --resume runs/arithmetic-suite/run-TIMESTAMP/report.json --allow-gpu
```

The report itself selects the prepared batch when resuming. All raw reports,
vectors, binaries and real search state stay outside Git.

## Preparation findings

All19 CPU CTest groups passed. The independent field/curve oracle passed
13,576 vectors in each of the four configurations (54,304 vector evaluations).
The three isolated CUDA executables and their GPU test targets compiled;
CPU known-answer self-tests passed for all three solver builds.

CPU-only resource inspection reports96 registers for all three search kernels.
Baseline and column multiplication use4576 stack bytes; fused reduction uses
4480. These are compiler resource counts, not measured performance or GPU
correctness results. The existing production executable and both local Puzzle71
checkpoints retained identical bytes throughout preparation. No GPU workloads
were executed.

## GPU results, 2026-11-08

The user ran the guarded suite on AC. Saved evidence is local at
`runs/arithmetic-suite/run-20261108T140859.404930Z/report.json`.
The report completed without errors:28 validated actions, with sampled peak
74.53°C below the85°C cutoff. All three configurations passed1,284 independent
hash vectors,20,808 square/inverse vectors,13,576 field/curve vectors and the
GPU pipeline self-test.

| Candidate | Screening paired gains | Confirmation paired gains | Decision |
| --- | --- | --- | --- |
| Column multiplication | −26.12%, −17.76% | Not run | Reject this implementation |
| Fused reduction | +9.86%, +0.18% | +5.69%, +12.70%, +10.72%, +0.63% | Qualifies; median paired gain +8.20% |

Fused reduction's confirmation throughput was959.88–996.90 Mkeys/s, versus
884.56–953.87 Mkeys/s for the separate-hash baseline. All four confirmation
pairs improved, although the spread is substantial and one gain was only0.63%.
The8.20% figure is the median of paired percentage gains, not a guarantee of
sustained throughput or equal improvement in every operating condition.

Baseline → fused reduction → baseline checkpoint continuation passed, with
1,655,713,632,1,844,130,404 and1,600,429,628 keys committed respectively.
The controller verified saved seed/order and exact committed-count increments
across the executable changes. No combination was built because only one
candidate qualified.

Recommendation: promote fused reduction while retaining the separate hash,
cap96/H128/G4/block64 and ordinary multiplication. Column multiplication remains
off. This run did not automatically replace the production executable or alter
launcher settings. Short cooled bursts establish the comparison above; sustained
thermal throughput remains a separate roadmap item.

## Production promotion, 2026-11-08

After the user requested continuation, `build-reg96` was configured with the
winning flags, rebuilt, and passed all19 CPU CTest groups. To retain the exact
identity already checked on GPU, the launcher-path executable was then atomically
replaced with the verified `reduce-fused` experiment executable. Its SHA256 is:

```text
bcf4216978741adf268de8e6fa081c7b6d951acf76d38b69d50899c3f7f8a52d
```

CPU crypto self-tests passed on that exact executable. The launcher's dry run
selects it under the existing shared checkpoint path. Both search checkpoint
files retained their SHA256 identities; no search or GPU workloads were run
during promotion. The previous production executable is retained locally at
`runs/promotions/fused-reduction-20261108/previous-krackpot_native`; the same
directory holds an ignored promotion record.

Run `./run-krackpot.sh` as before. It now uses fused reduction, with the same
separate hash, cap96/H128/G4/block64 and ordinary multiplication. The complete
rebuild command is in [range controls and tuning](krackpot-native-ranges.md).
Global CMake defaults and the explicit64-register baseline remain unchanged.

## Reduction after PTX column multiplication

The `reduction` suite uses the promoted PTX column multiplier, separate device
hash, and fused reduction as its baseline. Its rebuilt baseline emitted the
same 34,384 SASS instructions and encodings as the installed solver.

- `ptx-fold` uses an explicit multiply-add and carry chain in the first
  reduction fold. The remaining folds and canonical subtraction follow the
  existing path. The first fold is valid for any 512-bit input.
- `stream-fold` stores the first eight product limbs. Each subsequent limb
  immediately enters the first reduction fold, using the previous high limb
  and the fold carry. Only the final excess reaches the remaining folds.
  The raw multiply and standalone reducer remain independently testable.

With B = 2^32, each fold limb sums a low word, 977 times the current high
word, the preceding high word, and the carry. The total stays below 980B.
The first-fold excess is at most B+977. Both candidates preserve canonical
reduction and the field multiply's input/output aliases. The stream path
stages its eight output words locally before writing to the caller's result.
The carry instructions follow the [NVIDIA PTX ISA reference](https://docs.nvidia.com/cuda/parallel-thread-execution/).

```sh
python3 tools/optimization_suite.py --batch reduction --prepare
python3 tools/optimization_suite.py --batch reduction --run --allow-gpu
```

Preparation passed all 19 CPU CTest groups, including the portable streamed
path against independent Python answers. The GPU batch uses 61,893 field/curve
vectors per build, including 60,000 seeded random operand pairs. Arithmetic
records check arbitrary 512-bit reduction and field multiplication with
in-place aliases. Other records cover curve operations.
All three builds used 88 registers and a 4,480-byte stack. Static kernel
instruction counts were 34,384 baseline, 35,064 PTX, and 34,408 streaming.

| Candidate | Paired screening gains | Median | Result |
| --- | --- | ---: | --- |
| Explicit PTX carries | −3.17%, −4.84% | −4.01% | Slower in both pairs |
| Streaming fold | +0.91%, +0.16% | +0.53% | Below the 1% screening threshold |

All three builds passed the GPU field and curve, square and inverse, hash, and
pipeline checks. The guarded run completed 20 actions with a sampled peak of
76.83°C. Neither candidate advanced to confirmation. The production executable,
search checkpoints, and calibration files retained their recorded hashes.
Evidence: `runs/reduction-suite/run-20261121T213439.170199Z/report.json`.

### Current PTX production profile

Nsight Compute collected software instruction counters on a single validated
4,194,304-key synthetic dispatch. The diagnostic build used the promoted
sources at `4e71d37` with `-lineinfo`. All six allocated cubin sections matched
the installed production binary byte for byte. The profiler sampled a peak
of 53°C and verified the source attribution totals against its raw counters.

| Instruction attribution | Earlier separate-hash profile | PTX production profile |
| --- | ---: | ---: |
| Field arithmetic | 46.78% | 36.90% |
| SHA-256 | 25.25% | 29.98% |
| RIPEMD-160 | 25.27% | 30.01% |
| Total dynamic warp instructions | 696,140,255 | 586,310,307 |

The same synthetic dispatch size executed about 15.8% fewer warp instructions
with the PTX production build. This comparison bundles fused reduction and
PTX multiplication relative to the earlier profile. It measures instruction
count, not time. Affine coordinate construction accounts for 14.71% of current
warp instructions by outer call site. Batch and initial inversion together
account for 6.90%, excluding forward and backward batch products. The first
reduction-fold sum is associated with 3.11% by source-line attribution,
which can overlap with other lines.

Evidence: `runs/profiles/20261121T213343.666788Z/`. Hardware stalls,
occupancy, and memory counters remain pending because the driver restricts
them to administrators and noninteractive sudo requires a password.

To collect those counters interactively with the verified diagnostic build:

```sh
sudo python3 tools/profile_kernel.py \
  --ncu .local-tools/nsight-compute/root/usr/bin/ncu \
  --binary build-profile-ptx/krackpot_native --analysis all --allow-gpu
```
