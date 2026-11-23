# PTX symmetric column squaring experiments, 2026-11-23

This batch implements and measures roadmap item 25. All builds retain the
promoted production settings: SM 89, cap96, `H128/G4`, `block64`,
`KRACKPOT_HASH_NOINLINE=ON`, `KRACKPOT_REDUCE_FUSED=ON`,
`KRACKPOT_REDUCE_COMPACT=ON`, `KRACKPOT_MUL_PTX=3`, `KRACKPOT_ADD_PTX=ON`,
`KRACKPOT_RIPEMD_SCHEDULE=3`, expanded SHA-256 (`KRACKPOT_SHA_VARIANT=0`), and
single-kernel execution (`KRACKPOT_SPLIT_KERNELS=OFF`). Production, checkpoints,
and calibration files were left unchanged (no automatic promotion).

## Motivation and algorithm

In the promoted build, `fp_sqr` called `fp_mul(a, a, r)`, executing 64 PTX
`mad.lo.cc`/`madc.hi.cc`/`addc` multiply triples (192 PTX instructions) on
every squaring (~2 squarings/key across `affine_add` and `fp_inv`). The
earlier `KRACKPOT_SPECIALIZED_SQUARE` option lost before PTX column
accumulation existed because it used 64-bit C++ column math.

`KRACKPOT_SQUARE_PTX` implements a three-pass PTX symmetric column squarer in
`u256_square` (`include/uint256_device.h`):

1. **Off-diagonal column accumulation (28 products `0 <= i < j <= 7`)**:
   accumulates columns `1..13` with the same 96-bit PTX carry accumulator
   `(lo, mid, hi)` as `KRACKPOT_MUL_PTX=3` (`84` PTX instructions). Since the
   maximum off-diagonal sum for `A = 2^256 - 1` is strictly below `2^480`,
   `r[15]` before doubling is provably `0`.
2. **Parallel doubling**: shifts `r[1..14]` left by 1 bit using independent
   `__funnelshift_l` instructions (`r[15] = r[14] >> 31`, `r[0] = 0`).
3. **Diagonal addition (8 squares `a[k]^2`)**: adds all eight 64-bit diagonal
   squares into `r[0..15]` in two carry-linked 8-limb PTX blocks (`mad.lo.cc` /
   `madc.hi.cc`, staying below the 30-operand inline-asm limit). Total: ~117
   PTX instructions and 36 multiplies vs 192 instructions and 64 multiplies.

| Candidate | `KRACKPOT_SQUARE_PTX` | `fp_sqr` linkage |
| --- | ---: | --- |
| `baseline` | 0 | Calls `fp_mul(a, a, r)` |
| `square-auto` | 1 | `static __device__` (compiler-chosen inline) |
| `square-noinline` | 2 | `static __device__ __noinline__` |
| `square-inline` | 3 | `static __device__ __forceinline__` |

Global CMake default remains `KRACKPOT_SQUARE_PTX=0`.

## Full-build inspection and CPU verification

All 20 CPU CTest groups passed on `build-suite-square-ptx-baseline`.

| Build | Registers | Stack bytes | Static SASS | `IMAD` | `IADD3` | `SHF` | `LDL` | `STL` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `baseline` | 96 | 4,464 | 22,176 | 10,401 | 6,823 | 814 | 40 | 42 |
| `square-auto` | 96 | 4,448 | 21,040 | 9,464 | 6,295 | 1,276 | 39 | 41 |
| `square-noinline` | 96 | 5,056 | 16,952 | 7,092 | 5,242 | 831 | 104 | 213 |
| `square-inline` | 96 | 4,448 | 21,040 | 9,464 | 6,295 | 1,276 | 39 | 41 |

The rebuilt `baseline` matched the installed production binary's exact 22,176
SASS instructions and SHA-256 (`0a898732b86b...`). `square-auto` and
`square-inline` emitted identical SASS (`69cbfbae7d09...`), cutting 937 `IMAD`,
528 `IADD3`, 16 stack bytes, and 1,136 total static SASS instructions while
keeping `LDL`/`STL` slightly below baseline. `square-noinline` spilled heavily
(`5,056 B` stack, `LDL=104`, `STL=213`).

## Guarded GPU results

Evidence: `runs/square-ptx-suite/run-20261123T172230.749489Z/report.json`
(36 validated actions, verified AC throughout, peak sampled temperature
77.07°C below the 85°C cutoff). All 4 builds passed 1,284 GPU hash vectors,
20,808 raw/field/in-place square and inverse vectors, 56,139 field/curve/
add/sub/neg vectors, and the expanded native GPU pipeline self-test.

| Candidate | Screening ABBA (64 Mi) | Confirmation ABBAABBA (256 Mi) | Median confirmation | Decision |
| --- | --- | --- | ---: | --- |
| `square-auto` | +6.69%, −3.73% (median +1.48%) | Not run | — | Identical SASS to `square-inline`; 1 low-power/clock dip in screening (`1927.5 MHz / 73.6 W`) |
| `square-noinline` | −0.28%, −3.33% (median −1.81%) | Not run | — | Slower in both pairs (ABI spills) |
| `square-inline` | +5.87%, +1.72% (median +3.79%) | +1.56%, +7.81%, +3.46%, +2.61% | **+3.03%** | **Qualifies (4/4 pairs)** |

In confirmation, `square-inline` measured `1300.11`, `1272.24`, `1294.95`, and
`1262.39 Mkeys/s` against `1280.18`, `1180.12`, `1251.64`, and
`1230.31 Mkeys/s` for baseline:

- Pair 0: `+1.56%` (`1300.11` vs `1280.18 Mkeys/s`) at lower clock/power
  (`2017.5 MHz / 87.84 W` vs `2040.0 MHz / 90.07 W`).
- Pair 1: `+7.81%` (`2010.0 MHz / 89.19 W` vs baseline `1912.5 MHz / 81.40 W`).
- Pair 2: `+3.46%` at identical clock (`2010.0` vs `2010.0 MHz`) and lower
  power (`88.71` vs `89.62 W`).
- Pair 3: `+2.61%` at `60 MHz` lower clock and `8.1 W` lower power
  (`1942.5 MHz / 81.03 W` vs `2002.5 MHz / 89.10 W`).

`square-inline` passed `baseline -> square-inline -> baseline` shuffled V3
checkpoint continuation in isolated scratch state (`2,642,955,008`,
`2,725,754,112`, and `2,684,354,560` keys committed in 2s bursts, peaks
`76.4°C`, `74.3°C`, `74.3°C`).

Frozen GPU-tested winner:
`build-suite-square-ptx-square-inline/krackpot_native`, SHA-256:

```text
20d14db203bdbf9bd78ed423826b2aba1bff5f138e41b081d60be09222b19343
```

Recommendation: promote `KRACKPOT_SQUARE_PTX=3` (`square-inline`) into
`build-reg96` and the `production-sm89` preset upon explicit approval.
Production binary, root calibration, and both Puzzle 71 checkpoints remained
unchanged throughout this experiment.

## Production promotion, 2026-11-23

Following the user's request to promote, the `production-sm89` preset in
`CMakePresets.json` was updated with `KRACKPOT_SQUARE_PTX=3`, `build-reg96` was
reconfigured and rebuilt from that preset, and the exact frozen GPU-tested
executable above was atomically installed at `build-reg96/krackpot_native` with
its SHA-256 verified before and after installation:

```text
20d14db203bdbf9bd78ed423826b2aba1bff5f138e41b081d60be09222b19343
```

The installed executable passed `--selftest-cpu`, `./run-krackpot.sh --dry-run`
and `--plan` selected it under the existing shared Puzzle 71 checkpoint, and
`build-reg96` passed all 20 CPU CTest groups. Calibration and both real
checkpoint files retained identical SHA-256 identities throughout promotion; no
GPU work was run during promotion. The previous `field-ptx` production
executable (`106921238a5df8e592bb42b32fa211240fb230c0ec8785c0650ddaf38b5efff9`)
is archived locally at
`runs/promotions/square-ptx-20261123/previous-krackpot_native` alongside an
ignored `promotion.json` record. Global CMake defaults and the explicit
64-register baseline in `build/` remain unchanged.

## Reproduce

```sh
python3 tools/optimization_suite.py --batch square-ptx --prepare
python3 tools/optimization_suite.py --batch square-ptx --run --allow-gpu
```
