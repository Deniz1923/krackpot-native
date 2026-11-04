> **Historical and inaccurate:** This is an unimplemented plan, not a working solver. Puzzle 71’s address alone does not provide the public key required for Kangaroo. See [archive README](../README.md).

# Design: Kangaroo Fork for Puzzle 71

**Date:** 2026-11-01  
**Status:** Approved — proceed to implementation plan  
**Target:** Bitcoin Puzzle 71 (range 2^70..2^71-1, address `1PWo3JeB9jrGwfHDNpdGK54CRas7fsVzXU`)

---

## 1. Intent & Why

**Goal:** Solve Puzzle 71 using Pollard's Kangaroo algorithm on a single RTX 4070 laptop GPU (with future multi-GPU support).

**Why not brute force?** Brute force over 2^70 keys takes ~47,000 years at 794 Mkey/s. Kangaroo solves it in ~√N ≈ 2^35 group operations → **hours to days**.

**Why fork Pons' Kangaroo?** The algorithmic complexity (DP walks, herd management, collision algebra, crash-safe checkpoints, multi-thread coordination) is large and subtle. Pons' code has years of fixes and has solved Puzzles 66, 67, etc. Our kernels are faster — we swap them in.

---

## 2. Goals, Non-Goals, Anti-Goals

| Category | Details |
|----------|---------|
| **Goals** | - Fork Pons' Kangaroo (GPL v3) → strip network/telemetry/fees<br>- Replace `GPUMath.h`/`GPUCompute.h` with our affine-batch field/EC/hash kernels (2× speedup)<br>- Keep DP/checkpoint format **exactly** for future herd compatibility<br>- Triple-verify hits: GPU → CPU re-derive → address match → output WIF + `solution.txt`<br>- Zero network code; air-gapped signing ready<br>- Local file checkpointing (crash-safe, resume) |
| **Non-Goals** | - Multi-machine herd networking (interfaces only, no implementation)<br>- Auto-sweep / transaction broadcasting<br>- Windows support (Linux bare metal only) |
| **Anti-Goals** | - Any code that transmits private keys or DPs off-machine<br>- Any deviation from Pons' DP/checkpoint binary format<br>- Re-implementing Kangaroo algorithm from scratch |

---

## 3. Constraints

- **Hardware:** RTX 4070 laptop (CC 8.9), 8 GB VRAM, Linux bare metal
- **Upstream compatibility:** DP format, work file headers (`HEADW`, `HEADK`, `HEADKS`), `DP` struct, `DPHEADER`, `DP_CACHE` must remain bit-for-bit identical
- **License:** GPL v3 (upstream) — fork inherits this
- **Checkpointing:** Save period configurable; must survive power loss
- **Verification:** Triple-check before declaring hit (GPU candidate → CPU scalar_mul → hash160 → address match)

---

## 4. Approaches Considered

| Approach | Description | Verdict |
|----------|-------------|---------|
| **A. Fork Pons + inject our kernels** (chosen) | Keep algorithm, checkpointing, CPU/GPU coordination; replace only `GPUMath.h`/`GPUCompute.h`/SECPK1 math with our verified affine-batch kernels | ✅ Fastest to working solver; proven algorithm; maximal compatibility |
| B. Build Kangaroo into our native codebase | Reuse our C/CUDA project structure; implement algorithm from scratch | ❌ Weeks of algorithmic debugging; high risk of subtle bugs |
| C. Use Pons unmodified | Just compile and run | ❌ Their kernels are slower (~50% of ours); has network/telemetry we must remove |

---

## 5. Architecture Overview

```
┌─────────────────────────────────────────────────────────────┐
│                    kangaroo-native (fork)                   │
├─────────────────────────────────────────────────────────────┤
│  main.cpp              ← CLI, config parsing, orchestration │
│  Kangaroo.{h,cpp}      ← Algorithm, herd, DP table, I/O    │
│  HashTable.{h,cpp}     ← DP hash table, collision detection│
│  GPU/                  │                                     │
│    GPUEngine.{h,cu}    ← Device mgmt, kernel launch, pinned │
│    GPUCompute.cu       ← Kernel entry (unchanged interface) │
│    GPUMath.h     ← REPLACED: our affine-batch field/EC/hash │
│  SECPK1/               │  (Montgomery → pseudo-Mersenne)     │
│    Int.{h,cpp}         ← 256-bit int (Montgomery, keep API) │
│    Point.{h,cpp}       ← EC point ops (keep API)            │
│    ...                 │                                     │
└─────────────────────────────────────────────────────────────┘
```

**Key integration points:**
- `GPUEngine::SetParams()` → uploads jump table to constant memory (unchanged)
- `GPUEngine::Launch()` → calls `comp_kangaroos` kernel, returns `vector<ITEM>` DPs
- `Kangaroo::SolveKeyGPU()` → orchestrates GPU walk, feeds DPs to hash table
- `Kangaroo::AddToTable()` / `CollisionCheck()` → CPU-side collision resolution
- `Kangaroo::Output()` → **our replacement**: triple-verify + WIF + `solution.txt`

---

## 6. Kernel Replacement Strategy

| Pons (current) | Ours (replacement) |
|----------------|---------------------|
| Montgomery field (5×64-bit limbs) | Pseudo-Mersenne (8×32-bit limbs) — matches CPU |
| Jacobian point ops + batch inverse | Affine batch (same as our brute kernel) |
| SHA-256/RIPEMD only for DP check | Full hash160 + address for hit verification |
| 128 threads × 64 runs = 8192 steps/launch | Configurable; our `KEYS_PER_THREAD` equivalent |

**Files to replace:**
- `GPU/GPUMath.h` → our `include/secp256k1.h` + `include/uint256_device.h` + `include/sha256.h` + `include/ripemd160.h` (adapted for device)
- `GPU/GPUCompute.h` → thin wrapper calling our affine-batch walk
- `GPUEngine.cu` → minimal changes: use our kernel launch signature

**Files to keep (API only):**
- `SECPK1/Int.{h,cpp}` — CPU Montgomery math (hash table, collision check)
- `SECPK1/Point.{h,cpp}` — CPU point ops
- `HashTable.{h,cpp}` — DP storage, collision detection
- `Kangaroo.{h,cpp}` — algorithm orchestration (strip network code)

---

## 7. Checkpointing (Keep Exact Format)

**Work file headers (unchanged):**
- `HEADW` (0xFA6A8001) — full work file
- `HEADK` (0xFA6A8002) — kangaroo only
- `HEADKS` (0xFA6A8003) — compressed kangaroo

**DP struct (network + disk, 32 bytes):**
```c
struct DP {
  uint32_t kIdx;      // kangaroo index
  uint32_t h;         // hash prefix
  int128_t x;         // 128-bit x (low 128 of 256)
  int128_t d;         // 128-bit distance (low 128)
};
```

**Save path:** `Kangaroo::SaveWork()` / `SaveHeader()` / `SaveServerWork()` → keep logic, remove network branches

---

## 8. Hit Verification Flow (New)

```cpp
// In Kangaroo::Output() — REPLACES current
bool Kangaroo::Output(Int* pk, char sInfo, int sType) {
  // 1. CPU re-derive public key from private key
  Point PR = secp->ComputePublicKey(pk);
  if (!PR.equals(keysToSearch[keyIdx])) return false;

  // 2. Compute hash160 + Base58Check address
  uint8_t pkh[20];
  hash160_pubkey_cpu(PR, pkh);  // our CPU implementation
  char address[64];
  base58check_p2pkh_cpu(pkh, address);  // our CPU implementation

  // 3. Verify exact match
  if (strcmp(address, "1PWo3JeB9jrGwfHDNpdGK54CRas7fsVzXU") != 0) return false;

  // 4. Compute WIF (compressed)
  char wif[64];
  base58check_wif_cpu(pk, wif);  // our CPU implementation

  // 5. Output + save
  printf("\n*** PUZZLE 71 SOLVED ***\n");
  printf("Private key: 0x%s\n", pk->GetBase16().c_str());
  printf("WIF: %s\n", wif);
  printf("Address: %s\n", address);
  
  FILE* f = fopen("solution.txt", "w");
  if (f) {
    fprintf(f, "Private key: 0x%s\n", pk->GetBase16().c_str());
    fprintf(f, "WIF: %s\n", wif);
    fprintf(f, "Address: %s\n", address);
    fclose(f);
  }
  exit(0);
}
```

---

## 9. Build System

- **CMake** (like our native project) — replaces Makefile
- **CUDA arch:** default 89, override via `CMAKE_CUDA_ARCHITECTURES`
- **Dependencies:** CUDA Toolkit only (no OpenSSL, no libcurl, no network libs)
- **Targets:** `kangaroo_native` (single binary)

---

## 10. What's Left to the Builder

| Item | Decision |
|------|----------|
| Exact CMakeLists.txt structure | Builder's call (follow our native pattern) |
| DP size auto-tuning | Keep Pons' formula: `suggestedDP = rangePower/2 - log2(totalKangaroos)` |
| CPU/GPU thread ratios | Keep Pons' defaults; expose via CLI |
| Symmetry (`USE_SYMMETRY`) | **Enable** — 2× speedup; Pons recommends it |
| Wild offset | `rangeWidthDiv4` with symmetry (Pons default) |

---

## 11. Risk Mitigation

| Risk | Mitigation |
|------|------------|
| Kernel replacement breaks DP detection | Unit test: run Pons' kernel vs ours on same input, compare DP output bit-for-bit |
| Montgomery ↔ pseudo-Mersenne mismatch in collision check | Collision check runs on CPU (Montgomery); GPU only produces DPs. Verified by Pons' `CheckKey` using CPU math. |
| Checkpoint format drift | Automated test: save/load work file, verify bit-identical |
| GPL compliance | Keep license headers; publish fork source |

---

## 12. Acceptance Criteria

1. `./kangaroo_native -c config.puzzle71` starts and runs without network
2. Checkpoint file loads/resumes correctly (kill -9, restart, continue)
3. Synthetic test: known private key in small range → solver finds it, outputs correct WIF
4. Throughput ≥ 1.2× Pons' original on RTX 4070 (our kernels are faster)
5. Zero network connections (verified with `strace -f -e network`)
6. `solution.txt` contains valid WIF that imports in Electrum/Bitcoin Core

---

**Approved by:** [user]  
**Next step:** Invoke `superpowers:writing-plans` for implementation plan