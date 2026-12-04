# wordle-solver

A remake of [Jonathan Olson's Wordle Solver](https://jonathanolson.net/wordle-solver/) built on the updated 2026 New York Times Wordle dictionary, with pre-computed decision trees and a live in-browser solver fallback.

Live page: [https://teoyujie.org/wordle-solver/](https://teoyujie.org/wordle-solver/)

## Why rebuild the dictionary

Jonathan Olson's 2022 solver used Josh Wardle's original 2,315-word answer list and 12,972 valid guesses. Since then, the New York Times expanded the valid guess list to **14,855** words, expanded WordleBot's curated answer pool to **3,209** words (including `-ED` forms and additions such as `BALSA`, `GUANO`, `SNAFU`, `KAZOO`, `BENTO`, `BLOOP`, and `YAHOO`), and in February 2026 began reusing past answers. Any puzzle outside the original 2,315 words returns "no match found" on the 2022 solver.

This repository tracks three 2026 target sets (snapshot `2026-06-03`, all drawn from the official 14,855-word NYT valid guess list, which is a strict superset of the 12,915 five-letter Collins Scrabble Words CSW21):

| Dictionary | File | Answers | Valid guesses | Notes |
| --- | --- | ---: | ---: | --- |
| NYT 2026 expanded | `data/words-nyt-3209.txt` | 3,209 | 14,855 | Current NYT WordleBot answer pool (with `-ED`) |
| NYT 2026 core | `data/words-nyt-2983.txt` | 2,983 | 14,855 | NYT WordleBot filtered pool (without `-ED`) |
| All NYT valid words | `data/words-all-14855.txt` | 14,855 | 14,855 | Every five-letter word NYT Wordle accepts |

## Verified tree benchmarks

All 28 trees in `trees/` are checked against every word in their target dictionary by `solver/verify.py`, including exact NYT Hard Mode legality for every hard-mode tree.

### NYT 2026 expanded (3,209 answers, 14,855 guesses)

| Category | Starter | Avg guesses | Max | Distribution (1..6) |
| --- | --- | ---: | ---: | --- |
| Fastest average | `TARSE` | 3.5562 | 6 | `0 / 68 / 1464 / 1507 / 164 / 6` |
| Fastest average | `SALET` | 3.5631 | 6 | `0 / 80 / 1402 / 1571 / 152 / 4` |
| Fastest average | `CARET` | 3.5650 | 6 | `1 / 76 / 1401 / 1574 / 154 / 3` |
| Fastest average | `TRACE` | 3.5749 | 6 | `1 / 69 / 1409 / 1551 / 172 / 7` |
| Fastest average | `SLATE` | 3.5768 | 6 | `1 / 68 / 1410 / 1551 / 167 / 12` |
| Fastest average | `CRANE` | 3.5809 | 6 | `1 / 67 / 1405 / 1546 / 183 / 7` |
| Fewest 5+ (max 5) | `RATEL` | 3.5996 | 5 | `0 / 69 / 1254 / 1779 / 107` |
| Fewest 5+ (max 5) | `TALER` | 3.5993 | 5 | `0 / 64 / 1268 / 1767 / 110` |
| Fewest 5+ (max 5) | `ALTER` | 3.6049 | 5 | `1 / 62 / 1254 / 1779 / 113` |
| Fewest 5+ (max 5) | `LATER` | 3.6052 | 5 | `1 / 73 / 1231 / 1791 / 113` |
| Fewest 5+ (max 5) | `ARTEL` | 3.5993 | 5 | `0 / 65 / 1276 / 1748 / 120` |
| Fewest 5+ (max 5) | `CARET` | 3.5821 | 5 | `1 / 76 / 1316 / 1686 / 130` |
| Hard mode | `TARSE` | 3.6878 | 6 | `0 / 139 / 1200 / 1464 / 336 / 70` |
| Hard mode | `RANTS` | 3.7117 | 6 | `0 / 84 / 1203 / 1545 / 308 / 69` |
| Hard mode | `PLAIT` | 3.7149 | 6 | `1 / 111 / 1140 / 1566 / 332 / 59` |
| Hard mode | `CRAMP` | 3.7607 | 6 | `1 / 93 / 1042 / 1661 / 361 / 51` |

### All NYT valid words (14,855 answers, 14,855 guesses)

| Category | Starter | Avg guesses | Max | Solved in <= 6 |
| --- | --- | ---: | ---: | ---: |
| Fastest average | `SALET` | 4.1115 | 7 | 14,851 / 14,855 (99.97%) |
| Fastest average | `SLATE` | 4.1272 | 7 | 14,849 / 14,855 (99.96%) |
| Fastest average | `TARSE` | 4.1391 | 8 | 14,842 / 14,855 (99.91%) |
| Fastest average | `TRACE` | 4.1554 | 7 | 14,846 / 14,855 (99.94%) |
| Hard mode | `CRAMP` | 4.5044 | 13 | 14,114 / 14,855 (95.01%) |
| Hard mode | `CHOMP` | 4.5680 | 12 | 14,068 / 14,855 (94.70%) |

### NYT 2026 core (2,983 answers without `-ED`, 14,855 guesses)

| Category | Starter | Avg guesses | Max | Distribution (1..6+) |
| --- | --- | ---: | ---: | --- |
| Fastest average | `TARSE` | 3.5112 | 6 | `0 / 68 / 1438 / 1363 / 112 / 2` |
| Fastest average | `SALET` | 3.5216 | 6 | `0 / 78 / 1372 / 1433 / 99 / 1` |
| Fastest average | `SLATE` | 3.5216 | 6 | `1 / 69 / 1407 / 1390 / 111 / 5` |
| Fastest average | `TRACE` | 3.5250 | 6 | `1 / 67 / 1401 / 1396 / 115 / 3` |
| Hard mode | `TARSE` | 3.6252 | 7 | `0 / 136 / 1193 / 1348 / 266 / 39 / 1` |
| Hard mode | `CRAMP` | 3.7050 | 6 | `1 / 92 / 1039 / 1538 / 280 / 33` |

## Rebuild and verify

```sh
make trees
make verify
```

- `solver/solver.cpp`: C++20 branch-and-bound decision-tree search with entropy candidate ranking and exact NYT Hard Mode legality checks.
- `solver/generate_all.py`: Builds all 28 compact JSON trees and `trees/manifest.json`.
- `solver/verify.py`: Independently checks every word of every tree.
- `src/engine.ts`: Zero-dependency TypeScript scoring, hard-mode filter, subtree statistics, and live in-browser solver fallback used by `teoyujie.org/wordle-solver/`.

## Credits

- Original interactive solver concept and miniature colouring-grid UX: [Jonathan Olson](https://github.com/jonathanolson/wordle-solver).
- 2026 NYT WordleBot word-list snapshots: tracked via [WordGamesBot](https://github.com/WordGamesBot/wordgamesbot.github.io) and [alex1770/wordle](https://github.com/alex1770/wordle).
