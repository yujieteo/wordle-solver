# wordle-solver

A remake of [Jonathan Olson's Wordle Solver](https://jonathanolson.net/wordle-solver/) built on the updated 2026 New York Times Wordle dictionary, with **average-case**, **strict minimax**, **Greedy (4-guess Absurdle)**, and **randomised-adversary luck** decision trees in both Normal and Hard Mode, plus a live in-browser fallback.

Live page: [https://teoyujie.org/wordle-solver/](https://teoyujie.org/wordle-solver/)

## Objectives

- **Average (`--mode avg`):** Minimises expected guesses against a uniform random answer.
- **Strict minimax (`--mode minimax`):** Minimises guaranteed maximum depth across every word in the dictionary, then fewest worst-case leaves, then total guesses.
- **Greedy (4-guess Absurdle, `--mode luck-greedy`):** Targets an Absurdle-style largest-bucket adversary (with random tie-break on equal-sized largest buckets). Forces exact 4-guess wins on the 3,209 and 2,983 lists in both Normal and Hard Mode (`LAYER → TONUS → WHOMP` and `SAYER → CUNIT → ALBUM`), and 5-guess wins on all 14,855 words (`ALOES` normal, `CHOMP` hard).
- **Randomised-adversary luck (`--mode luck-weighted`, `luck-top3`, `luck-uniform`, `luck-p3`):** Minimises expected guesses (or maximises P(≤3 wins)) against adversaries that pick buckets with probability proportional to `|B|²`, uniformly among the top 3 largest buckets, or uniformly among all non-winning patterns.

## Dictionaries (snapshot `2026-06-03`)

| Dictionary | File | Answers | Valid guesses | Notes |
| --- | --- | ---: | ---: | --- |
| NYT 2026 expanded | `data/words-nyt-3209.txt` | 3,209 | 14,855 | Current NYT WordleBot answer pool (with `-ED`) |
| NYT 2026 core | `data/words-nyt-2983.txt` | 2,983 | 14,855 | NYT WordleBot filtered pool (without `-ED`) |
| All NYT valid words | `data/words-all-14855.txt` | 14,855 | 14,855 | Every five-letter word NYT Wordle accepts (superset of CSW21) |

## Verified tree benchmarks (97 trees)

All 97 trees in `trees/` are independently verified word-by-word by `solver/verify.py`, including exact NYT Hard Mode legality. All 10 exact Bellman `P(win ≤ 4)` trees (`bellman_p4.cpp`) are additionally verified to 6 decimal places by the standalone auditor `solver/audit_p4.py`. Opponent identification and KL-optimal probe design live in `solver/design_probes.cpp` and `solver/identify.py`.

### NYT 2026 expanded (3,209 answers, 14,855 guesses)

| Category | Starter | Avg guesses | Max | Worst-case words |
| --- | --- | ---: | ---: | --- |
| Fastest average | `TARSE` | 3.5562 | 6 | 6 in 6 |
| Fastest average | `SALET` | 3.5631 | 6 | 4 in 6 |
| Fastest average | `CARET` | 3.5650 | 6 | 3 in 6 |
| Adversarial (normal) | `RATED` | 3.6064 | 5 | 106 in 5 (0 sixes) |
| Adversarial (normal) | `RATEL` | 3.5996 | 5 | 107 in 5 (0 sixes) |
| Adversarial (normal) | `TALER` | 3.6008 | 5 | 110 in 5 (0 sixes) |
| Adversarial (normal) | `ALTER` | 3.6083 | 5 | 111 in 5 (0 sixes) |
| Adversarial (normal) | `CARET` | 3.5840 | 5 | 126 in 5 (0 sixes) |
| Adversarial (normal) | `SALET` | 3.5790 | 5 | 139 in 5 (0 sixes) |
| Hard mode (average) | `TARSE` | 3.6878 | 6 | 70 in 6 |
| Hard mode (average) | `RANTS` | 3.7117 | 6 | 69 in 6 |
| Adversarial (hard) | `CLAMP` | 3.7806 | 6 | 12 in 6 (0 sevens) |
| Adversarial (hard) | `CRAMP` | 3.7840 | 6 | 20 in 6 (0 sevens) |
| Adversarial (hard) | `TRAMP` | 3.7622 | 6 | 20 in 6 (0 sevens) |
| Adversarial (hard) | `RANTS` | 3.7270 | 6 | 26 in 6 (0 sevens) |

### All NYT valid words (14,855 answers, 14,855 guesses)

| Category | Starter | Avg guesses | Max | Worst-case words |
| --- | --- | ---: | ---: | --- |
| Fastest average | `SALET` | 4.1115 | 7 | 4 in 7 |
| Adversarial (normal) | `TARES` | 4.1068 | 7 | 5 in 7 |
| Adversarial (normal) | `SALET` | 4.1127 | 7 | 5 in 7 |
| Adversarial (normal) | `LANTS` | 4.1251 | 7 | 5 in 7 |
| Adversarial (normal) | `PRATE` | 4.1343 | 7 | 6 in 7 |
| Hard mode (average) | `CRAMP` | 4.5044 | 13 | 1 in 13 |
| Adversarial (hard) | `THUMP` | 4.5786 | 11 | 19 in 11 |
| Adversarial (hard) | `CHOMP` | 4.5919 | 11 | 19 in 11 |

### NYT 2026 core (2,983 answers without `-ED`, 14,855 guesses)

| Category | Starter | Avg guesses | Max | Worst-case words |
| --- | --- | ---: | ---: | --- |
| Fastest average | `TARSE` | 3.5112 | 6 | 2 in 6 |
| Adversarial (normal) | `RATED` | 3.5840 | 5 | 64 in 5 (0 sixes) |
| Adversarial (normal) | `RATEL` | 3.5712 | 5 | 71 in 5 (0 sixes) |
| Adversarial (normal) | `SALET` | 3.5384 | 5 | 81 in 5 (0 sixes) |
| Adversarial (normal) | `TARSE` | 3.5246 | 5 | 87 in 5 (0 sixes) |
| Hard mode (average) | `TARSE` | 3.6252 | 7 | 1 in 7 |
| Adversarial (hard) | `SCAMP` | 3.7442 | 6 | 2 in 6 (0 sevens) |
| Adversarial (hard) | `CLAMP` | 3.7134 | 6 | 4 in 6 (0 sevens) |
| Adversarial (hard) | `CHOMP` | 3.8022 | 6 | 5 in 6 (0 sevens) |
| Adversarial (hard) | `PLAIT` | 3.6778 | 6 | 6 in 6 (0 sevens) |

## Rebuild and verify

```sh
make trees
make verify
```
