# Krackpot Native

An offline, hand-tuned CUDA solver for Bitcoin Puzzle #71 (`1PWo3JeB9jrGwfHDNpdGK54CRas7fsVzXU`). It tests compressed public keys across the inclusive range `400000000000000000` through `7fffffffffffffffff` ($2^{70}$ keys), reaching **`1.40–1.46 Gkeys/s`** on an RTX 4070 Laptop GPU (SM 8.9, 36 SMs, 90 W TDP). It is strictly offline and does not construct, sign, or broadcast transactions.

## Performance progression (RTX 4070 Laptop GPU, SM 8.9, 90 W TDP)

| Milestone | Key changes | Measured peak (2 s burst) | Dynamic insns / key | Report |
| --- | --- | ---: | ---: | --- |
| Separate hash + fused reduction | `KRACKPOT_HASH_NOINLINE`, `KRACKPOT_REDUCE_FUSED`, cap96, `H128/G4` | ~0.88 Gkeys/s | ~5,311 | [Nov 4 results](docs/optimization-results-2026-11-04.md), [arithmetic](docs/arithmetic-experiments.md) |
| PTX column multiply | `KRACKPOT_MUL_PTX=3` (+16.30% confirmed) | ~1.06 Gkeys/s | ~4,473 | [PTX multiply](docs/multiplication-ptx-experiments-2026-11-15.md) |
| `constexpr` RIPEMD-160 | `KRACKPOT_RIPEMD_SCHEDULE=3` (+9.83% confirmed) | 1.17 Gkeys/s | — | [RIPEMD-160 tables](docs/ripemd-const-experiments-2026-11-23.md) |
| PTX field add/sub + compact reduction | `KRACKPOT_ADD_PTX=ON`, `KRACKPOT_REDUCE_COMPACT=ON` (+10.82% confirmed) | 1.25 Gkeys/s | — | [PTX field](docs/field-ptx-experiments-2026-11-23.md) |
| PTX symmetric squaring | `KRACKPOT_SQUARE_PTX=3` (+3.03% confirmed) | 1.30–1.40 Gkeys/s | — | [PTX square](docs/square-ptx-experiments-2026-11-23.md) |
| **Bernstein-Yang `safegcd` (promoted)** | `KRACKPOT_INV_SAFEGCD=ON` (+3.21% raw / +5.57% clk-norm confirmed) | **1.40–1.46 Gkeys/s** | **3,182.7** | [`int32-opt`](docs/int32-opt-experiments-2026-11-24.md), [Nsight profile](docs/safegcd-profile-2026-11-25.md) |

Hardware counters on the promoted `safegcd` build confirm `0/0` register spills, `< 2%` memory/control instructions, `78.51%` ALU pipe saturation (`2.04` IPC), and `89.5–90.0 W` steady-state TDP saturation. Optional FMA-pipe offload (`-DKRACKPOT_HASH_FMA=2`, default `0`) delivered **+5.54% clock-normalized IPC** (`keys/MHz`) in [FMA-offload experiments](docs/fma-offload-experiments-2026-11-25.md), though the 90 W laptop TDP cap reduced boost clocks enough to net −2.43% raw throughput; higher-TDP desktop GPUs can opt in via `-DKRACKPOT_HASH_FMA=2`.

## Build and run

Requires Linux, CMake, the CUDA toolkit, and a compatible NVIDIA GPU. The default preset targets compute capability 8.9 (RTX 40 series); override `CMAKE_CUDA_ARCHITECTURES` (or `CUDA_ARCH` for `build.sh`) for another GPU.

```sh
# Optimized SM 8.9 production build (promoted safegcd configuration)
cmake --fresh --preset production-sm89
cmake --build build-reg96 --parallel

# Or standard build
./build.sh

# Self-test and launch
./build-reg96/krackpot_native --selftest
./run-krackpot.sh
```

The launcher searches Puzzle #71 in **shuffled $2^{32}$-key chunks**, skipping the fixed local snapshot of third-party reported coverage (`config/coverage/p71site-2026-11-02/`). At ~1.40 Gkeys/s a $2^{32}$-key chunk takes roughly three seconds before moving to the next permuted chunk. The saved seed produces a repeatable bijective permutation without replacement. Live state is stored under `runs/puzzle71-p71site-2026-11-02-8ebccd1d38e1/` (gitignored) and resumes automatically.

- `./run-krackpot.sh --plan` — validate policy and print status without GPU work.
- `./run-krackpot.sh --sequential` — ascending order; sequential and shuffled modes retain each other's completed work.
- `./run-krackpot.sh --registers 64` — select the standard 64-register build; both builds share the same checkpoint.
- `./build-reg96/krackpot_native` — run directly over the full range without exclusions (state stays in the current working directory; `--device N` selects a GPU, `--selftest-cpu` runs CPU-only self-tests).

## Included searched coverage & checkpoint snapshot

This repository includes the verified work searched locally during development (**`36,321,458,840,192` keys** / `~36.32 trillion` keys, 0.00000308% of Puzzle #71, zero private keys):

- **Tool-readable exclusion list:** [config/coverage/local-searched-2026-11-25/excluded.txt](config/coverage/local-searched-2026-11-25/excluded.txt) (`8,416` sorted, merged inclusive hexadecimal `[start end]` intervals, verified 1:1 against `schedule_count_tested()`). Any solver (including `krackpot_native --exclude ...`) can skip these ranges directly. See [metadata.json](config/coverage/local-searched-2026-11-25/metadata.json) for checksums and provenance.
- **Read-only V3 checkpoint snapshot:** [checkpoints/puzzle71-v3-2026-11-25.dat](checkpoints/puzzle71-v3-2026-11-25.dat) (`304` bytes). Copy it to a working path and pass `--progress` (with `--exclude config/coverage/p71site-2026-11-02/excluded.txt --shuffle`) to continue directly from that cursor.

## Code map

1. [The launcher](tools/run_krackpot.py) selects the executable, validates the local exclusion snapshot, and imports compatible full-range progress. [CLI setup](src/main.c) validates the search options.
2. [The scheduler](src/schedule.c) combines saved progress, the [chunk permutation](src/chunk_order.c), and [coverage intervals](src/coverage.c) to select the next eligible span. A shuffled chunk chooses the region to visit; a dispatch is one GPU launch covering a slice of that region.
3. [The coordinator](src/coordinator.c) chooses the launch geometry and advances the cursor only after successful dispatch validation. The [CUDA kernel](src/search_kernel.cu) computes points (with `safegcd` batch inversion in [uint256_device.h](include/uint256_device.h) and PTX field arithmetic) and compares compressed-key hashes ([sha256.h](include/sha256.h), [ripemd160.h](include/ripemd160.h)). Hits are independently re-verified on CPU.
4. [Progress storage](src/progress.c) locks and atomically saves the cursor. [Tests](tests/) check arithmetic, exact boundaries, and checkpoint behavior. [Experiment tools](tools/optimization_suite.py) use isolated builds, AC power checks, and thermal guards.

## Progress and interruption

- After a successful dispatch with no hit, the coordinator advances the cursor by the exact tested count and saves atomically via temp file + rename (`search-progress.dat.lock` prevents concurrent writers). Corrupt or incompatible progress files fail loudly instead of silently resetting.
- Shuffled mode upgrades existing V1/V2 progress to V3 while preserving the sequential prefix; sequential mode respects completed shuffled chunks.
- Before searching, the launcher automatically imports a valid root `search-progress.dat` sequential prefix without modifying the source (`./run-krackpot.sh --prepare-progress`).
- If a candidate matches, the solver verifies it independently on CPU, prints its private key and WIF, and writes them in plaintext to `solution.txt` in the working directory. Protect terminal logs, backups, and `solution.txt` accordingly.

## Tests

```sh
ctest --test-dir build-reg96 --output-on-failure
python3 tests/test_gpu_resume.py build-reg96/krackpot_native --allow-gpu --all-orders
```

CTest runs 20 CPU-only test suites (arithmetic oracles, hash variants, exhaustive small-range shuffled traversal, exclusion, crash/checkpoint integrity, thermal guard, and profiling/suite tooling). `test_gpu_resume.py` explicitly runs GPU stop/resume checks in isolated temporary directories.

## RCKangaroo fork

The separate Puzzle #140 solver is preserved in the [standalone RCKangaroo fork](https://github.com/Deniz1923/RCKangaroo/tree/0233be4116b3a0bea8b095e58f7c7a69ab321562). Pollard's Kangaroo requires an exposed public key and therefore does not apply to address-only Puzzle #71.

## Documentation & research reports

- [Optimization roadmap](docs/optimization-roadmap.md) — complete log of all 31 tested/evaluated ideas and their verdicts.
- [Nsight Compute hardware profile (`safegcd`, 2026-11-25)](docs/safegcd-profile-2026-11-25.md) — SM 8.9 pipe utilization, warp stalls, and dynamic instruction breakdown.
- [FMA-pipe offload experiments (`#31`, 2026-11-25)](docs/fma-offload-experiments-2026-11-25.md) — dual-pipe IPC (+5.54% keys/MHz) vs the 90 W laptop TDP wall.
- [Cryptanalysis audit of solved Puzzle keys (`#1–#130`, 2026-11-25)](docs/cryptanalysis-audit-2026-11-25.md) — statistical, bit-bias, hash-chain, LLL lattice, 2015 PRNG, and BIP-32/Electrum sweeps.
- [Bernstein-Yang `safegcd` & `int32-opt` report](docs/int32-opt-experiments-2026-11-24.md) and [`safegcd-opt` follow-up](docs/safegcd-opt-experiments-2026-11-24.md).
- Earlier optimization reports: [kernel-opt](docs/kernel-opt-experiments-2026-11-24.md), [geometry-ptx](docs/geometry-ptx-experiments-2026-11-24.md), [hash-opt](docs/hash-opt-experiments-2026-11-23.md), [square-ptx](docs/square-ptx-experiments-2026-11-23.md), [field-ptx](docs/field-ptx-experiments-2026-11-23.md), [ripemd-const](docs/ripemd-const-experiments-2026-11-23.md), [split-kernels](docs/split-kernel-experiments-2026-11-23.md), [mul-ptx](docs/multiplication-ptx-experiments-2026-11-15.md), [arithmetic log](docs/arithmetic-experiments.md).
- Operations & verification guides: [offline ranges & tuning](docs/krackpot-native-ranges.md), [kernel profiling](docs/kernel-profiling.md), [prepared optimization suite](docs/optimization-suite.md), [checkpoint audit](docs/checkpoint-audit.md).

## License

[MIT](LICENSE)
