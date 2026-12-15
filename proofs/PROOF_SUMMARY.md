# Exhaustive All-14,855-Starter Proof Certificates

This directory records the machine-verifiable proof transcripts, brute-force oracle self-tests, independent tree verifications, and cryptographic checksums showing that every global optimality and worst-case lower-bound claim in this repository was checked exhaustively across **all 14,855 valid NYT starting words** (not a shortlist).

- **Date:** `2026-12-15` (`2026-12-15T07:44:57Z`)
- **NYT dictionary snapshot:** `2026-06-03`
- **Hardware / compiler:** Apple M5 (10 cores), `clang++ -O3 -flto -std=c++20`
- **Checksums:** [`SHA256SUMS.txt`](SHA256SUMS.txt) binds all 4 input word lists, solver source files, `trees/manifest.json`, and all 108 verified decision trees.
- **Reproduce everything from source:** Run [`../solver/reproduce_proofs.sh`](../solver/reproduce_proofs.sh).

## 1. Exhaustive all-14,855-starter theorems

Every row below checked **all 14,855 valid NYT starting words** with mathematically sound branch-and-bound lower bounds (audited against exact brute-force search in [`exact-minisum-self-test.txt`](certificates/exact-minisum-self-test.txt)) or zero-pruning exact bitmask meet-in-the-middle ([`prove_minimax_bounds.py`](../solver/prove_minimax_bounds.py)).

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
| `nyt-2983` (2,983) | Hard | 6 | **Global optimum: `LEAST` = 10,789** (avg 3.61683, 35 sixes; beats `SALET` 10,807 and `TARSE` 10,816) | 14,855 / 14,855 | 351.8s | [`nyt-2983-hard-max6-global.txt`](certificates/nyt-2983-hard-max6-global.txt) |
| `nyt-3209` (3,209) | Normal | 5 | **Global optimum: `TARSE` = 11,425** (avg 3.56030, 0 sixes) | 14,855 / 14,855 | 274.4s | [`nyt-3209-normal-max5-global.txt`](certificates/nyt-3209-normal-max5-global.txt) |
| `nyt-3209` (3,209) | Normal | 6 | **Global optimum: `TARSE` = 11,412** (avg 3.55625, 11 sixes) | 14,855 / 14,855 | 142.8s | [`nyt-3209-normal-max6-global.txt`](certificates/nyt-3209-normal-max6-global.txt) |
| `all-14855` (14,855) | Normal | 5 | **Globally infeasible** via 19-word `_ills` family (zero-pruning exact bitmask proof -> minimax ≥ 6; also proves `SALET` and `TARES` are forced to ≥ 7). Combined with verified max-6 trees (`TARNS`, `LANTS`, `LARNT`), **proves exact minimax = 6**. | 14,855 / 14,855 | ~0.2s | [`all-14855-minimax-lower-bound.txt`](certificates/all-14855-minimax-lower-bound.txt) |

### Additional exact minimax theorem
- **`nyt-2983` Hard Mode exact minimax = 5:** Lower bound ≥ 5 follows from [`nyt-2983-normal-max4-infeas.txt`](certificates/nyt-2983-normal-max4-infeas.txt) (Hard Mode is strictly more restricted than Normal Mode). Upper bound ≤ 5 is witnessed by the independently verified exact Hard Mode tree [`trees/nyt-2983.adv-hard.ploat.json`](../trees/nyt-2983.adv-hard.ploat.json) (`PLOAT`, total 11,028, avg 3.69695, max 5, zero sixes).

## 2. Solver soundness & tree verification certificates

| Check | Scope | Certificate |
| --- | --- | --- |
| Brute-force oracle self-test | 200,000 NEON table checks + 960 Normal brute-force oracle checks + 480 Hard Mode brute-force oracle checks + 40 `LB_2` soundness checks + 40 NEON zero-collision oracle checks | [`exact-minisum-self-test.txt`](certificates/exact-minisum-self-test.txt) |
| Independent word-by-word tree verifier | All 108 trees in `trees/`, verifying 100% answer coverage, exact counts/max depth, and exact NYT Hard Mode legality | [`verify-all-108-trees.txt`](certificates/verify-all-108-trees.txt) |
| Exact Bellman `P(win ≤ 4)` auditor | All 10 Bellman trees audited independently to 6 decimal places | [`audit-bellman-p4.txt`](certificates/audit-bellman-p4.txt) |
| Cryptographic checksums | SHA-256 of all 4 word lists, solver source files, `manifest.json`, and all 108 trees | [`SHA256SUMS.txt`](SHA256SUMS.txt) |

## 3. What is *not* exhaustively proven across all 14,855 starters

For complete transparency, the following entries are verified upper bounds or fixed-starter exact optima, **not** exhaustive all-14,855-starter global proofs:

- **`nyt-3209` Hard Mode (`max-depth = 6` and `max-depth = 5`):** Lower bound ≥ 5 is proven (via `nyt-2983 ⊂ nyt-3209`); `TARSE` (11,832, max 6) is exact for the fixed starter `TARSE`, and `CLAMP` (12 in 6) is a verified minimax beam tree, but all 14,855 starters have not been exhaustively refuted in Hard Mode on `nyt-3209` due to `-ED` branching.
- **`nyt-2983` Hard Mode (`max-depth = 5` average):** Worst-case max = 5 is proven exact across all 14,855 starters, and `PLOAT` (11,028) is exact for `PLOAT`, but another starter could achieve a lower max-5 Hard Mode average on `nyt-2983`.
- **`all-14855` Normal Mode average & depth-6 leaf count:** Worst-case max = 6 is proven exact across all 14,855 starters, while `TARNS` (4.11882 max 6 / 4.10562 max 7), `LANTS` (4.12992 max 6), and `LARNT` (4.14702 max 6, 370 sixes) are verified tree upper bounds.
- **`all-14855` Hard Mode:** `THUMP` (max 11, 19 in 11) and `CRAMP` (4.50441 avg) are verified beam upper bounds.

## 4. Verify locally in seconds

```sh
# 1. Verify cryptographic hashes of word lists, solver source, and all 108 trees
shasum -a 256 -c proofs/SHA256SUMS.txt

# 2. Verify every one of the 108 decision trees word-by-word (incl. Hard Mode legality)
python3 solver/verify.py

# 3. Reproduce the zero-pruning all-14,855 lower-bound proof on all-14855 Normal Mode (~0.2s)
python3 solver/prove_minimax_bounds.py

# 4. Run the brute-force oracle self-test on exact_minisum (~1s)
make solver/exact_minisum
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-orig-2315.txt --self-test

# 5. Re-run every exhaustive all-14,855-starter global proof (~18 min on Apple M5)
./solver/reproduce_proofs.sh
```
