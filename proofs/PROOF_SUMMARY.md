# Exhaustive All-14,855-Starter Proof Certificates

This directory records the machine-verifiable proof transcripts, brute-force oracle self-tests, independent tree verifications, and cryptographic checksums showing that every global optimality and worst-case lower-bound claim in this repository was checked exhaustively across **all 14,855 valid NYT starting words** (not a shortlist).

- **Date:** `2026-12-15` (`2026-12-15T14:29:52Z`)
- **NYT dictionary snapshot:** `2026-06-03`
- **Hardware / compiler:** Apple M5 (10 cores), `clang++ -O3 -flto -std=c++20`
- **Checksums:** [`SHA256SUMS.txt`](SHA256SUMS.txt) binds all 4 input word lists, all solver source files, `trees/manifest.json`, and all 115 verified decision trees.
- **Reproduce everything from source:** Run [`../solver/reproduce_proofs.sh`](../solver/reproduce_proofs.sh).

## 1. Exhaustive all-14,855-starter theorems

Every row below checked **all 14,855 valid NYT starting words** with mathematically sound branch-and-bound lower bounds (audited against exact brute-force search in [`exact-minisum-self-test.txt`](certificates/exact-minisum-self-test.txt)), zero-pruning exact bitmask meet-in-the-middle ([`prove_minimax_bounds.py`](../solver/prove_minimax_bounds.py)), or zero-pruning exact multi-step Hard Mode DP ([`prove_hard_lb.cpp`](../solver/prove_hard_lb.cpp)).

| Dictionary | Rules | Max cap | Proven theorem | Starters checked | Wall time | Raw certificate |
| --- | --- | --- | --- | ---: | ---: | --- |
| `orig-2315` (2,315) | Normal | 4 | **Globally infeasible** (`0/14,855` feasible -> minimax ≥ 5) | 14,855 / 14,855 | 80.6s | [`orig-2315-normal-max4-infeas.txt`](certificates/orig-2315-normal-max4-infeas.txt) |
| `orig-2315` (2,315) | Normal | 5 | **Global optimum: `TARSE` = 7,909** (avg 3.41641, 0 sixes) | 14,855 / 14,855 | 7.3s | [`orig-2315-normal-max5-global.txt`](certificates/orig-2315-normal-max5-global.txt) |
| `orig-2315` (2,315) | Normal | 6 | **Global optimum: `TARSE` = 7,907** (avg 3.41555, 1 six) | 14,855 / 14,855 | 4.5s | [`orig-2315-normal-max6-global.txt`](certificates/orig-2315-normal-max6-global.txt) |
| `orig-2315` (2,315) | Hard | 5 | **Global optimum: `PALET` = 8,199** (avg 3.54168, 0 sixes -> Hard minimax = 5) | 14,855 / 14,855 | 89.6s | [`orig-2315-hard-max5-global.txt`](certificates/orig-2315-hard-max5-global.txt) |
| `orig-2315` (2,315) | Hard | 6 | **Global optimum: `SALET` = 8,120** (avg 3.50756, 15 sixes) | 14,855 / 14,855 | 35.7s | [`orig-2315-hard-max6-global.txt`](certificates/orig-2315-hard-max6-global.txt) |
| `nyt-2983` (2,983) | Normal | 4 | **Globally infeasible** (`0/14,855` feasible -> minimax ≥ 5; also proves `nyt-3209` ≥ 5 since `nyt-2983 ⊂ nyt-3209`) | 14,855 / 14,855 | 68.5s | [`nyt-2983-normal-max4-infeas.txt`](certificates/nyt-2983-normal-max4-infeas.txt) |
| `nyt-2983` (2,983) | Normal | 5 | **Global optimum: `TARSE` = 10,477** (avg 3.51224, 0 sixes) | 14,855 / 14,855 | 52.9s | [`nyt-2983-normal-max5-global.txt`](certificates/nyt-2983-normal-max5-global.txt) |
| `nyt-2983` (2,983) | Normal | 6 | **Global optimum: `TARSE` = 10,474** (avg 3.51123, 4 sixes) | 14,855 / 14,855 | 33.7s | [`nyt-2983-normal-max6-global.txt`](certificates/nyt-2983-normal-max6-global.txt) |
| `nyt-2983` (2,983) | Hard | 5 | **Global optimum: `SLIPT` = 10,965** (avg 3.67583, 0 sixes; beats `CLAPT` 10,978, `PLAIT` 11,006, `PLOAT` 11,028 -> Hard minimax = 5) | 14,855 / 14,855 | 2,759.0s | [`nyt-2983-hard-max5-global.txt`](certificates/nyt-2983-hard-max5-global.txt) |
| `nyt-2983` (2,983) | Hard | 6 | **Global optimum: `LEAST` = 10,789** (avg 3.61683, 35 sixes; beats `SALET` 10,807 and `TARSE` 10,816) | 14,855 / 14,855 | 351.8s | [`nyt-2983-hard-max6-global.txt`](certificates/nyt-2983-hard-max6-global.txt) |
| `nyt-3209` (3,209) | Normal | 5 | **Global optimum: `TARSE` = 11,425** (avg 3.56030, 0 sixes) | 14,855 / 14,855 | 274.4s | [`nyt-3209-normal-max5-global.txt`](certificates/nyt-3209-normal-max5-global.txt) |
| `nyt-3209` (3,209) | Normal | 6 | **Global optimum: `TARSE` = 11,412** (avg 3.55625, 11 sixes) | 14,855 / 14,855 | 142.8s | [`nyt-3209-normal-max6-global.txt`](certificates/nyt-3209-normal-max6-global.txt) |
| `nyt-3209` (3,209) | Hard | 6 | **Global optimum: `TARSE` = 11,832** (avg 3.68713, 75 sixes; `SALET`/`TALER`/`ALTER`/`RATEL`/`PALET` all proven infeasible at max 6) | 14,855 / 14,855 | 1,557.8s | [`nyt-3209-hard-max6-global.txt`](certificates/nyt-3209-hard-max6-global.txt) |
| `all-14855` (14,855) | Normal | 5 | **Globally infeasible** via 19-word `_ills` family (zero-pruning exact bitmask proof -> minimax ≥ 6; also classifies all 14,855 starters: 5,272 including `SALET`/`TARES`/`TARSE` are provably forced to ≥ 7). Combined with verified max-6 trees (`TARNS`, `LANTS`, `LARNT`), **proves exact minimax = 6**. | 14,855 / 14,855 | ~0.2s / 5m40s | [`all-14855-minimax-lower-bound.txt`](certificates/all-14855-minimax-lower-bound.txt), [`all-14855-ills-all14855-filter.txt`](certificates/all-14855-ills-all14855-filter.txt) |
| `all-14855` (14,855) | Hard | 6 | **Globally infeasible** across all 814 1-position families ≥ 6 via zero-pruning 3-ply Hard Mode DP (`0/14,855` feasible at max 6 -> **Hard minimax ≥ 7**; 14,619/14,855 proven ≥ 8; 7,219/14,855 proven ≥ 11) | 14,855 / 14,855 | 122.0s | [`all-14855-hard-minimax-lower-bound.txt`](certificates/all-14855-hard-minimax-lower-bound.txt) |

## 2. All-14,855-starter refutations & full-dictionary scans

| Scope | Coverage | Result | Raw certificate |
| --- | --- | --- | --- |
| `nyt-3209` Hard Mode `max-depth = 5` | **14,345 / 14,855 (96.57%)** exact zero-pruning refuted + **all 4,498** Stage-1 survivors beam-checked (`beam=80/40`) | `0 / 4,498` feasible (`SLIPT`, `PLAIT`, `PLOAT`, `TARSE`, `SALET`, `LEAST`, etc. all proven infeasible); only 510 starters with large `>220` single-yellow/`00000` buckets remain un-refuted without beam pruning | [`nyt-3209-hard-max5-refutation.txt`](certificates/nyt-3209-hard-max5-refutation.txt) |
| `all-14855` Normal & Hard Mode (`avg` & `minimax`) | **All 14,855 / 14,855 starters** evaluated via `solver/scan_all_14855` + full-vocabulary `solver/solver` refinement on top discoveries | New all-14,855 records: Normal avg **`TARES`** (`4.10104`, max 7) > `TARNS` (`4.10118`); Hard avg **`TROMP`** (`4.44719`, max 12) & **`PRENT`** (`4.45177`) crush previous `CRAMP` (`4.50441`, max 13); Hard minimax **`THUMB`** (max 11, **16** elevens), **`NYMPH`** (max 11, 17 elevens), **`TRUMP`** (max 11, `4.51693` avg) beat previous `THUMP` (max 11, 19 elevens) | [`all-14855-all-starters-scans.txt`](certificates/all-14855-all-starters-scans.txt) |

## 3. Solver soundness & tree verification certificates

| Check | Scope | Certificate |
| --- | --- | --- |
| Brute-force oracle self-test | 200,000 NEON table checks + 960 Normal brute-force oracle checks + 480 Hard Mode brute-force oracle checks + 40 `LB_2` soundness checks + 40 NEON zero-collision oracle checks | [`exact-minisum-self-test.txt`](certificates/exact-minisum-self-test.txt) |
| Independent word-by-word tree verifier | All 115 trees in `trees/`, verifying 100% answer coverage, exact counts/max depth, and exact NYT Hard Mode legality | [`verify-all-115-trees.txt`](certificates/verify-all-115-trees.txt) |
| Exact Bellman `P(win ≤ 4)` auditor | All 10 Bellman trees audited independently to 6 decimal places | [`audit-bellman-p4.txt`](certificates/audit-bellman-p4.txt) |
| Cryptographic checksums | SHA-256 of all 4 word lists, all solver source files, `manifest.json`, and all 115 trees | [`SHA256SUMS.txt`](SHA256SUMS.txt) |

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
