# PTX field add/sub and compact final reduction experiments, 2026-11-23

This batch implements and measures roadmap item 26. All builds retain the
promoted production settings: SM 89, cap96, `H128/G4`, `block64`,
`KRACKPOT_HASH_NOINLINE=ON`, `KRACKPOT_REDUCE_FUSED=ON`, `KRACKPOT_MUL_PTX=3`,
`KRACKPOT_RIPEMD_SCHEDULE=3`, expanded SHA-256 (`KRACKPOT_SHA_VARIANT=0`), and
single-kernel execution (`KRACKPOT_SPLIT_KERNELS=OFF`). Production, checkpoints,
and calibration files were left unchanged (no automatic promotion).

## Motivation and candidates

In the Nov 21 PTX hardware profile
(`runs/profiles/20261121T214057.656246Z/analysis.json`), the #2 and #3 stall
hotspots in the entire kernel were both in `include/uint256_device.h`:

- `u256_sub_raw` (`4.58%` of dynamic instructions, 28,250 not-issued stall
  samples), using 64-bit `uint64_t` borrow emulation plus branchy `u256_geq` in
  `fp_add`/`fp_sub`.
- `mod_p`'s second and third `uint64_t` carry folds (`4.32%` of dynamic
  instructions, 22,290 stall samples), followed by a provably unreachable fourth
  fold plus `u256_geq` and `u256_sub_raw`.

| Candidate | `KRACKPOT_ADD_PTX` | `KRACKPOT_REDUCE_COMPACT` | Change |
| --- | :---: | :---: | --- |
| `baseline` | OFF | OFF | Promoted `KRACKPOT_RIPEMD_SCHEDULE=3` + `KRACKPOT_MUL_PTX=3` build |
| `add-ptx` | ON | OFF | PTX `add.cc`/`addc.cc`/`sub.cc`/`subc.cc` for `u256_add_raw`/`u256_sub_raw` and branchless `fp_add`/`fp_sub`/`fp_neg` |
| `reduce-compact` | OFF | ON | PTX 3-limb Fold 2 (`rr + e*(B+977)`) + fused branchless canonical add/select on `(c2 \| c3)`, dropping Fold 4 and `u256_geq` |
| `both` | ON | ON | Both changes enabled together |

## Carry, alias, and 512-bit reduction bounds

Write `B = 2^32`, `c = B + 977`, `p = B^8 - c`.

- **`fp_add(a, b, r)`** for canonical `a, b < p`: `a + b >= p` iff `(a + b)`
  overflows `B^8` (`cab = 1`) or `((a + b) mod B^8) + c` overflows `B^8`
  (`cred = 1`). When `cab = 1`, `s = a + b - B^8 <= B^8 - 2c - 2`, so
  `s + c = a + b - p < p`. Selecting `(cab | cred) ? (s + c) : s` is exact and
  branchless.
- **`fp_sub(a, b, r)`** for canonical `a, b < p`: `subc.u32 bw, 0, 0` yields
  `0xFFFFFFFF` on borrow and `0` otherwise. Subtracting `(bw & 977, bw & 1, 0..0)`
  adds `p` modulo `B^8` when `a < b` (never underflowing since `s >= c + 1`) and
  is a no-op when `a >= b`.
- **`mod_p` compact final fold** for arbitrary 512-bit input `A < B^16`: after
  the fused first fold, `e <= B + 977`, so `e * c <= B^2 + 1954*B + 977^2 < 2*B^2`
  fits in three 32-bit limbs `(f0, f1, f2)` with `f2 <= 1`. Adding `(f0, f1, f2)`
  into `rr` yields `(s, c2)` with `c2 in {0, 1}`. Whenever `c2 == 1`,
  `s <= B^2 + 1954*B + 977^2 - 1 << p - c`, so `s + c` can neither overflow
  `B^8` nor reach `p`. Therefore one branchless `+ c` and select on `(c2 | c3)`
  produces the canonical residue for every 512-bit input.
- Every PTX `asm` block consumes all input limbs before writing outputs and
  keeps its carry-flag lifetime strictly inside the block, preserving all
  in-place aliases (`r == a`, `r == b`, `a == b`).

## Full-build inspection and CPU verification

`tests/field_vectors.h` and `tests/test_field.py` were expanded with a new
`kind == 3` oracle suite directly testing `fp_add`, `fp_sub`, `fp_neg`,
`fp_dbl`, `fp_tri`, and all in-place aliases across canonical boundary values
(`0, 1, 976..978, 2^32±1, 2^32+976..978, p-2^32-978, p-2, p-1`, sums `p-1, p,
p+1, 2p-2`, differences `-1, 0, 1`) and random pairs. All 20 CPU CTest groups
passed, including 18,138 CPU field/curve vectors across 8 configurations
(including the portable `reduce-compact` proof).

| Build | Registers | Stack bytes | Static SASS | `IMAD` | `IADD3` | `BRA` | `LDL` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `baseline` | 86 | 4,416 | 33,744 | 14,633 | 9,645 | 1,203 | 24 |
| `add-ptx` | 84 | 4,416 | 27,160 | 12,851 | 8,340 | 765 | 25 |
| `reduce-compact` | 96 | 4,480 | 26,184 | 11,154 | 7,946 | 399 | 53 |
| `both` | 96 | 4,464 | 22,176 | 10,401 | 6,823 | 39 | 40 |

The rebuilt `baseline` matched the installed production binary's exact 33,744
SASS instructions and SHA-256 (`db876880f51b...`). `both` cut static SASS by
34.3% and eliminated 96.8% of static branches (`1,203 -> 39`).

## Guarded GPU results

Evidence: `runs/field-ptx-suite/run-20261123T164534.809602Z/report.json`
(44 validated actions, verified AC throughout, peak sampled temperature
77.24°C below the 85°C cutoff). All 4 builds passed 1,284 GPU hash vectors,
20,808 square/inverse vectors, 56,139 field/curve/add/sub/neg vectors, and the
expanded native GPU pipeline self-test.

| Candidate | Screening ABBA (64 Mi) | Confirmation ABBAABBA (256 Mi) | Median confirmation | Decision |
| --- | --- | --- | ---: | --- |
| `add-ptx` | +2.52%, +5.29% (median +3.90%) | +12.96%, +3.05%, +2.26%, −14.59% | +2.65% | One low-clock dip (1702.5 MHz); did not qualify |
| `reduce-compact` | +16.67%, −1.37% (median +7.65%) | Not run | — | Mixed screening; did not advance |
| `both` | +7.60%, +7.08% (median +7.34%) | +13.46%, +7.93%, +12.39%, +9.25% | **+10.82%** | **Qualifies (4/4 pairs)** |

In confirmation, `both` measured `1198.39`, `1224.12`, `1147.55`, and
`1248.37 Mkeys/s` against `1056.24`, `1134.20`, `1021.06`, and
`1142.69 Mkeys/s` for baseline:

- Pair 0: `+13.46%` at identical median clock (`2025.0` vs `2025.0 MHz`) and
  power (`88.56` vs `88.83 W`).
- Pair 1: `+7.93%` at matched clock (`1980.0` vs `1972.5 MHz`) and power
  (`86.94` vs `86.44 W`).
- Pair 2: `+12.39%` (`1987.5 MHz / 90.38 W` vs baseline `1777.5 MHz / 74.53 W`).
- Pair 3: `+9.25%` (`1248.37 Mkeys/s`) even at lower median clock and power
  (`1972.5 MHz / 87.32 W` vs baseline `2010.0 MHz / 89.54 W`).

`both` passed `baseline -> both -> baseline` shuffled V3 checkpoint
continuation in isolated scratch state (`2,311,420,912`, `2,520,417,296`, and
`2,415,919,104` keys committed in 2s bursts, peaks `77.3°C`, `77.7°C`,
`77.6°C`).

Frozen GPU-tested winner:
`build-suite-field-ptx-both/krackpot_native`, SHA-256:

```text
106921238a5df8e592bb42b32fa211240fb230c0ec8785c0650ddaf38b5efff9
```

Recommendation: promote `KRACKPOT_ADD_PTX=ON` and `KRACKPOT_REDUCE_COMPACT=ON`
into `build-reg96` and the `production-sm89` preset upon explicit approval.
Production binary, root calibration, and both Puzzle 71 checkpoints remained
unchanged throughout this experiment.

## Production promotion, 2026-11-23

Following the user's request to promote, the `production-sm89` preset in
`CMakePresets.json` was updated with `KRACKPOT_ADD_PTX=ON` and
`KRACKPOT_REDUCE_COMPACT=ON`, `build-reg96` was reconfigured and rebuilt from
that preset, and the exact frozen GPU-tested executable above was atomically
installed at `build-reg96/krackpot_native` with its SHA-256 verified before and
after installation:

```text
106921238a5df8e592bb42b32fa211240fb230c0ec8785c0650ddaf38b5efff9
```

The installed executable passed `--selftest-cpu`, `./run-krackpot.sh --dry-run`
and `--plan` selected it under the existing shared Puzzle 71 checkpoint, and
`build-reg96` passed all 20 CPU CTest groups. Calibration and both real
checkpoint files retained identical SHA-256 identities throughout promotion; no
GPU work was run during promotion. The previous `constexpr`-RIPEMD production
executable (`d42810d8f97ddb25ecfd5e91f12d7d7a4a9c55e5df93e9d55668a0c4b60f8f30`)
is archived locally at
`runs/promotions/field-ptx-20261123/previous-krackpot_native` alongside an
ignored `promotion.json` record. Global CMake defaults and the explicit
64-register baseline in `build/` remain unchanged.

## Reproduce

```sh
python3 tools/optimization_suite.py --batch field-ptx --prepare
python3 tools/optimization_suite.py --batch field-ptx --run --allow-gpu
```
