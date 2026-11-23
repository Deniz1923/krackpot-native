# Split curve and hash kernel experiments, 2026-11-23

This batch implements and measures roadmap item 18: splitting elliptic-curve
point generation and compressed-key HASH160 into two separate CUDA kernels
connected by a bounded device buffer. All candidates retain the promoted PTX
column multiplier (`KRACKPOT_MUL_PTX=3`), fused reduction, `H128/G4`,
`block64` curve geometry, and exact dispatch clipping. Production, checkpoints,
and calibration files were left unchanged.

## Design and exact-offset invariants

When `KRACKPOT_SPLIT_KERNELS=ON` (default `OFF`), the solver compiles two
separate CUDA translation units:

- `src/search_kernel.cu` compiles `curve_kernel` with its own `-maxrregcount`
  (`KRACKPOT_MAX_REGISTERS`) and curve workgroup size (`KRACKPOT_BLOCK_SIZE`).
- `src/hash_kernel.cu` compiles `hash_pubkey_kernel` with an independent
  `-maxrregcount` (`KRACKPOT_HASH_MAX_REGISTERS`), block size
  (`KRACKPOT_HASH_BLOCK_SIZE`), and keys-per-thread loop factor
  (`KRACKPOT_HASH_KEYS_PER_THREAD`).

Because `MAX_KEYS_PER_DISPATCH` is 2^28 keys (~8.9 GB at 33 B/key), the
coordinator allocates a single bounded intermediate buffer sized to
`KRACKPOT_SPLIT_BUFFER_KEYS` (default 33,554,432 keys = ~1.004 GiB):

- `d_x_lo` (`uint4`, 16 B/key) and `d_x_hi` (`uint4`, 16 B/key) store the
  eight little-endian limbs of affine `x`, indexed as
  `slot = key_offset * tile_threads + local_thread` so every warp write in
  `curve_kernel` and every warp read in `hash_pubkey_kernel` is unit-stride
  coalesced (`STG.E.128.CS` / `LDG.E.128.CS`).
- `d_parity` (`uint32_t`, 1 bit/key = 0.125 B/key) packs `y.limbs[0] & 1` per
  warp via `__ballot_sync(0xffffffffu, ...)` while keeping any partially active
  tail warp converged through `max_S = __shfl_sync(0xffffffffu, S, 0)`.
- `split_tile_count` and `split_tile_at` partition each dispatch's workgroups
  evenly into bounded tiles (`tile.thread_count * keys_per_thread <= capacity`),
  eliminating 1-block tail tiles while preserving each key's exact global
  `(thread_id, key_offset)` through both kernels.

All split launches execute sequentially on the default stream between
`start_event` and `stop_event`, so benchmark rates include buffer writes,
buffer reads, and every tile's kernel launches end-to-end.

## Candidates and resource inspection

| Candidate | Curve cap / block | Hash cap / block | Extra setting | Curve regs / stack | Hash regs / stack | Total static SASS |
| --- | --- | --- | --- | ---: | ---: | ---: |
| `baseline` | 96 / 64 | fused (`HASH_NOINLINE=ON`) | `SPLIT_KERNELS=OFF` | 88 / 4,480 B | — | 34,384 |
| `c96-h64-b128` | 96 / 64 | 64 / 128 | — | 88 / 4,352 B | 56 / 64 B | 34,408 |
| `c96-h48-b256` | 96 / 64 | 48 / 256 | — | 88 / 4,352 B | 48 / 64 B | 34,408 |
| `c96-h64-b256` | 96 / 64 | 64 / 256 | — | 88 / 4,352 B | 56 / 64 B | 34,408 |
| `c80-h64-b128` | 80 / 64 | 64 / 128 | — | 80 / 4,368 B | 56 / 64 B | 34,496 |
| `c96-h48-roll` | 96 / 64 | 48 / 128 | `SHA_VARIANT=1` | 88 / 4,352 B | 48 / 64 B | 34,408 |
| `c96-h64-k4` | 96 / 64 | 64 / 128 | `HASH_KEYS_PER_THREAD=4` | 88 / 4,352 B | 64 / 112 B | 34,552 |

The rebuilt `baseline` emitted the exact 34,384 SASS instructions and SHA-256
(`f79ada2786d7...`) of the installed production binary.

Isolating `hash_pubkey_kernel` also exposed a compiler artifact shared with the
fused kernel: `hash_pubkey_kernel` still allocates 64 bytes of local stack and
emits 160 `LDL` instructions per hash (out of 184 `LDL`s in the fused baseline)
because `RM_R_L[80]` and `RM_R_R[80]` in `include/ripemd160.h` are
`__device__ __constant__` arrays rather than compile-time `constexpr` tables,
preventing `nvcc` from promoting `X[16]` into registers. That change was left
out of this batch to keep the split-kernel measurement unconfounded.

## Verification

- **CPU tests**: All 20 CTest groups passed, including expanded
  `dispatch_bounds` tiling invariants and a new
  `coordinator_checkpoint_cpu_split` fake-CUDA multi-tile coordinator test.
- **GPU correctness**: All 7 builds passed 1,284 hash vectors, 20,808
  square/inverse vectors, 13,893 field/curve vectors, and the expanded native
  GPU pipeline self-test (including 1-key dispatches, buffer start, tile-0 end,
  tile-1 start, last valid key of `MAX_KEYS_PER_DISPATCH`, and first key past
  `MAX_KEYS_PER_DISPATCH` returning 0 hits).
- **Cross-build checkpoint continuation**: A guarded 3-step shuffled test
  (`baseline -> c96-h64-b128 -> baseline`, peak 72.7°C) verified identical
  V3 seed, permutation position, and exact committed-key increments
  (`2,082,123,343` -> `3,910,839,887` -> `6,167,724,032` keys) in private
  temporary state.

## Guarded GPU screening results

Evidence: `runs/split-kernels-suite/run-20261123T154314.018326Z/report.json`
(52 validated actions, verified AC throughout, peak sampled temperature
75.23°C below the 85°C cutoff). Screening ran 2-second ABBA pairs at
67,108,864 keys/dispatch.

| Candidate | Paired screening gains | Median | Median SM clock (cand / base) | Median power (cand / base) | Decision |
| --- | --- | ---: | --- | --- | --- |
| `c96-h64-b128` | −6.51%, −3.49% | −5.00% | 1980 / 1988 MHz | 89.3–90.6 / 88.6–88.9 W | Slower in both pairs |
| `c96-h48-b256` | −7.03%, −5.33% | −6.18% | 1950–1980 / 1965–1988 MHz | 89.7–90.1 / 87.4–88.5 W | Slower in both pairs |
| `c96-h64-b256` | −8.49%, −8.47% | −8.48% | 1980 / 1988 MHz | 87.9–90.9 / 89.0–89.4 W | Slower in both pairs |
| `c80-h64-b128` | −9.17%, −20.48% | −14.82% | 1980–1988 / 1950–1973 MHz | 90.1–90.5 / 88.3–88.9 W | Slower in both pairs |
| `c96-h48-roll` | −22.90%, −8.84% | −15.87% | 1980 / 1973–2003 MHz | 90.6 / 88.2–88.8 W | Slower in both pairs |
| `c96-h64-k4` | −15.55%, −10.39% | −12.97% | 1950–1980 / 1973–1980 MHz | 90.1–90.8 / 88.9–89.9 W | Slower in both pairs |

None of the six split-kernel configurations qualified for confirmation. Even
with a coalesced 32.125 B/key intermediate buffer and `hash_pubkey_kernel`
reaching 56–48 registers (75%–83.3% theoretical occupancy), the 64.25 B/key
DRAM round-trip, inter-kernel tile drain boundaries, and slightly higher board
power draw outweighed the occupancy and call-boundary gains. Meanwhile,
`curve_kernel` still required 88 registers on its own and degraded sharply when
capped at 80 registers.

Production remains the promoted single-kernel build (`build-reg96`). The
split-kernel option remains off by default.

## Reproduce

```sh
python3 tools/optimization_suite.py --batch split-kernels --prepare
python3 tools/optimization_suite.py --batch split-kernels --run --allow-gpu
```
