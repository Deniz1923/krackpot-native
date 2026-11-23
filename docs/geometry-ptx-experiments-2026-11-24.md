# Geometry and register-cap re-sweep on the 21,040-SASS PTX kernel (`#9`), 2026-11-24

This batch re-sweeps register cap, inversion batch half-size, batches per
thread, and block size (roadmap item `#9`) on top of the promoted 21,040-SASS
production kernel (`KRACKPOT_MUL_PTX=3`, `KRACKPOT_SQUARE_PTX=3`,
`KRACKPOT_ADD_PTX=ON`, `KRACKPOT_REDUCE_FUSED=ON`, `KRACKPOT_REDUCE_COMPACT=ON`,
`KRACKPOT_RIPEMD_SCHEDULE=3`, `KRACKPOT_HASH_NOINLINE=ON`, SM 89, cap96,
`H128/G4`, `block64`). Earlier promotions cut static SASS by 38.8%
(`34,384 -> 21,040`) and branches by 96.8% (`1,203 -> 39`), shifting both
register pressure and per-thread latency hiding. Production (`build-reg96`,
SHA-256 `20d14db203bdbf9bd78ed423826b2aba1bff5f138e41b081d60be09222b19343`),
checkpoints, and calibration files remained unchanged.

## Candidates

| Candidate | Flag changed from baseline | Hypothesis |
| --- | --- | --- |
| `baseline` | none (`cap96`, `H128`, `G4`, `block64`) | Promoted production build (20 warps/SM) |
| `reg80` | `KRACKPOT_MAX_REGISTERS=80` | Lift occupancy to 24 warps/SM (50%) after PTX/constexpr register reductions |
| `reg128` | `KRACKPOT_MAX_REGISTERS=128` | Trade occupancy (16 warps/SM) for fewer local spills and instructions |
| `reg0` | `KRACKPOT_MAX_REGISTERS=0` | Compiler-chosen register allocation (uncapped) |
| `half64` | `KRACKPOT_BATCH_HALF=64` | Cut per-thread local-memory stack nearly in half (`2,400` vs `4,448 B`) |
| `half256` | `KRACKPOT_BATCH_HALF=256` | Halve modular inversion frequency (`8,544 B` stack) |
| `batches2` | `KRACKPOT_BATCHES_PER_THREAD=2` | Double grid blocks per launch for finer SM tail/wave balance |
| `batches8` | `KRACKPOT_BATCHES_PER_THREAD=8` | Amortize per-thread point setup over 8 batches |
| `block128` | `KRACKPOT_BLOCK_SIZE=128` | 128 threads/block (4 warps/block) |

## Full-build inspection and CPU verification

All 9 isolated builds compiled cleanly under `build-suite-geom-ptx-*`, every
binary passed its native CPU self-test, and all 20 CPU CTest groups passed on
`build-suite-geom-ptx-baseline`.

| Build | Registers | Stack bytes | Static SASS | `LDL` | `STL` | `BRA` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `baseline` | 96 | 4,448 | 21,040 | 39 | 41 | 39 |
| `reg80` | 80 | 4,448 | 21,064 | 42 | 47 | 39 |
| `reg128` | 126 | 4,416 | 20,696 | 24 | 27 | 39 |
| `reg0` | 110 | 4,416 | 20,880 | 24 | 27 | 39 |
| `half64` | 96 | 2,400 | 21,040 | 39 | 41 | 39 |
| `half256` | 96 | 8,544 | 21,040 | 39 | 41 | 39 |
| `batches2` | 96 | 4,448 | 21,040 | 39 | 41 | 39 |
| `batches8` | 96 | 4,448 | 21,040 | 39 | 41 | 39 |
| `block128` | 96 | 4,448 | 21,040 | 39 | 41 | 39 |

The rebuilt `baseline` matched the installed production binary's exact 21,040
SASS instructions and disassembly SHA-256 (`69cbfbae7d09...`). Notably, `reg80`
achieved 80 registers with only +3 `LDL` / +6 `STL` and unchanged stack bytes,
while `reg128` and `reg0` both cut 15 `LDL`, 14 `STL`, and 32 stack bytes
(`-344` and `-160` SASS respectively).

## Guarded GPU results

Evidence: `runs/geometry-ptx-suite/run-20261123T211001.093793Z/report.json`
(76 validated actions, verified AC throughout, peak sampled temperature
`78.44°C` below the `85°C` cutoff). All 9 builds passed all four GPU
correctness suites (`36/36`): 1,284 SHA-256/HASH160 vectors, 20,808
square/inverse vectors, 18,138 field/curve vectors, and the native GPU pipeline
self-test.

| Candidate | Screening ABBA (64 Mi) | Clock-norm screen | Confirmation ABBAABBA (256 Mi) | Clock-norm confirm | Decision |
| --- | --- | ---: | --- | ---: | --- |
| `reg80` | −1.40%, −0.39% (median **−0.90%**) | −0.35% | Not run | — | Did not beat `cap96` |
| `reg128` | +3.79%, +2.21% (median **+3.00%**) | +0.75% | −4.47%, +4.23%, +1.07%, −1.75% (median **−0.34%**) | −1.08% | Failed confirmation (`measured_winners: []`) |
| `reg0` | +2.11%, −2.30% (median **−0.09%**) | −0.83% | Not run | — | Mixed / tied |
| `half64` | −1.99%, +0.23% (median **−0.88%**) | −1.79% | Not run | — | Slower when clock-normalized |
| `half256` | −1.30%, −0.93% (median **−1.11%**) | −0.75% | Not run | — | Slower in both pairs |
| `batches2` | +0.71%, −2.82% (median **−1.05%**) | +1.71% | Not run | — | Slower raw; pair 1 matched-clock +0.71% |
| `batches8` | −3.83%, −8.47% (median **−6.15%**) | −7.24% | Not run | — | Clearly slower |
| `block128` | −1.62%, −3.67% (median **−2.64%**) | −4.75% | Not run | — | Clearly slower |

### Telemetry notes

- `reg128` cleared the screening gate (`+3.00%` raw) mainly because `baseline`
  ran at lower SM clocks during those two pairs (`1,995` / `2,040 MHz` vs
  `2,048` / `2,078 MHz`; clock-normalized screen was `+0.75%`).
- In the 4-pair 256 Mi confirmation, `baseline` measured **`1,403.84`**,
  `1,329.83`, `1,351.95`, and `1,362.61 Mkeys/s` against `reg128`'s `1,341.15`,
  `1,386.09`, `1,366.48`, and `1,338.71 Mkeys/s`. Clock-normalized confirmation
  was **−1.08%** (`−5.52%`, `+5.00%`, `−0.41%`, `−1.75%`), with 3 of 4 pairs
  negative and `baseline` winning at matched `2,025 MHz` (`1,362.61` vs
  `1,338.71 Mkeys/s`, `−1.75%`).
- Overall, even after the 38.8% SASS reduction from `#22`/`#25`/`#26`, the
  existing production geometry (`KRACKPOT_MAX_REGISTERS=96`,
  `KRACKPOT_BATCH_HALF=128`, `KRACKPOT_BATCHES_PER_THREAD=4`,
  `KRACKPOT_BLOCK_SIZE=64`) remains the verified local optimum on RTX 4070
  Laptop GPU (SM 8.9). Production is retained unchanged.

## Reproduce

```sh
python3 tools/optimization_suite.py --batch geometry-ptx --prepare
python3 tools/optimization_suite.py --batch geometry-ptx --run --allow-gpu
```
