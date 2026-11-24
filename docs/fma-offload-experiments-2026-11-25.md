# FMA-pipe offload experiments (`fma-offload`, 2026-11-25)

Directly motivated by the [Nov 25 Nsight Compute hardware profile](safegcd-profile-2026-11-25.md)
of the promoted `safegcd` build — which measured the Ada (SM 8.9) **ALU pipe at
78.51% active** (`2.531` cyc/issue `math_pipe_throttle`, capping scheduler IPC at
`2.04/4.00`) while **FMA / FMAheavy sat 68.8%–84.4% idle** (`15.60%` / `31.20%`,
and `16.97:1` ALU:IMAD inside `hash_affine`) — this batch tested four progressive
levels of explicit FMA-pipe (`IMAD` / `IMAD.HI.U32` / `IMAD.WIDE.U32`) offload in
SHA-256 and RIPEMD-160 (`KRACKPOT_HASH_FMA=1..4`, default `0`).

**Result:** All 5 builds passed **20/20 GPU correctness checks** (`16,644` hash +
`20,808` square/inverse + `18,138` field/curve + pipeline, peak `75.81°C`
correctness / `78.46°C` overall, well under the `85°C` cutoff) with
**`measured_winners: []`**. The architectural dual-issue hypothesis was **confirmed
in silicon** (`fma-all-add` achieved **+5.54% clock-normalized IPC**, `+5.29%` to
`+5.79%`, and `fma-shr-add` achieved **+2.15%** confirmation median), **but the
RTX 4070 Laptop GPU's ~90 W TDP cap clawed back −135 to −172 MHz (−7.5%) of SM
boost clock** under the higher switching energy of simultaneous `IMAD` + `ALU`
execution, turning `+5.54%` keys/MHz into **−2.43% raw throughput**. Promoted
`safegcd` (`build-reg96/krackpot_native`, SHA-256
`5f3d0e7a0c488201dc5574856960455b77a6f6104d0548511efb9b16358d568f`) is retained
unchanged, and `KRACKPOT_HASH_FMA` defaults to `0`.

## Technique and SASS pipe balance

To prevent `ptxas` from folding `mad.lo.u32 d, a, 1, b` back into ALU `IADD3`,
`kp_fma_one()` loads `(blockDim.x != 0u) ? 1u : 0u` into a uniform register
(`UR`, zero vector-register cost), forcing true FMA-pipe `IMAD` emission:

- `kp_fma_shr(x, n)` → `mul.hi.u32` → `IMAD.HI.U32` (1-for-1 ALU `SHF` → FMA swap)
- `kp_fma_add(a, b, one)` → `mad.lo.u32` → `IMAD`
- `kp_fma_rotr/rotl(x, n, one)` → `mul.wide.u32` + `mad.lo.u32` → `IMAD.WIDE.U32` + `IMAD`

All 5 SM 8.9 builds held identical register/stack footprints (`96` regs, `4,416 B`
stack, `LDL=8 / STL=5` in `hash_affine`, zero extra spills), with `baseline`
reproducing the promoted binary bit-for-bit in SASS (`21,176` insns,
`ecbab6ebe9db`):

| Candidate | `KRACKPOT_HASH_FMA` | Total SASS | `hash_affine` insns | `hash_affine` ALU | `hash_affine` IMAD | ALU : FMA | `max(ALU, FMA)` vs baseline |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `baseline` | `0` | 21,176 | 2,080 | 1,951 | 115 | 16.97 : 1 | 1,951 (ref) |
| `fma-shr-add` | `1` | 21,336 | 2,243 | 1,779 | 450 | 3.95 : 1 | 1,779 (−8.8%) |
| `fma-all-add` | `2` | 21,704 | 2,611 | 1,409 | 1,186 | **1.19 : 1** | **1,409 (−27.8%)** |
| `fma-rot-light` | `3` | 21,640 | 2,542 | 1,489 | 1,039 | 1.43 : 1 | 1,489 (−23.7%) |
| `fma-rot-heavy` | `4` | 21,912 | 2,819 | 1,206 | 1,596 | 0.76 : 1 | 1,596 (−18.2%) |

## Guarded GPU measurements

Run report: `runs/fma-offload-suite/run-20261124T213724.212256Z/report.json`
(AC power verified, cooldown `<= 55°C`, cutoff `85°C`, max sampled temp `78.46°C`).

### Screening (ABBA, 67,108,864 keys/dispatch, 2 s bursts)

| Candidate | Pair 0 raw / clk-norm | Pair 1 raw / clk-norm | Median raw | Median clk-norm | Median ΔSM clock | Advanced? |
| --- | --- | --- | ---: | ---: | ---: | --- |
| `fma-shr-add` | +0.66% / +1.43% | +9.73% / +8.52% | +5.19% | +4.97% | −15 / +22 MHz | Yes (`confirm`) |
| `fma-all-add` | −3.61% / **+5.29%** | −1.26% / **+5.79%** | −2.43% | **+5.54%** | **−172 / −135 MHz** | No |
| `fma-rot-light` | −3.04% / +0.66% | +1.26% / +4.32% | −0.89% | +2.49% | −75 / −60 MHz | No |
| `fma-rot-heavy` | −10.28% / −5.83% | −10.75% / −9.41% | −10.52% | −7.62% | −98 / −30 MHz | No |

### Confirmation for `fma-shr-add` (ABBAABBA, 268,435,456 keys/dispatch, 2 s bursts)

| Pair | `baseline` (Mkeys/s @ MHz, W) | `fma-shr-add` (Mkeys/s @ MHz, W) | Raw gain | Clock-norm gain | ΔSM clock |
| ---: | --- | --- | ---: | ---: | ---: |
| 0 | 1,394.60 @ 1,965 MHz (83.6 W) | 1,385.67 @ 1,875 MHz (80.6 W) | −0.64% | +4.13% | −90 MHz |
| 1 | 1,364.95 @ 1,890 MHz (81.4 W) | 1,400.68 @ 1,905 MHz (86.1 W) | +2.62% | +1.81% | +15 MHz |
| 2 | 1,380.38 @ 1,950 MHz (82.5 W) | 1,392.89 @ 1,920 MHz (88.1 W) | +0.91% | +2.48% | −30 MHz |
| 3 | 1,422.76 @ 1,995 MHz (71.2 W) | 1,315.97 @ 1,950 MHz (61.6 W) | −7.51% | −5.37% | −45 MHz |
| **Median** | — | — | **+0.13%** | **+2.15%** | — |

## Key hardware takeaway: the 90 W laptop TDP power wall

Inspecting steady-state power and SM clock samples explains the entire curve:

- **Dual-pipe issue works exactly as modeled:** Moving `hash_affine` from
  `16.97:1` (`baseline`) to `1.19:1` (`fma-all-add`) raised keys/MHz by
  **+5.54%** (`0.715–0.716` vs `0.676–0.680 Mkeys/s per MHz`), while overshooting
  to `0.76:1` (`fma-rot-heavy`) flipped the bottleneck to `FMAheavy` (`−7.62%`
  keys/MHz).
- **The 90 W laptop power limit cancels the IPC gain:** Both `baseline` and
  `fma-all-add` pin at **`89.5–90.0 W`** steady state, but `fma-all-add` hits
  that ceiling at **`1,860–1,890 MHz`** versus `baseline`'s **`2,025–2,070 MHz`**
  (`−135` to `−172 MHz`). Replacing 3-input ALU `IADD3`s with 2-input `IMAD`s
  increases both instruction count (`2,080 → 2,611`) and per-instruction
  switching energy (32×32 integer multiplier datapath + concurrent ALU/FMAheavy
  issue), so the power cap takes away ~7.5% clock to pay for +5.5% IPC.
- **Architectural conclusion for this GPU:** On a power-capped 90 W laptop GPU,
  only optimizations that **reduce total executed instructions or energy per key**
  (as `safegcd` did, cutting dynamic warp instructions by 28.0%) can push raw
  wall-clock throughput past `~1.40–1.46 Gkeys/s`. `KRACKPOT_HASH_FMA=2` remains
  available as an opt-in build flag for desktop GPUs with higher TDP headroom or
  clock-locked operation, where its `+5.54%` keys/MHz gain is not power-clipped.
