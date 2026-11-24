# Kernel-side optimization batch (`#7`, `#14`, `#15`, register-ABI hash), 2026-11-24

This batch implements and measures four orthogonal kernel-level optimizations
against the promoted 21,040-SASS PTX production build (`KRACKPOT_MUL_PTX=3`,
`KRACKPOT_SQUARE_PTX=3`, `KRACKPOT_ADD_PTX=ON`, `KRACKPOT_REDUCE_FUSED=ON`,
`KRACKPOT_REDUCE_COMPACT=ON`, `KRACKPOT_RIPEMD_SCHEDULE=3`,
`KRACKPOT_HASH_NOINLINE=ON`, SM 89, cap96, `H128/G4`, `block64`): roadmap items
`#15` (table placement & aliasing), `#7` (full-batch fast path & dead final
centre-advance skip), `#14` (4-bit windowed thread-point initialization), and
a register-value ABI for `__noinline__` hashing. Production (`build-reg96`,
SHA-256 `20d14db203bdbf9bd78ed423826b2aba1bff5f138e41b081d60be09222b19343`),
checkpoints, and calibration files remained unchanged.

## Candidates

| Candidate | Flag changed from baseline | Change |
| --- | --- | --- |
| `baseline` | none | Promoted 21,040-SASS production build |
| `restrict-hoist` (`#15a`) | `KRACKPOT_TABLE_PLACEMENT=1` | `__restrict__` on all kernel pointers, hoist `target_pkh[0..4]` into registers at entry, and 128-bit `uint4` `__ldg` loads for `kg_table` |
| `const-tables` (`#15b`) | `KRACKPOT_TABLE_PLACEMENT=2` | Place `kg_table`, `offset_table`, and `target_pkh` in `__constant__` memory (uploaded via async D2D `cudaMemcpyToSymbolAsync`) + `__restrict__` |
| `full-batch` (`#7`) | `KRACKPOT_FULL_BATCH_FAST=ON` | Check `c + BATCH_HALF < S` once per batch to remove all 257 per-key `offset < S` checks on complete batches, skip the dead final centre advance (`c + BATCH_KEYS - BATCH_HALF < S`), and keep an exact clipped partial-tail fallback |
| `hash-reg-abi` | `KRACKPOT_HASH_REG_ABI=ON` | Pass `x0..x7`, `y_lsb`, and `target_pkh[0..4]` by value in registers to `__noinline__ hash_match_reg` and return `uint32_t diff` in `R4`, eliminating `x3`/`pkh[5]` local-stack spills on every key |
| `windowed-init` (`#14`) | `KRACKPOT_WINDOWED_INIT=ON` | 4-bit windowed `offset_table` (`build_windowed_offset_table_cpu`, 78 entries covering 22 bits), initialize `R` directly from `base`, and walk 6 compact windows (`#pragma unroll 1`) instead of 22 unrolled bit additions |

All new options default off (`0` / `OFF`).

## Full-build inspection and CPU verification

- Added 22-bit windowed reconstruction verification inside
  `secp256k1_cpu_selftest()` (`src/secp256k1_cpu.c`) comparing
  `build_windowed_offset_table_cpu` sums against `scalar_mul_cpu` across 10
  edge/multi-window thread IDs up to `0x3fffff`.
- Added mixed full-batch + partial-tail boundary checks
  (`2 * WORKGROUP_SIZE * KEYS_PER_THREAD - (BATCH_HALF + 1)`) in
  `coordinator_selftest()` (`src/coordinator.c`), cross-validated by the
  independent linear-span CPU emulator in `tests/test_coordinator_checkpoint.c`.
- All 6 isolated builds passed `--selftest-cpu`, all 23 tests in
  `tests/test_optimization_suite.py` passed, and all 20 CPU CTest groups passed
  on `build-suite-kernel-opt-baseline`.

| Build | Registers | Stack bytes | Static SASS | `LDG` | `LDC`/`ULDC` | `LDL` | `STL` | `BRA` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `baseline` | 96 | 4,448 | 21,040 | 206 | 3 | 39 | 41 | 39 |
| `restrict-hoist` | 96 | 4,448 | 20,949 | 125 | 7 | 37 | 39 | 38 |
| `const-tables` | 96 | 4,432 | 20,880 | 38 | 53 | 30 | 33 | 39 |
| `full-batch` | 96 | 4,480 | 21,800 | 238 | 1 | 42 | 40 | 48 |
| `hash-reg-abi` | 96 | 4,384 | 20,920 | 206 | 3 | 25 | 28 | 39 |
| `windowed-init` | 96 | 4,432 | 13,512 | 158 | 6 | 31 | 38 | 28 |

The rebuilt `baseline` matched the installed production binary's exact 21,040
SASS instructions and disassembly SHA-256 (`69cbfbae7d09...`). Static resource
reductions landed exactly as targeted: `const-tables` eliminated 168 `LDG`
instructions (81.6%) and 9 `LDL` / 8 `STL`; `hash-reg-abi` cut 64 stack bytes,
14 `LDL`, and 13 `STL` from the per-key hash ABI; `windowed-init` shrank total
static SASS by 35.8% (`21,040 -> 13,512`) and branches from 39 to 28.

## Guarded GPU results

Evidence: `runs/kernel-opt-suite/run-20261124T110303.050392Z/report.json`
(52 validated actions across one clean thermal-cooldown `--resume`, verified AC
throughout, peak sampled temperature `78.50°C` below the `85°C` cutoff). All 6
builds passed all four GPU correctness suites (`24/24`): 1,284 SHA-256/HASH160
vectors, 20,808 square/inverse vectors, 18,138 field/curve vectors, and the
expanded native GPU pipeline self-test (including mixed full-batch + partial
tail and high-thread-ID windowed cases).

| Candidate | Screening ABBA (64 Mi) | Clock-norm screen | Confirmation ABBAABBA (256 Mi) | Clock-norm confirm | Decision |
| --- | --- | ---: | --- | ---: | --- |
| `restrict-hoist` (`#15a`) | +4.30%, +0.08% (median **+2.19%**) | +2.36% | −1.27%, +4.52%, +1.19%, −2.04% (median **−0.04%**) | **−1.70%** | Failed confirmation (`measured_winners: []`) |
| `const-tables` (`#15b`) | −0.98%, +0.54% (median **−0.22%**) | −0.59% | Not run | — | Flat / slightly slower |
| `full-batch` (`#7`) | −1.62%, +2.79% (median **+0.59%**) | −1.06% | Not run | — | Mixed / slower clock-normalized |
| `hash-reg-abi` | −5.93%, +1.32% (median **−2.30%**) | +0.32% | Not run | — | Mixed / slower raw |
| `windowed-init` (`#14`) | −2.66%, +0.32% (median **−1.17%**) | −2.29% | Not run | — | Slower when clock-normalized |

### Architectural takeaway

Despite large static reductions in global loads (`-168 LDG`), local-memory ABI
traffic (`-14 LDL / -13 STL`), per-key tail checks (`257` checks/batch), and
startup code size (`-7,528` SASS / `-35.8%`), none of the five candidates
improved end-to-end throughput (`measured_winners: []`). In confirmation,
`restrict-hoist` measured `1,356.21`, `1,366.39`, **`1,407.41`**, and
`1,273.73 Mkeys/s` against `1,373.70`, `1,307.28`, `1,390.80`, and
`1,300.23 Mkeys/s` for `baseline` (−0.04% raw median, −1.70% clock-normalized).
This corroborates the Nsight Compute finding that the 21,040-SASS Ada SM 8.9
kernel is saturated on the INT32 math pipeline (`IMAD`/`IADD3`/`SHF`/`LOP3`):
LSU, constant-cache, branch, ABI-stack, and startup savings are absorbed in the
shadow of the inner per-key INT32 stream. Production is retained unchanged.

## Reproduce

```sh
python3 tools/optimization_suite.py --batch kernel-opt --prepare
python3 tools/optimization_suite.py --batch kernel-opt --run --allow-gpu
```
