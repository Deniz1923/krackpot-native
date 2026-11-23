# Native checkpoint audit

Scope: Krackpot Native's sequential/shuffled progress, exclusion policy,
one-way launcher import, atomic saves, and the optimization suite's checkpoint
continuation checks. This is not an audit of the separate RCKangaroo format.
All audit execution was CPU-only; no GPU workloads or NVIDIA queries ran.

## Findings and fixes

1. A graceful stop during a successful dispatch set `running=false` before the
   coordinator could advance its checkpoint. That completed batch repeated on
   restart. `coordinator_stop` now requests a stop while allowing the in-flight
   dispatch to finish validation and commit. A failed dispatch, rejected hit,
   or verified solution still does not advance the batch. A stop before launch
   now avoids launching another dispatch. Both normal binaries were rebuilt.
2. The reader followed final-component checkpoint symlinks while deriving the
   lock from the alias pathname. Saving replaced the alias and forked history.
   Checkpoint readers now reject those symlinks and require regular files;
   nonblocking open also prevents hanging on a FIFO. Existing regular-file
   checkpoints need no migration.

Both regressions were reproduced before fixing them. An independent reviewer
compiled and ran the current coordinator, progress and fault tests and found
no remaining blocking issue in the reviewed paths.

## Evidence

- The actual coordinator is compiled against CPU-memory CUDA stubs, with no
  CUDA library linked. In sequential and shuffled modes, it commits a
  successfully completed dispatch interrupted by a stop, while failed dispatches
  and CPU-rejected hits leave the cursor unchanged.
- Writer fault injection covers full-disk-style flush failure, file fsync
  failure, rename failure, directory fsync failure, and SIGKILL immediately
  before/after rename. V1 and V3 tests retain a readable old or new state.
  Directory fsync failure can report an error after the valid new file has
  already replaced the old one; it never creates a partial main checkpoint.
- A 600-case independent bitmap model checked 266,799 simulated batches and
  26,230 save/crash restarts. It used multiple exclusion runs, varied chunk and
  dispatch sizes, unaligned starts near 2^70, mixed search orders, failed
  dispatch retries, and cumulative-count assertions. No eligible key was
  missed or already committed key repeated. Unsaved work was allowed to repeat
  after a simulated crash. Normal CTest runs 60 cases; `test_checkpoint_model
  --full` runs the longer audit.
- Existing tests cover V1/V2/V3 reads, range/policy/checksum mismatch rejection,
  duplicate locks, every V3 field's corruption, permutation inversion, sparse
  tails, mode switching, imports, and exact integer counting.
- Copies of both current user checkpoints passed the actual native reader and
  policy-bound import validation. Source copies remained unchanged and the
  shuffled destination retained its seed, index and offset. Original files
  were checked byte-for-byte after validation and were not modified:
  - `search-progress.dat`: SHA-256
    `157eb5729acd5e49e1d2135f9ca9948bd406380b44b29b5a5e0285e6e24fc867`
  - launcher checkpoint under
    `runs/puzzle71-p71site-2026-11-02-8ebccd1d38e1/`: SHA-256
    `c495277f260cec5d9190d0bab8431e02b1a23582de4d1a6d6ecfdc28101e6850`

The rebuilt cap96 binary SHA-256 is
`6acca2be5da3e5e64bed5096380e8fe7edcffff78dfb12378521486aa03fb708`.
Disassembly verified that its GPU instruction stream is identical to the
previous production binary; the fixes affect host control and file I/O.
The isolated optimization builds and their source/artifact manifest are
refreshed to include these changes.

## What the checkpoint guarantees, and its limits

A saved sequential prefix and saved shuffled prefix represent a union of work
already completed or explicitly excluded by the bound policy. Both modes use
that same union, so switching order or kernel geometry does not restart work.
The launcher import advances only the sequential prefix, preserving shuffled
history. A failed/incomplete dispatch is retried rather than skipped.

The writer creates its temporary file beside the checkpoint, flushes and
fsyncs it, atomically renames it, then fsyncs the directory. The seed is persisted
before the first shuffled dispatch. Corrupt or mismatched files fail closed;
they do not silently start a new search. Keep one stable checkpoint pathname
and retain its lock file while it is in use.

A hard crash, SIGKILL or forced reboot can replay work since the last periodic
save, normally about ten seconds plus an in-flight dispatch. A graceful Ctrl+C
now saves the completed last dispatch. The fault tests simulate process death
and I/O errors, not an actual machine power loss or faulty storage firmware.
Checksums detect accidental corruption, not whether third-party exclusion
claims or GPU arithmetic were correct.

Different checkpoint paths are independent histories. The direct full-range
solver's sequential cursor is imported into the launcher at startup, one way;
running those two histories concurrently can overlap. The optimization suite
uses private temporary checkpoints and does not modify the user's real search
history. Later guarded GPU tests passed baseline → PTX candidate → baseline
shuffled checkpoint continuation in private state. See the
[PTX multiplication results](multiplication-ptx-experiments-2026-11-15.md).
