# Shuffled Puzzle #71 chunks

The user chose shuffled chunks as the launcher default, with sequential mode available. Keep offline operation, exact dispatch bounds, current exclusions, full-range progress imports and the faster register build preference.

Use contiguous 2^32-key chunks and a seeded bijection of chunk IDs, rather than independent sampling with replacement. An eight-round balanced Feistel permutation uses SHA-256 round functions. Round the domain width up to an even number of bits; discard permuted IDs outside a partial final domain. At Puzzle #71's default geometry the domain is exactly 2^38 chunks. This is a reproducible pseudorandom traversal, not a promise of better odds or a uniformly chosen permutation among all permutations.

Extend the same checkpoint to V3: retain the sequential processed prefix and add the 256-bit OS-generated seed, chunk size, permutation position and partial-chunk offset. Bind all fields to the checksum and exclusion policy. Continue accepting V1/V2 files; initialize shuffled history without discarding their prefix. Preserve atomic save, fsync and locks. Persist the seed before any GPU dispatch.

Keep both modes' progress in one state. Shuffled mode skips the saved sequential prefix. Sequential mode uses the inverse permutation to skip shuffled chunks already completed, including the prefix of a partial chunk. Both apply the existing exclusions. New imports of genuine full-range sequential work advance the sequential prefix without clearing shuffled history. Reject attempts to import a shuffled source as though its work were a contiguous full-range prefix.

Avoid a huge bitmap, independent new seeds on restart, and rerandomizing visited chunks. Do not change the GPU kernel. Ctrl+C saves; a crash can repeat work since the last checkpoint. Saved completed work must not repeat in either mode. Existing original progress files stay recoverable through backwards-compatible reading; older binaries will reject V3 rather than silently reset it.

Verification: exhaustive small-domain permutation/inverse checks; exhaustive toy searches with exclusions, partial chunks, restarts and mode changes; V3 integrity and old-format compatibility; CLI read-only planning; both builds compile and all CPU tests pass. GPU execution needs separate explicit permission. A subsequently approved check ran four sequential 4-second searches in temporary directories and verified both traversal modes' stop/resume behavior, including a shuffled chunk boundary.
