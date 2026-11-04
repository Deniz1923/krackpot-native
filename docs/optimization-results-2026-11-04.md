# AC-powered optimization results, 2026-11-04

Recommended candidate: `build-suite-hash-noinline/krackpot_native`, with
`KRACKPOT_HASH_NOINLINE=ON`, cap96, H128/G4, block64 and generic squaring.
After the measurements and explicit user approval, `build-reg96` was rebuilt
with this configuration. The existing launcher now selects the promoted build
through its usual path; its checkpoint path is unchanged.

## Measurements

| Experiment | Median paired gain | Outcome |
| --- | ---: | --- |
| Fully unrolled rolling SHA | -1.34% screening | Rejected |
| Chunked rolling SHA | -5.49% screening | Rejected |
| Separate hash function | +8.76% confirmation | Won all four confirmation pairs |
| RIPEMD unroll4 | +1.56% screening | Inconsistent; rejected |
| Compact multiplication loops | -62.52% screening | Rejected |
| Block128 | -1.09% screening | Rejected |
| Cap80 | +0.82% confirmation | Inconsistent; rejected |
| Cap112 | -2.59% screening | Rejected |
| Cap128 | +0.62% screening | Inconsistent; rejected |
| Compiler-selected registers | +6.10% confirmation | Won all four confirmation pairs |
| Separate hash + compiler registers | +8.29% vs baseline | Lost direct comparison with separate hash alone |

Screening used ABBA with 64-Mi-key dispatches. Confirmation used ABBAABBA with
256-Mi-key dispatches. Each measurement ran for approximately two seconds.
The separate hash function's four gains over baseline were +12.70%, +9.11%,
+8.41%, and +5.51%. These are paired relative results, not a sustained thermal
throughput guarantee.

The two independent winners were then compared directly in another ABBAABBA
set. Separate-hash rates were 947.41, 935.33, 938.22 and 896.65 Mkeys/s;
compiler-selected rates were 891.65, 882.77, 882.00 and 872.34 Mkeys/s.
The separate hash function won all four pairs, with a median relative gain of
6.10%. The combination lost three of four pairs to separate hash alone, with
a median change of -1.70%, so the simpler cap96/separate-hash candidate is
preferred. The compiler-selected kernel uses 245 registers/thread.

## Correctness, checkpoints and heat

All twelve configurations (baseline, ten independent alternatives and one
combination) passed independent GPU hash/arithmetic vectors and native
known-key/exact-tail tests. Both independent speed winners passed shuffled
baseline → candidate → baseline checkpoint continuation, including saved seed,
position and committed-key-count checks. No real search checkpoint was used
as scratch. Their final modification times predate this run.

The highest recorded core temperature was 79°C, below the device-clamped 85°C
cutoff. Every action required verified AC power, no competing CUDA client,
at least ten seconds idle and a start temperature <=55°C. Clocks and caches
were not forced; clock/environment variation remains a limitation. These are
short-burst comparisons. Memory/hotspot temperatures were not measured.

The suite initially stopped on an erroneous block128 self-test expectation:
67 keys imply stride2 with block64, but stride1 with block128, making the
supposedly excluded key valid. CPU linear-interval emulation reproduced it.
The test now uses `WORKGROUP_SIZE+3` keys, and physical last-thread cases also
follow the block size. Both block sizes passed CPU emulation and the corrected
GPU tests. All sixteen CPU CTest groups passed after the fix. No kernel/search
logic was changed to suppress the failure.

The initial report remains intact. Twenty successful checks were carried into
a new report only after exact executable and vector hashes matched the
refreshed manifest. No speed measurements had occurred before that restart.
There are 130 validated actions including checkpoint and final head-to-head
runs; the failed old test is preserved separately in the original report.

## Artifacts

- Main report:
  `runs/optimization-suite/run-20261104T095229.505907Z/report.json`
- Final direct comparison: `winner-head-to-head.json` beside the main report
- Condensed results: `summary.json` beside the main report
- Original interrupted report:
  `runs/optimization-suite/run-20261104T094332.834958Z/report.json`

Production SHA-256 before promotion was
`6acca2be5da3e5e64bed5096380e8fe7edcffff78dfb12378521486aa03fb708`.
The promotion verification is recorded in `promotion.json` beside the main
report, including production/candidate identities and checkpoint-preservation
checks. The raw benchmark reports retain the production identity at test time.
