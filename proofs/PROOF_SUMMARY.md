# Exhaustive All-14,855-Starter Proof Certificates

This directory records the machine-verifiable proof transcripts, brute-force oracle self-tests, independent tree verifications, and cryptographic checksums showing that every global optimality and lower-bound claim in this repository was proven exhaustively across **all 14,855 valid NYT starting words** with zero heuristic pruning.

- **Date:** `2026-12-16` (`2026-12-16T00:32:20Z`)
- **NYT dictionary snapshot:** `2026-06-03`
- **Hardware / compiler:** Apple M5 (10 cores), `clang++ -O3 -flto -std=c++20`
- **Checksums:** [`SHA256SUMS.txt`](SHA256SUMS.txt) binds all 4 input word lists, all solver source files, `trees/manifest.json`, and all 115 verified decision trees (134 digests).
- **Reproduce everything from source:** Run [`../solver/reproduce_proofs.sh`](../solver/reproduce_proofs.sh).

## 1. Exhaustive all-14,855-starter theorems

Every row below checked **all 14,855 valid NYT starting words** with zero heuristic pruning: mathematically sound branch-and-bound (`exact_minisum.cpp`, audited against brute-force search in [`exact-minisum-self-test.txt`](certificates/exact-minisum-self-test.txt)), zero-pruning exact bitmask meet-in-the-middle ([`prove_minimax_bounds.py`](../solver/prove_minimax_bounds.py)), zero-pruning exact multi-step Hard Mode DP ([`prove_hard_lb.cpp`](../solver/prove_hard_lb.cpp)), or zero-pruning exact 2-ply average lower-bound proving ([`prove_avg_lb.cpp`](../solver/prove_avg_lb.cpp)).

| Dictionary | Mode | Max | Outcome | Starter | Avg | Total | Starters | Time | Certificate |
| --- | --- | ---: | --- | --- | ---: | ---: | ---: | ---: | --- |
| Classic (2,315) | Normal | 4 | Infeasible (max ≥5) | — | — | — | 14,855 | 80.6s | [`orig-2315-normal-max4-infeas.txt`](certificates/orig-2315-normal-max4-infeas.txt) |
| Classic (2,315) | Normal | 5 | Proven exact | `TARSE` | 3.41641 | 7,909 | 14,855 | 7.3s | [`orig-2315-normal-max5-global.txt`](certificates/orig-2315-normal-max5-global.txt) |
| Classic (2,315) | Normal | 6 | Proven exact | `TARSE` | 3.41555 | 7,907 | 14,855 | 4.5s | [`orig-2315-normal-max6-global.txt`](certificates/orig-2315-normal-max6-global.txt) |
| Classic (2,315) | Hard | 5 | Proven exact | `PALET` | 3.54168 | 8,199 | 14,855 | 89.6s | [`orig-2315-hard-max5-global.txt`](certificates/orig-2315-hard-max5-global.txt) |
| Classic (2,315) | Hard | 6 | Proven exact | `SALET` | 3.50756 | 8,120 | 14,855 | 35.7s | [`orig-2315-hard-max6-global.txt`](certificates/orig-2315-hard-max6-global.txt) |
| NYT core (2,983) | Normal | 4 | Infeasible (max ≥5) | — | — | — | 14,855 | 68.5s | [`nyt-2983-normal-max4-infeas.txt`](certificates/nyt-2983-normal-max4-infeas.txt) |
| NYT core (2,983) | Normal | 5 | Proven exact | `TARSE` | 3.51224 | 10,477 | 14,855 | 52.9s | [`nyt-2983-normal-max5-global.txt`](certificates/nyt-2983-normal-max5-global.txt) |
| NYT core (2,983) | Normal | 6 | Proven exact | `TARSE` | 3.51123 | 10,474 | 14,855 | 33.7s | [`nyt-2983-normal-max6-global.txt`](certificates/nyt-2983-normal-max6-global.txt) |
| NYT core (2,983) | Hard | 5 | Proven exact | `SLIPT` | 3.67583 | 10,965 | 14,855 | 2,759.0s | [`nyt-2983-hard-max5-global.txt`](certificates/nyt-2983-hard-max5-global.txt) |
| NYT core (2,983) | Hard | 6 | Proven exact | `LEAST` | 3.61683 | 10,789 | 14,855 | 351.8s | [`nyt-2983-hard-max6-global.txt`](certificates/nyt-2983-hard-max6-global.txt) |
| NYT expanded (3,209) | Normal | 5 | Proven exact | `TARSE` | 3.56030 | 11,425 | 14,855 | 274.4s | [`nyt-3209-normal-max5-global.txt`](certificates/nyt-3209-normal-max5-global.txt) |
| NYT expanded (3,209) | Normal | 6 | Proven exact | `TARSE` | 3.55625 | 11,412 | 14,855 | 142.8s | [`nyt-3209-normal-max6-global.txt`](certificates/nyt-3209-normal-max6-global.txt) |
| NYT expanded (3,209) | Hard | 5 | Infeasible (max = 6) | — | — | — | 14,855 | 2,553.2s | [`nyt-3209-hard-max5-infeas.txt`](certificates/nyt-3209-hard-max5-infeas.txt) |
| NYT expanded (3,209) | Hard | 6 | Proven exact | `TARSE` | 3.68713 | 11,832 | 14,855 | 1,557.8s | [`nyt-3209-hard-max6-global.txt`](certificates/nyt-3209-hard-max6-global.txt) |
| All NYT (14,855) | Normal | 5 | Infeasible (max = 6) | — | — | — | 14,855 | 0.2s | [`all-14855-minimax-lower-bound.txt`](certificates/all-14855-minimax-lower-bound.txt) |
| All NYT (14,855) | Normal | 6 | 5,272 forced to ≥7 | — | — | — | 14,855 | 340.0s | [`all-14855-ills-all14855-filter.txt`](certificates/all-14855-ills-all14855-filter.txt) |
| All NYT (14,855) | Normal | — | Avg LB ≥ 3.75160 | `TARES` | 3.75160 | 55,730 | 14,855 | 864.8s | [`all-14855-normal-avg-lb.txt`](certificates/all-14855-normal-avg-lb.txt) |
| All NYT (14,855) | Hard | 6 | Infeasible (max ≥7) | — | — | — | 14,855 | 122.0s | [`all-14855-hard-minimax-lower-bound.txt`](certificates/all-14855-hard-minimax-lower-bound.txt) |
| All NYT (14,855) | Hard | — | Avg LB ≥ 3.80828 | `RESAT` | 3.80828 | 56,572 | 14,855 | 313.6s | [`all-14855-hard-avg-lb.txt`](certificates/all-14855-hard-avg-lb.txt) |

Notes:
- `NYT core (2,983)` Normal max-4 infeasibility immediately implies `NYT expanded (3,209)` Normal and Hard max ≥ 5 because `nyt-2983 ⊂ nyt-3209`.
- `NYT core (2,983)` Hard max-5 `SLIPT` (10,965) beats `CLAPT` (10,978), `PLAIT` (11,006), and `PLOAT` (11,028); max-6 `LEAST` (10,789) beats `SALET` (10,807) and `TARSE` (10,816).
- `NYT expanded (3,209)` Hard max-5 infeasibility (`0 / 14,855` feasible, zero pruning) combined with verified max-6 trees proves exact Hard minimax = **6**; `TARSE` (11,832 / 3.68713) is proven globally optimal at max 6 (`SALET`, `TALER`, `ALTER`, `RATEL`, `PALET`, and `TALES` are all proven infeasible within 6 guesses).
- `All NYT (14,855)` Normal max-5 infeasibility (via the 19-word `_ills` family) combined with verified max-6 trees (`TARNS`, `LANTS`, `LARNT`) proves exact minimax = **6**; 5,272/14,855 starters including `SALET`, `TARES`, and `TARSE` are provably forced to ≥ 7.
- `All NYT (14,855)` Hard max-6 infeasibility (zero-pruning 3-ply DP across all 814 families ≥ 6) proves Hard minimax **≥ 7** (`14,615/14,855` proven ≥ 8; `7,219/14,855` proven ≥ 11); combined with verified max-9 trees (`CLAMP`, `TRUMP`, `CHOMP`), Hard minimax is proven in **[7, 9]**.

## 2. Upper-bound construction logs

| Dictionary | Mode | Objective | Coverage | Result | Certificate |
| --- | --- | --- | --- | --- | --- |
| All NYT (14,855) | Normal & Hard | Best avg & Min max | 14,855 / 14,855 starters + trap-aware minimax | Normal avg `TARES` 4.10104 (max 7), max-6 `TARNS` 4.11882 / `LARNT` 370 sixes; Hard avg `TROMP` 4.44719 (max 12); Hard minimax max-9 `CLAMP` (379 nines), `TRUMP` (410 nines), `CHOMP` (469 nines) | [`all-14855-all-starters-scans.txt`](certificates/all-14855-all-starters-scans.txt), [`verify-all-115-trees.txt`](certificates/verify-all-115-trees.txt) |

## 3. Solver soundness & tree verification certificates

| Check | Scope | Certificate |
| --- | --- | --- |
| Brute-force oracle self-tests | `exact_minisum` (200,000 NEON + 960 Normal + 480 Hard + 40 `LB_2` checks) + `prove_avg_lb` (100 Normal & Hard brute-force checks) | [`exact-minisum-self-test.txt`](certificates/exact-minisum-self-test.txt) |
| Independent tree verifier | All 115 trees: 100% answer coverage, exact totals/max depth, and exact NYT Hard Mode legality | [`verify-all-115-trees.txt`](certificates/verify-all-115-trees.txt) |
| Bellman `P(win ≤ 4)` auditor | All 10 Bellman trees independently audited to 6 decimal places | [`audit-bellman-p4.txt`](certificates/audit-bellman-p4.txt) |
| Cryptographic checksums | SHA-256 of all 4 word lists, solver sources, `manifest.json`, and all 115 trees (134 digests) | [`SHA256SUMS.txt`](SHA256SUMS.txt) |

## 4. Exact remaining open intervals

Every curated dictionary (`orig-2315`, `nyt-2983`, `nyt-3209`) in both Normal and Hard Mode is now **100% proven exact** across all 14,855 starters on both worst-case max and best average (within 6 guesses). Only three intervals on `all-14855` remain non-tight, with both sides mathematically proven / independently verified:

- **`all-14855` Normal Mode average:** Proven in **`[3.75160, 4.10104]`** (`[55,730, 60,921]`, or `4.11882` within exact max = 6 via `TARNS`).
- **`all-14855` Hard Mode worst-case max:** Proven in **`[7, 9]`** (`0/14,855` win in 6; `14,615/14,855` proven ≥ 8; verified max-9 trees for `CLAMP`, `TRUMP`, and `CHOMP`).
- **`all-14855` Hard Mode average:** Proven in **`[3.80828, 4.44719]`** (`[56,572, 66,063]` via `TROMP`).

## 5. Verify locally in seconds

```sh
# 1. Verify cryptographic hashes of word lists, solver source, and all 115 trees
shasum -a 256 -c proofs/SHA256SUMS.txt

# 2. Verify every one of the 115 decision trees word-by-word (incl. Hard Mode legality)
python3 solver/verify.py

# 3. Run brute-force oracle self-tests on exact_minisum & prove_avg_lb (~2s)
make solver/exact_minisum solver/prove_avg_lb
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-orig-2315.txt --self-test
./solver/prove_avg_lb --guesses data/words-orig-2315.txt --answers data/words-orig-2315.txt --self-test

# 4. Reproduce zero-pruning all-14,855 minimax lower-bound proofs (~2m)
python3 solver/prove_minimax_bounds.py
make solver/prove_hard_lb && ./solver/prove_hard_lb --words data/words-all-14855.txt --min-fam 6 --two-ply-target 9

# 5. Re-run every exhaustive all-14,855-starter proof from scratch
./solver/reproduce_proofs.sh
```
