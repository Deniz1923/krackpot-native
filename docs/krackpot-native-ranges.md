# Offline range selection and performance tuning

The CUDA brute-force searcher targets Puzzle #71. The direct binary defaults to sequential order; the launcher defaults to shuffled chunks and reads a fixed local coverage snapshot. V1/V2 sequential progress remains readable and upgrades on first shuffled search. The searcher and launcher have no pool client, payout code or networking.

## Run the configured search

```sh
./run-krackpot.sh --plan       # CPU validation only
./run-krackpot.sh --dry-run    # print command; no writes or GPU work
./run-krackpot.sh --prepare-progress  # carry saved full-range work forward; no GPU
./run-krackpot.sh              # start GPU search; Ctrl+C saves
./run-krackpot.sh --sequential  # ascending order using the same completed-work history
./run-krackpot.sh --registers 64  # explicitly use the baseline
```

Both register builds share the same cursor at `runs/puzzle71-p71site-2026-11-02-8ebccd1d38e1/search-progress.dat`. The launcher prefers cap96 if its executable exists, otherwise cap64. The launcher always uses its repository-relative run directory, so invoking it from elsewhere does not restart the search. It verifies the local exclusion file's SHA-256 before running and fails if the snapshot changes. The solver independently binds its checkpoint to the canonical interval policy. Do not change a snapshot in place. Nothing is refreshed automatically.

The policy has its own checkpoint, but saved work from the repository-root `search-progress.dat` is automatically carried forward before the launcher starts GPU work. The CPU-only importer requires a valid sequential no-exclusion source with exactly matching bounds and a valid destination policy. It locks both files, preserves the source, and advances the destination's sequential prefix only if the source is farther along, retaining any shuffled history. Missing, corrupt, locked, mismatched, shuffled or exclusion-based import sources are errors; they do not silently reset the search. If no root checkpoint exists, a fresh search remains possible without an import. `--prepare-progress` performs the import and exits without initializing CUDA; `--plan` and `--dry-run` remain read-only.

The transfer is deliberately one-way. A full-range cursor certifies the saved prefix was dispatched without exclusions. A policy-bound cursor can also cover keys skipped based on someone else's claim, so copying it back into the no-exclusion checkpoint would incorrectly mark those keys as checked. Keeping the original full-range source preserves that distinction without throwing away its completed work. Switching between the 64- and 96-register builds continues the same policy and cursor. As with all checkpoints, a hard crash can repeat unsaved work.

## Shuffled chunks and shared progress

The launcher partitions the selected interval into 2^32-key chunks and visits chunk IDs through a saved seeded permutation. At the user's observed 807.5 Mkeys/s, a full chunk takes about 5.3 seconds. Keys inside each chunk remain contiguous so the existing CUDA pipeline can scan them. Exclusions and short final chunks still clip exact dispatch counts. This changes the places searched first; it does not improve the odds per distinct eligible key tested under a uniform-key assumption.

A dispatch is one GPU launch covering the next eligible slice. At the current
2^28-key cap, an uninterrupted full chunk takes 16 dispatches. The measured
production geometry uses 64 threads per block and usually assigns up to 1,028
keys per thread. Dispatch calibration changes launch size while the checkpoint
preserves the chunk size, permutation, and cursor.

V3 progress retains the sequential processed prefix, an OS-generated 256-bit seed, the chunk size, the permutation index and the offset within the active chunk. All are covered by the checkpoint checksum and policy validation. The seed is saved before the first GPU dispatch, so graceful restarts keep the same order. The eight-round SHA-256 Feistel mapping is bijective; for a non-power-of-two chunk count, out-of-range mapped IDs are skipped. No huge visited bitmap is required, and no newly sampled chunk can collide with an earlier one in this traversal.

Shuffled order skips the saved sequential prefix. Sequential order uses the inverse permutation to recognize completed shuffled chunks and the processed prefix of an active chunk. Both modes therefore share one checkpoint, preserving the earlier full-range import and the subsequent sequential work when shuffled mode first starts. The same mechanism keeps new full-range imports safe. Sparse remaining work uses direct permutation lookups; long scans yield regularly so stop and save requests remain responsive.

The direct binary exposes `--shuffle` and `--sequential` (default). The launcher defaults to shuffled order and accepts `--sequential`. Do not delete the checkpoint, replace its seed or use a different progress path to switch modes. Old binaries reject V3 rather than treating it as new progress. A crash can still repeat work since the last atomic checkpoint; graceful stops commit a successfully completed in-flight dispatch before saving. Independent random sessions on different computers or progress paths can overlap; this history coordinates one checkpoint only. See the [CPU checkpoint audit](checkpoint-audit.md) for tested crash/error cases and the stop/alias fixes.

On 2026-11-02 both builds passed all eight CPU test groups and CPU crypto self-tests passed. An explicitly approved GPU check passed sequential stop/resume (2,881,854,080 to 5,965,854,080 committed keys) and shuffled stop/resume (3,138,854,080 to 6,093,967,296), including a shuffled chunk boundary. These checks used temporary checkpoints; the real launcher state was outside the test. The earlier unexplained display freeze is not diagnosed by these successful tests.

## Range selection

Options:

- `--range-start HEX` and `--range-end HEX`: inclusive bounds inside Puzzle #71.
- `--exclude FILE`: explicitly trusted local intervals to skip.
- `--progress FILE`: separate progress path (default `search-progress.dat`).
- `--shuffle` / `--sequential`: choose traversal order while sharing saved work in one checkpoint.
- `--import-progress FILE`: validate and carry a saved no-exclusion cursor into the selected nonempty exclusion policy, then exit without GPU initialization. Requires matching bounds; incompatible with `--plan`, self-tests and benchmarks.
- `--plan`: validate and summarize the configuration without initializing CUDA or writing a progress file.

Copy config/exclusions.example.txt to a local file and add full hex start/end pairs, one pair per line. Blank lines and `#` comments are accepted. Endpoints are inclusive. Pool prefix identifiers need conversion to full key bounds; they must not be pasted as if they were complete private keys. Malformed, reversed and out-of-puzzle intervals are errors. Overlaps and adjacent exclusions are merged before use.

```sh
./build/krackpot_native --plan --exclude my-exclusions.txt
./build/krackpot_native --exclude my-exclusions.txt --progress search-with-exclusions.dat
```

The second command runs the GPU. The exclusion set's canonical SHA-256 digest is stored in policy-bound V2/V3 progress; modifying/removing the policy causes a resume error instead of silently treating skipped work as checked. Reordering equivalent merged intervals is allowed. A different policy needs a new progress file, which can be seeded from a compatible sequential no-exclusion checkpoint. Work recorded only under an older exclusion policy is not automatically merged into a different policy. Prior random searches are not recoverable from the old calibration files.

GPU dispatches now honor the exact requested key count. Tail threads stop before excluded intervals and selected range ends; padding to a workgroup does not imply extra tested keys or advance the cursor over untested keys. CPU properties cover short gaps and merged exclusions. GPU self-tests exercise odd-size dispatches and reject synthetic hits outside the requested range. These checks passed for the promoted PTX build.

## Public coverage claims

Research on 2026-11-02 found public pool reports, including [btcpuzzle.info](https://btcpuzzle.info/puzzle/71), claiming about 1% coverage. Its public range IDs contain masked characters; expanding each mask into all possible values would skip unreported keys. We do not use those masked IDs. The pool's [planted-key checks](https://btcpuzzle.info/how-to-join-pool) test some work, not every private key in an interval.

A different tracker, [p71.site](https://p71.site/allRange), provides an [exact chunk-ID export](https://p71.site/ranges/puzzle71/cleared-download?duration=ALL). The fixed [snapshot metadata](../config/coverage/p71site-2026-11-02/metadata.json) records its provenance and checksums, alongside the original raw inputs:

- Retrieved 2026-11-02; 2,793 unique exact IDs out of 67,108,864 chunks, each of size 2^44 keys.
- Coverage: 49,134,975,622,053,888 keys, **0.0041618943%** of Puzzle #71, merged into 2,354 inclusive intervals.
- Tracker metadata says 2,794 cleared chunks, but the export contains 2,793. We skip only the exported IDs; the discrepancy is recorded. Sample rows were dated March 2026; retrieval today does not establish when every scan happened.
- Sample boundary rows confirm one-based IDs and exclusive source ends. The offline importer converts chunk `n` to `[2^70 + (n-1)*2^44, 2^70 + n*2^44 - 1]`.

This snapshot is **not** the other pool's approximately 1% map. “Not reported cleared in this snapshot” does not mean nobody has searched those keys. The export is an unverified third-party claim, not proof that every key in each chunk was checked. If a false claim covers the solution, this search will skip it. The direct binary without `--exclude` remains available for a later complete-range pass, with a separate cursor.

The solver only reads your local exclusion file. It never contacts these services or uploads results.

`tools/import_pool_ranges.py` converts already downloaded metadata, exact IDs, and sample boundaries into a new snapshot directory. It performs no networking, rejects masked/out-of-range IDs and inconsistent boundaries, and refuses to replace an existing snapshot. A new policy needs its own progress file; keeping the original snapshot makes an old session reproducible.

## Performance changes and measurement

The coordinator reuses CUDA timing events rather than creating/destroying them per dispatch, and uploads a target hash only when it changes. Displayed rate now accounts for host work, checkpointing, device recovery and deliberate gaps instead of reporting kernel time alone. The exact-dispatch guard also avoids workgroup padding outside requested boundaries. A lower displayed wall rate than an earlier kernel-only rate is not itself a slowdown.

The 64-register build cap remains the default. Compiler analysis for SM89 found roughly 1,528 bytes of spill stores / 1,484 bytes of spill loads at cap64, versus 4/4 at cap96. The uncapped compiler used 245 registers. More registers reduce spilling but may reduce GPU occupancy, so compiler figures do not prove runtime speedups.

The measured SM89 production configuration builds into `build-reg96/`.

```sh
cmake --fresh --preset production-sm89
cmake --build build-reg96 -j2
```

Use `--fresh` to discard stale CMake cache entries, including experimental
flags. The preset pins the measured production overrides, and other flags
start from the project's defaults. A different CUDA compiler may change the
emitted kernel.

`KRACKPOT_MAX_REGISTERS=0` lets the compiler choose. CMake keeps cap64 as the baseline so that the two build directories remain comparable; the launcher prefers the measured cap96 variant.

On 2026-11-03, temperature-limited tuning selected four batches per thread with batch half-size128 and cap96. Two-pass screening measured862.52 versus809.80Mkeys/s for the previous cap96/two-batch configuration, a6.51% gain. Both confirmation pairs favored four batches; the second pair was affected by a declining baseline clock, so do not interpret its15.67% difference as the expected gain. All measured bursts stayed at or below76C. Cross-geometry shuffled checkpoint resume passed at a peak73C. These are short-burst results, not sustained thermal limits. The launcher continues using build-reg96 and the same checkpoint; its local CMake cache now selects four batches per thread. The original two-batch cap96 reference remains in build-opt-h128-g2.

On 2026-11-04, the separate device hash function won all four confirmation pairs
against that four-batch cap96 baseline, with median gain8.76%, and won the direct
comparison against compiler-selected registers by median6.10%. After user
approval, `build-reg96` was rebuilt with `KRACKPOT_HASH_NOINLINE=ON`, preserving
the other selected settings and the existing launcher/checkpoint path. The
tested candidate passed GPU correctness and baseline→candidate→baseline resume
checks. See [full results](optimization-results-2026-11-04.md).

On 2026-11-08, fused reduction won all four confirmation pairs against that
separate-hash baseline, with median paired gain8.20% and peak74.53°C. It passed
independent GPU arithmetic/hash/pipeline checks and cross-build checkpoint
continuation. Production now additionally enables `KRACKPOT_REDUCE_FUSED=ON`;
column multiplication stays off. See [arithmetic results](arithmetic-experiments.md).

On 2026-11-15, PTX column multiplication won all four confirmation pairs against
the fused-reduction build (median gain 16.30%), passed expanded independent GPU
oracles and cross-build checkpoint continuation, and was promoted with
`KRACKPOT_MUL_PTX=3`. The older C++ column option remains off. See
[PTX results and promotion](multiplication-ptx-experiments-2026-11-15.md).

On 2026-11-23, `constexpr` interleaved RIPEMD-160 tables (`KRACKPOT_RIPEMD_SCHEDULE=3`)
eliminated 160 `LDL`, 160 `ULEA`, and 80 `ULDC` per hash, won all four
confirmation pairs against the PTX build (median paired gain 9.83%, reaching up
to 1,169.66 Mkeys/s in short bursts), passed 16,644 independent GPU hash vectors
and cross-build shuffled checkpoint continuation, and was promoted into
`build-reg96` and the `production-sm89` preset. See
[`constexpr` RIPEMD-160 results and promotion](ripemd-const-experiments-2026-11-23.md).

Later on 2026-11-23, PTX carry-chain field add/sub (`KRACKPOT_ADD_PTX=ON`)
combined with compact PTX final reduction (`KRACKPOT_REDUCE_COMPACT=ON`) cut
static SASS by 34.3% (`33,744 -> 22,176`) and static branches by 96.8%
(`1,203 -> 39`), won all four confirmation pairs against the `constexpr`-RIPEMD
build (median paired gain 10.82%, pairs +7.93% to +13.46%, reaching up to
1,248.37 Mkeys/s in short bursts), passed 56,139 independent GPU field/curve/
add/sub/neg vectors and cross-build shuffled checkpoint continuation, and was
promoted into `build-reg96` and the `production-sm89` preset. See
[PTX field add/sub and compact reduction results and promotion](field-ptx-experiments-2026-11-23.md).

Following that, PTX symmetric column squaring (`KRACKPOT_SQUARE_PTX=3`) cut 937
`IMAD`, 528 `IADD3`, 16 stack bytes, and 1,136 static SASS instructions
(`22,176 -> 21,040`), won all four confirmation pairs against the `field-ptx`
build (median paired gain 3.03%, pairs +1.56% to +7.81%, reaching up to
1,300.11 Mkeys/s in short bursts), passed 20,808 square/inverse + 56,139
field/curve GPU vectors and cross-build shuffled checkpoint continuation, and
was promoted into `build-reg96` and the `production-sm89` preset. See
[PTX symmetric squaring results and promotion](square-ptx-experiments-2026-11-23.md).

On 2026-11-24, 30-bit signed-limb Bernstein-Yang `safegcd` field inversion
(`KRACKPOT_INV_SAFEGCD=ON`) replaced the 270-op Fermat addition chain with a
`__noinline__` sparse-`p` `divsteps30_var` inverse, lowering `search_kernel`
stack by 32 bytes (`4,448 -> 4,416 B`), winning all four 256 Mi confirmation
pairs against the `square-ptx` build (+3.21% raw median, +1.66% to +8.84%;
**+5.57% clock-normalized median** at 30–60 MHz lower SM clocks, reaching up to
**1,448.08 Mkeys/s**), passing 56,139 field/curve + 20,808 inverse + 1,284 hash
GPU vectors and cross-build shuffled V3 checkpoint continuation, and was
promoted into `build-reg96` and the `production-sm89` preset. The launcher now
uses the exact GPU-tested winner, with its existing checkpoint path. See
[`int32-opt` results and promotion](int32-opt-experiments-2026-11-24.md).

The legacy register-comparison script below now records complete CMake configurations because the standard/optimized builds also differ in kernel geometry. It does not monitor temperatures during each run. For temperature-controlled experiments, use `python3 tools/tune_kernel.py --build-only`, then explicitly `python3 tools/tune_kernel.py --allow-gpu`; see the [tuning audit](optimization-audit-2026-11-03.md). The tuning harness uses short bursts, cooldowns, a device-derived cutoff and telemetry-failure termination.

These commands RUN GPU work; stop other GPU searches and compare under the same power/thermal conditions. Run separately:

```sh
./build/krackpot_native --benchmark 5
./build-reg96/krackpot_native --benchmark 5
```

Your first pair measured 758.68 versus 770.96 Mkeys/s (about 1.62% faster for cap96). One pair cannot distinguish that small gain from clock, power or thermal variation. For a repeated comparison, plug in the laptop, stop Kangaroo and other CUDA workloads, then explicitly run:

```sh
python3 tools/benchmark_krackpot.py --allow-gpu
```

The approved local comparison on 2026-11-02 completed all eight trials on the RTX 4070 Laptop GPU. AC power remained connected; sampled temperature rose from 54 to 65 C. Cap96 won all four adjacent, order-balanced pairs:

| Build | Trial rates (Mkeys/s wall) | Median |
| --- | --- | --- |
| cap64 | 651.98, 641.87, 638.37, 631.48 | 640.12 |
| cap96 | 661.86, 657.16, 646.78, 649.31 | 653.24 |

The median paired improvement was **1.95%**, with individual pairs ranging from 1.32% to 2.82%. This supports preferring cap96 on this machine; it is a small gain in the synthetic pipeline benchmark, not proof of the same gain in every search configuration. Absolute rates differ from the earlier pair, so do not interpret them as a before/after regression. The complete local report is [runs/benchmarks/20261102T075916.744030Z.json](../runs/benchmarks/20261102T075916.744030Z.json), including binary hashes and all trial output. Runtime reports stay ignored by Git.

This runs only one solver process at a time: two 2-second warmups, then eight 5-second trials in 64/96/96/64/64/96/96/64 order, with 1-second gaps. Allow roughly one minute including setup. Read-only NVIDIA queries reject competing CUDA processes and recheck before/after every trial. KDE's desktop compositor is allowed because this driver lists it as a small CUDA client: identify it by `/usr/bin/kwin_wayland`, or by owner and process name if its executable link is inaccessible. Calibration writes are isolated in a temporary directory; no search cursor is read or advanced. The JSON report under `runs/benchmarks/` stores binary hashes, trial outputs, rates, power-supply state and GPU telemetry, saving after each completed trial. Pair comparisons reduce ordering bias but are not statistical proof, especially if power or temperature changes. The harness does not change the default build. Timeout handling stops only its own subprocess; a stalled driver cannot be repaired by a Python timeout.

The bounded synthetic benchmark validates a known hit on every 2^22-key dispatch and does not read/advance the search cursor. It may load/rewrite the existing dispatch-size calibration file during normal coordinator cleanup. Duration is checked between completed dispatches, not a hardware watchdog; an unhealthy driver can still stall a call. It reports end-to-end dispatch throughput including host transfers, with a fixed base point to isolate register/setup effects; normal search also computes a new base point for each chunk and can have different throughput.

Later GPU checks covered exact tails and checkpoint continuation for the promoted PTX build. See the [promotion results](multiplication-ptx-experiments-2026-11-15.md).
