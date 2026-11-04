# RCKangaroo offline checkpoint implementation

Goal: vendor RetiredC/RCKangaroo under rckangaroo/ and add complete session resume on Linux x86-64. Existing CUDA brute-force code is independent.

Approach: retain upstream arithmetic and search. Pause all workers between complete A/B/C batches, drain pending DPs, then save the CPU DP database, target/start/range/DP parameters, deterministic jump-table fingerprint, RNG, exact 128-bit cumulative operations/time, and each GPU's persistent walk/loop buffers. Rebuild scratch buffers and deterministic tables on load. Require identical worker geometry and kernel mode; reject incompatible files. Do not merge unrelated sessions or silently restart on load failure.

Persistence: versioned SHA-256 checked streaming format, bounded reads, private temp files, fsync + atomic rename + directory fsync, exclusive sidecar lock. SIGINT/SIGTERM request stop and final save; SIGKILL/power loss returns to the last completed snapshot. GPU failures retain the previous snapshot.

CLI: explicit -gpu, -checkpoint PATH, -resume PATH, -save-seconds N, -blocks N, -delay-ms N; checkpoint requires an explicit public-key target. Help/validation runs before CUDA. No network code. Default to ordinary source CUDA kernels; turbo must be explicitly requested. No GPU execution in this implementation session without additional authorization.

Tasks:
- [x] Vendor upstream with license/provenance and independent CMake/CPU-only test build.
- [x] Test streaming snapshot round-trip, corruption/truncation, atomic replacement, lock conflicts; implement persistence.
- [x] Test full database record export/import and RNG continuation on CPU.
- [x] Integrate pause barrier, persistent GPU-state capture/restore, CLI, periodic/final snapshots and failure handling.
- [x] Build CUDA without execution; run CPU tests and CLI validation; document opt-in GPU integration validation and remaining limits.

Review focus: no DP lost between worker pause and snapshot; no advancing state on failed GPU batch; config/kernel mismatch rejection before uploads; operation counters beyond 64 bits; no accidental GPU launch on missing CLI args/help. Runtime GPU equivalence remains unverified until opt-in integration tests run.

Verification status: CUDA build and eight CPU/CLI tests pass; seven host tests also build without CUDA. GPU scripts are supplied but intentionally unrun. No claim of verified GPU restart equivalence or sustained stability. Independent static review of persistence/buffer sequencing completed; findings addressed.
