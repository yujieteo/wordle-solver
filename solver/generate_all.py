#!/usr/bin/env python3
"""Generate and verify all optimal Wordle decision trees (average + adversarial, normal + hard)."""

import concurrent.futures
import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOLVER = ROOT / "solver" / "solver"
DATA = ROOT / "data"
TREES = ROOT / "trees"
TREES.mkdir(parents=True, exist_ok=True)

# (dict_id, ans_file, group, hard, word, mode_arg, strict, max_depth, beam, deep_beam)
JOBS = [
    # NYT 2026 Expanded (3,209 answers, 14,855 guesses)
    # Fastest average (normal)
    ("nyt-3209", "words-nyt-3209.txt", "avg", False, "tarse", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", False, "salet", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", False, "caret", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", False, "trace", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", False, "slate", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", False, "crane", "avg", False, 6, 60, 25),
    # Adversarial normal (strict max 5, zero 6s, fewest depth-5 leaves)
    ("nyt-3209", "words-nyt-3209.txt", "adv", False, "rated", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", False, "ratel", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", False, "taler", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", False, "alter", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", False, "caret", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", False, "salet", "minimax", True, 5, 60, 30),
    # Hard mode (average, max 6)
    ("nyt-3209", "words-nyt-3209.txt", "hard", True, "tarse", "avg", False, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "hard", True, "rants", "avg", False, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "hard", True, "plait", "avg", False, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "hard", True, "cramp", "avg", False, 6, 60, 30),
    # Adversarial hard mode (strict max 6, zero 7s, fewest depth-6 leaves)
    ("nyt-3209", "words-nyt-3209.txt", "adv-hard", True, "clamp", "minimax", True, 6, 80, 40),
    ("nyt-3209", "words-nyt-3209.txt", "adv-hard", True, "cramp", "minimax", True, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv-hard", True, "tramp", "minimax", True, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv-hard", True, "rants", "minimax", True, 6, 60, 30),

    # All NYT Valid Words (14,855 answers, 14,855 guesses)
    ("all-14855", "words-all-14855.txt", "avg", False, "salet", "avg", False, 6, 12, 5),
    ("all-14855", "words-all-14855.txt", "avg", False, "slate", "avg", False, 6, 12, 5),
    ("all-14855", "words-all-14855.txt", "avg", False, "tarse", "avg", False, 6, 12, 5),
    ("all-14855", "words-all-14855.txt", "avg", False, "trace", "avg", False, 6, 12, 5),
    # Adversarial normal (strict max 7, fewest depth-7 leaves)
    ("all-14855", "words-all-14855.txt", "adv", False, "tares", "minimax", True, 7, 10, 5),
    ("all-14855", "words-all-14855.txt", "adv", False, "salet", "minimax", True, 7, 10, 5),
    ("all-14855", "words-all-14855.txt", "adv", False, "lants", "minimax", True, 7, 10, 5),
    ("all-14855", "words-all-14855.txt", "adv", False, "prate", "minimax", True, 7, 10, 5),
    # Hard mode (average)
    ("all-14855", "words-all-14855.txt", "hard", True, "cramp", "avg", False, 8, 8, 3),
    ("all-14855", "words-all-14855.txt", "hard", True, "chomp", "avg", False, 8, 8, 3),
    # Adversarial hard mode (minimax depth-minimizing)
    ("all-14855", "words-all-14855.txt", "adv-hard", True, "chomp", "minimax", False, 10, 6, 3),
    ("all-14855", "words-all-14855.txt", "adv-hard", True, "thump", "minimax", False, 10, 6, 3),

    # NYT 2026 Core (2,983 answers without -ED, 14,855 guesses)
    ("nyt-2983", "words-nyt-2983.txt", "avg", False, "tarse", "avg", False, 6, 50, 22),
    ("nyt-2983", "words-nyt-2983.txt", "avg", False, "salet", "avg", False, 6, 50, 22),
    ("nyt-2983", "words-nyt-2983.txt", "avg", False, "slate", "avg", False, 6, 50, 22),
    ("nyt-2983", "words-nyt-2983.txt", "avg", False, "trace", "avg", False, 6, 50, 22),
    # Adversarial normal (strict max 5, zero 6s, fewest depth-5 leaves)
    ("nyt-2983", "words-nyt-2983.txt", "adv", False, "rated", "minimax", True, 5, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv", False, "ratel", "minimax", True, 5, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv", False, "salet", "minimax", True, 5, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv", False, "tarse", "minimax", True, 5, 50, 25),
    # Hard mode (average)
    ("nyt-2983", "words-nyt-2983.txt", "hard", True, "tarse", "avg", False, 6, 60, 30),
    ("nyt-2983", "words-nyt-2983.txt", "hard", True, "cramp", "avg", False, 6, 60, 30),
    # Adversarial hard mode (strict max 6, zero 7s, fewest depth-6 leaves)
    ("nyt-2983", "words-nyt-2983.txt", "adv-hard", True, "clamp", "minimax", True, 6, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv-hard", True, "scamp", "minimax", True, 6, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv-hard", True, "chomp", "minimax", True, 6, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv-hard", True, "plait", "minimax", True, 6, 50, 25),
]


def run_job(job, skip_existing=False):
    dict_id, ans_file, group, hard, word, mode_arg, strict, max_depth, beam, deep_beam = job
    filename = f"{dict_id}.{group}.{word}.json"
    out_path = TREES / filename
    if skip_existing and out_path.exists():
        meta = json.loads(out_path.read_text())
        return {
            "file": filename,
            "dict": dict_id,
            "group": group,
            "hard": hard,
            "word": word,
            "words": meta["words"],
            "total": meta["total"],
            "avg": round(meta["total"] / meta["words"], 5),
            "maxDepth": meta["maxDepth"],
            "counts": meta["counts"],
            "log": f"REUSED {filename}: avg={meta['total']/meta['words']:.4f}, max={meta['maxDepth']}, worst={meta['counts'][-1]}",
        }
    cmd = [
        str(SOLVER),
        "--guesses", str(DATA / "words-all-14855.txt"),
        "--answers", str(DATA / ans_file),
        "--dict", dict_id,
        "--mode", mode_arg,
        "--word", word,
        "--max-depth", str(max_depth),
        "--beam", str(beam),
        "--deep-beam", str(deep_beam),
        "--out", str(out_path),
    ]
    if hard:
        cmd.append("--hard")
    if strict:
        cmd.append("--strict")
    proc = subprocess.run(cmd, capture_output=True, text=True, check=True)
    meta = json.loads(out_path.read_text())
    return {
        "file": filename,
        "dict": dict_id,
        "group": group,
        "hard": hard,
        "word": word,
        "words": meta["words"],
        "total": meta["total"],
        "avg": round(meta["total"] / meta["words"], 5),
        "maxDepth": meta["maxDepth"],
        "counts": meta["counts"],
        "log": proc.stdout.strip(),
    }


def main():
    skip_existing = "--skip-existing" in sys.argv
    results = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
        futs = [ex.submit(run_job, job, skip_existing) for job in JOBS]
        for fut in concurrent.futures.as_completed(futs):
            res = fut.result()
            print(res["log"], flush=True)
            results.append(res)

    order = {(j[0], j[2], j[4]): idx for idx, j in enumerate(JOBS)}
    results.sort(key=lambda r: order[(r["dict"], r["group"], r["word"])])
    manifest = {
        "asOf": "2026-06-03",
        "guesses": 14855,
        "dictionaries": [
            {
                "id": "nyt-3209",
                "label": "NYT 2026 expanded",
                "words": 3209,
                "file": "words-nyt-3209.txt",
                "note": "Current NYT WordleBot answer pool (2026-06-03 snapshot, including -ED forms and post-2022 additions).",
            },
            {
                "id": "all-14855",
                "label": "All NYT valid words",
                "words": 14855,
                "file": "words-all-14855.txt",
                "note": "Every 5-letter word accepted by NYT Wordle (superset of Collins Scrabble Words CSW21 5-letter lexicon).",
            },
            {
                "id": "nyt-2983",
                "label": "NYT 2026 core",
                "words": 2983,
                "file": "words-nyt-2983.txt",
                "note": "NYT WordleBot filtered answer pool (excluding -ED past tenses).",
            },
        ],
        "trees": [{k: v for k, v in r.items() if k != "log"} for r in results],
    }
    (TREES / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Wrote {len(results)} trees + manifest.json")


if __name__ == "__main__":
    main()
