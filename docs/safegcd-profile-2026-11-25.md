# Hardware-counter profile of the promoted `safegcd` kernel (`#1` refresh), 2026-11-25

This profile captures software instruction counters and full Nsight Compute
(`2026.3.1.0`) hardware pipe/stall counters on the promoted `1.46 Gkeys/s`
`safegcd` production kernel (`KRACKPOT_INV_SAFEGCD=ON`, `KRACKPOT_MUL_PTX=3`,
`KRACKPOT_SQUARE_PTX=3`, `KRACKPOT_ADD_PTX=ON`, `KRACKPOT_REDUCE_FUSED=ON`,
`KRACKPOT_REDUCE_COMPACT=ON`, `KRACKPOT_RIPEMD_SCHEDULE=3`,
`KRACKPOT_HASH_NOINLINE=ON`, SM 89, cap96, `H128/G4`, `block64`, commit
`c2e31db`).

## Diagnostic binary verification

Built an isolated `-lineinfo` diagnostic executable in
`build-profile-safegcd/krackpot_native` using the exact promoted flags.
`cuobjdump --dump-sass` and `--dump-resource-usage` matched the installed
`build-reg96/krackpot_native` (`5f3d0e7a0c48...`) identically:
`21,176` static SASS instructions, disassembly SHA-256 `ecbab6ebe9db`,
`96` registers/thread, and `4,416` stack bytes.

## Captured runs

All captures ran on AC power with `<=55°C` cooldowns and `85°C` cutoff:
- Software control (`4,194,304` keys, peak `57°C`): `runs/profiles/20261124T211653.346163Z/`
- Hardware `basic` (`67,108,864` keys, 1,021 blocks, peak `65°C`): `runs/profiles/20261124T211905.437492Z/`
- Hardware `stalls` (`67,108,864` keys, 1,021 blocks, peak `73°C`): `runs/profiles/20261124T211918.113506Z/`
- Hardware `source` (`4,194,304` keys, 64 blocks, peak `59°C`): `runs/profiles/20261124T211932.646122Z/`

## Dynamic instruction reduction (4,194,304-key synthetic dispatch)

| Metric | Nov 4 separate-hash | Nov 21 PTX | **Nov 24 `safegcd`** |
| --- | ---: | ---: | ---: |
| Total dynamic warp instructions | 696,140,255 | 586,310,307 | **422,121,155** (−28.0% vs PTX) |
| Dynamic thread instructions / key | ~5,311 | ~4,473 | **3,182.7** |
| `sha256.h` share | 25.25% | 29.98% | **41.65%** (175.8M) |
| `ripemd160.h` share | 25.27% | 30.01% | **21.98%** (92.8M) |
| Field & curve (`uint256_device.h` + `secp256k1.h` + intrinsics) | 46.78% | 36.90% | **33.44%** (141.1M) |
| `search_kernel.cu` share | — | — | **2.36%** (10.0M) |

### Dynamic SASS opcode mix (422,121,155 verified warp instructions)

| Pipe | Top opcodes | Dynamic share |
| --- | --- | ---: |
| **ALU** | `SHF` 25.8%, `IADD3` 17.9%, `LOP3.LUT` 16.5%, `IADD3.X` 7.2%, `LEA.HI` 5.1%, `SEL` 3.5% | **~76.0%** |
| **FMA / IMAD** | `IMAD.WIDE` 10.0%, `IMAD.IADD` 3.8%, `IMAD.X` 3.3%, `IMAD.MOV` 3.0%, `IMAD` 0.4% | **~20.4%** |
| **FP32-only** | `FFMA` / `FMUL` / `FADD` | **0.00%** |
| **LSU / Control** | `LDG.E` 0.91%, `LDL` 0.28%, `PRMT` 0.25%, `BRA` 0.21% | **< 2.0%** |

## Hardware pipe utilization and warp stalls (67,108,864-key captures)

| Metric | Nov 4 separate-hash | Nov 21 PTX | **Nov 24 `safegcd`** |
| --- | ---: | ---: | ---: |
| Compute (SM) Throughput / SM Busy | 70.12% | 67.76% | **74.73% / 75.09%** |
| **ALU pipe active / elapsed** | — | — | **78.51% / 75.09%** |
| **FMA pipe active / elapsed** | — | — | **15.60% / 14.92%** |
| **FMAheavy pipe active / elapsed** | — | — | **31.20% / 29.85%** |
| LSU / Memory pipes busy | — | — | **6.25%** (DRAM 27.94%, L2 13.66%) |
| Executed IPC active (of 4.00 max/SM) | — | — | **2.04 inst/cycle** (`Issue Slots Busy` 48.76%) |
| Active / eligible warps per scheduler | — / 1.60 | — / 1.62 | **4.39 / 1.71** (`One or More Eligible` 51.45%) |
| Local / shared spilling requests | 0 / 0 | 0 / 0 | **0 / 0** |
| **Stall: Math-pipe throttle** | 1.717 cyc/issue | 1.806 cyc/issue | **2.531 cyc/issue** (#1 bottleneck) |
| Stall: Not selected | — | — | 2.331 cyc/issue |
| **Stall: Fixed-latency wait** | 1.182 cyc/issue | 1.796 cyc/issue | **1.521 cyc/issue** (#2 bottleneck) |
| Stall: Dispatch stall | 0.647 cyc/issue | 0.565 cyc/issue | 0.721 cyc/issue |
| Stall: Long scoreboard | 0.160 cyc/issue | 0.218 cyc/issue | 0.249 cyc/issue |
| Stall: No instruction available | 1.163 cyc/issue | 0.418 cyc/issue | **0.080 cyc/issue** (−81%) |

### Top PC-sampled stall locations (315,675 samples, 181,595 not-issued)

1. `uint256_device.h:383` (`u256_mul` column-carry): **71,154 samples (22.5%)**
2. `sha256.h:41` (`rotr32`): **39,373 samples (12.5%)**
3. `sha256.h:57` (`sha256_sigma1`): **19,005 samples (6.0%)**
4. `uint256_device.h:175` (`fp_sub`): **16,091 samples (5.1%)**
5. `sha256.h:53` (`sha256_sigma0`): **15,305 samples (4.8%)**
6. `uint256_device.h:679/680/702` (`mod_p` folds): **33,655 combined samples (10.7%)**
7. `ripemd160.h:56` (`rotl32`): **12,717 samples (4.0%)**

## Actionable conclusion for `#31`

The Ada SM 8.9 kernel is **heavily imbalanced across its two math pipelines**:
- The **ALU pipe** (`IADD3`/`SHF`/`LOP3`/`LEA`/`SEL`) is **78.51% saturated**,
  generating **2.531 cycles/issue of `math_pipe_throttle`** and capping
  scheduler issue rate at **2.04 IPC** (0.51 warp/scheduler/cycle — the exact
  half-rate ceiling of issuing predominantly to one 0.5-warp/cycle pipe).
- Meanwhile, the **FMA / FMAheavy pipe** (`IMAD`, `IMAD.WIDE`, `FFMA`) sits
  **68.8%–84.4% idle** (`15.60%` FMA / `31.20%` FMAheavy active).
- Moving ALU-bound operations in SHA-256 (`41.65%`), RIPEMD-160 (`21.98%`), and
  field arithmetic (`33.44%`) onto the idle FMA pipe — specifically:
  - Right shifts (`x >> n` → `mul.hi.u32(x, 1u << (32 - n))` = 1 `IMAD.HI`, 0 ALU),
  - 32-bit additions (`a + b` → `mad.lo.u32(a, r_one, b)` = 1 `IMAD`, 0 ALU),
  - 32-bit rotates (`rotr32(x, n)` → `mul.wide.u32` + `mad.lo.u32` on FMA pipe, 0 ALU),
  can raise scheduler issue rate above 2.04 IPC toward balanced dual-pipe
  execution (`ALU` + `FMA` issuing on alternating cycles).
