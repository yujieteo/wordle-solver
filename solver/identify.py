#!/usr/bin/env python3
"""
Empirical opponent identification for black-box randomised adversarial Wordle.

Fits the continuous power-law adversary family P(p | S, g) proportional to |B_p|^alpha
(unifying alpha=0 uniform-pattern, alpha=1 linear size-weighted / standard Wordle,
alpha=2 squared size-weighted, alpha->inf greedy Absurdle) plus Top-3 random across
candidate dictionaries (orig-2315, nyt-2983, nyt-3209, all-14855).

Reports:
  - Maximum Likelihood Estimate (MLE) alpha_hat with 95% profile-likelihood CI
  - Log-likelihoods, Bayes factors, and posterior weights across (model, dictionary)
  - Held-out (out-of-sample) negative log-likelihood on a 50/50 split of transcripts
  - Monte-Carlo chi-squared / G-test goodness-of-fit on bucket-size quantiles

Input format (JSON or plain text lines):
  Plain text: one game per line, space-separated "guess:pattern" pairs (e.g. "shunt:00000" or "layer:00000 tonus:01000")
  JSON: list of games, each a list of [guess, pattern] pairs.
"""

import json
import math
import pathlib
import random
import sys
from collections import Counter

DATA_DIR = pathlib.Path(__file__).resolve().parent.parent / "data"
DICT_FILES = [
    ("orig-2315", DATA_DIR / "words-orig-2315.txt"),
    ("nyt-2983", DATA_DIR / "words-nyt-2983.txt"),
    ("nyt-3209", DATA_DIR / "words-nyt-3209.txt"),
    ("all-14855", DATA_DIR / "words-all-14855.txt"),
]
ALL_GREEN = "22222"


def compute_score(answer: str, guess: str) -> str:
    res = [0, 0, 0, 0, 0]
    rem = {}
    for i in range(5):
        if guess[i] == answer[i]:
            res[i] = 2
        else:
            c = answer[i]
            rem[c] = rem.get(c, 0) + 1
    for i in range(5):
        if res[i] == 0:
            c = guess[i]
            if rem.get(c, 0) > 0:
                res[i] = 1
                rem[c] -= 1
    return "".join(str(x) for x in res)


def parse_transcripts(text: str):
    text = text.strip()
    if text.startswith("["):
        raw = json.loads(text)
        return [[(g.strip().lower(), p.strip()) for g, p in game] for game in raw]
    games = []
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        turns = []
        for tok in line.split():
            if ":" in tok:
                g, p = tok.split(":", 1)
            elif "=" in tok:
                g, p = tok.split("=", 1)
            else:
                raise ValueError(f"Expected guess:pattern token, got {tok!r}")
            g = g.strip().lower()
            p = p.strip().replace("b", "0").replace("g", "2").replace("y", "1")
            if len(g) != 5 or len(p) != 5 or any(c not in "012" for c in p):
                raise ValueError(f"Invalid turn {tok!r}")
            turns.append((g, p))
        if turns:
            games.append(turns)
    return games


def extract_turn_buckets(games, words):
    """For each observed non-winning turn, compute bucket counts under `words`.
    Returns (list of (counts_dict, obs_pat), impossible_count)."""
    obs = []
    impossible = 0
    for game in games:
        cands = list(words)
        for guess, pat in game:
            buckets = {}
            for w in cands:
                sc = compute_score(w, guess)
                buckets.setdefault(sc, []).append(w)
            non_win = {k: len(v) for k, v in buckets.items() if k != ALL_GREEN}
            if pat == ALL_GREEN:
                if ALL_GREEN not in buckets:
                    impossible += 1
                break
            if pat not in non_win:
                impossible += 1
                break
            obs.append((non_win, pat))
            cands = buckets[pat]
    return obs, impossible


def turn_prob(non_win: dict, pat: str, model: str, alpha: float = 0.0) -> float:
    if pat not in non_win:
        return 0.0
    if model == "power":
        if alpha == 0.0:
            return 1.0 / len(non_win)
        # Numerically stable log-sum-exp for large alpha
        log_ws = {k: alpha * math.log(sz) for k, sz in non_win.items()}
        m = max(log_ws.values())
        denom = sum(math.exp(v - m) for v in log_ws.values())
        return math.exp(log_ws[pat] - m) / denom
    if model == "greedy":
        mx = max(non_win.values())
        ties = [k for k, sz in non_win.items() if sz == mx]
        return (1.0 / len(ties)) if pat in ties else 0.0
    if model == "top3":
        ranked = sorted(non_win.items(), key=lambda kv: (-kv[1], kv[0]))
        top = [k for k, _ in ranked[:3]]
        return (1.0 / len(top)) if pat in top else 0.0
    raise ValueError(model)


def log_lik(obs, model: str, alpha: float = 0.0, eps: float = 1e-12) -> float:
    ll = 0.0
    for non_win, pat in obs:
        p = turn_prob(non_win, pat, model, alpha)
        if p <= 0.0:
            return -math.inf
        ll += math.log(max(p, eps))
    return ll


def fit_alpha_mle(obs, lo: float = -0.5, hi: float = 12.0):
    """Golden-section search for continuous MLE alpha_hat in [lo, hi], plus 95% profile-likelihood CI."""
    if not obs:
        return 0.0, -math.inf, (lo, hi)
    # Coarse grid first to avoid edge flatness
    grid = [lo + (hi - lo) * i / 125.0 for i in range(126)]
    best_a = max(grid, key=lambda a: log_lik(obs, "power", a))
    # Golden-section refinement around best_a
    a = max(lo, best_a - 0.3)
    b = min(hi, best_a + 0.3)
    phi = (math.sqrt(5.0) - 1.0) / 2.0
    c = b - phi * (b - a)
    d = a + phi * (b - a)
    fc = log_lik(obs, "power", c)
    fd = log_lik(obs, "power", d)
    for _ in range(45):
        if fc < fd:
            a = c
            c = d
            fc = fd
            d = a + phi * (b - a)
            fd = log_lik(obs, "power", d)
        else:
            b = d
            d = c
            fd = fc
            c = b - phi * (b - a)
            fc = log_lik(obs, "power", c)
    alpha_hat = 0.5 * (a + b)
    ll_max = log_lik(obs, "power", alpha_hat)

    # 95% profile-likelihood CI: 2*(ll_max - ll(alpha)) <= 3.841459
    thresh = ll_max - 1.92073
    ci_lo = lo
    if log_lik(obs, "power", lo) < thresh:
        l, r = lo, alpha_hat
        for _ in range(35):
            mid = 0.5 * (l + r)
            if log_lik(obs, "power", mid) < thresh:
                l = mid
            else:
                r = mid
        ci_lo = r
    ci_hi = hi
    if log_lik(obs, "power", hi) < thresh:
        l, r = alpha_hat, hi
        for _ in range(35):
            mid = 0.5 * (l + r)
            if log_lik(obs, "power", mid) < thresh:
                r = mid
            else:
                l = mid
        ci_hi = l
    return alpha_hat, ll_max, (ci_lo, ci_hi)


def monte_carlo_gof(
    obs, model: str, alpha: float = 0.0, sims: int = 2000, seed: int = 42
):
    """Exact Monte-Carlo goodness-of-fit test on observed bucket-size quantile bins (4 bins: small/mid/large/max)."""
    if len(obs) < 4:
        return None
    rng = random.Random(seed)

    # Precompute cumulative probability distribution and bin (0=singleton, 1=size 2..10, 2=size>10 non-max, 3=max bucket)
    def bin_of(non_win, pat):
        mx = max(non_win.values())
        sz = non_win[pat]
        if sz == mx:
            return 3
        if sz == 1:
            return 0
        if sz <= 10:
            return 1
        return 2

    obs_counts = [0, 0, 0, 0]
    exp_counts = [0.0, 0.0, 0.0, 0.0]
    turn_cdfs = []
    for non_win, pat in obs:
        obs_counts[bin_of(non_win, pat)] += 1
        bin_p = [0.0, 0.0, 0.0, 0.0]
        for k in non_win:
            bin_p[bin_of(non_win, k)] += turn_prob(non_win, k, model, alpha)
        for b in range(4):
            exp_counts[b] += bin_p[b]
        turn_cdfs.append(
            (bin_p[0], bin_p[0] + bin_p[1], bin_p[0] + bin_p[1] + bin_p[2])
        )

    def chi2_stat(counts):
        s = 0.0
        for o, e in zip(counts, exp_counts):
            if e > 1e-9:
                s += (o - e) ** 2 / e
            elif o > 0:
                return math.inf
        return s

    obs_stat = chi2_stat(obs_counts)
    ge = 0
    for _ in range(sims):
        sim_c = [0, 0, 0, 0]
        for c0, c1, c2 in turn_cdfs:
            u = rng.random()
            if u < c0:
                sim_c[0] += 1
            elif u < c1:
                sim_c[1] += 1
            elif u < c2:
                sim_c[2] += 1
            else:
                sim_c[3] += 1
        if chi2_stat(sim_c) >= obs_stat - 1e-12:
            ge += 1
    p_val = (ge + 1) / (sims + 1)
    return {
        "chi2": obs_stat,
        "p_value": p_val,
        "obs_bins": obs_counts,
        "exp_bins": [round(x, 2) for x in exp_counts],
    }


def analyze(games):
    print(f"Loaded {len(games)} game(s), {sum(len(g) for g in games)} total turn(s).\n")
    discrete_models = [
        ("Uniform pattern (a=0)", "power", 0.0),
        ("Linear |B| / Std (a=1)", "power", 1.0),
        ("Squared |B|^2 (a=2)", "power", 2.0),
        ("Top-3 random", "top3", 0.0),
        ("Greedy max-bucket (a=inf)", "greedy", 0.0),
    ]

    summary = []
    for dict_id, path in DICT_FILES:
        words = [
            w.strip() for w in path.read_text().splitlines() if len(w.strip()) == 5
        ]
        obs, impossible = extract_turn_buckets(games, words)
        if impossible > 0:
            print(
                f"[{dict_id}] REJECTED: {impossible} turn(s) impossible under this dictionary!"
            )
            continue
        alpha_hat, ll_mle, (ci_lo, ci_hi) = fit_alpha_mle(obs)
        gof = monte_carlo_gof(obs, "power", alpha_hat)
        print(
            f"=== Dictionary: {dict_id} ({len(words)} words, {len(obs)} valid turns) ==="
        )
        print(
            f"  Continuous MLE: alpha_hat = {alpha_hat:.3f}  (95% CI: [{ci_lo:.3f}, {ci_hi:.3f}]), logL = {ll_mle:.2f}"
        )
        if gof:
            print(
                f"  Goodness-of-fit (size bins [1, 2..10, >10, max]): obs={gof['obs_bins']} vs exp={gof['exp_bins']}, chi2={gof['chi2']:.2f}, p={gof['p_value']:.3f}"
            )

        # Held-out 50/50 split NLL if >= 6 observations
        split_ok = len(obs) >= 6
        if split_ok:
            half = len(obs) // 2
            train_obs, test_obs = obs[:half], obs[half:]
            a_tr, _, _ = fit_alpha_mle(train_obs)
            ho_mle = -log_lik(test_obs, "power", a_tr) / len(test_obs)
            print(
                f"  Held-out 50/50 NLL (fit alpha={a_tr:.2f} on first {half}, test on last {len(test_obs)}): MLE={ho_mle:.3f} nats/turn"
            )

        # Discrete model comparison + Bayes weights
        lls = []
        for label, m, al in discrete_models:
            ll = log_lik(obs, m, al)
            ho = (-log_lik(test_obs, m, al) / len(test_obs)) if split_ok else None
            lls.append((label, m, al, ll, ho))
        max_ll = max(x[3] for x in lls)
        weights = [math.exp(x[3] - max_ll) if math.isfinite(x[3]) else 0.0 for x in lls]
        wsum = sum(weights) or 1.0
        for (label, m, al, ll, ho), w in zip(lls, weights):
            ll_s = f"{ll:8.2f}" if math.isfinite(ll) else "    -inf"
            ho_s = (
                f" | held-out NLL={ho:.3f}"
                if (ho is not None and math.isfinite(ho))
                else (" | held-out NLL=inf" if ho is not None else "")
            )
            print(f"    {label:26s}: logL={ll_s} | post={100.0 * w / wsum:5.1f}%{ho_s}")
        print()
        summary.append((dict_id, ll_mle, alpha_hat, (ci_lo, ci_hi)))

    if summary:
        summary.sort(key=lambda x: -x[1])
        best = summary[0]
        print(
            f"TOP FIT: dictionary={best[0]}, alpha_hat={best[2]:.3f} (95% CI [{best[3][0]:.3f}, {best[3][1]:.3f}]), logL={best[1]:.2f}"
        )


def self_test():
    """Verify identify.py accurately recovers ground truth across synthetic opponents."""
    words = [
        w.strip()
        for w in (DATA_DIR / "words-nyt-3209.txt").read_text().splitlines()
        if len(w.strip()) == 5
    ]
    rng = random.Random(12345)
    probes = ["shunt", "shirt", "jambu", "layer", "oaten"] * 4  # 20 turns
    for true_name, model, true_a in [
        ("Uniform (a=0)", "power", 0.0),
        ("Linear (a=1)", "power", 1.0),
        ("Squared (a=2)", "power", 2.0),
        ("Greedy (a=inf)", "greedy", 0.0),
    ]:
        games = []
        for g in probes:
            buckets = {}
            for w in words:
                sc = compute_score(w, g)
                if sc != ALL_GREEN:
                    buckets[sc] = buckets.get(sc, 0) + 1
            pats = list(buckets.keys())
            probs = [turn_prob(buckets, p, model, true_a) for p in pats]
            u = rng.random()
            acc = 0.0
            chosen = pats[-1]
            for p, pr in zip(pats, probs):
                acc += pr
                if u <= acc:
                    chosen = p
                    break
            games.append([(g, chosen)])
        obs, imp = extract_turn_buckets(games, words)
        assert imp == 0
        a_hat, ll, (lo, hi) = fit_alpha_mle(obs)
        gof = monte_carlo_gof(obs, "power", a_hat, sims=500)
        print(
            f"[SELF-TEST {true_name:14s}] -> alpha_hat={a_hat:.2f} (95% CI [{lo:.2f}, {hi:.2f}]), GOF p={gof['p_value']:.3f}"
        )


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--self-test":
        self_test()
    elif len(sys.argv) > 1:
        text = pathlib.Path(sys.argv[1]).read_text()
        analyze(parse_transcripts(text))
    else:
        analyze(parse_transcripts(sys.stdin.read()))
