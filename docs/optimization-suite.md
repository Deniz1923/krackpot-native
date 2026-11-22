# Prepared optimization suite

This suite prepares experiments without GPU work, then runs them explicitly on
AC power. It does not replace the working solver, alter search progress, change
GPU settings, or automatically promote a candidate. No speedup is assumed.

The [2026-11-04 results](optimization-results-2026-11-04.md) record the completed
GPU suite, confirmed winners, direct comparison and checkpoint checks.

Later batches have their own baselines and manifests: the
[arithmetic experiments](arithmetic-experiments.md) and
[geometry around fused reduction](geometry-experiments-2026-11-08.md), and
[function boundaries](function-boundary-experiments-2026-11-08.md).
The [multiplication PTX batch](multiplication-ptx-experiments-2026-11-15.md) uses
`--batch mul-ptx` and a larger independent multiplication vector set.
The [hash-scheduling batch](hash-scheduling-experiments-2026-11-15.md) uses
`--batch hash-scheduling`, the promoted PTX baseline, and expanded hash vectors.
The [paired-point batch](paired-point-experiment-2026-11-15.md) uses
`--batch point-pairs` and independent positive/negative pair vectors.
Select them using `--batch arithmetic`, `--batch geometry` or `--batch boundaries` with the Python
suite's `--plan`, `--prepare` and explicitly authorized `--run --allow-gpu` modes.

## Commands

From the project directory:

```bash
# CPU compilation and CPU tests only; safe to prepare while unplugged.
./run-optimization-tests.sh --prepare

# Print the candidate list; no external commands, builds, or GPU queries.
./run-optimization-tests.sh --plan

# When plugged in, stop the solver and start the entire GPU experiment suite.
./run-optimization-tests.sh
```

No sudo or Nsight installation is needed for this benchmark suite. The no-argument
launcher explicitly selects the GPU run mode, which refuses to start without a
positive external-power reading. It does not wait in the background for AC power
or automatically start when power is connected.

Preparation writes `runs/optimization-suite/prepared.json`, independent expected
vector files, and isolated `build-suite-*` directories. It compiles with two CPU
jobs, runs native CPU self-tests for every configuration, runs the full CPU CTest
suite on the baseline, and records executable hashes, source hash, disassembly
instruction counts, and resource usage. GPU vector tests are compiled but are
never registered with CTest. A successful preparation is not GPU validation.

## Experiments

All use SM89, H128/G4, and generic squaring. The experimental baseline retains
the previous production settings: 96 registers, 64 threads per block, and an
inlined hash function. The current production build uses the measured winning
separate hash function; keeping the experimental baseline fixed makes the
reported comparisons reproducible.

| Candidate | Single change from baseline |
| --- | --- |
| sha-rolling | Fused expansion/compression with a 16-word SHA schedule, fully unrolled |
| sha-chunks | Rolling SHA schedule with a loop over four unrolled 16-round chunks |
| hash-noinline | Separate device hash function to reduce duplicated inlined code |
| ripemd-unroll4 | Unroll RIPEMD rounds by four instead of sixteen |
| mul-compact | Disable unrolling of the two schoolbook multiplication loops |
| block128 | 128 threads per block |
| reg80 / reg112 / reg128 / reg0 | Different register cap; zero lets the compiler choose |

These names describe source changes, not guaranteed improvements in generated
code. A compiler can produce larger code from a smaller loop. The prior losing
specialized-square and H64 variants are not repeated. All defaults remain the
existing algorithms and launch geometry; new options affect isolated builds.

The actual hash headers are compiled for CPU in all six SHA/RIPEMD combinations
and checked against independent hashlib SHA-256 and RIPEMD-160 results: 7,704
message checks, including bit patterns, both compressed public-key prefixes,
and deterministic random inputs. GPU stages later check the same independent
1,284 messages per candidate, 20,808 integer-derived arithmetic vectors, and
the solver's known-key/exact-tail self-tests. Both GPU vector targets use the
candidate's register cap. The native pipeline checks the candidate's actual
block geometry and inlining choice.

## GPU run order and decision rules

1. Verify frozen sources, executable/vector identities, AC power and absence of
   other CUDA work. Run all three correctness checks for every configuration.
2. Screen each candidate with two balanced pairs in ABBA order against baseline.
   Each speed run lasts two seconds with 64-million-key dispatches.
3. Confirm candidates that win both screening pairs with median gain above 1%.
   Confirmation uses ABBAABBA, two-second runs, and 256-million-key dispatches
   (268,435,456 keys, close to normal full-speed search dispatch sizes).
   Qualification requires all four pairs positive and median gain above 2%.
4. If at least two independent knobs qualify, build one combined candidate on
   CPU using the best measured alternative for each knob. It must pass the same
   correctness checks and confirmation against baseline, then beat the best
   individual candidate in a direct ABBAABBA confirmation to join the winners.
   SHA variants, register caps, and block choices are alternatives within their
   own knobs, not an exhaustive Cartesian-product search.
5. For each measured winner, verify baseline → candidate → baseline shuffled
   checkpoint continuation, including seed, saved position and committed work.
   This uses private temporary state. A real solution is preserved if one is
   encountered; user checkpoints and solution files are never used as scratch.

Each comparison records the minimum, median, and maximum paired gain. The
report also records each run's peak sampled temperature and median SM clock
and power sampled while the child process was active. Clock and power can
include process setup and are unavailable when there are no in-process samples.
The gain range is the observed spread across a small number of pairs. Use the
existing confirmation and checkpoint gates before promoting a candidate.

The full run can take tens of minutes because every GPU action has a deliberate
cooldown. GPU bursts are short, rather than one continuous long benchmark.

## Guards and interrupted runs

Every action waits at least ten seconds and for core temperature <=55°C.
The cutoff is min(85°C, reported device limit minus 2°C). Core telemetry and
external power are sampled throughout each child process; the process list is
also sampled, allowing only the owned CUDA child and the known desktop
compositor. Missing telemetry, lost/unknown AC, a competing CUDA client, or the
temperature cutoff aborts the action and terminates its dedicated process group.
Process-list checks use a one-second command timeout. Every action also has a
20-second subprocess runtime limit.

Monitoring is sampled, not a hard guarantee against a transient between samples;
memory/hotspot temperatures are not measured. No clocks, fans, power limits,
GPU reset, or driver permissions are changed. The normal search launcher does
not gain these experiment-only guards.

The report path is printed at startup. Each completed correctness/benchmark
action is persisted only after its final environment checks pass. To resume
after reconnecting power or cooling down:

```bash
./run-optimization-tests.sh --resume /absolute/path/to/report.json --allow-gpu
```

Completed validated actions are reused. Rejected actions run again. Checkpoint
continuation is rerun as a whole if interrupted, because its temporary state is
not retained. If sources, vectors or executables changed, the old run is rejected:
prepare again and start a new run. Do not combine measurements from changed
builds. Reports contain the configuration snapshot needed for review.
