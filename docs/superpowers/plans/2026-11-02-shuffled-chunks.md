# Shuffled chunks implementation plan

> **For agentic workers:** Use superpowers:executing-plans for inline execution. Follow the existing user's offline and GPU-permission constraints.

**Goal:** Default the launcher to resumable shuffled chunks without repeating recorded work when changing order.

**Architecture:** A host-only chunk permutation and scheduler reuse the CUDA dispatch path. One V3 checkpoint retains sequential and shuffled progress; policy imports preserve both.

**Tech Stack:** C11, existing SHA-256 implementation, Linux getrandom/flock/fsync, Python launcher/tests, unchanged CUDA kernel.

**Spec:** ../specs/2026-11-02-shuffled-chunks.md

## Global constraints

- Offline runtime; no payout or network code.
- Default chunks contain 2^32 contiguous keys.
- Preserve existing sequential progress and policy-bound exclusions.
- No GPU execution without new explicit permission.
- No commits or destructive state replacement requested.

## Review focus

- Non-power-of-two ranges and partially excluded chunks must never lose tail keys.
- Switching modes during a partially processed chunk must not duplicate completed work.
- Corrupt or geometrically invalid V3 records must fail closed.
- Full-range imports must retain the saved random seed and permutation position.
- Fully excluded ranges must finish without walking a huge permutation domain.

## Tasks

- [x] Write failing CPU properties for chunk geometry, bijection/inverse, scheduling, partial chunks and mixed-order resume. Implement include/chunk_order.h, src/chunk_order.c, include/schedule.h and src/schedule.c.
- [x] Extend include/progress.h and src/progress.c with V3 history, checked entropy, validation and checksum coverage. Add V3/legacy/restart/import tests, preserving atomic save and locking.
- [x] Integrate schedule_next/schedule_advance into src/coordinator.c. Add --shuffle/--sequential to src/main.c and default the launcher to --shuffle with --sequential available. Keep --plan and --dry-run read-only.
- [x] Build both register variants, run all CPU tests and crypto self-tests, request independent code review, and update user docs. Existing real state will migrate on the user's next launch.

Review caught a pathological CPU skip loop for an almost-complete imported prefix. Added inverse lookups for sparse remaining work in both traversal directions and bounded scan yields for stop/save responsiveness, with direct regression tests. Both builds pass all eight CPU test groups. A separate explicit approval permitted four 4-second GPU runs; sequential and shuffled stop/resume both passed, with the shuffled test crossing a chunk boundary. No real checkpoints were changed by these GPU tests.
