# Follow-up batch on promoted `safegcd` (`lazy-mod` and smaller `BATCH_HALF`), 2026-11-24

This follow-up batch tests whether the ~10× faster Bernstein-Yang `safegcd`
field inverse (`KRACKPOT_INV_SAFEGCD=ON`, newly promoted into `build-reg96` and
`production-sm89`) unlocks gains from `lazy-mod` (`KRACKPOT_LAZY_MOD=ON`) or
smaller per-thread inversion batches (`BATCH_HALF=64/32`, cutting local-memory
stack from `4,416 B` down to `2,368 B` and `1,344 B`). Promoted production
(`build-reg96/krackpot_native`, SHA-256
`5f3d0e7a0c488201dc5574856960455b77a6f6104d0548511efb9b16358d568f`),
checkpoints, and calibration files remained unchanged.

## Candidates

| Candidate | Flags changed from promoted `safegcd` baseline | Stack bytes | Static SASS | `SEL` |
| --- | --- | ---: | ---: | ---: |
| `baseline` | none (`safegcd`, `H128/G4`, `cap96`, `block64`) | 4,416 | 21,176 | 2,171 |
| `lazy-mod` | `KRACKPOT_LAZY_MOD=ON` | 4,416 | 21,120 | 2,136 |
| `half64` | `KRACKPOT_BATCH_HALF=64` (`G4`, `516` keys/thread) | 2,368 | 21,176 | 2,171 |
| `half64-g8` | `KRACKPOT_BATCH_HALF=64`, `KRACKPOT_BATCHES_PER_THREAD=8` (`1,032` keys/thread) | 2,368 | 21,176 | 2,171 |
| `half32-g8` | `KRACKPOT_BATCH_HALF=32`, `KRACKPOT_BATCHES_PER_THREAD=8` (`520` keys/thread) | 1,344 | 21,176 | 2,171 |

All 5 isolated builds compiled cleanly under `build-suite-safegcd-opt-*`, passed
`--selftest-cpu`, matched production's exact `21,176` SASS and disassembly hash
(`ecbab6ebe9db`) on `baseline`, and passed all 20 CPU CTest groups.

## Guarded GPU results

Evidence: `runs/safegcd-opt-suite/run-20261124T160855.054902Z/report.json`
(60 validated actions, verified AC throughout, peak sampled temperature
`79.75°C` below the `85°C` cutoff). All 5 builds passed all four GPU
correctness suites (`20/20`): 1,284 SHA-256/HASH160 vectors, 20,808
square/inverse vectors, 56,139 independent field/curve vectors, and the native
GPU pipeline self-test.

| Candidate | Screening ABBA (64 Mi) | Clock-norm screen | Confirmation ABBAABBA (256 Mi) | Clock-norm confirm | Decision |
| --- | --- | ---: | --- | ---: | --- |
| `lazy-mod` | −3.63%, +0.98% (median **−1.33%**) | +0.38% | Not run | — | Slower raw without Fermat's 270 ops |
| `half64` | +0.02%, +3.10% (median **+1.56%**) | +0.64% | +0.85%, +4.70%, +1.39%, +1.69% (median **+1.54%**) | +0.77% | All 4 raw pairs positive, but below `> 2%` gate (`+0.77%` clock-norm) |
| `half64-g8` | +0.27%, +4.19% (median **+2.23%**) | −1.40% | −1.79%, −3.11%, +8.65%, −1.54% (median **−1.66%**) | **−3.80%** | Failed confirmation (3/4 negative) |
| `half32-g8` | +0.01%, +5.00% (median **+2.51%**) | +1.41% | +0.91%, −2.52%, −4.31%, −1.44% (median **−1.98%**) | **−6.38%** | Failed confirmation (3/4 negative) |

### Takeaways

- The newly promoted `safegcd` baseline (`H128/G4`) reached **`1,462.05 Mkeys/s`**
  at `1,980 MHz` (`81.9 W`) and **`1,457.01 Mkeys/s`** at `2,018 MHz` (`81.1 W`)
  during confirmation.
- `half64` cut stack by 46% (`4,416 -> 2,368 B`) and won all 4 raw confirmation
  pairs, but only by `+1.54%` raw / `+0.77%` clock-normalized (below the `> 2%`
  gate, peaking at `1,433.64 Mkeys/s`).
- `half64-g8` and `half32-g8` both lost confirmation (`-3.80%` and `-6.38%`
  clock-normalized) as extra per-batch `safegcd` calls and larger `G=8`
  work-per-thread outweighed the smaller local-memory working set.
- With Fermat's 270 field ops removed by `safegcd`, `lazy-mod` no longer showed
  a measurable net gain (`-1.33%` raw / `+0.38%` clock-normalized).
- Promoted `safegcd` (`H128/G4`, `cap96`, `block64`) is retained unchanged.

## Reproduce

```sh
python3 tools/optimization_suite.py --batch safegcd-opt --prepare
python3 tools/optimization_suite.py --batch safegcd-opt --run --allow-gpu
```
