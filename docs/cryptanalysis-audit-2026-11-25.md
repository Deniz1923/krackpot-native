# Cryptanalysis audit of publicly solved Bitcoin Puzzle keys (2026-11-25)

Before concluding optimization of the brute-force CUDA solver at the RTX 4070
Laptop GPU's silicon + 90 W TDP ceiling (`1.40–1.46 Gkeys/s`), we ran an
offline CPU cryptanalysis audit against all **82 publicly solved Bitcoin Puzzle
private keys** (`#1–#65` from OEIS `A369920`, plus `#66–#70` and `#75–#130`) to
test whether the January 2015 key-generation process left any exploitable
statistical, algebraic, PRNG, or deterministic-wallet weakness.

## 1. Ground-truth verification

- All **82 / 82** solved keys satisfy $2^{N-1} \le k_N < 2^N$.
- All **49 / 49** checked ground-truth Bitcoin addresses (`#1–#32`, `#66–#70`,
  `#75–#130`) matched identically via independent pure-Python `secp256k1` +
  `SHA-256` + `RIPEMD-160` + Base58Check.

## 2. Track A — Statistical, bit-bias, hash-chain, and lattice audit

| Test | Observed | Uniform expectation | Verdict |
| --- | --- | --- | --- |
| Normalized interval position $u_N \in [0,1)$ (`#2..#130`) | mean `0.5077` (`p=0.811`), std `0.2671` | `0.5000` / `0.2887` | Uniform |
| Kolmogorov-Smirnov $D$ | `0.0723` (`p=0.776`) | `p > 0.05` | Uniform |
| Quartiles / Runs (`#2..#70`) | `[16, 24, 23, 18]` ($\chi^2=2.21$); `37` runs (`p=0.704`) | `20.2` each; `35.4` runs | Uniform |
| Free-bit balance (`3,633` bits) | `1,788 / 3,633` (`49.22%`, `p=0.344`) | `50.00%` | Unbiased |
| Max `\|z\|` LSB / MSB-relative bit position | LSB `b42` (`z=+2.08`); MSB `msb-9` (`z=-3.16`, $p_{\text{adj}}=0.096$) | Bonferroni `\|z\| > 3.35` | Noise |
| Consecutive XOR (`k_n ^ k_{n+1}`) | `1,191 / 2,346` (`50.77%`, `z=+0.74`) | `50.00%` | Independent |
| 24-bit / 20-bit substring overlaps (`82` keys) | `0` / `3` hits | `0.12` / `2.45` | Independent |
| Modular residues ($\bmod 3, 5, 7, 11, 13, 17, 257$) | All $\chi^2 \approx \text{df}$ | $\chi^2 \approx \text{df}$ | Uniform |
| Direct hash-chains & index-hashes (`25,920` checks, `#26..#70`) | `0` hits (`SHA-256/256d/512/RMD160/MD5` × raw/hex/WIF/addr) | `0` | Ruled out |
| Berlekamp-Massey over $\mathbb{F}_2$ (`#33..#70`, `1,216` low bits) | **`L = 608`** (`LSB`: `34/70`, `MSB-1`: `34/69`) | `608.0` (`35.0`, `34.5`) | No LFSR ≤ 608 bits |
| Exact power-of-2 LCGs ($\bmod 2^{16..64}$) & unknown-mod LCG | `0` matches (`det GCD = 3`) | `0` | Ruled out |
| LLL modular linear recurrence ($\bmod 2^{54}$, `#55..#68`) | `0` exact short relations; shortest norm `32` bits | Minkowski bound `2^31.7` | Ruled out |
| LLL integer orthogonal lattice (`#59..#68`) | Shortest norms `[122, 177, 183, 186, 213]` | `~150–300` | Ruled out |
| High-bit truncated LCG scan (`a = 1..20,000`) | Min circular arc `0.350` | `< 1e-12` for true LCG | Ruled out |

## 3. Track B — 2015-era PRNG sweeps (16-thread C++/OpenMP)

All PRNG engines were self-tested against live reference outputs before
sweeping `0..5,000,000` small seeds plus 2014–Jan 2015 Unix timestamps (around
the Jan 15, 2015 puzzle transaction timestamp `1421307910`), totaling **~46M
seed runs (>800M generator checks)** with **0 hits**:

- Python 2.7 `random()` float & Python 3 `randint()` (`_randbelow` rejection +
  `getrandbits`), `getrandbits(256)` BE/LE
- C++11 `std::mt19937` & `std::mt19937_64`
- PHP 5.x `mt_rand()` (including its historical twist quirk)
- `glibc rand()` (`TYPE_3` lagged Fibonacci), POSIX LCG, Java 48-bit `Random`,
  Xorshift64, SplitMix64

## 4. Track C — 2015-era hash, BIP-32, BIP-39 & Electrum 1.x sweeps

Verified against official BIP-32 Test Vector 1 (`m/0'` and `m/0'/1`), sweeping
**~5.77M seeds (>350M digests)** across low/high/BE/LE masking modes with **0
hits**:

- Indexed `SHA-256`, `SHA-256d`, `HMAC-SHA256`, iterated `SHA-256` hash chains,
  and **BIP-32 hardened** (`m/i'`, `m/0'/i'`) over `4,623` curated 2015 /
  Bitcoin / date phrases, integers `0..1,000,000` (dec/BE4/LE4), and Jan 1–16,
  2015 Unix timestamps (`1,382,401` seconds).
- **BIP-32 unhardened** (`m/i`, `m/0/i`, `m/0'/0/i`, `m/44'/0'/0'/0/i`),
  **BIP-39** test mnemonics, and **Electrum 1.9.8** (`100k` SHA-256 stretch)
  over `510` curated seeds / phrases / hex patterns / tx-window timestamps.

## Conclusion

The 82 solved keys are statistically and algebraically indistinguishable from
consecutive outputs of a real 128-to-256-bit CSPRNG / HD wallet masked to $N$
bits, matching the puzzle creator's 2017 statement. Without an on-chain public
key exposure for Puzzle #71, brute-force evaluation of
`secp256k1 → SHA-256 → RIPEMD-160` remains unavoidable.
