#!/usr/bin/env python3
"""
Standalone independent auditor for Bellman P(<=4) Wordle decision trees.

Reads ONLY the raw answer dictionary and exported tree JSON (zero shared code with the C++ solver)
and independently verifies:
  1. 100% dictionary coverage (every word resolves to a unique leaf, no dead ends)
  2. Exact NYT Hard Mode legality at every node when hard=true
  3. Exact win-depth distribution P(1), P(2), P(3), P(4), P(>=5), P(<=4), and E[guesses]
     under P_alpha(p | S, g) proportional to |B_p|^alpha (or Greedy / Top-3)
  4. Agreement with the solver's claimed P(<=4) to within 1e-5
"""

import json
import pathlib
import sys

ALL_GREEN = "22222"


def score(ans: str, guess: str) -> str:
    res = [0, 0, 0, 0, 0]
    rem = {}
    for i in range(5):
        if guess[i] == ans[i]:
            res[i] = 2
        else:
            c = ans[i]
            rem[c] = rem.get(c, 0) + 1
    for i in range(5):
        if res[i] == 0:
            c = guess[i]
            if rem.get(c, 0) > 0:
                res[i] = 1
                rem[c] -= 1
    return "".join(str(x) for x in res)


def hard_ok(cand: str, prev: str, pat: str) -> bool:
    need = {}
    for i in range(5):
        t = pat[i]
        if t == "2":
            if cand[i] != prev[i]:
                return False
            need[prev[i]] = need.get(prev[i], 0) + 1
        elif t == "1":
            need[prev[i]] = need.get(prev[i], 0) + 1
    have = {}
    for ch in cand:
        have[ch] = have.get(ch, 0) + 1
    return all(have.get(c, 0) >= n for c, n in need.items())


def _walk_answer_depth(tree, ans: str, hard: bool) -> int:
    node = tree
    depth = 0
    hist: list[tuple[str, str]] = []
    while True:
        depth += 1
        guess = node if isinstance(node, str) else node[0]
        if hard:
            for pg, pp in hist:
                assert hard_ok(guess, pg, pp), (
                    f"Hard-mode violation: {guess} after ({pg}, {pp}) on {ans}"
                )
        pat = score(ans, guess)
        if pat == ALL_GREEN:
            return depth
        assert not isinstance(node, str), f"Leaf {guess} did not match {ans}"
        assert pat in node[1], f"Missing branch {pat} at {guess} for {ans}"
        hist.append((guess, pat))
        node = node[1][pat]


def _bucket_probabilities(
    buckets: dict[str, list[str]], active: list[str], alpha: float
) -> dict[str, float]:
    if alpha == -1.0:  # Greedy
        non_win = [p for p in active if p != ALL_GREEN]
        max_size = max(len(buckets[p]) for p in non_win)
        ties = [p for p in non_win if len(buckets[p]) == max_size]
        return {p: 1.0 / len(ties) for p in ties}
    if alpha == -2.0:  # Top-3
        non_win = sorted(
            [p for p in active if p != ALL_GREEN],
            key=lambda p: (-len(buckets[p]), p),
        )
        top = non_win[:3]
        return {p: 1.0 / len(top) for p in top}
    weights = {p: (1.0 if alpha == 0.0 else (len(buckets[p]) ** alpha)) for p in active}
    total_w = sum(weights.values())
    return {p: w / total_w for p, w in weights.items()}


def _eval_depth_dist(
    node, cands: list[str], alpha: float, lucky: bool, depth: int = 1
) -> dict[int, float]:
    guess = node if isinstance(node, str) else node[0]
    if len(cands) == 1:
        assert guess == cands[0], f"Single candidate {cands[0]} guessed as {guess}"
        return {depth: 1.0}
    children = {} if isinstance(node, str) else node[1]
    buckets: dict[str, list[str]] = {}
    for w in cands:
        buckets.setdefault(score(w, guess), []).append(w)

    active = [p for p in buckets if lucky or p != ALL_GREEN]
    if not active:
        return {depth: 1.0}

    probs = _bucket_probabilities(buckets, active, alpha)
    out: dict[int, float] = {}
    for pat, pr in probs.items():
        if pat == ALL_GREEN:
            out[depth] = out.get(depth, 0.0) + pr
            continue
        sub = _eval_depth_dist(children[pat], buckets[pat], alpha, lucky, depth + 1)
        for d, spr in sub.items():
            out[d] = out.get(d, 0.0) + pr * spr
    return out


def audit(tree_path: pathlib.Path, dict_path: pathlib.Path):
    meta = json.loads(tree_path.read_text())
    words = [
        w.strip() for w in dict_path.read_text().splitlines() if len(w.strip()) == 5
    ]
    tree = meta["tree"]
    alpha = float(meta["alpha"])
    hard = bool(meta["hard"])
    lucky = bool(meta.get("allowLuckyHit", False))

    depth_counts: dict[int, int] = {}
    for ans in words:
        depth = _walk_answer_depth(tree, ans, hard)
        depth_counts[depth] = depth_counts.get(depth, 0) + 1

    dist = _eval_depth_dist(tree, words, alpha, lucky)
    p4 = sum(pr for d, pr in dist.items() if d <= 4)
    p3 = sum(pr for d, pr in dist.items() if d <= 3)
    p2 = sum(pr for d, pr in dist.items() if d <= 2)
    exp = sum(d * pr for d, pr in dist.items())
    avg_word = sum(d * c for d, c in depth_counts.items()) / len(words)
    max_d = max(depth_counts)

    claimed = meta.get("p4")
    if claimed is not None:
        diff = abs(p4 - claimed)
        assert diff < 1e-5, (
            f"Audit mismatch: claimed P(<=4)={claimed:.6f} vs audited {p4:.6f} (diff={diff:.6e})"
        )

    print(
        f"AUDIT OK [{tree_path.name}]: words={len(words)} hard={hard} alpha={alpha} | "
        f"P(<=4)={p4 * 100:.4f}% (P<=3={p3 * 100:.2f}%, P<=2={p2 * 100:.2f}%) | "
        f"E_alpha={exp:.4f} | word_avg={avg_word:.4f} max={max_d}"
    )


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print("Usage: audit_p4.py <tree.json> <dict.txt>", file=sys.stderr)
        sys.exit(1)
    audit(pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]))
