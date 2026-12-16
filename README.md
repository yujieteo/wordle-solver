# wordle-solver

A remake of [Jonathan Olson's Wordle Solver](https://jonathanolson.net/wordle-solver/) built on the 2026 New York Times Wordle dictionary, with **exhaustively proven global optima and zero-pruning lower bounds across all 14,855 starting words**, **strict minimax (guaranteed worst-case win)**, **Greedy (Absurdle)**, and **randomised-adversary luck** decision trees in both Normal and Hard Mode, plus a live in-browser fallback.

- Live page: [https://teoyujie.org/wordle-solver/](https://teoyujie.org/wordle-solver/)
- Exhaustive proof certificates & checksums: [`proofs/PROOF_SUMMARY.md`](proofs/PROOF_SUMMARY.md) · [`proofs/SHA256SUMS.txt`](proofs/SHA256SUMS.txt) · [`solver/reproduce_proofs.sh`](solver/reproduce_proofs.sh)
- Last updated: `2026-12-16` (`2026-12-16T00:32:20Z`) · NYT dictionary snapshot: `2026-06-03`

## How to read the tables

- **Lower bound vs. Upper bound:** Every **lower bound** is mathematically proven across *all 14,855 valid starters* with zero beam pruning (impossible for any valid Wordle strategy to beat). Every **upper bound** is achieved by a complete decision tree independently verified word-by-word (`solver/verify.py`). Whenever **lower bound = upper bound**, the answer is **proven exact**.
- **Avg & Total:** Mean guesses and total guesses across every word in the dictionary (assuming uniform answers; in a single lucky game, the minimum is always **1**).
- **Max & Words at max:** The worst-case guess count guaranteed to win every word in the dictionary, and how many words take that many guesses.
- **Status labels:**
  - **Proven exact:** Both lower and upper bounds match across all 14,855 starters (zero pruning).
  - **Exact (starter):** Proven optimal for that fixed opening word only.
  - **Max proven; beam:** Worst-case `Max` is proven globally exact across all 14,855 starters; `Avg` and `Words at max` come from a verified tree.
  - **Verified upper bound:** Complete verified decision tree (100% coverage and exact Hard Mode legality checked) whose global lower bound is proven in the summary table.

## Summary across all four dictionaries (14,855 valid guesses)

| Dictionary | Mode | Max lower bound | Max upper bound | Avg lower bound | Avg upper bound | Best starter | Status |
| --- | --- | ---: | ---: | ---: | ---: | --- | --- |
| Classic (2,315) | Normal | 5 | 5 | 3.41555 | 3.41555 | `TARSE` | Proven exact |
| Classic (2,315) | Hard | 5 | 5 | 3.50756 | 3.50756 | `SALET` | Proven exact |
| NYT core (2,983) | Normal | 5 | 5 | 3.51123 | 3.51123 | `TARSE` | Proven exact |
| NYT core (2,983) | Hard | 5 | 5 | 3.61683 | 3.61683 | `LEAST` | Proven exact |
| NYT expanded (3,209) | Normal | 5 | 5 | 3.55625 | 3.55625 | `TARSE` | Proven exact |
| NYT expanded (3,209) | Hard | 6 | 6 | 3.68713 | 3.68713 | `TARSE` | Proven exact |
| All NYT (14,855) | Normal | 6 | 6 | 3.75160 | 4.10104 | `TARES` | Max proven; avg bounded |
| All NYT (14,855) | Hard | 7 | 9 | 3.80828 | 4.44719 | `TROMP` | Both bounds proven |

- **Curated dictionaries (rows 1–6):** All six are **100% proven exact** across all 14,855 starters on both worst-case max and best average (within 6 guesses), including `NYT expanded (3,209)` Hard Mode (`0 / 14,855` starters win in 5 -> exact max = **6**; `TARSE` = 11,832 / 3.68713 proven globally optimal at ≤ 6).
- **All NYT (14,855) Normal:** Exact minimax = **6** (`solver/prove_minimax_bounds.py` proves `0/14,855` starters win in 5 via the 19-word `_ills` family; 5,272/14,855 starters including `SALET`, `TARES`, and `TARSE` are forced to ≥ 7). Guaranteed max-6 trees: `TARNS` (4.11882), `LANTS` (4.12992), and `LARNT` (4.14702, fewest sixes: 370). Unconstrained average is proven in **[3.75160, 4.10104]** (`solver/prove_avg_lb` proves `total ≥ 55,730` across all 14,855 starters; verified `TARES` = `60,921`, max 7).
- **All NYT (14,855) Hard:** Worst-case max is proven in **[7, 9]** (`solver/prove_hard_lb` proves `0/14,855` win in 6 across all 814 families ≥ 6, with `14,615/14,855` proven ≥ 8 and `7,219/14,855` proven ≥ 11; trap-aware `solver/solver` produces verified max-9 trees for `CLAMP` 379 nines, `TRUMP` 410 nines, and `CHOMP` 469 nines). Average is proven in **[3.80828, 4.44719]** (`solver/prove_avg_lb --hard` proves `total ≥ 56,572` across all 14,855 starters; verified `TROMP` = `66,063`, max 12).

## Solvers & proof tools

- **Exact minisum & global proof engine (`solver/exact_minisum.cpp`, Normal & Hard Mode):** C++20 NEON/AVX2 exact branch-and-bound minisum and pure-feasibility solver (`--global`, `--feas-only`). Proves all **11** global optima across all 14,855 starters and proves global infeasibility for `orig-2315` max-4, `nyt-2983` max-4, and `nyt-3209` Hard max-5 (`0 / 14,855`).
- **Exact Normal minimax lower-bound prover (`solver/prove_minimax_bounds.py`):** Standalone zero-pruning meet-in-the-middle bitmask proof across all 14,855 guesses that `all-14855` Normal Mode requires ≥ 6 guesses and classifies all 14,855 starters on `_ills`.
- **Exact Hard Mode minimax lower-bound prover (`solver/prove_hard_lb.cpp`):** C++20 zero-pruning exact multi-step DP across all 814 1-position families ≥ 6 and all 14,855 starters, proving `all-14855` Hard Mode minimax ≥ 7.
- **Exact 2-ply global average lower-bound prover (`solver/prove_avg_lb.cpp`):** C++20 zero-pruning exact 2-ply lower-bound prover (self-tested against brute-force exact minisum on 100 Normal + Hard instances) proving `all-14855` Normal `Avg ≥ 3.75160` (`55,730`) and Hard `Avg ≥ 3.80828` (`56,572`) across all 14,855 starters.
- **Trap-aware minimax/beam solver (`solver/solver.cpp`), full-lexicon scanner (`solver/scan_all_14855.cpp`), and exact Bellman `P(win ≤ 4)` (`solver/bellman_p4.cpp`):** Builds verified max-9 Hard Mode trees (`CLAMP`, `TRUMP`, `CHOMP`), max-6 Normal trees (`TARNS`, `LANTS`, `LARNT`), Greedy Absurdle, and 10 audited Bellman `P(win ≤ 4)` trees.

## Verified tree benchmarks (115 trees)

All **115** trees in `trees/` are independently verified word-by-word by `solver/verify.py`, including exact NYT Hard Mode legality (green letters stay fixed; every green and yellow letter appears at least as many times in all later guesses).

### Classic (`orig-2315`, 2,315 Josh Wardle answers, 14,855 guesses)

| Mode | Objective | Starter | Avg | Total | Max | Words at max | Status |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- |
| Normal | Best avg (≤6) | `TARSE` | 3.41555 | 7,907 | 6 | 1 | Proven exact |
| Normal | Min max (avg) | `TARSE` | 3.41641 | 7,909 | 5 | 69 | Proven exact |
| Normal | Best avg (≤6) | `SALET` | 3.41987 | 7,917 | 5 | 78 | Exact (starter) |
| Normal | Best avg (≤6) | `SLATE` | 3.42203 | 7,922 | 6 | 4 | Exact (starter) |
| Hard | Best avg (≤6) | `SALET` | 3.50756 | 8,120 | 6 | 15 | Proven exact |
| Hard | Best avg (≤6) | `TARSE` | 3.51793 | 8,144 | 6 | 18 | Exact (starter) |
| Hard | Min max (avg) | `PALET` | 3.54168 | 8,199 | 5 | 173 | Proven exact |

### NYT core (`nyt-2983`, 2,983 answers without `-ED`, 14,855 guesses)

| Mode | Objective | Starter | Avg | Total | Max | Words at max | Status |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- |
| Normal | Best avg (≤6) | `TARSE` | 3.51123 | 10,474 | 6 | 4 | Proven exact |
| Normal | Best avg (≤6) | `SALET` | 3.52129 | 10,504 | 6 | 2 | Exact (starter) |
| Normal | Best avg (≤6) | `SLATE` | 3.52129 | 10,504 | 6 | 7 | Exact (starter) |
| Normal | Best avg (≤6) | `TRACE` | 3.52497 | 10,515 | 6 | 11 | Exact (starter) |
| Normal | Min max (avg) | `TARSE` | 3.51224 | 10,477 | 5 | 167 | Proven exact |
| Normal | Min max (leaves) | `RATED` | 3.58398 | 10,691 | 5 | 64 | Max proven; beam |
| Normal | Min max (leaves) | `RATEL` | 3.57124 | 10,653 | 5 | 71 | Max proven; beam |
| Normal | Min max (leaves) | `SALET` | 3.53838 | 10,555 | 5 | 81 | Max proven; beam |
| Hard | Best avg (≤6) | `LEAST` | 3.61683 | 10,789 | 6 | 35 | Proven exact |
| Hard | Best avg (≤6) | `SALET` | 3.62286 | 10,807 | 6 | 35 | Exact (starter) |
| Hard | Best avg (≤6) | `TARSE` | 3.62588 | 10,816 | 6 | 47 | Exact (starter) |
| Hard | Best avg (≤6) | `CRAMP` | 3.70499 | 11,052 | 6 | 37 | Exact (starter) |
| Hard | Min max (avg) | `SLIPT` | 3.67583 | 10,965 | 5 | 354 | Proven exact |
| Hard | Min max (avg) | `PLOAT` | 3.69695 | 11,028 | 5 | 390 | Exact (starter) |
| Hard | Min max (leaves) | `SCAMP` | 3.74422 | 11,169 | 6 | 2 | Verified upper bound |
| Hard | Min max (leaves) | `CLAMP` | 3.71338 | 11,077 | 6 | 4 | Verified upper bound |
| Hard | Min max (leaves) | `CHOMP` | 3.80221 | 11,342 | 6 | 5 | Verified upper bound |
| Hard | Min max (leaves) | `PLAIT` | 3.67784 | 10,971 | 6 | 6 | Verified upper bound |

### NYT expanded (`nyt-3209`, 3,209 answers, 14,855 guesses)

| Mode | Objective | Starter | Avg | Total | Max | Words at max | Status |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- |
| Normal | Best avg (≤6) | `TARSE` | 3.55625 | 11,412 | 6 | 11 | Proven exact |
| Normal | Best avg (≤6) | `SALET` | 3.56279 | 11,433 | 6 | 8 | Exact (starter) |
| Normal | Best avg (≤6) | `CARET` | 3.56466 | 11,439 | 6 | 13 | Exact (starter) |
| Normal | Best avg (≤6) | `TRACE` | 3.57495 | 11,472 | 6 | 17 | Exact (starter) |
| Normal | Best avg (≤6) | `SLATE` | 3.57650 | 11,477 | 6 | 20 | Exact (starter) |
| Normal | Best avg (≤6) | `CRANE` | 3.58087 | 11,491 | 6 | 17 | Exact (starter) |
| Normal | Min max (avg) | `TARSE` | 3.56030 | 11,425 | 5 | 238 | Proven exact |
| Normal | Min max (leaves) | `RATED` | 3.60642 | 11,573 | 5 | 106 | Max proven; beam |
| Normal | Min max (leaves) | `RATEL` | 3.59956 | 11,551 | 5 | 107 | Max proven; beam |
| Normal | Min max (leaves) | `TALER` | 3.60081 | 11,555 | 5 | 110 | Max proven; beam |
| Normal | Min max (leaves) | `ALTER` | 3.60829 | 11,579 | 5 | 111 | Max proven; beam |
| Normal | Min max (leaves) | `CARET` | 3.58398 | 11,501 | 5 | 126 | Max proven; beam |
| Normal | Min max (leaves) | `SALET` | 3.57900 | 11,485 | 5 | 139 | Max proven; beam |
| Hard | Best avg (≤6) | `TARSE` | 3.68713 | 11,832 | 6 | 75 | Proven exact |
| Hard | Best avg (≤6) | `RANTS` | 3.71081 | 11,908 | 6 | 72 | Exact (starter) |
| Hard | Best avg (≤6) | `PLAIT` | 3.71144 | 11,910 | 6 | 63 | Exact (starter) |
| Hard | Best avg (≤6) | `CRAMP` | 3.75569 | 12,052 | 6 | 51 | Exact (starter) |
| Hard | Min max (leaves) | `CLAMP` | 3.78062 | 12,132 | 6 | 12 | Max proven; beam |
| Hard | Min max (leaves) | `CRAMP` | 3.78404 | 12,143 | 6 | 20 | Max proven; beam |
| Hard | Min max (leaves) | `TRAMP` | 3.76223 | 12,073 | 6 | 20 | Max proven; beam |
| Hard | Min max (leaves) | `RANTS` | 3.72702 | 11,960 | 6 | 26 | Max proven; beam |

Note: `SALET`, `TALER`, `ALTER`, `RATEL`, `PALET`, and `TALES` are all proven infeasible within 6 guesses in Hard Mode on `nyt-3209` due to `-ED` past-tense families.

### All NYT (`all-14855`, 14,855 answers, 14,855 guesses)

| Mode | Objective | Starter | Avg | Total | Max | Words at max | Status |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- |
| Normal | Min max (avg) | `TARNS` | 4.11882 | 61,185 | 6 | 445 | Max proven; beam |
| Normal | Min max (avg) | `LANTS` | 4.12992 | 61,350 | 6 | 411 | Max proven; beam |
| Normal | Min max (leaves) | `LARNT` | 4.14702 | 61,604 | 6 | 370 | Max proven; beam |
| Normal | Best avg (any) | `TARES` | 4.10104 | 60,921 | 7 | 19 | Verified upper bound |
| Normal | Best avg (any) | `TARNS` | 4.10118 | 60,923 | 7 | 15 | Verified upper bound |
| Normal | Best avg (any) | `SALET` | 4.11154 | 61,077 | 7 | 4 | Verified upper bound |
| Normal | Best avg (any) | `SLATE` | 4.12723 | 61,310 | 7 | 6 | Verified upper bound |
| Normal | Best avg (any) | `TARSE` | 4.13915 | 61,487 | 8 | 1 | Verified upper bound |
| Normal | Best avg (any) | `TRACE` | 4.15537 | 61,728 | 7 | 9 | Verified upper bound |
| Hard | Min max (leaves) | `CLAMP` | 5.46853 | 81,235 | 9 | 379 | Verified upper bound |
| Hard | Min max (leaves) | `TRUMP` | 5.48495 | 81,479 | 9 | 410 | Verified upper bound |
| Hard | Min max (leaves) | `CHOMP` | 5.62787 | 83,602 | 9 | 469 | Verified upper bound |
| Hard | Min max (leaves) | `NYMPH` | 5.61663 | 83,435 | 10 | 181 | Verified upper bound |
| Hard | Min max (leaves) | `THUMB` | 5.63608 | 83,724 | 10 | 200 | Verified upper bound |
| Hard | Best avg (any) | `TROMP` | 4.44719 | 66,063 | 12 | 2 | Verified upper bound |
| Hard | Best avg (any) | `PRENT` | 4.45177 | 66,131 | 15 | 1 | Verified upper bound |
| Hard | Best avg (any) | `CRAMP` | 4.50441 | 66,913 | 13 | 1 | Verified upper bound |
| Hard | Best avg (any) | `CHOMP` | 4.56802 | 67,858 | 12 | 3 | Verified upper bound |

## Rebuild and reproduce proofs

```sh
make all
make trees
make verify
```

To verify the published checksums and reproduce every exhaustive 14,855-starter proof from source (see [`proofs/PROOF_SUMMARY.md`](proofs/PROOF_SUMMARY.md) for all 23 raw certificates):

```sh
# Verify SHA-256 hashes of all word lists, solver sources, and 115 trees
shasum -a 256 -c proofs/SHA256SUMS.txt

# Zero-pruning exact all-14,855 lower-bound proofs on all-14855
python3 solver/prove_minimax_bounds.py
./solver/prove_hard_lb --words data/words-all-14855.txt --min-fam 6 --two-ply-target 9
./solver/prove_avg_lb --guesses data/words-all-14855.txt --answers data/words-all-14855.txt
./solver/prove_avg_lb --guesses data/words-all-14855.txt --answers data/words-all-14855.txt --hard

# Reproduce every exhaustive all-14,855-starter proof from scratch
./solver/reproduce_proofs.sh
```
