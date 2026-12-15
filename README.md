# wordle-solver

A remake of [Jonathan Olson's Wordle Solver](https://jonathanolson.net/wordle-solver/) built on the 2026 New York Times Wordle dictionary, with **exhaustively proven global optima across all 14,855 starting words**, **strict minimax (guaranteed worst-case win)**, **Greedy (Absurdle)**, and **randomised-adversary luck** decision trees in both Normal and Hard Mode, plus a live in-browser fallback.

- Live page: [https://teoyujie.org/wordle-solver/](https://teoyujie.org/wordle-solver/)
- Exhaustive proof certificates & checksums: [`proofs/PROOF_SUMMARY.md`](proofs/PROOF_SUMMARY.md) · [`proofs/SHA256SUMS.txt`](proofs/SHA256SUMS.txt) · [`solver/reproduce_proofs.sh`](solver/reproduce_proofs.sh)
- Last updated: `2026-12-15` (`2026-12-15T14:29:52Z`) · NYT dictionary snapshot: `2026-06-03`

## How to read the numbers (min, max, lower bound, upper bound)

- **Minimum guesses (single game):** Always **1** if the secret word happens to be your opener.
- **Minimum average guesses:** The lowest average number of guesses across every word in the dictionary (assuming each answer is equally likely), subject to winning every word within the tree's guess cap.
- **Maximum guesses (worst-case guaranteed win):** The fewest guesses that still **guarantees winning against every word in the dictionary** under optimal play — even if an adversary chooses the hardest possible word at every turn.
- **Lower bound (≥):** Mathematically proven impossible to do better — **all 14,855 valid starting words** have been checked and refuted below this value with zero beam pruning.
- **Upper bound (≤):** We built and independently verified (`solver/verify.py`) a complete decision tree covering 100% of the dictionary at this value.
- **Proven global optimum (Lower = Upper across all 14,855 starters):** No starting word or strategy in the entire 14,855-word game can beat this number.
- **Exact for fixed starter only:** Proven optimal *given that specific opening word*, not exhaustively proven across all 14,855 starters.
- **All-14,855-scanned tree (beam upper bound):** All 14,855 valid starters were evaluated, and top discoveries were refined with full-vocabulary beam search; a wider or zero-pruning global search could still improve the average or worst-case depth.

## Summary across all four dictionaries (14,855 valid guesses)

| Dictionary | Rules | Guaranteed win (worst-case max) | Best average (within 6 guesses) | Best average (at min worst-case) | Exhaustive across all 14,855 starters? |
| --- | --- | --- | --- | --- | --- |
| Classic Wordle (`orig-2315`, 2,315 words) | Normal | **5** (0/14,855 win in 4) | **`TARSE` 3.41555** (7,907 · max 6) | **`TARSE` 3.41641** (7,909 · max 5) | **Yes — all 14,855 proven** (max-4 infeas, max-5 & max-6 opt) |
| Classic Wordle (`orig-2315`, 2,315 words) | Hard | **5** (0/14,855 win in 4) | **`SALET` 3.50756** (8,120 · max 6) | **`PALET` 3.54168** (8,199 · max 5) | **Yes — all 14,855 proven** (max-4 infeas, max-5 & max-6 opt) |
| NYT 2026 core (`nyt-2983`, 2,983 words) | Normal | **5** (0/14,855 win in 4) | **`TARSE` 3.51123** (10,474 · max 6) | **`TARSE` 3.51224** (10,477 · max 5) | **Yes — all 14,855 proven** (max-4 infeas, max-5 & max-6 opt) |
| NYT 2026 core (`nyt-2983`, 2,983 words) | Hard | **5** (0/14,855 win in 4) | **`LEAST` 3.61683** (10,789 · max 6) | **`SLIPT` 3.67583** (10,965 · max 5) | **Yes — all 14,855 proven** (max-4 infeas, max-5 `SLIPT` & max-6 `LEAST` opt) |
| NYT 2026 expanded (`nyt-3209`, 3,209 words) | Normal | **5** (0/14,855 win in 4) | **`TARSE` 3.55625** (11,412 · max 6) | **`TARSE` 3.56030** (11,425 · max 5) | **Yes — all 14,855 proven** (max-4 infeas, max-5 & max-6 opt) |
| NYT 2026 expanded (`nyt-3209`, 3,209 words) | Hard | **5 or 6** (≥ 5 proven; 14,345/14,855 refuted at max 5 + 0/4,498 beam-feasible; ≤ 6 verified) | **`TARSE` 3.68713** (11,832 · max 6) | `CLAMP` 3.78062 (12 in 6) | **Yes for max-6 opt (`TARSE` 11,832)** & max-4 infeas; max-5 refuted on 96.6% exact + 100% beam |
| All NYT valid words (`all-14855`, 14,855 words) | Normal | **6** (0/14,855 win in 5) | `TARNS` 4.11882 (max 6) · `TARES` 4.10104 (max 7) | `TARNS` 4.11882 · `LANTS` 4.12992 · `LARNT` 4.14702 (all max 6, 0 sevens) | **Yes for worst-case = 6** (`prove_minimax_bounds.py` + verified max-6 trees); all 14,855 starters scanned for avg (beam upper bounds) |
| All NYT valid words (`all-14855`, 14,855 words) | Hard | **7–11** (**≥ 7 proven**; 0/14,855 win in 6; ≤ 11 verified) | — (**proven impossible in 6**) | `THUMB` 4.59993 (**16** in 11) · `TRUMP` 4.51693 (19 in 11) · `TROMP` **4.44719** (avg, max 12) | **Yes for lower bound ≥ 7** (`prove_hard_lb`, zero pruning); all 14,855 starters scanned for upper bounds |

### Why all 14,855 words always win in 6 in Normal Mode — and why Hard Mode needs ≥ 7

Earlier pages and shortlists only tested average-case starters like `SALET` and `TARES` on `all-14855`, which hit **max 7**. Our zero-pruning exact proofs across **all 14,855 valid guesses** establish the complete picture:

1. **Normal Mode exact minimax = 6 (`solver/prove_minimax_bounds.py`):** The 19-word `_ills` family (`bills, cills, dills, fills, gills, hills, jills, kills, lills, mills, nills, pills, rills, sills, tills, vills, wills, yills, zills`) can be split by at most 5 words per probe (at most 9 in 2 probes, and **no 4 probes cover ≥ 18/19**). Therefore **no starter out of all 14,855 can guarantee winning in ≤ 5 guesses** (exact lower bound = **6**). Furthermore, **5,272 / 14,855** starters — including `SALET`, `TARES`, and `TARSE` — hit only ≤ 2 `_ills` words on Turn 1 and are mathematically forced to **max ≥ 7**. Openers that hit 3–4 `_ills` words on Turn 1 — **`TARNS`** (`4.11882` avg, 445 sixes), **`LANTS`** (`4.12992` avg, 411 sixes), and **`LARNT`** (`4.14702` avg, 370 sixes) — all achieve independently verified **max 6 (zero sevens)** across all 14,855 words.
2. **Hard Mode exact minimax ≥ 7 (`solver/prove_hard_lb.cpp`):** Exact zero-pruning 3-ply multi-step Hard Mode DP across all 814 1-position families of size ≥ 6 proves that **0 / 14,855 starters** can guarantee winning `all-14855` Hard Mode in 6 guesses (`14,850 / 14,855` refuted in 1 ply; all 5 remaining — `abuzz`, `bwazi`, `fezzy`, `jazzy`, `thumb` — refuted in 2–3 plies; `14,619 / 14,855` proven ≥ 8; `7,219 / 14,855` proven ≥ 11). Scanning all 14,855 starters (`solver/scan_all_14855.cpp`) then discovered **`TROMP`** (`4.44719` Hard avg, max 12 — beating shortlist `CRAMP` 4.50441 by 850 guesses) and **`THUMB`** (max 11, **16** elevens — beating shortlist `THUMP` 19 elevens).

## Solvers & proof tools

- **Exact minisum & global proof engine (`solver/exact_minisum.cpp`, Normal & Hard Mode):** C++20 NEON/AVX2 exact branch-and-bound minisum solver. Exhaustively proves global optima across all 14,855 valid starting words (`--global`, both Normal and `--hard`, at `--max-depth 6`, `5`, and `4`), including `d+1` relaxation for Hard Mode and pure-feasibility engines (`is_feasible_d3_fast`, `is_feasible_hard_core`). Powers all **29** exact minisum trees (**11** exhaustively proven global optima across all 14,855 starters).
- **Exact Normal minimax lower-bound prover (`solver/prove_minimax_bounds.py`):** Standalone zero-pruning meet-in-the-middle bitmask proof across all 14,855 guesses that `all-14855` Normal Mode requires ≥ 6 guesses and classifies all 14,855 starters on `_ills`.
- **Exact Hard Mode minimax lower-bound prover (`solver/prove_hard_lb.cpp`):** C++20 zero-pruning exact multi-step DP across all 814 1-position families ≥ 6 and all 14,855 starters, proving `all-14855` Hard Mode minimax ≥ 7.
- **Exhaustive all-14,855 starter scanner (`solver/scan_all_14855.cpp`), beam/minimax solver (`solver/solver.cpp`), and exact Bellman `P(win ≤ 4)` (`solver/bellman_p4.cpp`):** Scans all 14,855 starters on `all-14855` and builds verified strict minimax, Greedy Absurdle, randomised-adversary luck, and 14,855-word trees. All 10 Bellman `P(win ≤ 4)` trees are audited to 6 decimal places by `solver/audit_p4.py`.

## Verified tree benchmarks (115 trees)

All **115** trees in `trees/` are independently verified word-by-word by `solver/verify.py`, including exact NYT Hard Mode legality (green letters stay fixed; every green and yellow letter appears at least as many times in all later guesses).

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
| Hard avg (max 6) | `TARSE` | 11,832 | 3.68713 | 6 | 75 in 6 (0 sevens) | **Proven global optimum (all 14,855 starters)** |
| Hard avg (max 6) | `RANTS` | 11,908 | 3.71081 | 6 | 72 in 6 (0 sevens) | Exact for fixed starter |
| Hard avg (max 6) | `PLAIT` | 11,910 | 3.71144 | 6 | 63 in 6 (0 sevens) | Exact for fixed starter |
| Hard avg (max 6) | `CRAMP` | 12,052 | 3.75569 | 6 | 51 in 6 (0 sevens) | Exact for fixed starter |
| Hard minimax | `CLAMP` | 12,132 | 3.78062 | 6 | 12 in 6 (0 sevens) | Verified tree (minimax beam; 14,345/14,855 refuted at max 5) |
| Hard minimax | `CRAMP` | 12,143 | 3.78404 | 6 | 20 in 6 (0 sevens) | Verified tree (minimax beam) |
| Hard minimax | `TRAMP` | 12,073 | 3.76223 | 6 | 20 in 6 (0 sevens) | Verified tree (minimax beam) |
| Hard minimax | `RANTS` | 11,960 | 3.72702 | 6 | 26 in 6 (0 sevens) | Verified tree (minimax beam) |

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
| Hard max-5 (min avg) | `SLIPT` | 10,965 | 3.67583 | 5 | 354 in 5 (0 sixes) | **Proven global max-5 Hard optimum (all 14,855 starters)** |
| Hard max-5 (guaranteed 5) | `PLOAT` | 11,028 | 3.69695 | 5 | 390 in 5 (0 sixes) | Exact for fixed starter |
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
| Normal minimax (guaranteed 6!) | `TARNS` | 61,185 | 4.11882 | **6** | 445 in 6 (0 sevens) | **Max = 6 proven exact across all 14,855**; avg is beam upper bound |
| Normal minimax (guaranteed 6!) | `LANTS` | 61,350 | 4.12992 | **6** | 411 in 6 (0 sevens) | **Max = 6 proven exact across all 14,855**; avg is beam upper bound |
| Normal minimax (guaranteed 6!) | `LARNT` | 61,604 | 4.14702 | **6** | 370 in 6 (0 sevens) | **Max = 6 proven exact across all 14,855**; avg is beam upper bound |
| Normal avg (unconstrained) | `TARES` | 60,921 | 4.10104 | 7 | 19 in 7 | All-14,855-scanned beam upper bound (`TARES` proven forced to max ≥ 7) |
| Normal avg (unconstrained) | `TARNS` | 60,923 | 4.10118 | 7 | 15 in 7 | All-14,855-scanned beam upper bound |
| Normal avg (unconstrained) | `SALET` | 61,077 | 4.11154 | 7 | 4 in 7 | Verified tree (`SALET` proven forced to max ≥ 7) |
| Normal avg (unconstrained) | `SLATE` | 61,310 | 4.12723 | 7 | 6 in 7 | Verified tree |
| Normal avg (unconstrained) | `TARSE` | 61,487 | 4.13915 | 8 | 1 in 8 | Verified tree (`TARSE` proven forced to max ≥ 7) |
| Normal avg (unconstrained) | `TRACE` | 61,728 | 4.15537 | 7 | 9 in 7 | Verified tree |
| Hard avg | `TROMP` | 66,063 | 4.44719 | 12 | 2 in 12 | All-14,855-scanned beam upper bound (beats `CRAMP` by 850 guesses) |
| Hard avg | `PRENT` | 66,131 | 4.45177 | 15 | 1 in 15 | All-14,855-scanned beam upper bound |
| Hard avg | `CRAMP` | 66,913 | 4.50441 | 13 | 1 in 13 | Verified tree (previous shortlist best) |
| Hard avg | `CHOMP` | 67,858 | 4.56802 | 12 | 3 in 12 | Verified tree |
| Hard minimax | `THUMB` | 68,332 | 4.59993 | **11** | **16** in 11 | All-14,855-scanned beam upper bound (**Hard minimax proven ≥ 7**) |
| Hard minimax | `NYMPH` | 68,576 | 4.61636 | **11** | 17 in 11 | All-14,855-scanned beam upper bound |
| Hard minimax | `TRUMP` | 67,099 | 4.51693 | **11** | 19 in 11 | All-14,855-scanned beam upper bound (fastest max-11 Hard avg) |
| Hard minimax | `THUMP` | 68,015 | 4.57859 | **11** | 19 in 11 | Verified tree (previous shortlist best) |
| Hard minimax | `CHOMP` | 68,213 | 4.59192 | **11** | 19 in 11 | Verified tree |

## Rebuild and reproduce proofs

```sh
make all
make trees
make verify
```

To verify the published checksums and reproduce every exhaustive 14,855-starter proof from source (see [`proofs/PROOF_SUMMARY.md`](proofs/PROOF_SUMMARY.md) for all 21 raw certificates):

```sh
# Verify SHA-256 hashes of all word lists, solver sources, and 115 trees
shasum -a 256 -c proofs/SHA256SUMS.txt

# Zero-pruning exact all-14,855 lower-bound proofs on all-14855 Normal (>= 6) & Hard (>= 7)
python3 solver/prove_minimax_bounds.py
./solver/prove_hard_lb --words data/words-all-14855.txt --min-fam 6 --two-ply-target 9

# Reproduce every exhaustive all-14,855-starter proof from scratch (~95 min on Apple M5)
./solver/reproduce_proofs.sh
```
