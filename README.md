# wordle-solver

A remake of [Jonathan Olson's Wordle Solver](https://jonathanolson.net/wordle-solver/) built on the 2026 New York Times Wordle dictionary, with **exhaustively proven global optima across all 14,855 starting words**, **strict minimax (guaranteed worst-case win)**, **Greedy (Absurdle)**, and **randomised-adversary luck** decision trees in both Normal and Hard Mode, plus a live in-browser fallback.

- Live page: [https://teoyujie.org/wordle-solver/](https://teoyujie.org/wordle-solver/)
- Exhaustive proof certificates & checksums: [`proofs/PROOF_SUMMARY.md`](proofs/PROOF_SUMMARY.md) · [`proofs/SHA256SUMS.txt`](proofs/SHA256SUMS.txt) · [`solver/reproduce_proofs.sh`](solver/reproduce_proofs.sh)
- Last updated: `2026-12-15` (`2026-12-15T14:29:52Z`) · NYT dictionary snapshot: `2026-06-03`

## How to read the tables

- **Avg & Total:** Mean guesses and total guesses across every word in the dictionary (assuming uniform answers). In a single lucky game, the minimum is always **1**.
- **Max & Words at max:** The worst-case guess count guaranteed to win every word in the dictionary, and how many words take that many guesses.
- **Max lower bound vs. Max upper bound:** **Lower bound** is proven impossible to beat across *all 14,855 valid starters* (zero beam pruning). **Upper bound** is the lowest guaranteed max achieved by a verified tree (`solver/verify.py`). Whenever **lower bound = upper bound**, the worst-case max is proven exact.
- **Status labels:**
  - **Proven optimal:** Proven globally best across all 14,855 starters (zero pruning).
  - **Exact (starter):** Proven best for that fixed opening word only.
  - **Max proven; beam:** Worst-case `Max` is proven globally exact across all 14,855 starters; `Avg` and `Words at max` come from a verified beam tree.
  - **Scanned (14,855):** All 14,855 starters were scanned and top candidates were refined with verified beam search; not a zero-pruning global proof.
  - **Verified beam:** Complete verified decision tree from beam search (100% coverage and exact Hard Mode legality checked).

## Summary across all four dictionaries (14,855 valid guesses)

| Dictionary | Mode | Max lower bound | Max upper bound | Best starter (≤6) | Avg (≤6) | Status |
| --- | --- | ---: | ---: | --- | ---: | --- |
| Classic (2,315) | Normal | 5 | 5 | `TARSE` | 3.41555 | Proven optimal |
| Classic (2,315) | Hard | 5 | 5 | `SALET` | 3.50756 | Proven optimal |
| NYT core (2,983) | Normal | 5 | 5 | `TARSE` | 3.51123 | Proven optimal |
| NYT core (2,983) | Hard | 5 | 5 | `LEAST` | 3.61683 | Proven optimal |
| NYT expanded (3,209) | Normal | 5 | 5 | `TARSE` | 3.55625 | Proven optimal |
| NYT expanded (3,209) | Hard | 5 | 6 | `TARSE` | 3.68713 | Avg proven; max 5–6 |
| All NYT (14,855) | Normal | 6 | 6 | `TARNS` | 4.11882 | Max proven; avg beam |
| All NYT (14,855) | Hard | 7 | 11 | — | — | Max ≥7 proven (≤6 impossible) |

- **NYT expanded (3,209) Hard:** `TARSE` (3.68713, total 11,832) is proven globally optimal within 6 guesses; at max 5, 14,345 / 14,855 starters (96.6%) are exact-refuted and 0 / 4,498 remaining candidates pass wide-beam search.
- **All NYT (14,855) Normal:** Exact minimax = **6** (`solver/prove_minimax_bounds.py` proves 0/14,855 starters win in 5 via the 19-word `_ills` family; 5,272/14,855 starters including `SALET`, `TARES`, and `TARSE` are forced to ≥7). Openers that probe 3–4 `_ills` words — `TARNS` (4.11882), `LANTS` (4.12992), and `LARNT` (4.14702, fewest sixes: 370) — all achieve verified max 6 with zero sevens.
- **All NYT (14,855) Hard:** Exact zero-pruning 3-ply DP (`solver/prove_hard_lb.cpp`) across all 814 1-position families ≥6 proves 0/14,855 starters win in 6 (lower bound ≥7; 14,619/14,855 proven ≥8; 7,219/14,855 proven ≥11). Scanning all 14,855 starters (`solver/scan_all_14855.cpp`) discovered `THUMB` (max 11, 16 elevens), `TRUMP` (max 11, 4.51693 avg), and `TROMP` (4.44719 avg, max 12 — beating shortlist `CRAMP` 4.50441 by 850 guesses).

## Solvers & proof tools

- **Exact minisum & global proof engine (`solver/exact_minisum.cpp`, Normal & Hard Mode):** C++20 NEON/AVX2 exact branch-and-bound minisum solver. Exhaustively proves global optima across all 14,855 valid starting words (`--global`, both Normal and `--hard`, at `--max-depth 6`, `5`, and `4`), including `d+1` relaxation for Hard Mode and pure-feasibility engines (`is_feasible_d3_fast`, `is_feasible_hard_core`). Powers all **29** exact minisum trees (**11** exhaustively proven global optima across all 14,855 starters).
- **Exact Normal minimax lower-bound prover (`solver/prove_minimax_bounds.py`):** Standalone zero-pruning meet-in-the-middle bitmask proof across all 14,855 guesses that `all-14855` Normal Mode requires ≥ 6 guesses and classifies all 14,855 starters on `_ills`.
- **Exact Hard Mode minimax lower-bound prover (`solver/prove_hard_lb.cpp`):** C++20 zero-pruning exact multi-step DP across all 814 1-position families ≥ 6 and all 14,855 starters, proving `all-14855` Hard Mode minimax ≥ 7.
- **Exhaustive all-14,855 starter scanner (`solver/scan_all_14855.cpp`), beam/minimax solver (`solver/solver.cpp`), and exact Bellman `P(win ≤ 4)` (`solver/bellman_p4.cpp`):** Scans all 14,855 starters on `all-14855` and builds verified strict minimax, Greedy Absurdle, randomised-adversary luck, and 14,855-word trees. All 10 Bellman `P(win ≤ 4)` trees are audited to 6 decimal places by `solver/audit_p4.py`.

## Verified tree benchmarks (115 trees)

All **115** trees in `trees/` are independently verified word-by-word by `solver/verify.py`, including exact NYT Hard Mode legality (green letters stay fixed; every green and yellow letter appears at least as many times in all later guesses).

### Classic (`orig-2315`, 2,315 Josh Wardle answers, 14,855 guesses)

| Mode | Objective | Starter | Avg | Total | Max | Words at max | Status |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- |
| Normal | Best avg (≤6) | `TARSE` | 3.41555 | 7,907 | 6 | 1 | Proven optimal |
| Normal | Min max (avg) | `TARSE` | 3.41641 | 7,909 | 5 | 69 | Proven optimal |
| Normal | Best avg (≤6) | `SALET` | 3.41987 | 7,917 | 5 | 78 | Exact (starter) |
| Normal | Best avg (≤6) | `SLATE` | 3.42203 | 7,922 | 6 | 4 | Exact (starter) |
| Hard | Best avg (≤6) | `SALET` | 3.50756 | 8,120 | 6 | 15 | Proven optimal |
| Hard | Best avg (≤6) | `TARSE` | 3.51793 | 8,144 | 6 | 18 | Exact (starter) |
| Hard | Min max (avg) | `PALET` | 3.54168 | 8,199 | 5 | 173 | Proven optimal |

### NYT core (`nyt-2983`, 2,983 answers without `-ED`, 14,855 guesses)

| Mode | Objective | Starter | Avg | Total | Max | Words at max | Status |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- |
| Normal | Best avg (≤6) | `TARSE` | 3.51123 | 10,474 | 6 | 4 | Proven optimal |
| Normal | Best avg (≤6) | `SALET` | 3.52129 | 10,504 | 6 | 2 | Exact (starter) |
| Normal | Best avg (≤6) | `SLATE` | 3.52129 | 10,504 | 6 | 7 | Exact (starter) |
| Normal | Best avg (≤6) | `TRACE` | 3.52497 | 10,515 | 6 | 11 | Exact (starter) |
| Normal | Min max (avg) | `TARSE` | 3.51224 | 10,477 | 5 | 167 | Proven optimal |
| Normal | Min max (leaves) | `RATED` | 3.58398 | 10,691 | 5 | 64 | Max proven; beam |
| Normal | Min max (leaves) | `RATEL` | 3.57124 | 10,653 | 5 | 71 | Max proven; beam |
| Normal | Min max (leaves) | `SALET` | 3.53838 | 10,555 | 5 | 81 | Max proven; beam |
| Hard | Best avg (≤6) | `LEAST` | 3.61683 | 10,789 | 6 | 35 | Proven optimal |
| Hard | Best avg (≤6) | `SALET` | 3.62286 | 10,807 | 6 | 35 | Exact (starter) |
| Hard | Best avg (≤6) | `TARSE` | 3.62588 | 10,816 | 6 | 47 | Exact (starter) |
| Hard | Best avg (≤6) | `CRAMP` | 3.70499 | 11,052 | 6 | 37 | Exact (starter) |
| Hard | Min max (avg) | `SLIPT` | 3.67583 | 10,965 | 5 | 354 | Proven optimal |
| Hard | Min max (avg) | `PLOAT` | 3.69695 | 11,028 | 5 | 390 | Exact (starter) |
| Hard | Min max (leaves) | `SCAMP` | 3.74422 | 11,169 | 6 | 2 | Verified beam |
| Hard | Min max (leaves) | `CLAMP` | 3.71338 | 11,077 | 6 | 4 | Verified beam |
| Hard | Min max (leaves) | `CHOMP` | 3.80221 | 11,342 | 6 | 5 | Verified beam |
| Hard | Min max (leaves) | `PLAIT` | 3.67784 | 10,971 | 6 | 6 | Verified beam |

### NYT expanded (`nyt-3209`, 3,209 answers, 14,855 guesses)

| Mode | Objective | Starter | Avg | Total | Max | Words at max | Status |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- |
| Normal | Best avg (≤6) | `TARSE` | 3.55625 | 11,412 | 6 | 11 | Proven optimal |
| Normal | Best avg (≤6) | `SALET` | 3.56279 | 11,433 | 6 | 8 | Exact (starter) |
| Normal | Best avg (≤6) | `CARET` | 3.56466 | 11,439 | 6 | 13 | Exact (starter) |
| Normal | Best avg (≤6) | `TRACE` | 3.57495 | 11,472 | 6 | 17 | Exact (starter) |
| Normal | Best avg (≤6) | `SLATE` | 3.57650 | 11,477 | 6 | 20 | Exact (starter) |
| Normal | Best avg (≤6) | `CRANE` | 3.58087 | 11,491 | 6 | 17 | Exact (starter) |
| Normal | Min max (avg) | `TARSE` | 3.56030 | 11,425 | 5 | 238 | Proven optimal |
| Normal | Min max (leaves) | `RATED` | 3.60642 | 11,573 | 5 | 106 | Max proven; beam |
| Normal | Min max (leaves) | `RATEL` | 3.59956 | 11,551 | 5 | 107 | Max proven; beam |
| Normal | Min max (leaves) | `TALER` | 3.60081 | 11,555 | 5 | 110 | Max proven; beam |
| Normal | Min max (leaves) | `ALTER` | 3.60829 | 11,579 | 5 | 111 | Max proven; beam |
| Normal | Min max (leaves) | `CARET` | 3.58398 | 11,501 | 5 | 126 | Max proven; beam |
| Normal | Min max (leaves) | `SALET` | 3.57900 | 11,485 | 5 | 139 | Max proven; beam |
| Hard | Best avg (≤6) | `TARSE` | 3.68713 | 11,832 | 6 | 75 | Proven optimal |
| Hard | Best avg (≤6) | `RANTS` | 3.71081 | 11,908 | 6 | 72 | Exact (starter) |
| Hard | Best avg (≤6) | `PLAIT` | 3.71144 | 11,910 | 6 | 63 | Exact (starter) |
| Hard | Best avg (≤6) | `CRAMP` | 3.75569 | 12,052 | 6 | 51 | Exact (starter) |
| Hard | Min max (leaves) | `CLAMP` | 3.78062 | 12,132 | 6 | 12 | Verified beam |
| Hard | Min max (leaves) | `CRAMP` | 3.78404 | 12,143 | 6 | 20 | Verified beam |
| Hard | Min max (leaves) | `TRAMP` | 3.76223 | 12,073 | 6 | 20 | Verified beam |
| Hard | Min max (leaves) | `RANTS` | 3.72702 | 11,960 | 6 | 26 | Verified beam |

Note: `SALET`, `TALER`, `ALTER`, `RATEL`, `PALET`, and `TALES` are all proven infeasible within 6 guesses in Hard Mode on `nyt-3209` due to `-ED` past-tense families.

### All NYT (`all-14855`, 14,855 answers, 14,855 guesses)

| Mode | Objective | Starter | Avg | Total | Max | Words at max | Status |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- |
| Normal | Min max (avg) | `TARNS` | 4.11882 | 61,185 | 6 | 445 | Max proven; beam |
| Normal | Min max (avg) | `LANTS` | 4.12992 | 61,350 | 6 | 411 | Max proven; beam |
| Normal | Min max (leaves) | `LARNT` | 4.14702 | 61,604 | 6 | 370 | Max proven; beam |
| Normal | Best avg (any) | `TARES` | 4.10104 | 60,921 | 7 | 19 | Scanned (14,855) |
| Normal | Best avg (any) | `TARNS` | 4.10118 | 60,923 | 7 | 15 | Scanned (14,855) |
| Normal | Best avg (any) | `SALET` | 4.11154 | 61,077 | 7 | 4 | Verified beam |
| Normal | Best avg (any) | `SLATE` | 4.12723 | 61,310 | 7 | 6 | Verified beam |
| Normal | Best avg (any) | `TARSE` | 4.13915 | 61,487 | 8 | 1 | Verified beam |
| Normal | Best avg (any) | `TRACE` | 4.15537 | 61,728 | 7 | 9 | Verified beam |
| Hard | Best avg (any) | `TROMP` | 4.44719 | 66,063 | 12 | 2 | Scanned (14,855) |
| Hard | Best avg (any) | `PRENT` | 4.45177 | 66,131 | 15 | 1 | Scanned (14,855) |
| Hard | Best avg (any) | `CRAMP` | 4.50441 | 66,913 | 13 | 1 | Verified beam |
| Hard | Best avg (any) | `CHOMP` | 4.56802 | 67,858 | 12 | 3 | Verified beam |
| Hard | Min max (leaves) | `THUMB` | 4.59993 | 68,332 | 11 | 16 | Scanned (14,855) |
| Hard | Min max (leaves) | `NYMPH` | 4.61636 | 68,576 | 11 | 17 | Scanned (14,855) |
| Hard | Min max (avg) | `TRUMP` | 4.51693 | 67,099 | 11 | 19 | Scanned (14,855) |
| Hard | Min max (leaves) | `THUMP` | 4.57859 | 68,015 | 11 | 19 | Verified beam |
| Hard | Min max (leaves) | `CHOMP` | 4.59192 | 68,213 | 11 | 19 | Verified beam |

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
