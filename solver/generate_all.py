#!/usr/bin/env python3
"""Generate and verify all optimal Wordle decision trees (average, adversarial minimax, and stochastic luck)."""

import concurrent.futures
import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOLVER = ROOT / "solver" / "solver"
BELLMAN = ROOT / "solver" / "bellman_p4"
DATA = ROOT / "data"
TREES = ROOT / "trees"
TREES.mkdir(parents=True, exist_ok=True)

# (dict_id, ans_file, group, tag, luck_label, hard, word, mode_arg, strict, max_depth, beam, deep_beam)
JOBS = [
    # ============================================================
    # NYT 2026 Expanded (3,209 answers, 14,855 guesses)
    # ============================================================
    # Fastest average (normal)
    ("nyt-3209", "words-nyt-3209.txt", "avg", "", "", False, "tarse", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", "", "", False, "salet", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", "", "", False, "caret", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", "", "", False, "trace", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", "", "", False, "slate", "avg", False, 6, 60, 25),
    ("nyt-3209", "words-nyt-3209.txt", "avg", "", "", False, "crane", "avg", False, 6, 60, 25),
    # Adversarial normal (strict max 5, zero 6s, fewest depth-5 leaves)
    ("nyt-3209", "words-nyt-3209.txt", "adv", "", "", False, "rated", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", "", "", False, "ratel", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", "", "", False, "taler", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", "", "", False, "alter", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", "", "", False, "caret", "minimax", True, 5, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv", "", "", False, "salet", "minimax", True, 5, 60, 30),
    # Adversarial luck (normal · randomised adversaries)
    ("nyt-3209", "words-nyt-3209.txt", "luck", "greedy", "Greedy (4-guess)", False, "layer", "luck-greedy", False, 6, 250, 25),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "greedy", "Greedy (4-guess)", False, "sayer", "luck-greedy", False, 6, 250, 25),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "weighted", "Size-weighted", False, "layer", "bellman-a2", False, 6, 120, 0),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "weighted", "Size-weighted", False, "taler", "bellman-a2", False, 6, 120, 0),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "weighted", "Size-weighted", False, "rated", "luck-weighted", False, 6, 40, 18),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "top3", "Top-3 random", False, "taler", "luck-top3", False, 6, 35, 18),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "uniform", "Uniform pattern", False, "clamp", "bellman-a0", False, 9, 120, 0),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "uniform", "Uniform pattern", False, "jambu", "luck-uniform", False, 9, 30, 12),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "uniform", "Uniform pattern", False, "zanja", "luck-uniform", False, 9, 30, 12),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "uniform", "Uniform pattern", False, "salet", "luck-uniform", False, 8, 25, 10),
    ("nyt-3209", "words-nyt-3209.txt", "luck", "p3", "Max ≤3 wins", False, "trace", "luck-p3", True, 5, 50, 25),
    # Hard mode (average, max 6)
    ("nyt-3209", "words-nyt-3209.txt", "hard", "", "", True, "tarse", "avg", False, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "hard", "", "", True, "rants", "avg", False, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "hard", "", "", True, "plait", "avg", False, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "hard", "", "", True, "cramp", "avg", False, 6, 60, 30),
    # Adversarial hard mode (strict max 6, zero 7s, fewest depth-6 leaves)
    ("nyt-3209", "words-nyt-3209.txt", "adv-hard", "", "", True, "clamp", "minimax", True, 6, 100, 80),
    ("nyt-3209", "words-nyt-3209.txt", "adv-hard", "", "", True, "cramp", "minimax", True, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv-hard", "", "", True, "tramp", "minimax", True, 6, 60, 30),
    ("nyt-3209", "words-nyt-3209.txt", "adv-hard", "", "", True, "rants", "minimax", True, 6, 60, 30),
    # Adversarial luck (hard · randomised adversaries)
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "greedy", "Greedy (4-guess)", True, "layer", "luck-greedy", False, 9, 250, 25),
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "greedy", "Greedy (4-guess)", True, "sayer", "luck-greedy", False, 9, 250, 25),
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "weighted", "Size-weighted", True, "taler", "bellman-a2", False, 8, 120, 0),
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "weighted", "Size-weighted", True, "alter", "bellman-a2", False, 8, 120, 0),
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "weighted", "Size-weighted", True, "ratel", "luck-weighted", False, 8, 40, 18),
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "top3", "Top-3 random", True, "taler", "luck-top3", False, 8, 35, 18),
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "uniform", "Uniform pattern", True, "clamp", "bellman-a0", False, 11, 120, 0),
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "uniform", "Uniform pattern", True, "jambu", "luck-uniform", False, 11, 30, 12),
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "uniform", "Uniform pattern", True, "zanja", "luck-uniform", False, 11, 30, 12),
    ("nyt-3209", "words-nyt-3209.txt", "luck-hard", "p3", "Max ≤3 wins", True, "tarse", "luck-p3", True, 6, 50, 25),

    # ============================================================
    # All NYT Valid Words (14,855 answers, 14,855 guesses)
    # ============================================================
    ("all-14855", "words-all-14855.txt", "avg", "", "", False, "salet", "avg", False, 6, 12, 5),
    ("all-14855", "words-all-14855.txt", "avg", "", "", False, "slate", "avg", False, 6, 12, 5),
    ("all-14855", "words-all-14855.txt", "avg", "", "", False, "tarse", "avg", False, 6, 12, 5),
    ("all-14855", "words-all-14855.txt", "avg", "", "", False, "trace", "avg", False, 6, 12, 5),
    ("all-14855", "words-all-14855.txt", "adv", "", "", False, "tares", "minimax", True, 7, 10, 5),
    ("all-14855", "words-all-14855.txt", "adv", "", "", False, "salet", "minimax", True, 7, 10, 5),
    ("all-14855", "words-all-14855.txt", "adv", "", "", False, "lants", "minimax", True, 7, 10, 5),
    ("all-14855", "words-all-14855.txt", "adv", "", "", False, "prate", "minimax", True, 7, 10, 5),
    # Adversarial luck (normal · 14,855)
    ("all-14855", "words-all-14855.txt", "luck", "greedy", "Greedy (5-guess)", False, "aloes", "luck-greedy", False, 8, 40, 12),
    ("all-14855", "words-all-14855.txt", "luck", "weighted", "Size-weighted", False, "lares", "luck-weighted", False, 8, 8, 4),
    ("all-14855", "words-all-14855.txt", "luck", "weighted", "Size-weighted", False, "tares", "luck-weighted", False, 8, 8, 4),
    ("all-14855", "words-all-14855.txt", "luck", "top3", "Top-3 random", False, "tares", "luck-top3", False, 8, 12, 6),
    ("all-14855", "words-all-14855.txt", "luck", "uniform", "Uniform pattern", False, "wizzo", "luck-uniform", False, 12, 4, 2),
    ("all-14855", "words-all-14855.txt", "luck", "uniform", "Uniform pattern", False, "salet", "luck-uniform", False, 9, 6, 3),
    ("all-14855", "words-all-14855.txt", "hard", "", "", True, "cramp", "avg", False, 8, 8, 3),
    ("all-14855", "words-all-14855.txt", "hard", "", "", True, "chomp", "avg", False, 8, 8, 3),
    ("all-14855", "words-all-14855.txt", "adv-hard", "", "", True, "thump", "minimax", True, 11, 16, 12),
    ("all-14855", "words-all-14855.txt", "adv-hard", "", "", True, "chomp", "minimax", True, 11, 16, 12),
    # Adversarial luck (hard · 14,855)
    ("all-14855", "words-all-14855.txt", "luck-hard", "greedy", "Greedy (5-guess)", True, "chomp", "luck-greedy", False, 14, 6, 2),
    ("all-14855", "words-all-14855.txt", "luck-hard", "weighted", "Size-weighted", True, "chomp", "luck-weighted", False, 14, 6, 3),
    ("all-14855", "words-all-14855.txt", "luck-hard", "top3", "Top-3 random", True, "tares", "luck-top3", False, 12, 6, 3),
    ("all-14855", "words-all-14855.txt", "luck-hard", "uniform", "Uniform pattern", True, "wizzo", "luck-uniform", False, 14, 4, 2),
    ("all-14855", "words-all-14855.txt", "luck-hard", "uniform", "Uniform pattern", True, "clamp", "luck-uniform", False, 12, 6, 3),

    # ============================================================
    # NYT 2026 Core (2,983 answers without -ED, 14,855 guesses)
    # ============================================================
    ("nyt-2983", "words-nyt-2983.txt", "avg", "", "", False, "tarse", "avg", False, 6, 50, 22),
    ("nyt-2983", "words-nyt-2983.txt", "avg", "", "", False, "salet", "avg", False, 6, 50, 22),
    ("nyt-2983", "words-nyt-2983.txt", "avg", "", "", False, "slate", "avg", False, 6, 50, 22),
    ("nyt-2983", "words-nyt-2983.txt", "avg", "", "", False, "trace", "avg", False, 6, 50, 22),
    ("nyt-2983", "words-nyt-2983.txt", "adv", "", "", False, "rated", "minimax", True, 5, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv", "", "", False, "ratel", "minimax", True, 5, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv", "", "", False, "salet", "minimax", True, 5, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv", "", "", False, "tarse", "minimax", True, 5, 50, 25),
    # Adversarial luck (normal · 2,983)
    ("nyt-2983", "words-nyt-2983.txt", "luck", "greedy", "Greedy (4-guess)", False, "sayer", "luck-greedy", False, 5, 250, 25),
    ("nyt-2983", "words-nyt-2983.txt", "luck", "greedy", "Greedy (4-guess)", False, "layer", "luck-greedy", False, 6, 250, 25),
    ("nyt-2983", "words-nyt-2983.txt", "luck", "weighted", "Size-weighted", False, "layer", "bellman-a2", False, 6, 120, 0),
    ("nyt-2983", "words-nyt-2983.txt", "luck", "weighted", "Size-weighted", False, "taler", "luck-weighted", False, 6, 40, 18),
    ("nyt-2983", "words-nyt-2983.txt", "luck", "top3", "Top-3 random", False, "taler", "luck-top3", False, 6, 35, 18),
    ("nyt-2983", "words-nyt-2983.txt", "luck", "uniform", "Uniform pattern", False, "clamp", "bellman-a0", False, 9, 120, 0),
    ("nyt-2983", "words-nyt-2983.txt", "luck", "uniform", "Uniform pattern", False, "buded", "luck-uniform", False, 9, 30, 12),
    ("nyt-2983", "words-nyt-2983.txt", "luck", "uniform", "Uniform pattern", False, "jambu", "luck-uniform", False, 9, 30, 12),
    ("nyt-2983", "words-nyt-2983.txt", "luck", "uniform", "Uniform pattern", False, "salet", "luck-uniform", False, 8, 25, 10),
    ("nyt-2983", "words-nyt-2983.txt", "luck", "p3", "Max ≤3 wins", False, "trace", "luck-p3", True, 5, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "hard", "", "", True, "tarse", "avg", False, 6, 60, 30),
    ("nyt-2983", "words-nyt-2983.txt", "hard", "", "", True, "cramp", "avg", False, 6, 60, 30),
    ("nyt-2983", "words-nyt-2983.txt", "adv-hard", "", "", True, "scamp", "minimax", True, 6, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv-hard", "", "", True, "clamp", "minimax", True, 6, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv-hard", "", "", True, "chomp", "minimax", True, 6, 50, 25),
    ("nyt-2983", "words-nyt-2983.txt", "adv-hard", "", "", True, "plait", "minimax", True, 6, 50, 25),
    # Adversarial luck (hard · 2,983)
    ("nyt-2983", "words-nyt-2983.txt", "luck-hard", "greedy", "Greedy (4-guess)", True, "sayer", "luck-greedy", False, 9, 250, 25),
    ("nyt-2983", "words-nyt-2983.txt", "luck-hard", "greedy", "Greedy (4-guess)", True, "layer", "luck-greedy", False, 9, 250, 25),
    ("nyt-2983", "words-nyt-2983.txt", "luck-hard", "weighted", "Size-weighted", True, "taler", "bellman-a2", False, 8, 120, 0),
    ("nyt-2983", "words-nyt-2983.txt", "luck-hard", "weighted", "Size-weighted", True, "ratel", "luck-weighted", False, 8, 40, 18),
    ("nyt-2983", "words-nyt-2983.txt", "luck-hard", "top3", "Top-3 random", True, "taler", "luck-top3", False, 8, 35, 18),
    ("nyt-2983", "words-nyt-2983.txt", "luck-hard", "uniform", "Uniform pattern", True, "clamp", "bellman-a0", False, 11, 120, 0),
    ("nyt-2983", "words-nyt-2983.txt", "luck-hard", "uniform", "Uniform pattern", True, "jambu", "luck-uniform", False, 11, 30, 12),
    ("nyt-2983", "words-nyt-2983.txt", "luck-hard", "uniform", "Uniform pattern", True, "zanja", "luck-uniform", False, 11, 30, 12),
    ("nyt-2983", "words-nyt-2983.txt", "luck-hard", "p3", "Max ≤3 wins", True, "tarse", "luck-p3", False, 6, 60, 30),
]


def tree_filename(job):
    dict_id, _ans, group, tag, _lbl, _hard, word, *_rest = job
    return f"{dict_id}.{group}.{tag}.{word}.json" if tag else f"{dict_id}.{group}.{word}.json"


def run_job(job, skip_existing=False):
    dict_id, ans_file, group, tag, luck_label, hard, word, mode_arg, strict, max_depth, beam, deep_beam = job
    filename = tree_filename(job)
    out_path = TREES / filename
    if skip_existing and out_path.exists():
        meta = json.loads(out_path.read_text())
        rec = {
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
            "log": f"REUSED {filename}: avg={meta['total']/meta['words']:.4f}, max={meta['maxDepth']}",
        }
        if luck_label:
            rec["label"] = luck_label
        if "stochExp" in meta:
            rec["stochExp"] = round(meta["stochExp"], 4)
        if "p4" in meta:
            rec["p4"] = round(meta["p4"], 6)
        return rec
    if mode_arg.startswith("bellman-a"):
        alpha_str = mode_arg[len("bellman-a"):]
        cmd = [
            str(BELLMAN),
            "--guesses", str(DATA / "words-all-14855.txt"),
            "--answers", str(DATA / ans_file),
            "--dict", dict_id,
            "--mode", f"bellman-p4-a{alpha_str}",
            "--alpha", alpha_str,
            "--word", word,
            "--beam", str(beam),
            "--out", str(out_path),
        ]
        if hard:
            cmd.append("--hard")
    else:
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
    rec = {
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
    if luck_label:
        rec["label"] = luck_label
    if "stochExp" in meta:
        rec["stochExp"] = round(meta["stochExp"], 4)
    if "p4" in meta:
        rec["p4"] = round(meta["p4"], 6)
    return rec


def main():
    skip_existing = "--skip-existing" in sys.argv
    results = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
        futs = [ex.submit(run_job, job, skip_existing) for job in JOBS]
        for fut in concurrent.futures.as_completed(futs):
            res = fut.result()
            print(res["log"], flush=True)
            results.append(res)

    order = {tree_filename(j): idx for idx, j in enumerate(JOBS)}
    results.sort(key=lambda r: order[r["file"]])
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
