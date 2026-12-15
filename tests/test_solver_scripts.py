import importlib.util
import io
import json
import math
import pathlib
import subprocess
import tempfile
import unittest
from contextlib import redirect_stdout

ROOT = pathlib.Path(__file__).resolve().parent.parent


def load_module(name: str, rel_path: str):
    spec = importlib.util.spec_from_file_location(name, ROOT / rel_path)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


audit_p4 = load_module("audit_p4", "solver/audit_p4.py")
identify = load_module("identify", "solver/identify.py")
prove_minimax_bounds = load_module(
    "prove_minimax_bounds", "solver/prove_minimax_bounds.py"
)
verify = load_module("verify", "solver/verify.py")

SMALL_WORDS = [
    "batch",
    "catch",
    "hatch",
    "match",
    "patch",
    "watch",
    "plumb",
    "crane",
    "slate",
    "chomp",
    "wombs",
    "fjord",
]


class IdentifyTests(unittest.TestCase):
    def test_parse_transcripts_formats_and_validation(self):
        plain = """
        # comment line
        shunt:00000 layer=bgybb
        crane:22222
        """
        self.assertEqual(
            identify.parse_transcripts(plain),
            [[("shunt", "00000"), ("layer", "02100")], [("crane", "22222")]],
        )
        as_json = json.dumps([[["CRANE", "01020"]]])
        self.assertEqual(identify.parse_transcripts(as_json), [[("crane", "01020")]])
        with self.assertRaises(ValueError):
            identify.parse_transcripts("badtoken")
        with self.assertRaises(ValueError):
            identify.parse_transcripts("crane:01234")

    def test_extract_turn_buckets_and_probabilities(self):
        obs, imp = identify.extract_turn_buckets(
            [[("batch", "02222"), ("catch", "22222")]], SMALL_WORDS
        )
        self.assertEqual(imp, 0)
        self.assertEqual(len(obs), 1)
        counts, pat = obs[0]
        self.assertEqual(pat, "02222")
        self.assertEqual(counts[pat], 5)

        self.assertAlmostEqual(
            identify.turn_prob(counts, pat, "power", 0.0), 1.0 / len(counts)
        )
        self.assertAlmostEqual(
            identify.turn_prob(counts, pat, "power", 1.0), 5.0 / sum(counts.values())
        )
        self.assertAlmostEqual(identify.turn_prob(counts, pat, "greedy", 0.0), 1.0)
        self.assertAlmostEqual(identify.turn_prob(counts, pat, "top3", 0.0), 1.0 / 3.0)
        self.assertEqual(identify.turn_prob(counts, "11111", "power", 1.0), 0.0)
        with self.assertRaises(ValueError):
            identify.turn_prob(counts, pat, "unknown", 0.0)

        _, imp_bad = identify.extract_turn_buckets([[("batch", "11111")]], SMALL_WORDS)
        self.assertEqual(imp_bad, 1)

    def test_fit_alpha_mle_and_monte_carlo_gof(self):
        self.assertEqual(identify.fit_alpha_mle([]), (0.0, -math.inf, (-0.5, 12.0)))
        self.assertIsNone(
            identify.monte_carlo_gof([({"00000": 2}, "00000")], "power", 1.0)
        )

        # 6 observations consistently picking the largest bucket -> high alpha_hat
        buckets = {"00000": 10, "00001": 2, "00010": 1, "00100": 1}
        obs = [(buckets, "00000")] * 6
        alpha_hat, ll_max, (ci_lo, ci_hi) = identify.fit_alpha_mle(obs)
        self.assertGreater(alpha_hat, 1.5)
        self.assertLessEqual(ci_lo, alpha_hat)
        self.assertLessEqual(alpha_hat, ci_hi)
        self.assertTrue(math.isfinite(ll_max))

        gof = identify.monte_carlo_gof(obs, "power", alpha_hat, sims=100, seed=7)
        self.assertIsNotNone(gof)
        assert gof is not None
        self.assertEqual(gof["obs_bins"], [0, 0, 0, 6])
        self.assertGreaterEqual(gof["p_value"], 0.0)
        self.assertLessEqual(gof["p_value"], 1.0)


class AuditAndVerifyTests(unittest.TestCase):
    def test_audit_existing_bellman_tree(self):
        buf = io.StringIO()
        with redirect_stdout(buf):
            audit_p4.audit(
                ROOT / "trees" / "nyt-2983.luck.uniform.clamp.json",
                ROOT / "data" / "words-nyt-2983.txt",
            )
        self.assertIn("AUDIT OK [nyt-2983.luck.uniform.clamp.json]", buf.getvalue())

    def test_cpp_solver_modes_and_bellman_end_to_end(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = pathlib.Path(td)
            words_path = tmp / "words.txt"
            words_path.write_text("\n".join(SMALL_WORDS) + "\n")
            guesses_set = set(SMALL_WORDS)

            # Test C++ solver across deterministic, hard, and stochastic modes
            cases = [
                ("avg", False, False, 6),
                ("minimax", False, True, 4),
                ("few5", False, False, 6),
                ("luck-p3", False, False, 6),
                ("luck-greedy", False, False, 6),
                ("luck-top3", False, False, 6),
                ("luck-weighted", False, False, 6),
                ("luck-uniform", False, False, 6),
                ("avg", True, False, 6),
            ]
            for mode, hard, strict, max_depth in cases:
                out_path = tmp / f"tree_{mode}_{int(hard)}.json"
                cmd = [
                    str(ROOT / "solver" / "solver"),
                    "--guesses",
                    str(words_path),
                    "--answers",
                    str(words_path),
                    "--dict",
                    "small",
                    "--mode",
                    mode,
                    "--word",
                    "chomp",
                    "--max-depth",
                    str(max_depth),
                    "--beam",
                    "12",
                    "--deep-beam",
                    "12",
                    "--out",
                    str(out_path),
                ]
                if hard:
                    cmd.append("--hard")
                if strict:
                    cmd.append("--strict")
                subprocess.run(cmd, check=True, capture_output=True, text=True)
                buf = io.StringIO()
                with redirect_stdout(buf):
                    verify.verify_tree(out_path, guesses_set, SMALL_WORDS)
                self.assertIn(
                    f"OK {out_path.name}: {len(SMALL_WORDS)} words", buf.getvalue()
                )

            # Compile bellman_p4.cpp into temp dir so we test current source without modifying repo binaries
            bellman_bin = tmp / "bellman_p4_test"
            subprocess.run(
                [
                    "clang++",
                    "-O3",
                    "-std=c++20",
                    "-Wall",
                    "-Wextra",
                    str(ROOT / "solver" / "bellman_p4.cpp"),
                    "-o",
                    str(bellman_bin),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            for alpha, hard in [
                (0.0, False),
                (2.0, False),
                (-1.0, False),
                (-2.0, False),
                (2.0, True),
            ]:
                out_path = tmp / f"bellman_{alpha}_{int(hard)}.json"
                cmd = [
                    str(bellman_bin),
                    "--guesses",
                    str(words_path),
                    "--answers",
                    str(words_path),
                    "--dict",
                    "small",
                    "--alpha",
                    str(alpha),
                    "--word",
                    "chomp",
                    "--beam",
                    "12",
                    "--out",
                    str(out_path),
                ]
                if hard:
                    cmd.append("--hard")
                subprocess.run(cmd, check=True, capture_output=True, text=True)
                buf = io.StringIO()
                with redirect_stdout(buf):
                    audit_p4.audit(out_path, words_path)
                self.assertIn(f"AUDIT OK [{out_path.name}]", buf.getvalue())

    def test_exact_minisum_oracle_and_trees(self):
        exact_bin = ROOT / "solver" / "exact_minisum"
        # 1. Built-in exact-vs-bruteforce oracle (NEON table + normal + hard mode)
        res = subprocess.run(
            [
                str(exact_bin),
                "--guesses",
                str(ROOT / "data" / "words-all-14855.txt"),
                "--answers",
                str(ROOT / "data" / "words-orig-2315.txt"),
                "--self-test",
            ],
            check=True,
            capture_output=True,
            text=True,
        )
        self.assertIn("SELF-TEST PASSED", res.stdout)

        # 2. Verify exact normal + hard mode trees against independent verify.py
        with tempfile.TemporaryDirectory() as td:
            tmp = pathlib.Path(td)
            all_guesses = set(
                (ROOT / "data" / "words-all-14855.txt").read_text().splitlines()
            )
            orig_answers = (
                (ROOT / "data" / "words-orig-2315.txt").read_text().splitlines()
            )

            out_normal = tmp / "orig-2315.exact.salet.json"
            subprocess.run(
                [
                    str(exact_bin),
                    "--guesses",
                    str(ROOT / "data" / "words-all-14855.txt"),
                    "--answers",
                    str(ROOT / "data" / "words-orig-2315.txt"),
                    "--dict",
                    "orig-2315",
                    "--word",
                    "salet",
                    "--out",
                    str(out_normal),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            data_n = json.loads(out_normal.read_text())
            self.assertEqual(data_n["total"], 7917)
            self.assertEqual(data_n["maxDepth"], 5)
            buf = io.StringIO()
            with redirect_stdout(buf):
                verify.verify_tree(out_normal, all_guesses, orig_answers)
            self.assertIn("OK orig-2315.exact.salet.json: 2315 words", buf.getvalue())

            # Hard mode exact on SMALL_WORDS verified against verify.py
            words_path = tmp / "small.txt"
            words_path.write_text("\n".join(SMALL_WORDS) + "\n")
            out_hard = tmp / "small.exact.hard.chomp.json"
            subprocess.run(
                [
                    str(exact_bin),
                    "--guesses",
                    str(words_path),
                    "--answers",
                    str(words_path),
                    "--dict",
                    "small",
                    "--word",
                    "chomp",
                    "--hard",
                    "--out",
                    str(out_hard),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            buf2 = io.StringIO()
            with redirect_stdout(buf2):
                verify.verify_tree(out_hard, set(SMALL_WORDS), SMALL_WORDS)
            self.assertIn("OK small.exact.hard.chomp.json: 12 words", buf2.getvalue())

    def test_prove_all_14855_minimax_lower_bound(self):
        res = prove_minimax_bounds.prove_all_14855_ills_lower_bound(ROOT)
        self.assertEqual(res["guesses_checked"], 14855)
        self.assertEqual(res["family_size"], 19)
        self.assertFalse(res["depth5_feasible"])
        self.assertEqual(res["proven_minimax_lower_bound"], 6)
        starters = res["starters"]
        self.assertFalse(starters["salet"]["depth6_feasible_on_ills"])
        self.assertFalse(starters["tares"]["depth6_feasible_on_ills"])
        self.assertTrue(starters["lants"]["depth6_feasible_on_ills"])
        self.assertTrue(starters["larnt"]["depth6_feasible_on_ills"])


if __name__ == "__main__":
    unittest.main()
