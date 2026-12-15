#!/usr/bin/env python3
"""Exact, zero-pruning set-cover lower-bound proofs on Wordle trap families.

Proves across all 14,855 valid NYT guesses (no beam search, no heuristic pruning):
1. On the 19-word `_ills` family in `all-14855`, 1 guess separates at most 5 words,
   2 guesses separate at most 9 words, and NO 4 guesses separate >= 18 of the 19 words.
   Therefore NO strategy in Normal mode can guarantee <= 5 guesses on `all-14855`
   (proven minimax lower bound = 6).
2. Popular average-case openers `salet` and `tares` each leave 17 `_ills` words in a
   single bucket on Turn 1, and NO 4 subsequent guesses separate >= 16 of those 17.
   Therefore `salet` and `tares` are provably forced to need >= 7 guesses on `all-14855`.
"""

from __future__ import annotations

import pathlib
from collections import Counter


def score(answer: str, guess: str) -> tuple[int, int, int, int, int]:
    res = [0, 0, 0, 0, 0]
    rem: dict[str, int] = {}
    for i in range(5):
        if guess[i] == answer[i]:
            res[i] = 2
        else:
            rem[answer[i]] = rem.get(answer[i], 0) + 1
    for i in range(5):
        if res[i] == 0 and rem.get(guess[i], 0) > 0:
            res[i] = 1
            rem[guess[i]] -= 1
    return (res[0], res[1], res[2], res[3], res[4])


def build_family_masks(
    guesses: list[str], family: list[str]
) -> tuple[dict[str, int], list[int]]:
    word_mask: dict[str, int] = {}
    masks: set[int] = set()
    for g in guesses:
        pats = [score(w, g) for w in family]
        counts = Counter(pats)
        big_p, _ = counts.most_common(1)[0]
        assert all(v == 1 for p, v in counts.items() if p != big_p), (
            f"Non-singleton non-majority bucket for {g}"
        )
        m = 0
        for i, p in enumerate(pats):
            if p != big_p:
                m |= 1 << i
        word_mask[g] = m
        masks.add(m)

    sorted_m = sorted(masks, key=lambda x: -x.bit_count())
    maximal: list[int] = []
    for m in sorted_m:
        if not any((m & om) == m for om in maximal):
            maximal.append(m)
    return word_mask, maximal


def can_four_probes_cover(step2: set[int], rem_mask: int, need: int) -> bool:
    s2_rem = sorted({s & rem_mask for s in step2}, key=lambda x: -x.bit_count())
    max_r = s2_rem[0].bit_count()
    if max_r * 2 < need:
        return False
    top_r = [x for x in s2_rem if x.bit_count() >= need - max_r]
    for x in top_r:
        for y in top_r:
            if (x | y).bit_count() >= need:
                return True
    return False


def prove_all_14855_ills_lower_bound(root: pathlib.Path) -> dict[str, object]:
    guesses = (root / "data" / "words-all-14855.txt").read_text().splitlines()
    ills = [w for w in guesses if w[1:] == "ills"]
    n = len(ills)
    full = (1 << n) - 1
    word_mask, maximal = build_family_masks(guesses, ills)

    step2: set[int] = set()
    for a in maximal:
        for b in maximal:
            step2.add(a | b)

    max_1 = maximal[0].bit_count()
    max_2 = max(x.bit_count() for x in step2)
    depth5_possible = can_four_probes_cover(step2, full, n - 1)

    starter_checks: dict[str, dict[str, object]] = {}
    for w in ("salet", "tares", "lants", "larnt", "sater"):
        m0 = word_mask[w]
        rem = full ^ m0
        rem_n = rem.bit_count()
        ok6 = can_four_probes_cover(step2, rem, rem_n - 1)
        starter_checks[w] = {
            "separated_turn1": m0.bit_count(),
            "remaining_ills": rem_n,
            "depth6_feasible_on_ills": ok6,
        }

    return {
        "family": "_ills",
        "family_size": n,
        "guesses_checked": len(guesses),
        "maximal_masks": len(maximal),
        "max_covered_1_probe": max_1,
        "max_covered_2_probes": max_2,
        "depth5_feasible": depth5_possible,
        "proven_minimax_lower_bound": 5 if depth5_possible else 6,
        "starters": starter_checks,
    }


def main() -> None:
    root = pathlib.Path(__file__).resolve().parent.parent
    res = prove_all_14855_ills_lower_bound(root)
    print(
        f"PROVEN LOWER BOUND [all-14855 normal]: >= {res['proven_minimax_lower_bound']} "
        f"(family={res['family']}, size={res['family_size']}, "
        f"guesses_checked={res['guesses_checked']}, "
        f"max_1probe={res['max_covered_1_probe']}, max_2probe={res['max_covered_2_probes']}, "
        f"depth5_feasible={res['depth5_feasible']})"
    )
    starters = res["starters"]
    assert isinstance(starters, dict)
    for w, info in starters.items():
        print(
            f"  {w.upper():5s}: hits {info['separated_turn1']} of _ills -> "
            f"{info['remaining_ills']} left -> depth-6 feasible on _ills: {info['depth6_feasible_on_ills']}"
        )


if __name__ == "__main__":
    main()
