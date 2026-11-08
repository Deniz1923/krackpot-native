# Geometry around the fused-reduction winner

This batch compares four single-setting alternatives with the promoted
separate-hash, fused-reduction build. H128, block64, generic squaring and
ordinary multiplication remain fixed. Production and real checkpoints are
preserved during the experiment.

| Configuration | Register cap | Batches per thread |
| --- | ---: | ---: |
| baseline | 96 | 4 |
| reg80 | 80 | 4 |
| reg112 | 112 | 4 |
| batches2 | 96 | 2 |
| batches8 | 96 | 8 |

The adjacent register caps explore the occupancy/spill tradeoff with the new
reduction schedule. Two and eight batches explore work amortization against
four. These are fresh comparisons with the current arithmetic; they do not
assume earlier geometry outcomes transfer to this kernel. No exhaustive grid.

```sh
python3 tools/optimization_suite.py --batch geometry --prepare
python3 tools/optimization_suite.py --batch geometry --run --allow-gpu
```

Preparation compiles five isolated `build-suite-geometry-*` configurations,
checks every solver's CPU self-test and runs the baseline CPU CTest suite.
Frozen identities and independently generated expected vectors are saved
under `runs/geometry-suite/`. The GPU phase requires verified AC, no competing
CUDA work, cooldown <=55°C with at least10 seconds idle, and cutoff <=85°C
clamped to the device limit. All five builds must pass independent GPU hash,
square/inverse, field/curve and pipeline checks before benchmarking.

Screening uses two-second ABBA bursts. Consistent improvements above1% median
advance to ABBAABBA confirmation with larger dispatches. Qualification requires
four positive pairs and >2% median gain. If both a register and batch change
qualify, the best combined configuration must independently pass correctness,
confirmation, and a direct comparison with the best individual. Winners must
also pass baseline/candidate/baseline shuffled checkpoint continuation in
private temporary state. Production promotion remains a separate action.

## Results

Completed report:
`runs/geometry-suite/run-20261108T142817.298674Z/report.json`.
All19 CPU CTest groups passed, including the new geometry-plan regression.
All five configurations passed independent GPU hash, square/inverse,
field/curve and pipeline checks. The guarded run completed36 actions without
errors, with sampled peak75.52°C and verified AC throughout.

| Candidate | First paired gain | Second paired gain | Median paired gain | Outcome |
| --- | ---: | ---: | ---: | --- |
| reg80 | +0.45% | −5.73% | −2.64% | Mixed; no confirmation |
| reg112 | +7.99% | −5.96% | +1.02% | Mixed; no confirmation |
| batches2 | −1.36% | +1.08% | −0.14% | Mixed; no confirmation |
| batches8 | −9.58% | −7.27% | −8.42% | Slower in both pairs |

No candidate met the screening requirement of two positive pairs with median
gain above1%. Consequently no confirmation, combined build or cross-build
checkpoint search was run, and nothing was promoted. The mixed results for
reg80/reg112/batches2 do not establish that those configurations are universally
slower; they provide no consistent gain to justify replacing production.
Eight batches per thread was clearly worse in this screening run.

Keep the existing96-register/H128/four-batch/block64 production configuration
with separate hashing and fused reduction. The production executable, root
calibration and both real search checkpoints retained their SHA256 identities.
No driver, clock, fan, voltage or power settings were changed. Raw reports,
expected vectors and build outputs remain ignored by Git.
