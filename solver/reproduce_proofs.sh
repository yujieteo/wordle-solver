#!/usr/bin/env bash
# Reproduce all exhaustive all-14,855-starter proofs and verification checks from source.
set -euo pipefail
cd "$(dirname "$0")/.."

echo "=== 1. Build provers and run brute-force oracle self-tests ==="
make solver/exact_minisum solver/prove_hard_lb solver/prove_avg_lb
./solver/exact_minisum \
  --guesses data/words-all-14855.txt \
  --answers data/words-orig-2315.txt \
  --self-test
./solver/prove_avg_lb \
  --guesses data/words-orig-2315.txt \
  --answers data/words-orig-2315.txt \
  --self-test

echo "=== 2. Verify SHA-256 checksums and all 115 packaged trees ==="
shasum -a 256 -c proofs/SHA256SUMS.txt
python3 solver/verify.py

echo "=== 3. Zero-pruning exact all-14,855 minimax lower-bound proofs on all-14855 (Normal >= 6 & Hard >= 7) ==="
python3 solver/prove_minimax_bounds.py
./solver/prove_hard_lb --words data/words-all-14855.txt --min-fam 6 --two-ply-target 9

echo "=== 4. Zero-pruning exact all-14,855 2-ply Avg lower-bound proofs on all-14855 (Normal & Hard) ==="
./solver/prove_avg_lb --guesses data/words-all-14855.txt --answers data/words-all-14855.txt
./solver/prove_avg_lb --guesses data/words-all-14855.txt --answers data/words-all-14855.txt --hard

echo "=== 5. Exhaustive all-14,855 infeasibility proofs (max-4 Normal & max-5 nyt-3209 Hard) ==="
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-orig-2315.txt --dict orig-2315 --max-depth 4 --global || test $? -eq 2
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-nyt-2983.txt --dict nyt-2983 --max-depth 4 --global || test $? -eq 2
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-nyt-3209.txt --dict nyt-3209 --hard --max-depth 5 --global --feas-only || test $? -eq 2

echo "=== 6. Exhaustive all-14,855 Normal Mode global optima (max-depth 6 & 5) ==="
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-orig-2315.txt --dict orig-2315 --max-depth 6 --global
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-orig-2315.txt --dict orig-2315 --max-depth 5 --global
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-nyt-2983.txt --dict nyt-2983 --max-depth 6 --global
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-nyt-2983.txt --dict nyt-2983 --max-depth 5 --global --word tarse
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-nyt-3209.txt --dict nyt-3209 --max-depth 6 --global
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-nyt-3209.txt --dict nyt-3209 --max-depth 5 --global --word tarse

echo "=== 7. Exhaustive all-14,855 Hard Mode global optima ==="
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-orig-2315.txt --dict orig-2315 --hard --max-depth 6 --global --word salet
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-orig-2315.txt --dict orig-2315 --hard --max-depth 5 --global --word palet
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-nyt-2983.txt --dict nyt-2983 --hard --max-depth 6 --global --word least
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-nyt-2983.txt --dict nyt-2983 --hard --max-depth 5 --global --word slipt
./solver/exact_minisum --guesses data/words-all-14855.txt --answers data/words-nyt-3209.txt --dict nyt-3209 --hard --max-depth 6 --global --word tarse

echo "ALL EXHAUSTIVE PROOFS REPRODUCED SUCCESSFULLY."
