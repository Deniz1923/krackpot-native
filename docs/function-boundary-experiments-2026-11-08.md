# Function boundaries around the fused-reduction winner

This batch tests whether a further device function boundary improves the
promoted separate-hash/fused-reduction kernel. All builds retain cap96,
H128/four batches/block64, generic squaring and ordinary multiplication.
Each candidate forces exactly one additional CUDA function to remain separate:

| Candidate | Compile option | Function |
| --- | --- | --- |
| sha-noinline | `KRACKPOT_SHA_NOINLINE=ON` | `sha256_pubkey33` |
| ripemd-noinline | `KRACKPOT_RIPEMD_NOINLINE=ON` | `ripemd160_sha32` |
| inverse-noinline | `KRACKPOT_INVERSE_NOINLINE=ON` | `fp_inv` |

The original separate `hash_affine` wrapper remains enabled in every build.
All three new options default off. They change CUDA inlining attributes only;
the mathematical algorithms are unchanged. Host oracle builds retain their
ordinary declarations. CUDA test targets receive the same options as the
solver, so actual device call paths are checked independently.

```sh
python3 tools/optimization_suite.py --batch boundaries --prepare
python3 tools/optimization_suite.py --batch boundaries --run --allow-gpu
```

Preparation uses four isolated `build-suite-boundaries-*` directories, CPU
crypto self-tests, the CPU CTest suite, and frozen binary/source/vector hashes
in `runs/boundaries-suite/prepared.json`. SASS/resource inspection reads the
executables without running GPU work. GPU validation checks independent hashes,
square/inverse, field/curve operations and the native search pipeline for every
build before speed comparisons.

The experiment retains the established AC and process-ownership checks,
<=55°C cooldown with at least10 seconds idle, <=85°C device-clamped cutoff,
two-second balanced ABBA screening and ABBAABBA confirmation. Winners require
four positive confirmation pairs and median gain >2%. Independently qualifying
changes may be combined, but that combination must pass correctness and beat
both baseline and the best individual. Winners also require baseline/candidate/
baseline checkpoint continuation in private state. Production and real search
checkpoints remain unchanged during the experiment.

## Generated code and CPU preparation

All19 CPU CTest groups and every solver's CPU crypto self-test passed. ELF
symbol inspection confirms that baseline retains the separate hash wrapper,
and each candidate additionally retains its requested SHA, RIPEMD or inversion
function. Local `symbols.txt`, `kernel.sass` and `resources.txt` files under each
isolated build directory preserve that inspection without entering Git.

| Build | Registers | Stack bytes |
| --- | ---: | ---: |
| baseline | 96 | 4480 |
| sha-noinline | 96 | 4576 |
| ripemd-noinline | 96 | 4512 |
| inverse-noinline | 96 | 4688 |

These resource changes confirm different generated code, not faster execution.

## GPU results

Completed report:
`runs/boundaries-suite/run-20261108T204112.707793Z/report.json`.
All four configurations passed independent GPU hash, square/inverse,
field/curve and pipeline checks. The controller completed36 validated actions
without errors, with verified AC throughout and sampled peak74.38°C.

| Candidate | Screening paired gains | Screening median | Outcome |
| --- | --- | ---: | --- |
| sha-noinline | −7.86%, −3.76% | −5.81% | Slower in both pairs |
| ripemd-noinline | −6.19%, −2.83% | −4.51% | Slower in both pairs |
| inverse-noinline | +1.20%, +3.64% | +2.42% | Advanced to confirmation |

Inversion's four confirmation gains were−0.94%, +4.76%, −1.84% and−4.75%,
with median−1.39%. Only one pair favored the candidate. Its initial screening
gain did not reproduce under confirmation, so it failed the existing promotion
gate. This is why screening alone does not justify a production change.

No candidate qualified, no combination was built, and no checkpoint search was
needed. All three experimental options remain off in production. Keep the
existing separate hash wrapper, fused reduction and cap96/H128/four-batch/
block64 configuration. Production executable, calibration and both real search
checkpoints retained their SHA256 identities. No hardware settings were changed.
The raw run reports, vector files, disassembly and binaries remain outside Git.
