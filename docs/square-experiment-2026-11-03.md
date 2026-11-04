# Specialized squaring experiment

Status: mathematically correct, but slower on this RTX4070 Laptop GPU. Keep `KRACKPOT_SPECIALIZED_SQUARE=OFF` (default). The working build-reg96 executable remains byte-for-byte identical to the previously selected four-batch build.

## Implementation and validation

`u256_square` in include/uint256_device.h computes eight diagonal and28 distinct cross-products with a96-bit column accumulator. It retains both the65th bit of a doubled cross-product and any overflow from adding the low64bits. Columns contribute at most eight full64-bit products plus the prior carry, so the accumulator cannot overflow. The512-bit product is reduced using the existing modular reduction. A local product buffer keeps field squaring safe when input and output alias.

The build option affects field squaring only; generic multiplication remains unchanged. Both experiment builds use SM89, cap96, batch half-size128 and four batches per thread. They differ only in the squaring flag.

Independent Python integer arithmetic checked20,808 inputs: raw512-bit squares, modular squares and in-place modular squares, plus almost1,000 inverse checks using the specialized path. Cases include zero, powers of two, carry boundaries, values around the field prime, all-one limbs and20,000 deterministic random256-bit inputs. The GPU additionally matched all20,808 independent vectors for raw/field/in-place squares and inverses. Both solver builds passed GPU known-key/exact-tail self-tests and all ten CPU test groups.

## Temperature-controlled comparison

The report is `runs/benchmarks/square-tuning-20261103T205353Z/report.json`. Measurements alternated baseline/candidate in ABBAABBA order, using64-million-key synthetic dispatches for2seconds per run. Each started after at least10seconds idle and cooling to at most55C. The sampled cutoff was85C, clamped below the device's reported target. No power/clock/fan settings were changed. The maximum sampled core temperature was75C; memory/hotspot temperatures were not measured.

| Routine | Four measured rates, Mkeys/s | Median |
| --- | --- | --- |
| Generic multiplication for squares |884.61,853.43,848.16,870.77|862.10|
| Symmetric Comba square |806.85,809.71,835.38,831.19|820.45|

Paired changes were−8.79%,−5.12%,−1.51%,−4.55%; median−4.83%. The specialized routine lost every pair, so it was not promoted. Fewer distinct source-level multiplication products did not translate into faster whole-kernel execution. Both kernels still use96registers and4,528-byte stack frames; determining the precise instruction/latency bottleneck would require profiling. No unsupported claim about the cause or a speedup is made.

Static disassembly contains52,032 instruction lines for the baseline and54,920 for the candidate. This is emitted code size, not a dynamic instruction count or proof of the cause of the slowdown. The GPU vector test defines the existing inversion-output behavior for zero as zero; zero does not have a mathematical multiplicative inverse.

The conditional cross-build resume test was skipped because the candidate failed the performance gate. Existing search checkpoints were not used or modified. The previously selected generic-square, four-batch configuration stays in use through the normal launcher.

To reproduce, configure isolated build-square-baseline/build-square-specialized directories with `KRACKPOT_SPECIALIZED_SQUARE=OFF`/`ON`, matching other options, then explicitly run `python3 tools/tune_square.py --allow-gpu`. The arithmetic test executable is opt-in and is never run by CTest. The normal solver still has no automatic temperature control; the temperature guard here applies to the experiment harness.
