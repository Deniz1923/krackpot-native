# Krackpot Native

An offline CUDA searcher for the Bitcoin Puzzle 71 address. It tests compressed public keys derived from the inclusive range `400000000000000000` through `7fffffffffffffffff`. It does not construct, sign, or broadcast a transaction. The unfinished Kangaroo experiment and its historical notes are preserved in [archive/](archive/README.md); they are not part of this searcher.

## Build and run

Requires Linux, CMake, the CUDA toolkit, and a compatible NVIDIA GPU. The default build targets compute capability 8.9 (RTX 40 series); set `CUDA_ARCH` when building for another GPU.

```sh
./build.sh
./build/krackpot_native --selftest
./run-krackpot.sh
```

The launcher searches Puzzle #71 in **shuffled 2^32-key chunks**, skipping the fixed local snapshot of third-party reported coverage. At about 800 Mkeys/s a chunk takes roughly five seconds before the search moves elsewhere. The saved seed produces a repeatable order without replacement. It keeps its checkpoint and any solution under `runs/puzzle71-p71site-2026-11-02-8ebccd1d38e1/` and resumes automatically. Use `./run-krackpot.sh --sequential` for ascending order; both modes retain each other's completed work. Use `./run-krackpot.sh --plan` to inspect the policy without GPU work. It prefers the 96-register build when available, otherwise uses the standard 64-register build. The optimized build uses four batches per thread, a separate device hash function, fused modular reduction and PTX column multiplication. PTX multiplication measured an additional 16.30% median paired gain over the fused-reduction build in short controlled trials; see the [PTX results and production settings](docs/multiplication-ptx-experiments-2026-11-15.md). `./run-krackpot.sh --registers 64` selects the baseline explicitly; both builds share the same checkpoint. See the tuning document below to rebuild the optimized variant.

Run `./build/krackpot_native` directly for the complete range without exclusions; its state stays in your current directory. Progress is displayed in the terminal; press Ctrl+C to stop and save. `--device N` selects a GPU. Use `--selftest-cpu` for CPU tests only. The full self-test runs synthetic GPU matches. The earlier display freeze remains unexplained; GPU commands are explicitly invoked.

## Progress and interruption

The direct binary defaults to ascending order. Use the launcher for the shared shuffled search. Advanced standalone uses of `--shuffle` should select a separate `--progress FILE`; a standalone shuffled history cannot be merged automatically into the launcher as a contiguous full-range prefix. After every successful GPU dispatch the program advances the selected traversal's in-memory position by the actual number of keys dispatched. It periodically saves `search-progress.dat` in the working directory and saves again on a graceful stop. The file is written via a temporary file and atomic rename; `search-progress.dat.lock` prevents simultaneous processes using the same progress file. A corrupt or incompatible progress file causes an error instead of silently resetting the search. Keep the progress file when restarting or moving the search.

Shuffled mode upgrades existing V1/V2 progress to V3 on first use, preserving the processed sequential prefix. V3 stores the seed, chunk position and partial-chunk offset as well as that prefix; it remains small instead of storing a bitmap of the entire range. Sequential mode consults the same history to avoid completed shuffled work. Changing order or register builds does not create a fresh search. Older binaries cannot read V3; keep using these updated builds. Shuffling spreads attempts across the interval, without improving the probability per distinct key tested.

Before searching, the launcher automatically carries saved work from the repository-root `search-progress.dat` into its policy-bound checkpoint. It accepts only a valid sequential no-exclusion source with matching bounds, locks both files, leaves the source unchanged, and never moves the launcher backward or clears its shuffled history. Run `./run-krackpot.sh --prepare-progress` to perform this import without GPU work. Skipped third-party claims cannot be imported back into the full-range cursor as if you had checked those keys yourself.

A sudden power loss, process kill, or device error can cause keys since the last saved cursor to be tested again. This prevents skipping work whose completion was not saved. A GPU dispatch already in flight on Ctrl+C may also be repeated. The periodic save is checked between dispatches, approximately every 10 seconds, so a slow dispatch can lengthen the interval. The lock covers only processes using the same progress file: different working directories or computers start at the same range and can overlap. Existing `calibration.bin` files only tune dispatch size and do not contain search progress; previous randomly sampled work cannot be recovered or excluded.

Startup prints `Tried in previous sessions` once, excluding the current session. That count reconstructs the union of sequential and shuffled completed work, excluding untested pool claims. The launcher includes genuine full-range source work even where it overlaps those claims. The live line shows only the current session count, speed and compact key, updating in place within the terminal width. Redirected output logs progress at most once every five seconds. Shutdown prints the session count. Independent progress files not supplied to the launcher are not counted. No checkpoint format change is needed. Offline searching removes the website's payout transaction, but the odds and runtime remain extremely unfavorable.

If a candidate matches, the program independently verifies it on the CPU, prints its private key and WIF, and writes them in plaintext to `solution.txt` in the working directory. Protect terminal logs, backups, and this file accordingly. There is no automated payout or transaction submission.

## Tests

```sh
ctest --test-dir build --output-on-failure
python3 tests/test_gpu_resume.py build-reg96/krackpot_native --allow-gpu --all-orders
```

The second test explicitly runs GPU work and requires a working GPU with other CUDA searches stopped. It runs four 4-second searches in isolated temporary directories, checking stop/resume and exact committed work counts for sequential and shuffled order. `--selftest` additionally exercises known CPU vectors and synthetic GPU matches. CTest runs only CPU tests, including exhaustive small-range shuffled traversal, exclusion, checkpoint-integrity and mode-switch properties.

## RCKangaroo fork

Run `./run-kangaroo.sh` for the configured Puzzle #140 attempt (DP 22). It automatically resumes its checkpoint and keeps runtime files under `runs/puzzle140-dp22/`. Use `--dry-run` to inspect the command without GPU work. Ctrl+C saves and stops.

A separate RCKangaroo v4 fork with full session checkpoints now lives in [rckangaroo/](rckangaroo/LOCAL_README.md). It requires the target public key. Its CUDA executable builds and CPU checkpoint/collision tests pass. You reported successful synthetic GPU solve and resume tests for the original low-DP path. The newer high-DP extension has not been GPU-tested here, and the earlier display freeze remains unexplained. Follow the local README for build, checkpoint behavior, workload controls and explicitly invoked GPU tests.

## Puzzle #71 range controls and tuning

The brute-force solver supports local `--exclude FILE`, inclusive `--range-start`/`--range-end`, and separate `--progress FILE` cursors. `--plan` validates these without GPU work. The launcher uses a fixed snapshot of 2,793 chunks reported cleared by p71.site: **0.00416189%** of the interval. This is separate from another pool's roughly 1% claim, whose public range IDs are masked. These reports cannot prove a key has been searched. Nothing is downloaded while searching.

See [offline ranges and tuning](docs/krackpot-native-ranges.md) for provenance, coverage trust limits, checkpoint compatibility and the repeated register-build benchmark.

See [kernel profiling](docs/kernel-profiling.md) for the bounded Nsight Compute run and the administrator counter permission requirement.

The [prepared optimization suite](docs/optimization-suite.md) builds candidates on CPU and compares them later on AC power: `./run-optimization-tests.sh`.

The [checkpoint audit](docs/checkpoint-audit.md) records CPU crash/recovery tests and fixes for graceful-stop commits and checkpoint aliases.

The [optimization roadmap](docs/optimization-roadmap.md) preserves the full next-experiment shortlist; item1 is complete in the [promoted-kernel profile](docs/promoted-kernel-profile-2026-11-04.md).

The [arithmetic experiment batch](docs/arithmetic-experiments.md) adds independent field/curve oracles and two isolated candidates against the promoted configuration. Prepare without GPU work using `python3 tools/optimization_suite.py --batch arithmetic --prepare`; GPU comparisons require a separate explicit invocation.
