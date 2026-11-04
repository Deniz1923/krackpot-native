# Offline RCKangaroo with full session checkpoints

This directory contains the real RetiredC RCKangaroo v4 search implementation plus local checkpoint support. Provenance and GPL license are in UPSTREAM.md and LICENSE.TXT. Upstream's README.md is retained as historical documentation; this file describes the local build.

**Status:** CUDA compilation and CPU/CLI tests verified. You reported successful synthetic GPU solve and checkpoint-resume tests for the original 14-bit DP path. The added 33–60-bit DP path has CPU predicate tests and CUDA compilation coverage; it has not been executed on a GPU here. The earlier display freeze remains unexplained; these tests do not establish sustained stability.

## Build without running any GPU workload

Linux x86-64, CMake 3.24+, a C++17 compiler, OpenSSL development files and CUDA toolkit are required. This build defaults to Ada (SM 89); override CMAKE_CUDA_ARCHITECTURES at configuration for another supported device. The local portability and persistence layer targets Linux only.

```sh
cmake -S rckangaroo -B rckangaroo/build -DCMAKE_BUILD_TYPE=Release
cmake --build rckangaroo/build -j2
ctest --test-dir rckangaroo/build --output-on-failure
```

To build the host tests without CUDA at all, configure another directory with `-DRCK_BUILD_GPU=OFF`. CTest does not run a GPU search. Running the executable with no arguments prints help and exits with status 2; `--help` exits with status 0.

## Start and resume (these commands RUN GPU work)

For a days-to-weeks Puzzle #140 attempt, use the repository launcher:

```sh
./run-kangaroo.sh
```

It uses explicit DP 22, GPU 0, one block, a 50ms batch gap, and 60-second saves. It automatically resumes its checkpoint in `runs/puzzle140-dp22/`, independently of your shell's working directory. Solutions are written to `RESULTS.TXT` in that same directory. This starts a separate DP 22 session and does not migrate an older checkpoint with another DP value. `./run-kangaroo.sh --dry-run` prints the exact command without running it. Stop an existing search before launching another on the same GPU.

DP 22 is a practical compromise for short attempts, not a measured universal optimum. At an illustrative 100 million sustained operations/sec, it produces about 69 MiB/day of checkpoint DP records and roughly 79 MiB/day of record/list RAM growth, plus the fixed table and pool overhead. With 6,144 walks, a given walk averages about 4.3 minutes to its next DP. Actual rates depend on the GPU, delays and workload. Lower DP can recognize collisions sooner but increases storage, transfer and CPU processing costs. The automatic planner below instead targets average-work-scale storage and is not the launcher's policy.

Supply a public key and the interval containing its scalar. An address alone cannot be used. `-range N` means an interval of width 2^N beginning at `-start`; accepted N is 32 through 170. Source CUDA supports DP bits 14 through 60. Turbo cubins support 14 through 32. No implicit random benchmark is started.

The following is a TEMPLATE; replace PUBLIC_KEY_HEX and START_HEX. It is not a preconfigured funded-puzzle run.

```sh
./rckangaroo/build/rckangaroo -gpu 0 \
  -pubkey PUBLIC_KEY_HEX -start START_HEX -range 139 -dp 24 \
  -blocks 1 -delay-ms 50 -checkpoint session.rck -save-seconds 60
```

After a stop or reboot, use the same target, range, DP size, GPU selection, blocks and kernel mode:

```sh
./rckangaroo/build/rckangaroo -gpu 0 \
  -pubkey PUBLIC_KEY_HEX -start START_HEX -range 139 -dp 24 \
  -blocks 1 -delay-ms 50 -resume session.rck -save-seconds 60
```

A resume continues updating the same file. Fresh runs refuse to overwrite an existing checkpoint. The path is relative to the working directory, so use an absolute path if you switch directories. A sidecar `.lock` prevents concurrent use of that path. Checkpoints are local files and are not compatible with Pons work files or upstream tame-only files. Restore requires the same source/build format and worker geometry; changing workload size requires a fresh session. Different GPUs/computers or checkpoints can still duplicate search work.

Defaults use one CUDA block with an interruptible 20ms gap between batches. These settings reduce the workload; they do not establish that the laptop will remain stable. Increasing `-blocks` increases the number of walks and resource usage. `-delay-ms` changes gaps, not the duration of an individual kernel. `-turbo` explicitly enables upstream precompiled assembly kernels on SM89/SM120. Run from rckangaroo/build when using turbo so its cubin files can be found. Turbo files and assembly sources are retained, and turbo is off by default.

## What a checkpoint contains

All workers pause at a boundary after a completed kernel A/B/C triplet. The main thread then drains pending DPs and saves:

- The complete CPU DP database, including both tame and wild records.
- Public key, interval start, range bits, DP bits and jump-table identity.
- GPU layout and kernel mode, active point coordinates, distances, loop table, L1S2 flags and last-point history.
- RNG state, an exact 128-bit cumulative operation counter and accumulated elapsed milliseconds.

Per-batch DP buffers, jump lists, inverse mailboxes and looped-walk scratch are regenerated or overwritten before use. Pending restart requests are processed before workers pause. Geometry for every GPU is checked before any restored walk data is uploaded. The layout is deliberately strict; snapshots are not portable across arbitrary architectures/builds.

Files have a version header and SHA-256 checksum. Loading verifies the complete file before applying state, rejects incompatible metadata, and never silently substitutes a new search. Saving uses a private temporary file, fsync, atomic rename, then directory fsync. Ctrl+C/SIGTERM stops at a batch boundary and saves. A power loss or SIGKILL returns to the last completed snapshot and may repeat work since then. Device errors or DP buffer overflow stop the search and preserve the previous checkpoint. Kernel stalls can delay or prevent a graceful stop; file saving cannot recover a hung driver.

DPs require substantial RAM. Upstream's prefix table alone uses about 192 MiB, plus records and allocator overhead. Each DP adds roughly 35 bytes on disk; per-worker buffers add about 5 MiB per ordinary CUDA block (plus layout overhead). Large searches can exceed RAM or disk. The solver reports estimates; allocation or I/O failures are errors, not evidence of progress. SHA-256 detects corruption; it does not authenticate a checkpoint supplied by someone else.

This build has no networking or payout mechanism. A found scalar is re-derived and checked against the exact public key and interval before printing and appending it to RESULTS.TXT. That file is opened with private permissions for new files. Keys and checkpoints are plaintext; preserve their privacy and keep backups. The work counter measures curve steps, not unique private keys searched. Kangaroo intentionally permits walks to collide.

## Explicit GPU validation, deferred

These scripts are NOT part of CTest and require `--allow-gpu`:

```sh
python3 rckangaroo/tests/gpu_solve_test.py --allow-gpu rckangaroo/build/rckangaroo
python3 rckangaroo/tests/gpu_resume_test.py --allow-gpu rckangaroo/build/rckangaroo
```

Run them separately. The first attempts a small synthetic solve with independently known key 1. The second runs two temporary sessions, checks that a saved DP count is restored, and verifies continuation can save again. Neither has been run here. Further GPU validation should compare uninterrupted and resumed walk state, exercise multi-GPU restore and turbo separately, and test device-error behavior before trusting a long funded search.

## DP density and memory estimates

`-dp N` stores approximately one point per 2^N curve operations, assuming uniformly distributed point coordinates. Each extra bit approximately halves record growth and doubles the expected interval between DPs. The source CUDA predicate supports up to 60 bits; turbo uses upstream cubins and rejects more than 32. Existing 14–32-bit predicates are preserved exactly, including the ordering of the tested bits, so existing checkpoints still load with their original DP setting.

Inspect a budget-based estimate WITHOUT initializing CUDA:

```sh
./rckangaroo/build/rckangaroo --plan -range 139 -dp auto -dp-memory-mib 4096
```

For a single block and Puzzle #140, this chooses DP 44. The upstream empirical average-work model estimates about 2,306 MiB for the prefix table and DP records, and 1.8 GiB of record payload in the checkpoint, plus fixed walk/session data. DP 32 estimates roughly 8,327 GiB of RAM and 7,286 GiB of records at that same work scale. These are average-work planning estimates, not hard memory caps or completion deadlines. RAM overhead varies with allocation, and a longer-than-average search may exceed the estimate. The empirical overhead formula is inherited from upstream; it is not a calibrated probability model. Extreme sparse settings on small ranges emit a warning and suppress the live mean-time estimate. Their printed work scale includes a two-DP arrival floor and is not a reliable average.

Use the same `-dp auto -dp-memory-mib 4096` options on a real run, or explicitly select `-dp 44`. Auto selects the lowest supported DP whose average-work RAM estimate fits the budget, accounting for selected GPUs and `-blocks`, including up to 32 MiB of pool-page tail allocation. Auto refuses settings outside the empirical model’s planning floor; small ranges with many walks may need explicit DP selection. Changing geometry changes the estimate. To change DP from an existing session, use a NEW checkpoint filename; this build rejects an old snapshot whose DP setting differs. Keep the old checkpoint if you want to continue the original run.

Sparser DPs trade storage for detection latency; they do not speed up the random walks themselves. For illustration at 100 million sustained operations/sec:

| DP | Mean interval between generated DPs |
|---|---:|
| 24 | 0.168 seconds |
| 32 | 43 seconds |
| 40 | 3.05 hours |
| 44 | 2.04 days |

This table describes DP arrivals across the whole herd. For a particular walk, multiply these intervals by the number of equally paced walks (6,144 at one block); collision recognition depends on the intersecting walks reaching a DP.

The long intervals matter to short attempts: a collision cannot be recognized until the intersecting paths reach a stored distinguished point. Sparse storage makes a long search manageable but can delay an unusually early success. A zero DP count is not evidence that a high-DP search has stalled. This is a statistical expectation, not a timer or success probability.

The progress display now reports wall-clock Mops/s, including gaps between batches, CPU processing, checkpoint saves and pauses, alongside the observed DP rate and modeled interval to the next DP. It counts curve operations rather than private-key guesses. Run the existing synthetic GPU tests separately if you want to recheck the unchanged low-DP path after rebuilding; they do not validate rare 44-bit DP arrivals.
