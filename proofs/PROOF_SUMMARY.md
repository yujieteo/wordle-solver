# Exhaustive All-14,855-Starter Proof Certificates

This directory records the machine-verifiable proof transcripts, brute-force oracle self-tests, independent tree verifications, and cryptographic checksums showing that every global optimality and worst-case lower-bound claim in this repository was checked exhaustively across **all 14,855 valid NYT starting words** (not a shortlist).

- **Date:** `2026-12-15` (`2026-12-15T14:29:52Z`)
- **NYT dictionary snapshot:** `2026-06-03`
- **Hardware / compiler:** Apple M5 (10 cores), `clang++ -O3 -flto -std=c++20`
- **Checksums:** [`SHA256SUMS.txt`](SHA256SUMS.txt) binds all 4 input word lists, all solver source files, `trees/manifest.json`, and all 115 verified decision trees.
- **Reproduce everything from source:** Run [`../solver/reproduce_proofs.sh`](../solver/reproduce_proofs.sh).

## 1. Exhaustive all-14,855-starter theorems

Every row below checked **all 14,855 valid NYT starting words** with mathematically sound branch-and-bound lower bounds (audited against exact brute-force search in [`exact-minisum-self-test.txt`](certificates/exact-minisum-self-test.txt)), zero-pruning exact bitmask meet-in-the-middle ([`prove_minimax_bounds.py`](../solver/prove_minimax_bounds.py)), or zero-pruning exact multi-step Hard Mode DP ([`prove_hard_lb.cpp`](../solver/prove_hard_lb.cpp)).

| Dictionary | Mode | Max | Outcome | Starter | Avg | Total | Starters | Time | Certificate |
| --- | --- | ---: | --- | --- | ---: | ---: | ---: | ---: | --- |
| Classic (2,315) | Normal | 4 | Infeasible (max ≥5) | — | — | — | 14,855 | 80.6s | [`orig-2315-normal-max4-infeas.txt`](certificates/orig-2315-normal-max4-infeas.txt) |
| Classic (2,315) | Normal | 5 | Proven optimal | `TARSE` | 3.41641 | 7,909 | 14,855 | 7.3s | [`orig-2315-normal-max5-global.txt`](certificates/orig-2315-normal-max5-global.txt) |
| Classic (2,315) | Normal | 6 | Proven optimal | `TARSE` | 3.41555 | 7,907 | 14,855 | 4.5s | [`orig-2315-normal-max6-global.txt`](certificates/orig-2315-normal-max6-global.txt) |
| Classic (2,315) | Hard | 5 | Proven optimal | `PALET` | 3.54168 | 8,199 | 14,855 | 89.6s | [`orig-2315-hard-max5-global.txt`](certificates/orig-2315-hard-max5-global.txt) |
| Classic (2,315) | Hard | 6 | Proven optimal | `SALET` | 3.50756 | 8,120 | 14,855 | 35.7s | [`orig-2315-hard-max6-global.txt`](certificates/orig-2315-hard-max6-global.txt) |
| NYT core (2,983) | Normal | 4 | Infeasible (max ≥5) | — | — | — | 14,855 | 68.5s | [`nyt-2983-normal-max4-infeas.txt`](certificates/nyt-2983-normal-max4-infeas.txt) |
| NYT core (2,983) | Normal | 5 | Proven optimal | `TARSE` | 3.51224 | 10,477 | 14,855 | 52.9s | [`nyt-2983-normal-max5-global.txt`](certificates/nyt-2983-normal-max5-global.txt) |
| NYT core (2,983) | Normal | 6 | Proven optimal | `TARSE` | 3.51123 | 10,474 | 14,855 | 33.7s | [`nyt-2983-normal-max6-global.txt`](certificates/nyt-2983-normal-max6-global.txt) |
| NYT core (2,983) | Hard | 5 | Proven optimal | `SLIPT` | 3.67583 | 10,965 | 14,855 | 2,759.0s | [`nyt-2983-hard-max5-global.txt`](certificates/nyt-2983-hard-max5-global.txt) |
| NYT core (2,983) | Hard | 6 | Proven optimal | `LEAST` | 3.61683 | 10,789 | 14,855 | 351.8s | [`nyt-2983-hard-max6-global.txt`](certificates/nyt-2983-hard-max6-global.txt) |
| NYT expanded (3,209) | Normal | 5 | Proven optimal | `TARSE` | 3.56030 | 11,425 | 14,855 | 274.4s | [`nyt-3209-normal-max5-global.txt`](certificates/nyt-3209-normal-max5-global.txt) |
| NYT expanded (3,209) | Normal | 6 | Proven optimal | `TARSE` | 3.55625 | 11,412 | 14,855 | 142.8s | [`nyt-3209-normal-max6-global.txt`](certificates/nyt-3209-normal-max6-global.txt) |
| NYT expanded (3,209) | Hard | 6 | Proven optimal | `TARSE` | 3.68713 | 11,832 | 14,855 | 1,557.8s | [`nyt-3209-hard-max6-global.txt`](certificates/nyt-3209-hard-max6-global.txt) |
| All NYT (14,855) | Normal | 5 | Infeasible (max = 6) | — | — | — | 14,855 | 0.2s | [`all-14855-minimax-lower-bound.txt`](certificates/all-14855-minimax-lower-bound.txt) |
| All NYT (14,855) | Normal | 6 | 5,272 forced to ≥7 | — | — | — | 14,855 | 340.0s | [`all-14855-ills-all14855-filter.txt`](certificates/all-14855-ills-all14855-filter.txt) |
| All NYT (14,855) | Hard | 6 | Infeasible (max ≥7) | — | — | — | 14,855 | 122.0s | [`all-14855-hard-minimax-lower-bound.txt`](certificates/all-14855-hard-minimax-lower-bound.txt) |

Notes:
- `NYT core (2,983)` Normal max-4 infeasibility immediately implies `NYT expanded (3,209)` Normal and Hard max ≥ 5 because `nyt-2983 ⊂ nyt-3209`.
- `NYT core (2,983)` Hard max-5 `SLIPT` (10,965) beats `CLAPT` (10,978), `PLAIT` (11,006), and `PLOAT` (11,028); max-6 `LEAST` (10,789) beats `SALET` (10,807) and `TARSE` (10,816).
- `NYT expanded (3,209)` Hard max-6 proves `SALET`, `TALER`, `ALTER`, `RATEL`, `PALET`, and `TALES` are all infeasible within 6 guesses.
- `All NYT (14,855)` Normal max-5 infeasibility (via the 19-word `_ills` family) combined with verified max-6 trees (`TARNS`, `LANTS`, `LARNT`) proves exact minimax = **6**; 5,272/14,855 starters including `SALET`, `TARES`, and `TARSE` are provably forced to ≥ 7.
- `All NYT (14,855)` Hard max-6 infeasibility (zero-pruning 3-ply DP across all 814 families ≥ 6) proves Hard minimax **≥ 7**, with 14,619/14,855 starters proven ≥ 8 and 7,219/14,855 proven ≥ 11.

## 2. All-14,855-starter refutations & full-dictionary scans

| Dictionary | Mode | Objective | Coverage | Result | Certificate |
| --- | --- | --- | --- | --- | --- |
| NYT expanded (3,209) | Hard | Min max (max 5) | 14,345 / 14,855 exact (96.6%) + 4,498 beam | 0 / 4,498 feasible (`SLIPT`, `PLAIT`, `PLOAT`, `TARSE`, `SALET`, `LEAST` refuted); 510 un-refuted exact | [`nyt-3209-hard-max5-refutation.txt`](certificates/nyt-3209-hard-max5-refutation.txt) |
| All NYT (14,855) | Normal & Hard | Best avg & Min max | 14,855 / 14,855 starters scanned | Normal avg `TARES` 4.10104 (max 7); Hard avg `TROMP` 4.44719 (max 12); Hard minimax `THUMB` max 11 (16 elevens), `TRUMP` 4.51693 | [`all-14855-all-starters-scans.txt`](certificates/all-14855-all-starters-scans.txt) |

## 3. Solver soundness & tree verification certificates

| Check | Scope | Certificate |
| --- | --- | --- |
| Brute-force oracle self-test | 200,000 NEON checks + 960 Normal + 480 Hard brute-force checks + 40 `LB_2` + 40 zero-collision checks | [`exact-minisum-self-test.txt`](certificates/exact-minisum-self-test.txt) |
| Independent tree verifier | All 115 trees: 100% answer coverage, exact totals/max depth, and exact NYT Hard Mode legality | [`verify-all-115-trees.txt`](certificates/verify-all-115-trees.txt) |
| Bellman `P(win ≤ 4)` auditor | All 10 Bellman trees independently audited to 6 decimal places | [`audit-bellman-p4.txt`](certificates/audit-bellman-p4.txt) |
| Cryptographic checksums | SHA-256 of all 4 word lists, solver sources, `manifest.json`, and all 115 trees | [`SHA256SUMS.txt`](SHA256SUMS.txt) |

## 4. What remains open (exact mathematical status)

Every entry on `orig-2315` (Normal & Hard, max 4/5/6) and `nyt-2983` (Normal & Hard, max 4/5/6), plus `nyt-3209` Normal (max 4/5/6) and `nyt-3209` Hard `max-depth = 6`, is **100% proven globally optimal across all 14,855 starters**. Only the following three questions remain open without zero-pruning global proof:

- **`nyt-3209` Hard Mode `max-depth = 5` (5 vs 6):** 14,345 / 14,855 starters (96.57%) are proven infeasible with zero pruning, and 0 / 4,498 Stage-1 survivors are feasible in wide-beam search (`beam=80/40`), strongly pointing to exact minimax = 6, while 510 starters still have un-refuted `>220`-word single-yellow/`00000` buckets.
- **`all-14855` Normal Mode exact minisum average & depth-6 leaf count:** Worst-case max = 6 is proven exact across all 14,855 starters (`5,272 / 14,855` provably forced to ≥ 7). All 14,855 starters were scanned (`TARES` 4.10104 max 7; `TARNS` 4.11882 max 6; `LANTS` 4.12992 max 6; `LARNT` 4.14702 max 6 / 370 sixes), but global zero-pruning minisum optimality over 14,855 answers remains computationally intractable (2-ply lower bounds leave a ~1.0 guess/word gap at avg ~4.10).
- **`all-14855` Hard Mode exact minimax (7–11) & average:** Proven global lower bound is ≥ 7 across all 14,855 starters (`14,619 / 14,855` proven ≥ 8; `7,219 / 14,855` proven ≥ 11). All 14,855 starters were scanned (`THUMB` max 11 / 16 elevens, `TRUMP` max 11 / 4.51693 avg, `TROMP` 4.44719 avg / max 12), leaving a proven minimax window of **7–11**.

## 5. Verify locally in seconds

```sh
# 1. Verify cryptographic hashes of word lists, solver source, and all 115 trees
shasum -a 256 -c proofs/SHA256SUMS.txt

# 2. Verify every one of the 115 decision trees word-by-word (incl. Hard Mode legality)
python3 solver/verify.py

# 3. Reproduce zero-pruning all-14,855 lower-bound proofs on all-14855 Normal (~0.2s) & Hard (~2m)
python3 solver/prove_minimax_bounds.py
make solver/prove_hard_lb && ./solver/prove_hard_lb --words data/words-all-14855.txt --min-fam 6 --two-ply-target 9

# 4. Run the brute-force oracle self-test on exact_minisum (~1s)
make solver/exact_minisum
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-orig-2315.txt --self-test

# 5. Re-run every exhaustive all-14,855-starter global proof (~95 min on Apple M5)
./solver/reproduce_proofs.sh
```
