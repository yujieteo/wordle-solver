#!/usr/bin/env python3
"""Independently verify every generated Wordle decision tree against its dictionary."""

import json
import pathlib
import sys


def compute_score(answer: str, guess: str) -> str:
    res = [0] * 5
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
    return "".join(str(x) for x in res)


def hard_compatible(cand: str, prev_guess: str, pat: str) -> bool:
    needed: dict[str, int] = {}
    for i in range(5):
        if pat[i] == "2":
            if cand[i] != prev_guess[i]:
                return False
            needed[prev_guess[i]] = needed.get(prev_guess[i], 0) + 1
        elif pat[i] == "1":
            needed[prev_guess[i]] = needed.get(prev_guess[i], 0) + 1
    for ch, cnt in needed.items():
        if cand.count(ch) < cnt:
            return False
    return True


def _walk_answer_depth(
    root, ans: str, guesses: set[str], hard: bool, tree_name: str
) -> int:
    node = root
    depth = 0
    history: list[tuple[str, str]] = []
    while True:
        depth += 1
        if isinstance(node, str):
            guess, children = node, None
        else:
            guess, children = node
        assert guess in guesses, f"{tree_name}: invalid guess {guess}"
        if hard:
            for pg, pp in history:
                assert hard_compatible(guess, pg, pp), (
                    f"{tree_name}: hard mode violation {guess} after ({pg}, {pp}) for {ans}"
                )
        pat = compute_score(ans, guess)
        if pat == "22222":
            return depth
        assert children is not None and pat in children, (
            f"{tree_name}: missing pattern {pat} at {guess} for {ans}"
        )
        history.append((guess, pat))
        node = children[pat]


def verify_tree(tree_path: pathlib.Path, guesses: set[str], answers: list[str]) -> None:
    data = json.loads(tree_path.read_text())
    hard = bool(data["hard"])
    root = data["tree"]

    counts: list[int] = []
    total = 0

    for ans in answers:
        depth = _walk_answer_depth(root, ans, guesses, hard, tree_path.name)
        if len(counts) < depth:
            counts.extend([0] * (depth - len(counts)))
        counts[depth - 1] += 1
        total += depth

    assert data["words"] == len(answers), f"{tree_path.name}: words mismatch"
    assert data["total"] == total, f"{tree_path.name}: total {data['total']} != {total}"
    assert data["counts"] == counts, (
        f"{tree_path.name}: counts {data['counts']} != {counts}"
    )
    assert data["maxDepth"] == len(counts), f"{tree_path.name}: maxDepth mismatch"
    print(
        f"OK {tree_path.name}: {data['words']} words, avg={total / len(answers):.4f}, "
        f"max={len(counts)}, dist={counts}"
    )


def main() -> None:
    root = pathlib.Path(__file__).resolve().parent.parent
    guesses = set((root / "data" / "words-all-14855.txt").read_text().splitlines())
    dicts = {
        "orig-2315": (root / "data" / "words-orig-2315.txt").read_text().splitlines(),
        "nyt-3209": (root / "data" / "words-nyt-3209.txt").read_text().splitlines(),
        "nyt-2983": (root / "data" / "words-nyt-2983.txt").read_text().splitlines(),
        "all-14855": sorted(guesses),
    }

    paths = (
        [pathlib.Path(p) for p in sys.argv[1:]]
        if len(sys.argv) > 1
        else sorted((root / "trees").glob("*.json"))
    )
    if not paths:
        print("No tree files found to verify.")
        sys.exit(1)

    for p in paths:
        if p.name == "manifest.json":
            continue
        meta = json.loads(p.read_text())
        verify_tree(p, guesses, dicts[meta["dict"]])


if __name__ == "__main__":
    main()
