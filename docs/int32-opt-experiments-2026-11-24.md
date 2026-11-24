# Dynamic INT32 optimization batch (`#28`: Bernstein-Yang `safegcd`, PTX Fold-1, lazy `mod_p_256`), 2026-11-24

This batch targets the remaining dynamic INT32 instruction count in secp256k1
field arithmetic (~1,270 insns/key, 38% of the 21,040-SASS kernel; SHA-256 and
RIPEMD-160 are already at the hardware instruction minimum of 2,090 insns/key)
against the promoted production build (`KRACKPOT_MUL_PTX=3`,
`KRACKPOT_SQUARE_PTX=3`, `KRACKPOT_ADD_PTX=ON`, `KRACKPOT_REDUCE_FUSED=ON`,
`KRACKPOT_REDUCE_COMPACT=ON`, `KRACKPOT_RIPEMD_SCHEDULE=3`,
`KRACKPOT_HASH_NOINLINE=ON`, SM 89, cap96, `H128/G4`, `block64`). Production
(`build-reg96`, SHA-256
`20d14db203bdbf9bd78ed423826b2aba1bff5f138e41b081d60be09222b19343`),
checkpoints, and calibration files remained unchanged pending explicit
promotion approval.

## Candidates

| Candidate | Flag changed from baseline | Change |
| --- | --- | --- |
| `baseline` | none | Promoted 21,040-SASS production build (`1.30–1.40 Gkeys/s`) |
| `safegcd` | `KRACKPOT_INV_SAFEGCD=ON` | Replace Fermat `fp_inv` (`255` `fp_sqr` + `15` `fp_mul`, ~50k insns/batch) with `__noinline__` 30-bit signed-limb Bernstein-Yang variable-time `safegcd` (`divsteps30_var`, fixed 9 register limbs, sparse-`p` reduction `p = 2^16·2^240 - 4·2^30 - 977` with zero `p` multiplies on limbs 2..7) |
| `reduce-ptx` | `KRACKPOT_REDUCE_PTX=ON` | Replace C Fold-1 and `(e0, e1)` Fold-2 precomputation in `mod_p` with straight-line PTX `mad.lo.cc` / `madc.hi.cc` / `add.cc` carry chains (100% canonical `[0, p-1]`) |
| `lazy-mod` | `KRACKPOT_LAZY_MOD=ON` | Non-canonical `[0, 2^256-1]` `mod_p_256` (4-instruction `s0..s2` carry fold replacing the 17-instruction canonical `< p` `IADD3.X`/`SEL` tail) on intermediate multiplies/squares feeding only `fp_mul`/`fp_sqr`/`fp_inv` (`A[i]`, `u`, `inv_i`, `lam`, `ls`, and Fermat `fp_inv`) |

All three new options default off (`OFF`).

## Full-build inspection and CPU verification

- Expanded `tests/test_square.py` to compile `include/uint256_device.h` directly
  with `KRACKPOT_INV_SAFEGCD=1` and `KRACKPOT_LAZY_MOD=1` on CPU, verifying
  1,500 adversarial and random inputs (`0`, `1`, `2`, `p-2`, `p-1`, `p`, `p+1`,
  `2^256-1`, all bit boundaries) against Python's `pow(a % P, -1, P)` and
  `pow(a, 2, P)`.
- Added `test_int32_opt_batch_isolates_one_knob_on_promoted_baseline` in
  `tests/test_optimization_suite.py` (`24/24` passed).
- All 4 isolated builds passed `--selftest-cpu` and all 20 CPU CTest groups
  passed on `build-suite-int32-opt-baseline`.

| Build | Registers | Stack bytes | Static SASS | `IMAD` | `IADD3` | `SEL` | Fwd loop insns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `baseline` | 96 | 4,448 | 21,040 | 9,464 | 6,295 | 2,236 | 227 |
| `safegcd` | 96 | 4,416 | 21,176 | 9,412 | 6,167 | 2,171 | 227 |
| `reduce-ptx` | 96 | 4,464 | 21,240 | 8,899 | 6,740 | 2,414 | 227 |
| `lazy-mod` | 96 | 4,448 | 20,968 | 9,482 | 6,257 | 2,189 | 215 |

The rebuilt `baseline` matched the installed production binary's exact 21,040
SASS instructions and disassembly SHA-256 (`69cbfbae7d09...`). `safegcd`
lowered `search_kernel` stack by 32 bytes (`4,448 -> 4,416 B`) while replacing
the 270-op Fermat addition chain with ~18 iterations of 30-bit `divsteps`, and
`lazy-mod` cut 12 instructions per intermediate `fp_mul` (`227 -> 215` insns in
the forward batch loop).

## Guarded GPU results

Evidence: `runs/int32-opt-suite/run-20261124T121317.420448Z/report.json`
(44 validated actions across one clean thermal-cooldown `--resume`, verified AC
throughout, peak sampled temperature `78.38°C` below the `85°C` cutoff). All 4
builds passed all four GPU correctness suites (`16/16`): 1,284 SHA-256/HASH160
vectors, 20,808 square/inverse vectors (including `0`, `p-1`, `p`, `p+1`,
`2^256-1`), 56,139 independent field/curve vectors, and the expanded native GPU
pipeline self-test.

| Candidate | Screening ABBA (64 Mi) | Clock-norm screen | Confirmation ABBAABBA (256 Mi) | Clock-norm confirm | Decision |
| --- | --- | ---: | --- | ---: | --- |
| `safegcd` | +5.70%, +12.43% (median **+9.07%**) | **+11.03%** | +1.80%, +4.61%, +8.84%, +1.66% (median **+3.21%**) | **+5.57%** | **Confirmed winner (`4/4` pairs + resume verified)** |
| `reduce-ptx` | −1.68%, +2.32% (median **+0.32%**) | −0.60% | Not run | — | Mixed / tied |
| `lazy-mod` | +3.46%, +4.80% (median **+4.13%**) | +3.21% | +15.55%, +2.77%, +0.73%, −7.01% (median **+1.75%**) | +1.75% | Missed 4/4 gate (1 power-dip pair); worth re-testing on top of `safegcd` |

### Confirmed winner details (`safegcd`)

- **Frozen GPU-verified binary**:
  `build-suite-int32-opt-safegcd/krackpot_native`
  SHA-256: `5f3d0e7a0c488201dc5574856960455b77a6f6104d0548511efb9b16358d568f`
- **Confirmation throughput (4 pairs, 256 Mi dispatches)**:
  - Pair 1: `1,392.75` vs `1,368.06 Mkeys/s` (`1,950` vs `2,010 MHz`, `80.0` vs `83.3 W`) → `+1.80%` raw, **`+4.94%` clock-normalized**
  - Pair 2: **`1,448.08`** vs `1,384.28 Mkeys/s` (`1,980` vs `2,010 MHz`, `75.8` vs `78.5 W`) → `+4.61%` raw, **`+6.19%` clock-normalized**
  - Pair 3: `1,400.16` vs `1,286.45 Mkeys/s` (`2,025` vs `2,055 MHz`, `61.2` vs `54.4 W`) → `+8.84%` raw, **`+10.45%` clock-normalized**
  - Pair 4: `1,402.21` vs `1,379.30 Mkeys/s` (`2,010` vs `2,040 MHz`, `63.4` vs `81.3 W`) → `+1.66%` raw, **`+3.18%` clock-normalized**
  - `safegcd` won **all 4 confirmation pairs despite running 30–60 MHz slower than baseline on every single pair**, delivering **`+5.57%` clock-normalized median** and breaking the 1.40 Gkeys/s ceiling at **`1,448.08 Mkeys/s`**.
- **Cross-build shuffled V3 checkpoint resume (`baseline -> safegcd -> baseline`)**:
  - Stage 0 (`baseline`): checked `2,424,998,464` keys (position 0, offset 0 → 2,424,998,464).
  - Stage 1 (`safegcd`): resumed cleanly, checked **`2,675,275,200` keys** (`+10.3%` over baseline's 2-second burst), advancing into position 1, offset `805,306,368`.
  - Stage 2 (`baseline`): resumed cleanly at position 1, offset `805,306,368`, checked `2,415,919,104` keys.
- **Note on `lazy-mod`**: at matched clocks in confirmation (`2,010`/`2,025 MHz`), `lazy-mod` won `+2.77%` (`1,407.49` vs `1,369.53 Mkeys/s`) and `+0.73%` (`1,385.73` vs `1,375.63 Mkeys/s`), losing only pair 4 during a `51.5 W` vs `83.2 W` laptop power dip. Once `safegcd` is promoted, testing `safegcd + lazy-mod` alongside smaller `BATCH_HALF` (`H=64` / `H=32`, now that `fp_inv` is ~10× faster) is a strong follow-up.

## Promotion

After explicit user approval on 2026-11-24:
- Archived the previous `build-reg96/krackpot_native`
  (`20d14db203bdbf9bd78ed423826b2aba1bff5f138e41b081d60be09222b19343`) and wrote
  promotion metadata under `runs/promotions/safegcd-20261124/promotion.json`.
- Enabled `KRACKPOT_INV_SAFEGCD=ON` in `CMakePresets.json` (`production-sm89`),
  rebuilt `build-reg96` cleanly with `--fresh`, verified exact SASS disassembly
  match (`21,176` instructions, hash `ecbab6ebe9db`), and atomically installed
  the exact frozen GPU-verified binary
  (`5f3d0e7a0c488201dc5574856960455b77a6f6104d0548511efb9b16358d568f`) into
  `build-reg96/krackpot_native`.
- Verified `--selftest-cpu`, `./run-krackpot.sh --dry-run`,
  `./run-krackpot.sh --plan`, all 20 CPU CTest groups on `build-reg96`, and
  unchanged checkpoint and calibration SHA-256 digests.

## Reproduce

```sh
python3 tools/optimization_suite.py --batch int32-opt --prepare
python3 tools/optimization_suite.py --batch int32-opt --run --allow-gpu
```
