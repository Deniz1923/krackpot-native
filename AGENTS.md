# Repository workflow

The user has authorized local Git commits for completed work. Commit coherent
changes after appropriate verification, and report the commit hash. Keep commits
scoped to the requested work. Do not push unless the user requests it.

Keep search checkpoints, solutions/private keys, calibration, run reports, build
output, the local chat transcript, and archived runtime state out of commits.
Required upstream RCKangaroo cubins are intentional source dependencies.

GPU tests require explicit authorization. Use the existing AC and temperature
guards for optimization runs; normal CTest is CPU-only. Never reset the GPU or
change driver, clock, fan, voltage or power settings as part of testing.
