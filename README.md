# wordle-solver

A remake of [Jonathan Olson's Wordle Solver](https://jonathanolson.net/wordle-solver/) built on the 2026 New York Times Wordle dictionary, with **exhaustively proven global optima across all 14,855 starting words**, **strict minimax (guaranteed worst-case win)**, **Greedy (Absurdle)**, and **randomised-adversary luck** decision trees in both Normal and Hard Mode, plus a live in-browser fallback.

- Live page: [https://teoyujie.org/wordle-solver/](https://teoyujie.org/wordle-solver/)
- Exhaustive proof certificates & checksums: [`proofs/PROOF_SUMMARY.md`](proofs/PROOF_SUMMARY.md) · [`proofs/SHA256SUMS.txt`](proofs/SHA256SUMS.txt) · [`solver/reproduce_proofs.sh`](solver/reproduce_proofs.sh)
- Last updated: `2026-12-15` (`2026-12-15T07:44:57Z`) · NYT dictionary snapshot: `2026-06-03`

## How to read the numbers (min, max, lower bound, upper bound)

- **Minimum guesses (single game):** Always **1** if the secret word happens to be your opener.
- **Minimum average guesses:** The lowest average number of guesses across every word in the dictionary (assuming each answer is equally likely), subject to winning every word within the tree's guess cap.
- **Maximum guesses (worst-case guaranteed win):** The fewest guesses that still **guarantees winning against every word in the dictionary** under optimal play — even if an adversary chooses the hardest possible word at every turn.
- **Lower bound (≥):** Mathematically proven impossible to do better — **all 14,855 valid starting words** have been checked and refuted below this value.
- **Upper bound (≤):** We built and independently verified (`solver/verify.py`) a complete decision tree covering 100% of the dictionary at this value.
- **Proven global optimum (Lower = Upper across all 14,855 starters):** No starting word or strategy in the entire 14,855-word game can beat this number.
- **Exact for fixed starter only:** Proven optimal *given that specific opening word*, not exhaustively proven across all 14,855 starters.
- **Verified tree (upper bound, beam search):** A complete, word-by-word verified tree built with beam-bounded search; a wider or exhaustive search could still find a lower average or fewer worst-case leaves.

## Summary across all four dictionaries (14,855 valid guesses)

| Dictionary | Rules | Guaranteed win (worst-case max) | Best average (within 6 guesses) | Best average (at min worst-case) | Exhaustive across all 14,855 starters? |
| --- | --- | --- | --- | --- | --- |
| Classic Wordle (`orig-2315`, 2,315 words) | Normal | **5** (0/14,855 win in 4) | **`TARSE` 3.41555** (7,907 · max 6) | **`TARSE` 3.41641** (7,909 · max 5) | **Yes — all 14,855 proven** (max-4 infeas, max-5 & max-6 opt) |
| Classic Wordle (`orig-2315`, 2,315 words) | Hard | **5** (0/14,855 win in 4) | **`SALET` 3.50756** (8,120 · max 6) | **`PALET` 3.54168** (8,199 · max 5) | **Yes — all 14,855 proven** (max-4 infeas, max-5 & max-6 opt) |
| NYT 2026 core (`nyt-2983`, 2,983 words) | Normal | **5** (0/14,855 win in 4) | **`TARSE` 3.51123** (10,474 · max 6) | **`TARSE` 3.51224** (10,477 · max 5) | **Yes — all 14,855 proven** (max-4 infeas, max-5 & max-6 opt) |
| NYT 2026 core (`nyt-2983`, 2,983 words) | Hard | **5** (0/14,855 win in 4) | **`LEAST` 3.61683** (10,789 · max 6) | `PLOAT` 3.69695 (11,028 · max 5) | **Yes** for max-4 infeas & max-6 opt (`LEAST`); `PLOAT` max-5 is fixed-starter exact |
| NYT 2026 expanded (`nyt-3209`, 3,209 words) | Normal | **5** (0/14,855 win in 4) | **`TARSE` 3.55625** (11,412 · max 6) | **`TARSE` 3.56030** (11,425 · max 5) | **Yes — all 14,855 proven** (max-4 infeas, max-5 & max-6 opt) |
| NYT 2026 expanded (`nyt-3209`, 3,209 words) | Hard | **5 or 6** (≥ 5 proven; ≤ 6 verified) | `TARSE` 3.68713 (11,832 · max 6) | `CLAMP` 3.78062 (12 in 6) | **No** (max-4 infeas proven via `nyt-2983 ⊂ nyt-3209`; `TARSE` max-6 is fixed-starter exact) |
| All NYT valid words (`all-14855`, 14,855 words) | Normal | **6** (0/14,855 win in 5) | `TARNS` 4.11882 (max 6) · `TARNS` 4.10562 (max 7) | `TARNS` 4.11882 · `LANTS` 4.12992 · `LARNT` 4.14702 (all max 6, 0 sevens) | **Yes for worst-case = 6** (`solver/prove_minimax_bounds.py` + verified max-6 trees); **No for average** (upper bounds) |
| All NYT valid words (`all-14855`, 14,855 words) | Hard | **≤ 11** (verified upper bound) | — (cannot win in 6) | `THUMP` 4.57859 (19 in 11) | **No** (verified beam upper bound) |

### Why all 14,855 words always win in 6 (and why `SALET` / `TARES` needed 7)

Earlier pages and shortlists only tested average-case starters like `SALET` and `TARES` on `all-14855`, which hit **max 7**. Our zero-pruning exact proof (`solver/prove_minimax_bounds.py`) explains why across **all 14,855 valid guesses**:

1. The 19-word `_ills` family (`bills, cills, dills, fills, gills, hills, jills, kills, lills, mills, nills, pills, rills, sills, tills, vills, wills, yills, zills`) can be split by at most 5 words per probe (at most 9 in 2 probes, and **no 4 probes cover ≥ 18/19**). Therefore **no starter out of all 14,855 can guarantee winning in ≤ 5 guesses** (exact lower bound = **6**).
2. Both `SALET` and `TARES` hit only 2 of the 19 `_ills` words on Turn 1, leaving **17** in a single bucket (`salet:10200` and `tares:00002`), and no 4 subsequent probes cover 16 of those 17. Both `SALET` and `TARES` are therefore **mathematically forced to max ≥ 7**.
3. Openers that hit 3–4 of `_ills` on Turn 1 — **`TARNS`** (`4.11882` avg, 445 sixes), **`LANTS`** (`4.12992` avg, 411 sixes), and **`LARNT`** (`4.14702` avg, 370 sixes) — all achieve independently verified **max 6 (zero sevens)** across all 14,855 words, proving **exact minimax = 6** for `all-14855` Normal Mode.

## Solvers & proof tools

- **Exact minisum & global proof engine (`solver/exact_minisum.cpp`, Normal & Hard Mode):** C++20 NEON/AVX2 exact branch-and-bound minisum solver. Exhaustively proves global optima across all 14,855 valid starting words (`--global`, both Normal and `--hard`, at `--max-depth 6`, `5`, and `4`), including a NEON-accelerated pure-feasibility engine (`is_feasible_d3_fast`) that proves `0/14,855` starters can solve `orig-2315`, `nyt-2983`, or `nyt-3209` in 4 guesses. Powers all 28 exact minisum trees (9 exhaustively proven global optima across all 14,855 starters).
- **Exact minimax lower-bound prover (`solver/prove_minimax_bounds.py`):** Standalone zero-pruning exact meet-in-the-middle bitmask proof across all 14,855 guesses that `all-14855` Normal Mode requires at least 6 guesses and that `SALET`/`TARES` are forced to ≥ 7.
- **Minimax, Greedy & stochastic solver (`solver/solver.cpp`) and exact Bellman `P(win ≤ 4)` (`solver/bellman_p4.cpp`):** Builds strict minimax, Greedy Absurdle, randomised-adversary luck, and 14,855-word trees. All 10 Bellman `P(win ≤ 4)` trees are audited to 6 decimal places by `solver/audit_p4.py`.

## Verified tree benchmarks (108 trees)

All **108** trees in `trees/` are independently verified word-by-word by `solver/verify.py`, including exact NYT Hard Mode legality (green letters stay fixed; every green and yellow letter appears at least as many times in all later guesses).

### NYT 2026 expanded (`nyt-3209`, 3,209 answers, 14,855 guesses)

| Category | Starter | Total | Avg guesses | Max | Worst-case words | Proof status |
| --- | --- | ---: | ---: | ---: | --- | --- |
| Normal avg (max 6) | `TARSE` | 11,412 | 3.55625 | 6 | 11 in 6 | **Proven global optimum (all 14,855 starters)** |
| Normal avg (max 6) | `SALET` | 11,433 | 3.56279 | 6 | 8 in 6 | Exact for fixed starter |
| Normal avg (max 6) | `CARET` | 11,439 | 3.56466 | 6 | 13 in 6 | Exact for fixed starter |
| Normal avg (max 6) | `TRACE` | 11,472 | 3.57495 | 6 | 17 in 6 | Exact for fixed starter |
| Normal avg (max 6) | `SLATE` | 11,477 | 3.57650 | 6 | 20 in 6 | Exact for fixed starter |
| Normal avg (max 6) | `CRANE` | 11,491 | 3.58087 | 6 | 17 in 6 | Exact for fixed starter |
| Normal max-5 (min avg) | `TARSE` | 11,425 | 3.56030 | 5 | 238 in 5 (0 sixes) | **Proven global max-5 avg optimum (all 14,855 starters)** |
| Normal max-5 (min leaves) | `RATED` | 11,573 | 3.60642 | 5 | 106 in 5 (0 sixes) | Verified tree (minimax beam; max=5 proven exact) |
| Normal max-5 (min leaves) | `RATEL` | 11,551 | 3.59956 | 5 | 107 in 5 (0 sixes) | Verified tree (minimax beam; max=5 proven exact) |
| Normal max-5 (min leaves) | `TALER` | 11,555 | 3.60081 | 5 | 110 in 5 (0 sixes) | Verified tree (minimax beam; max=5 proven exact) |
| Normal max-5 (min leaves) | `ALTER` | 11,579 | 3.60829 | 5 | 111 in 5 (0 sixes) | Verified tree (minimax beam; max=5 proven exact) |
| Normal max-5 (min leaves) | `CARET` | 11,501 | 3.58398 | 5 | 126 in 5 (0 sixes) | Verified tree (minimax beam; max=5 proven exact) |
| Normal max-5 (min leaves) | `SALET` | 11,485 | 3.57900 | 5 | 139 in 5 (0 sixes) | Verified tree (minimax beam; max=5 proven exact) |
| Hard avg (max 6) | `TARSE` | 11,832 | 3.68713 | 6 | 75 in 6 (0 sevens) | Exact for fixed starter (not globally proven) |
| Hard avg (max 6) | `RANTS` | 11,908 | 3.71081 | 6 | 72 in 6 (0 sevens) | Exact for fixed starter |
| Hard avg (max 6) | `PLAIT` | 11,910 | 3.71144 | 6 | 63 in 6 (0 sevens) | Exact for fixed starter |
| Hard avg (max 6) | `CRAMP` | 12,052 | 3.75569 | 6 | 51 in 6 (0 sevens) | Exact for fixed starter |
| Hard minimax | `CLAMP` | 12,132 | 3.78062 | 6 | 12 in 6 (0 sevens) | Verified tree (minimax beam; upper bound) |
| Hard minimax | `CRAMP` | 12,143 | 3.78404 | 6 | 20 in 6 (0 sevens) | Verified tree (minimax beam; upper bound) |
| Hard minimax | `TRAMP` | 12,073 | 3.76223 | 6 | 20 in 6 (0 sevens) | Verified tree (minimax beam; upper bound) |
| Hard minimax | `RANTS` | 11,960 | 3.72702 | 6 | 26 in 6 (0 sevens) | Verified tree (minimax beam; upper bound) |

Note: `SALET`, `TALER`, `ALTER`, `RATEL`, `PALET`, and `TALES` are all proven infeasible within 6 guesses in Hard Mode on `nyt-3209` due to `-ED` past-tense families.

### NYT 2026 core (`nyt-2983`, 2,983 answers without `-ED`, 14,855 guesses)

| Category | Starter | Total | Avg guesses | Max | Worst-case words | Proof status |
| --- | --- | ---: | ---: | ---: | --- | --- |
| Normal avg (max 6) | `TARSE` | 10,474 | 3.51123 | 6 | 4 in 6 | **Proven global optimum (all 14,855 starters)** |
| Normal avg (max 6) | `SALET` | 10,504 | 3.52129 | 6 | 2 in 6 | Exact for fixed starter |
| Normal avg (max 6) | `SLATE` | 10,504 | 3.52129 | 6 | 7 in 6 | Exact for fixed starter |
| Normal avg (max 6) | `TRACE` | 10,515 | 3.52497 | 6 | 11 in 6 | Exact for fixed starter |
| Normal max-5 (min avg) | `TARSE` | 10,477 | 3.51224 | 5 | 167 in 5 (0 sixes) | **Proven global max-5 avg optimum (all 14,855 starters)** |
| Normal max-5 (min leaves) | `RATED` | 10,691 | 3.58398 | 5 | 64 in 5 (0 sixes) | Verified tree (minimax beam; max=5 proven exact) |
| Normal max-5 (min leaves) | `RATEL` | 10,653 | 3.57124 | 5 | 71 in 5 (0 sixes) | Verified tree (minimax beam; max=5 proven exact) |
| Normal max-5 (min leaves) | `SALET` | 10,555 | 3.53838 | 5 | 81 in 5 (0 sixes) | Verified tree (minimax beam; max=5 proven exact) |
| Hard avg (max 6) | `LEAST` | 10,789 | 3.61683 | 6 | 35 in 6 (0 sevens) | **Proven global optimum (all 14,855 starters)** |
| Hard avg (max 6) | `SALET` | 10,807 | 3.62286 | 6 | 35 in 6 (0 sevens) | Exact for fixed starter |
| Hard avg (max 6) | `TARSE` | 10,816 | 3.62588 | 6 | 47 in 6 (0 sevens) | Exact for fixed starter |
| Hard avg (max 6) | `CRAMP` | 11,052 | 3.70499 | 6 | 37 in 6 (0 sevens) | Exact for fixed starter |
| Hard max-5 (guaranteed 5!) | `PLOAT` | 11,028 | 3.69695 | 5 | 390 in 5 (0 sixes) | **Exact for fixed starter (proves Hard minimax = 5!)** |
| Hard minimax (max 6) | `SCAMP` | 11,169 | 3.74422 | 6 | 2 in 6 (0 sevens) | Verified tree (minimax beam) |
| Hard minimax (max 6) | `CLAMP` | 11,077 | 3.71338 | 6 | 4 in 6 (0 sevens) | Verified tree (minimax beam) |
| Hard minimax (max 6) | `CHOMP` | 11,342 | 3.80221 | 6 | 5 in 6 (0 sevens) | Verified tree (minimax beam) |
| Hard minimax (max 6) | `PLAIT` | 10,971 | 3.67784 | 6 | 6 in 6 (0 sevens) | Verified tree (minimax beam) |

### Classic Wordle (`orig-2315`, 2,315 Josh Wardle answers, 14,855 guesses)

| Category | Starter | Total | Avg guesses | Max | Worst-case words | Proof status |
| --- | --- | ---: | ---: | ---: | --- | --- |
| Normal avg (max 6) | `TARSE` | 7,907 | 3.41555 | 6 | 1 in 6 | **Proven global optimum (all 14,855 starters)** |
| Normal max-5 (min avg) | `TARSE` | 7,909 | 3.41641 | 5 | 69 in 5 (0 sixes) | **Proven global max-5 avg optimum (all 14,855 starters)** |
| Normal avg (max 6) | `SALET` | 7,917 | 3.41987 | 5 | 78 in 5 (0 sixes) | Exact for fixed starter |
| Normal avg (max 6) | `SLATE` | 7,922 | 3.42203 | 6 | 4 in 6 | Exact for fixed starter |
| Hard avg (max 6) | `SALET` | 8,120 | 3.50756 | 6 | 15 in 6 (0 sevens) | **Proven global optimum (all 14,855 starters)** |
| Hard avg (max 6) | `TARSE` | 8,144 | 3.51793 | 6 | 18 in 6 (0 sevens) | Exact for fixed starter |
| Hard max-5 (min avg) | `PALET` | 8,199 | 3.54168 | 5 | 173 in 5 (0 sixes) | **Proven global max-5 Hard optimum (all 14,855 starters)** |

### All NYT valid words (`all-14855`, 14,855 answers, 14,855 guesses)

| Category | Starter | Total | Avg guesses | Max | Worst-case words | Proof status |
| --- | --- | ---: | ---: | ---: | --- | --- |
| Normal minimax (guaranteed 6!) | `TARNS` | 61,185 | 4.11882 | **6** | 445 in 6 (0 sevens) | **Max = 6 proven exact across all 14,855**; avg is upper bound |
| Normal minimax (guaranteed 6!) | `LANTS` | 61,350 | 4.12992 | **6** | 411 in 6 (0 sevens) | **Max = 6 proven exact across all 14,855**; avg is upper bound |
| Normal minimax (guaranteed 6!) | `LARNT` | 61,604 | 4.14702 | **6** | 370 in 6 (0 sevens) | **Max = 6 proven exact across all 14,855**; avg is upper bound |
| Normal avg (unconstrained) | `TARNS` | 60,989 | 4.10562 | 7 | 5 in 7 | Verified tree (upper bound, not exhaustive) |
| Normal avg (unconstrained) | `SALET` | 61,077 | 4.11154 | 7 | 4 in 7 | Verified tree (upper bound; `SALET` proven forced to max ≥ 7) |
| Normal avg (unconstrained) | `SLATE` | 61,310 | 4.12723 | 7 | 6 in 7 | Verified tree (upper bound) |
| Normal avg (unconstrained) | `TARSE` | 61,487 | 4.13915 | 8 | 1 in 8 | Verified tree (upper bound) |
| Normal avg (unconstrained) | `TRACE` | 61,728 | 4.15537 | 7 | 9 in 7 | Verified tree (upper bound) |
| Hard avg | `CRAMP` | 66,913 | 4.50441 | 13 | 1 in 13 | Verified tree (upper bound) |
| Hard minimax | `THUMP` | 68,015 | 4.57859 | 11 | 19 in 11 | Verified tree (upper bound) |
| Hard minimax | `CHOMP` | 68,213 | 4.59192 | 11 | 19 in 11 | Verified tree (upper bound) |

## Rebuild and reproduce proofs

```sh
make all
make trees
make verify
```

To verify the published checksums and reproduce every exhaustive 14,855-starter proof from source (see [`proofs/PROOF_SUMMARY.md`](proofs/PROOF_SUMMARY.md) for all 15 raw certificates):

```sh
# Verify SHA-256 hashes of all word lists, solver sources, and 108 trees
shasum -a 256 -c proofs/SHA256SUMS.txt

# Zero-pruning exact lower bound = 6 across all 14,855 starters on all-14855 Normal Mode (~0.2s)
python3 solver/prove_minimax_bounds.py

# Reproduce every exhaustive all-14,855-starter proof from scratch (~18 min on Apple M5)
./solver/reproduce_proofs.sh
```
