# Hash-side optimization experiments (`#23`, `#24`, `#27`), 2026-11-23

This batch implements and measures roadmap items 23, 24, and 27 against the
promoted PTX symmetric-squaring build (`KRACKPOT_MUL_PTX=3`,
`KRACKPOT_SQUARE_PTX=3`, `KRACKPOT_ADD_PTX=ON`, `KRACKPOT_REDUCE_FUSED=ON`,
`KRACKPOT_REDUCE_COMPACT=ON`, `KRACKPOT_RIPEMD_SCHEDULE=3`,
`KRACKPOT_HASH_NOINLINE=ON`, SM 89, cap96, `H128/G4`, `block64`). Production,
checkpoints, and calibration files remained unchanged.

## Candidates

| Candidate | Flags changed from baseline | Change |
| --- | --- | --- |
| `baseline` | none | Promoted 1.30 Gkeys/s production build |
| `sha-const` (`#23`) | `KRACKPOT_SHA_SCHEDULE=3` | `constexpr` `K[64]` and explicit constant folding of `W[9..14]=0`, `W[15]=264`, `W[16..31]`, and round-0 IV in `include/sha256.h` |
| `ripemd-early` (`#24`) | `KRACKPOT_RIPEMD_EARLY=ON` | Exact RIPEMD-160 target check `ripemd160_sha32_match` returning `int` from `hash_match_affine`: checks `out[2] = 0x10325476 + rotl32(B_77, 10) + rotl32(Bp_76, 10)` after right round 75 and left round 76, skipping the last 7 half-rounds + 4 finalization words for `1 - 2^-32` of keys and finishing all 80 rounds on any 32-bit match |
| `pack-prmt` (`#27`) | `KRACKPOT_PACK_PRMT=ON` | Replaces shift/mask/OR packing in `pubkey_to_sha_input` with `__byte_perm(..., 0x4321u)` (`PRMT`) |
| `all-three` | all three enabled | Combined build |

All new options default off (`0` / `OFF`).

## Full-build inspection and CPU verification

Both `tests/test_hash_variants.py` (CPU, 19,260 checks across 15 configs) and
`tests/test_hash_gpu.cu` (GPU, 16,644 vectors) were expanded to test
`ripemd160_sha32_match` on every vector for: (1) exact 160-bit match (`1`),
(2) all four `out[2]`-only partial matches where `target[0]`, `target[1]`,
`target[3]`, or `target[4]` is flipped (exercising the rare 80-round
continuation path, expecting `0`), and (3) flipped `target[2]` early rejection
(expecting `0`). All 20 CPU CTest groups passed.

| Build | Registers | Stack bytes | Static SASS | `SHF` | `PRMT` | `LDL` | `STL` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `baseline` | 96 | 4,448 | 21,040 | 1,276 | 8 | 39 | 41 |
| `sha-const` | 96 | 4,448 | 21,040 | 1,276 | 8 | 39 | 41 |
| `ripemd-early` | 96 | 4,464 | 21,024 | 1,276 | 8 | 34 | 35 |
| `pack-prmt` | 96 | 4,448 | 21,032 | 1,262 | 16 | 39 | 41 |
| `all-three` | 96 | 4,464 | 21,016 | 1,262 | 16 | 34 | 35 |

The rebuilt `baseline` matched the installed production binary's exact 21,040
SASS instructions and SHA-256 (`69cbfbae7d09...`). `nvcc` already performed the
SHA-256 padding constant folding automatically in `baseline` (same instruction
counts). `ripemd-early` eliminated 5 `LDL` and 6 `STL` from the `__noinline__`
return buffer in addition to dynamically skipping 7 RIPEMD-160 half-rounds per
key.

## Guarded GPU results

Evidence: `runs/hash-opt-suite/run-20261123T203208.892535Z/report.json`
(52 validated actions, verified AC throughout, peak sampled temperature
78.70°C below the 85°C cutoff). All 5 builds passed 16,644 independent GPU
hash vectors (including all `out[2]` exact, partial-match, and early-reject
checks), 20,808 square/inverse vectors, 56,139 field/curve vectors, and the
expanded native GPU pipeline self-test.

| Candidate | Screening ABBA (64 Mi) | Confirmation ABBAABBA (256 Mi) | Median confirmation | Decision |
| --- | --- | --- | ---: | --- |
| `sha-const` | −2.37%, +3.95% (median +0.79%) | Not run | — | Mixed / tied; `nvcc` already folds SHA constants |
| `pack-prmt` | −0.79%, −2.60% (median −1.69%) | Not run | — | Slower in both pairs |
| `ripemd-early` | +9.54%, +3.64% (median +6.59%) | +6.80%, +1.92%, +4.59%, −3.77% | +3.26% | Did not meet 4/4 gate (1 boost-dip pair) |
| `all-three` | +6.38%, +4.04% (median +5.21%) | +3.51%, −5.73%, +0.95%, +3.53% | +2.23% | Did not meet 4/4 gate; `pack-prmt` diluted gain |

Telemetry note for `ripemd-early`: in confirmation it measured `1393.38`,
`1304.96`, **`1417.37`**, and `1324.39 Mkeys/s` against `1304.66`, `1280.43`,
`1355.11`, and `1376.23 Mkeys/s` for baseline. It won pairs 0, 1, and 2 despite
lower median SM clocks than baseline (`2010` vs `2062.5 MHz`, `1837.5` vs
`2017.5 MHz`, and `2010` vs `2040 MHz`), and lost pair 3 during a
`−105 MHz / −9.7 W` boost dip (`1890 MHz / 76.47 W` vs `1995 MHz / 86.17 W`).
Because it did not satisfy the strict 4/4 gate in this run, production was
retained unchanged.

## Standalone `ripemd-early` re-test

A clean 2-build standalone run (`--batch ripemd-early`, 12 validated actions,
peak 74.85°C, `runs/ripemd-early-suite/run-20261123T205345.780288Z/report.json`)
resolved the earlier boost-dip ambiguity: at matched/higher clocks (`2070` vs
`2070 MHz`, `2100` vs `2055 MHz`), `ripemd-early` lost both ABBA screening
pairs (`−1.21%`, `−1.81%`, median **−1.51%**: `1,332.10` vs `1,348.46` and
`1,312.35` vs `1,336.55 Mkeys/s`). The early-exit branch reconvergence and
16-byte stack increase (`4,464` vs `4,448 B`) outweighed the 7 skipped RIPEMD
half-rounds. All three candidates (`#23`, `#24`, `#27`) are closed; production
remains unchanged.

## Reproduce

```sh
python3 tools/optimization_suite.py --batch hash-opt --prepare
python3 tools/optimization_suite.py --batch hash-opt --run --allow-gpu
python3 tools/optimization_suite.py --batch ripemd-early --prepare
python3 tools/optimization_suite.py --batch ripemd-early --run --allow-gpu
```
