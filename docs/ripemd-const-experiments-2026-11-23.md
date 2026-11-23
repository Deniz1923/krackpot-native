# `constexpr` RIPEMD-160 table and constant-folding experiments, 2026-11-23

This batch implements and measures roadmap item 22. All candidates retain the
promoted production settings: SM 8.9, cap96, `H128/G4`, `block64`,
`KRACKPOT_HASH_NOINLINE=ON`, `KRACKPOT_REDUCE_FUSED=ON`, `KRACKPOT_MUL_PTX=3`,
expanded SHA-256 (`KRACKPOT_SHA_VARIANT=0`), and single-kernel execution
(`KRACKPOT_SPLIT_KERNELS=OFF`). Production, checkpoints, and calibration files
were left unchanged (no automatic promotion).

## Motivation and candidates

In the verified Nov 21 PTX profile
(`runs/profiles/20261121T214057.656246Z/analysis.json`) and isolated hash
disassembly, `RM_R_L[80]`, `RM_R_R[80]`, `RM_S_L[80]`, and `RM_S_R[80]` in
`include/ripemd160.h` were `__device__ __constant__` arrays rather than
compile-time `constexpr` tables. Because the indices were opaque to `nvcc`,
`X[16]` stayed on the 64-byte local stack and every hash executed 160 `LDL`,
160 `ULEA`, and 80 `ULDC` instructions (~9.0% of all dynamic warp instructions
in the solver).

| Candidate | `KRACKPOT_RIPEMD_SCHEDULE` | Change |
| --- | ---: | --- |
| `baseline` | 0 | Existing `__constant__` tables and `X[16]` array |
| `const-tables` | 2 | `constexpr` `RL`/`RR`/`SL`/`SR`/`KL`/`KR`, scalar `x0..x7` registers, folded zero/`0x80`/`256` message words, sequential left-then-right step per round |
| `const-interleaved` | 3 | Same `constexpr` tables and constant folding, with interleaved left/right lane operations per round |
| `const-split-lanes` | 4 | Same `constexpr` tables and constant folding, running all 80 left rounds before all 80 right rounds |

Global CMake defaults remain `KRACKPOT_RIPEMD_SCHEDULE=0`.

## Full-build inspection and CPU verification

All 20 CPU CTest groups passed on `build-suite-ripemd-const-baseline`, including
17,976 CPU SHA-256/HASH160 oracle checks across 14 hash configurations in
`tests/test_hash_variants.py`.

| Build | Registers | Stack bytes | Static SASS | `LDL` | `STL` | `ULEA` | `ULDC` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `baseline` | 88 | 4,480 | 34,384 | 184 | 40 | 160 | 89 |
| `const-tables` | 86 | 4,416 | 33,744 | 24 | 36 | 0 | 9 |
| `const-interleaved` | 86 | 4,416 | 33,744 | 24 | 36 | 0 | 9 |
| `const-split-lanes` | 86 | 4,416 | 33,744 | 24 | 36 | 0 | 9 |

The rebuilt `baseline` matched the installed production binary's exact 34,384
SASS instructions and SHA-256 (`f79ada2786d7...`). All three candidates dropped
exactly 160 `LDL`, 4 `STL`, 160 `ULEA`, 80 `ULDC`, 64 stack bytes, 2 registers,
and 640 static SASS instructions.

## Guarded GPU results

Evidence: `runs/ripemd-const-suite/run-20261123T161248.501602Z/report.json`
(52 validated actions, verified AC throughout, peak sampled temperature
75.05°C below the 85°C cutoff). Every configuration passed 16,644 independent
GPU hash vectors, 20,808 square/inverse vectors, 13,893 field/curve vectors,
and the expanded native GPU pipeline self-test.

| Candidate | Screening ABBA (64 Mi) | Confirmation ABBAABBA (256 Mi) | Median confirmation | Decision |
| --- | --- | --- | ---: | --- |
| `const-tables` | +20.18%, +3.30% (median +11.74%) | +5.25%, +9.15%, +16.87%, +2.38% | **+7.20%** | Qualifies (4/4 pairs) |
| `const-interleaved` | +10.66%, +8.23% (median +9.44%) | +18.13%, +12.09%, +7.57%, +2.14% | **+9.83%** | Qualifies (4/4 pairs, best) |
| `const-split-lanes` | +0.14%, +4.59% (median +2.37%) | +9.00%, −0.85%, +3.82%, +9.64% | +6.41% | One negative pair; rejected |

In confirmation, `const-interleaved` measured `1169.66`, `1112.41`, `1120.39`,
and `1064.73 Mkeys/s` against `990.13`, `992.39`, `1041.51`, and
`1042.46 Mkeys/s` for baseline. Eliminating local-memory `LDL` traffic also
kept board power around 89–90 W while allowing SM clocks to sustain roughly
1995–2010 MHz versus 1943–1965 MHz on baseline. Note that pair 2's baseline
sample included a lower power reading (`70.53 W` median), while the remaining
three pairs were within ~1.4 W of each other; these remain short 2-second burst
comparisons, not a sustained thermal throughput guarantee.

Both qualifying candidates passed `baseline -> candidate -> baseline` shuffled
V3 checkpoint continuation in isolated scratch state:

- `const-tables`: `2,131,370,968`, `2,432,031,784`, and `2,147,483,648` keys
  committed (peaks 74.3°C, 76.2°C, 75.0°C).
- `const-interleaved`: `2,131,370,968`, `2,432,031,784`, and `2,147,483,648`
  keys committed (peaks 74.4°C, 75.1°C, 74.7°C).

Frozen GPU-tested best winner:
`build-suite-ripemd-const-const-interleaved/krackpot_native`, SHA-256:

```text
d42810d8f97ddb25ecfd5e91f12d7d7a4a9c55e5df93e9d55668a0c4b60f8f30
```

Recommendation: promote `KRACKPOT_RIPEMD_SCHEDULE=3` (`const-interleaved`)
into `build-reg96` and the `production-sm89` preset upon explicit approval.
Production binary, root calibration, and both Puzzle 71 checkpoints remained
unchanged throughout this experiment.

## Production promotion, 2026-11-23

Following the user's request to promote, the `production-sm89` preset in
`CMakePresets.json` was updated with `KRACKPOT_RIPEMD_SCHEDULE=3`, `build-reg96`
was reconfigured and rebuilt from that preset, and the exact frozen GPU-tested
executable above was atomically installed at `build-reg96/krackpot_native` with
its SHA-256 verified before and after installation:

```text
d42810d8f97ddb25ecfd5e91f12d7d7a4a9c55e5df93e9d55668a0c4b60f8f30
```

The installed executable passed `--selftest-cpu`, `./run-krackpot.sh --dry-run`
and `--plan` selected it under the existing shared Puzzle 71 checkpoint, and
`build-reg96` passed all 20 CPU CTest groups. Calibration and both real
checkpoint files retained identical SHA-256 identities throughout promotion; no
GPU work was run during promotion. The previous PTX production executable
(`f25d25f93bbbd5e6e1f3f773d8a32c6a67a4b93a1536d933db775b7e4c56b32c`) is archived
locally at `runs/promotions/ripemd-const-20261123/previous-krackpot_native`
alongside an ignored `promotion.json` record. Global CMake defaults and the
explicit 64-register baseline in `build/` remain unchanged.

## Reproduce

```sh
python3 tools/optimization_suite.py --batch ripemd-const --prepare
python3 tools/optimization_suite.py --batch ripemd-const --run --allow-gpu
```
