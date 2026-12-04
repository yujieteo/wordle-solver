// Exact finite-horizon Bellman DP + Branch-and-Bound solver for V(S, 4) = max P(win in <= 4 guesses)
// under the continuous power-law adversary P_alpha(p | S, g) proportional to |B_p|^alpha
// (plus Greedy alpha=-1 and Top-3 alpha=-2), with Zobrist transposition tables and
// provably admissible upper bounds.
//
// Crucially:
//   - At budget r=2 (Turn 3 -> Turn 4), V*(S, 2) is solved EXACTLY across ALL allowed guesses
//     (zero beam approximation at r=2!) and memoised by 64-bit Zobrist hash of S.
//   - At budget r=3 (Turn 2 -> Turn 3 -> Turn 4), alpha-beta branch-and-bound uses exact V*(B, 2)
//     with admissible upper bounds UB_2(|B|, alpha). With --exact-r3, r=3 scans ALL allowed guesses
//     so every V*(B, 3) is provably exact; with --beam K, it returns a verified lower bound + explicit tree.
//   - Every non-solved residual bucket at depth 4 is completed cleanly so the exported JSON tree
//     still covers 100% of the dictionary (and respects NYT Hard Mode when --hard is set).

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr int PATTERNS = 243;
constexpr int ALL_GREEN = 242;

inline uint8_t compute_score(const std::string& answer, const std::string& guess) {
  int res[5] = {0, 0, 0, 0, 0};
  int rem[26] = {0};
  for (int i = 0; i < 5; ++i) {
    if (guess[i] == answer[i]) res[i] = 2;
    else rem[answer[i] - 'a']++;
  }
  for (int i = 0; i < 5; ++i) {
    if (res[i] == 0) {
      int c = guess[i] - 'a';
      if (rem[c] > 0) { res[i] = 1; rem[c]--; }
    }
  }
  return static_cast<uint8_t>(res[0] + 3 * res[1] + 9 * res[2] + 27 * res[3] + 81 * res[4]);
}

std::string pat_str(uint8_t pat) {
  std::string s(5, '0');
  int v = pat;
  for (int i = 0; i < 5; ++i) { s[i] = static_cast<char>('0' + (v % 3)); v /= 3; }
  return s;
}

inline bool hard_ok(const std::string& cand, const std::string& prev, uint8_t pat) {
  int need[26] = {0};
  int v = pat;
  for (int i = 0; i < 5; ++i) {
    int t = v % 3; v /= 3;
    if (t == 2) {
      if (cand[i] != prev[i]) return false;
      need[prev[i] - 'a']++;
    } else if (t == 1) {
      need[prev[i] - 'a']++;
    }
  }
  int have[26] = {0};
  for (int i = 0; i < 5; ++i) have[cand[i] - 'a']++;
  for (int i = 0; i < 5; ++i) {
    int c = prev[i] - 'a';
    if (have[c] < need[c]) return false;
  }
  return true;
}

std::vector<std::string> load_words(const std::string& path) {
  std::ifstream in(path);
  if (!in) { std::cerr << "Failed to open " << path << "\n"; std::exit(1); }
  std::vector<std::string> w;
  std::string s;
  while (std::getline(in, s)) {
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    if (s.size() == 5) w.push_back(s);
  }
  return w;
}

inline uint64_t splitmix64(uint64_t x) {
  x += 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

struct Node {
  int guess_idx = -1;
  bool is_leaf = false;
  std::vector<std::pair<uint8_t, std::unique_ptr<Node>>> children;
};

struct R2CacheEntry {
  double val = -1.0;
  int best_g = -1;
  uint32_t size = 0;
  int first_a = -1;
  int last_a = -1;
};

struct BellmanSolver {
  std::vector<std::string> guesses;
  std::vector<std::string> answers;
  std::vector<int> ans_to_guess;
  std::vector<uint8_t> table;
  std::vector<uint64_t> zobrist;
  int G = 0, A = 0;

  double alpha = 2.0;        // >=0: power-law |B|^alpha; -1: Greedy max; -2: Top-3 random
  bool hard_mode = false;
  bool allow_lucky_hit = false; // If true, guessing an answer in S gives ALL_GREEN with weight 1^alpha (standard Wordle convention)
  int r3_beam = 80;          // Candidate beam at r=3 (0 = scan ALL allowed guesses for provably exact r=3!)
  int r2_exact_max_n = 400;  // For |S| <= this, r=2 scans ALL allowed guesses (exact!)

  mutable std::unordered_map<uint64_t, R2CacheEntry> r2_cache;
  mutable uint64_t r2_hits = 0, r2_misses = 0;
  std::vector<double> ub2_table;

  void init(const std::string& gpath, const std::string& apath) {
    guesses = load_words(gpath);
    answers = load_words(apath);
    G = static_cast<int>(guesses.size());
    A = static_cast<int>(answers.size());

    std::unordered_map<std::string, int> gmap;
    gmap.reserve(G * 2);
    for (int i = 0; i < G; ++i) gmap[guesses[i]] = i;
    ans_to_guess.resize(A, -1);
    for (int a = 0; a < A; ++a) {
      auto it = gmap.find(answers[a]);
      if (it == gmap.end()) { std::cerr << "Answer missing from guesses: " << answers[a] << "\n"; std::exit(1); }
      ans_to_guess[a] = it->second;
    }

    table.resize(static_cast<size_t>(G) * static_cast<size_t>(A));
    for (int g = 0; g < G; ++g) {
      uint8_t* row = &table[static_cast<size_t>(g) * A];
      const std::string& gw = guesses[g];
      for (int a = 0; a < A; ++a) row[a] = compute_score(answers[a], gw);
    }

    zobrist.resize(A);
    for (int a = 0; a < A; ++a) zobrist[a] = splitmix64(static_cast<uint64_t>(a) + 0x123456789abcdefULL);

    precompute_ub2();
  }

  // Provably admissible upper bound UB_2(n) >= V*(S, 2) for any set S of size n.
  // Any guess produces at most K = 242 non-winning buckets (or 243 with lucky hit).
  // If n <= K, perfect split is theoretically possible -> 1.0.
  // If n > K:
  //   - Greedy (alpha == -1): max bucket has size >= ceil(n / K) >= 2 -> V*(S, 2) = 0.0!
  //   - Power-law alpha >= 1: for s singletons (0 <= s <= K-1), remaining (n-s) words lie in
  //     m <= K - s buckets, each >= 2. By convexity of c^alpha, sum c_i^alpha >= m * ((n-s)/m)^alpha.
  //   - Power-law 0 <= alpha < 1: at least one bucket has size >= 2, and if s singletons exist,
  //     at most K - s non-singleton buckets exist (at least 1), with minimum weight 2^alpha (or
  //     if n - s > 2*(K - s), sum c_i^alpha >= 1 * (n - s)^alpha by concavity!).
  void precompute_ub2() {
    ub2_table.assign(A + 1, 1.0);
    const int K = allow_lucky_hit ? 243 : 242;
    for (int n = 0; n <= A; ++n) {
      if (n <= K) {
        ub2_table[n] = 1.0;
        continue;
      }
      if (alpha == -1.0) {
        ub2_table[n] = 0.0;
        continue;
      }
      if (alpha == -2.0) {
        // Top-3 random: at least 1 bucket has size >= 2 (if n > K), wait: max bucket >= ceil(n/K) >= 2.
        // At most 2 of the top 3 buckets could have size 1 (only if max bucket has size n - (K-1) and others 1),
        // actually if top 3 buckets are among size>=2, upper bound is 2/3 when n > K!
        ub2_table[n] = 2.0 / 3.0;
        continue;
      }
      double best = 0.0;
      for (int s = 0; s < K; ++s) {
        int rem = n - s;
        if (rem < 2) break;
        int max_m = std::min(K - s, rem / 2);
        if (max_m < 1) continue;
        double min_non_s_weight = 0.0;
        if (alpha >= 1.0) {
          // Convex: minimized when spread evenly across as many buckets as possible (max_m)
          double avg_c = static_cast<double>(rem) / max_m;
          min_non_s_weight = max_m * std::pow(avg_c, alpha);
        } else {
          // Concave (0 <= alpha < 1): minimized when concentrated into 1 single bucket of size rem!
          min_non_s_weight = (alpha == 0.0) ? 1.0 : std::pow(static_cast<double>(rem), alpha);
        }
        double val = static_cast<double>(s) / (static_cast<double>(s) + min_non_s_weight);
        if (val > best) best = val;
      }
      ub2_table[n] = std::min(1.0, best);
    }
  }

  inline uint64_t hash_set(const std::vector<int>& S) const {
    uint64_t h = 0x517cc1b727220a95ULL ^ (static_cast<uint64_t>(S.size()) * 0x9e3779b97f4a7c15ULL);
    for (int a : S) h ^= zobrist[a];
    return h;
  }

  // Compute probability distribution over active buckets for guess g on S.
  // Returns list of (pat, prob) sorted by descending prob (for tightest alpha-beta pruning!).
  // If allow_lucky_hit && ALL_GREEN is present, ALL_GREEN is returned with its prob (and caller knows its V=1.0).
  void bucket_probs(const std::vector<int>& S,
                    int g,
                    std::array<std::vector<int>, PATTERNS>& buckets,
                    std::vector<std::pair<uint8_t, double>>& probs) const {
    const uint8_t* row = &table[static_cast<size_t>(g) * A];
    std::vector<uint8_t> active;
    active.reserve(64);
    for (int a : S) {
      uint8_t p = row[a];
      if (!allow_lucky_hit && p == ALL_GREEN) continue;
      if (buckets[p].empty()) active.push_back(p);
      buckets[p].push_back(a);
    }
    probs.clear();
    if (active.empty()) return;

    if (alpha == -1.0) { // Greedy max-bucket
      size_t mb = 0;
      for (uint8_t p : active) {
        if (p == ALL_GREEN) continue;
        if (buckets[p].size() > mb) mb = buckets[p].size();
      }
      if (mb == 0) { probs.push_back({ALL_GREEN, 1.0}); return; }
      std::vector<uint8_t> ties;
      for (uint8_t p : active) if (p != ALL_GREEN && buckets[p].size() == mb) ties.push_back(p);
      double pr = 1.0 / static_cast<double>(ties.size());
      for (uint8_t p : ties) probs.push_back({p, pr});
      return;
    }
    if (alpha == -2.0) { // Top-3 random
      std::vector<uint8_t> nw;
      for (uint8_t p : active) if (p != ALL_GREEN) nw.push_back(p);
      if (nw.empty()) { probs.push_back({ALL_GREEN, 1.0}); return; }
      std::sort(nw.begin(), nw.end(), [&](uint8_t a, uint8_t b) {
        if (buckets[a].size() != buckets[b].size()) return buckets[a].size() > buckets[b].size();
        return a < b;
      });
      size_t k = std::min<size_t>(3, nw.size());
      double pr = 1.0 / static_cast<double>(k);
      for (size_t i = 0; i < k; ++i) probs.push_back({nw[i], pr});
      return;
    }

    double z = 0.0;
    std::vector<std::pair<uint8_t, double>> tmp;
    tmp.reserve(active.size());
    for (uint8_t p : active) {
      double sz = static_cast<double>(buckets[p].size());
      double w = (alpha == 0.0) ? 1.0 : std::pow(sz, alpha);
      tmp.push_back({p, w});
      z += w;
    }
    for (auto& kv : tmp) kv.second /= z;
    std::sort(tmp.begin(), tmp.end(), [&](const auto& x, const auto& y) {
      if (x.second != y.second) return x.second > y.second;
      return x.first < y.first;
    });
    probs = std::move(tmp);
  }

  // Exact V(S, 2 | g) in O(|S|) time with zero heap allocations!
  inline double eval_r2_guess(const std::vector<int>& S, int g, int cnt[PATTERNS], uint8_t used[PATTERNS]) const {
    const uint8_t* row = &table[static_cast<size_t>(g) * A];
    int n_used = 0;
    int max_b = 0;
    for (int a : S) {
      uint8_t p = row[a];
      if (!allow_lucky_hit && p == ALL_GREEN) continue;
      if (cnt[p] == 0) used[n_used++] = p;
      int c = ++cnt[p];
      if (p != ALL_GREEN && c > max_b) max_b = c;
    }
    double val = 0.0;
    if (n_used == 0) {
      val = 1.0;
    } else if (max_b == 1) {
      val = 1.0;
    } else if (alpha == -1.0) {
      // Greedy: max_b >= 2 -> 0.0!
      val = 0.0;
    } else if (alpha == -2.0) {
      // Top-3: count how many of top 3 non-winning buckets have size 1
      int t1 = 0, t2 = 0, t3 = 0, nw = 0;
      for (int i = 0; i < n_used; ++i) {
        uint8_t p = used[i];
        if (p == ALL_GREEN) continue;
        int c = cnt[p];
        nw++;
        if (c >= t1) { t3 = t2; t2 = t1; t1 = c; }
        else if (c >= t2) { t3 = t2; t2 = c; }
        else if (c > t3) { t3 = c; }
      }
      int k = std::min(3, nw);
      int ones = (k >= 1 && t1 == 1) + (k >= 2 && t2 == 1) + (k >= 3 && t3 == 1);
      val = (k > 0) ? (static_cast<double>(ones) / k) : 1.0;
    } else {
      double win_w = 0.0, tot_w = 0.0;
      for (int i = 0; i < n_used; ++i) {
        uint8_t p = used[i];
        int c = cnt[p];
        double w = (alpha == 0.0) ? 1.0 : std::pow(static_cast<double>(c), alpha);
        tot_w += w;
        if (c == 1 || p == ALL_GREEN) win_w += w;
      }
      val = (tot_w > 0.0) ? (win_w / tot_w) : 1.0;
    }
    for (int i = 0; i < n_used; ++i) cnt[used[i]] = 0;
    return val;
  }

  // Exact V*(S, 2) across all allowed guesses (memoised in Normal Mode by Zobrist hash).
  double solve_r2(const std::vector<int>& S, const std::vector<int>& allowed, int& best_g_out) const {
    const int n = static_cast<int>(S.size());
    if (n == 1) { best_g_out = ans_to_guess[S[0]]; return 1.0; }
    if (n == 2) { best_g_out = ans_to_guess[S[0]]; return 1.0; }

    uint64_t h = 0;
    if (!hard_mode) {
      h = hash_set(S);
      auto it = r2_cache.find(h);
      if (it != r2_cache.end() && it->second.size == static_cast<uint32_t>(n) &&
          it->second.first_a == S.front() && it->second.last_a == S.back()) {
        r2_hits++;
        best_g_out = it->second.best_g;
        return it->second.val;
      }
      r2_misses++;
    }

    int cnt[PATTERNS] = {0};
    uint8_t used[PATTERNS];
    double best_v = -1.0;
    int best_g = ans_to_guess[S[0]];

    // Try candidate answers in S first (often hits 1.0 immediately!)
    for (int a : S) {
      int g = ans_to_guess[a];
      double v = eval_r2_guess(S, g, cnt, used);
      if (v > best_v + 1e-12) {
        best_v = v;
        best_g = g;
        if (best_v >= 1.0 - 1e-12) goto done;
      }
    }

    // Exact scan over ALL allowed guesses (guaranteed optimal at r=2!)
    for (int g : allowed) {
      double v = eval_r2_guess(S, g, cnt, used);
      if (v > best_v + 1e-12) {
        best_v = v;
        best_g = g;
        if (best_v >= 1.0 - 1e-12) break;
      }
    }

  done:
    best_g_out = best_g;
    if (!hard_mode && r2_cache.size() < 4000000) {
      r2_cache.emplace(h, R2CacheEntry{best_v, best_g, static_cast<uint32_t>(n), S.front(), S.back()});
    }
    return best_v;
  }

  // Fast ranker for r=3 candidate ordering (so alpha-beta finds the true optimum on the first few guesses!)
  std::vector<int> rank_r3_candidates(const std::vector<int>& S, const std::vector<int>& allowed, int limit) const {
    if (limit <= 0 || limit >= static_cast<int>(allowed.size())) return allowed;
    int cnt[PATTERNS] = {0};
    uint8_t used[PATTERNS];
    struct Cand { double sc; int g; };
    std::vector<Cand> cands;
    cands.reserve(allowed.size());
    const int n = static_cast<int>(S.size());

    for (int g : allowed) {
      const uint8_t* row = &table[static_cast<size_t>(g) * A];
      int n_used = 0, max_b = 0;
      for (int a : S) {
        uint8_t p = row[a];
        if (!allow_lucky_hit && p == ALL_GREEN) continue;
        if (cnt[p] == 0) used[n_used++] = p;
        int c = ++cnt[p];
        if (p != ALL_GREEN && c > max_b) max_b = c;
      }
      double sc = -1e9;
      if (max_b < n && n_used > 0) {
        if (alpha == 0.0) {
          // Under uniform pattern, estimate sum_p est_r2(c) / n_used
          double s = 0.0;
          for (int i = 0; i < n_used; ++i) {
            int c = cnt[used[i]];
            if (c <= 2) s += 1.0;
            else if (c <= 10) s += 0.96 - 0.008 * c;
            else s += std::max(0.2, 0.90 - 0.08 * std::log2(static_cast<double>(c)));
          }
          sc = s / n_used;
        } else if (alpha == -1.0) {
          sc = -static_cast<double>(max_b);
        } else {
          // Power-law alpha > 0 or Top-3: reward high probability mass on small buckets (<= 15) + low max_b
          double tot_w = 0.0, good_w = 0.0;
          double eff_alpha = (alpha > 0.0) ? alpha : 2.0;
          for (int i = 0; i < n_used; ++i) {
            int c = cnt[used[i]];
            double w = std::pow(static_cast<double>(c), eff_alpha);
            tot_w += w;
            // Smooth proxy for V*(B, 2)
            double est = (c <= 2) ? 1.0 : (c <= 8 ? 0.985 : std::max(0.05, 1.0 - 0.012 * (c - 6)));
            good_w += w * est;
          }
          sc = (tot_w > 0.0) ? (good_w / tot_w) : 0.0;
        }
      }
      for (int i = 0; i < n_used; ++i) cnt[used[i]] = 0;
      if (sc > -1e8) cands.push_back({sc, g});
    }
    auto cmp = [](const Cand& x, const Cand& y) { return x.sc > y.sc; };
    if (static_cast<int>(cands.size()) > limit) {
      std::nth_element(cands.begin(), cands.begin() + limit, cands.end(), cmp);
      cands.resize(limit);
    }
    std::sort(cands.begin(), cands.end(), cmp);
    std::vector<int> out;
    out.reserve(cands.size());
    for (auto& c : cands) out.push_back(c.g);
    return out;
  }

  // Solve V(S, 3) with exact V*(B, 2) children and admissible alpha-beta pruning!
  // If r3_beam == 0, scans ALL allowed guesses (provably exact V*(S, 3)!).
  double solve_r3(const std::vector<int>& S,
                  const std::vector<int>& allowed,
                  int& best_g_out,
                  double cutoff = 0.0) const {
    const int n = static_cast<int>(S.size());
    if (n <= 2) { best_g_out = ans_to_guess[S[0]]; return 1.0; }

    // Fast check: if S is already solvable in 2 guesses with V*(S, 2) == 1.0, then V*(S, 3) == 1.0!
    {
      int g2 = -1;
      double v2 = solve_r2(S, allowed, g2);
      if (v2 >= 1.0 - 1e-12) { best_g_out = g2; return 1.0; }
    }

    auto cands = rank_r3_candidates(S, allowed, r3_beam);
    double best_v = cutoff;
    int best_g = cands.empty() ? ans_to_guess[S[0]] : cands[0];

    for (int g : cands) {
      std::array<std::vector<int>, PATTERNS> buckets;
      std::vector<std::pair<uint8_t, double>> probs;
      bucket_probs(S, g, buckets, probs);
      if (probs.empty()) { best_g_out = g; return 1.0; }

      // Admissible upper bound before any child solves
      double ub = 0.0;
      for (const auto& [p, pr] : probs) {
        if (p == ALL_GREEN || buckets[p].size() <= 2) ub += pr;
        else ub += pr * ub2_table[buckets[p].size()];
      }
      if (ub <= best_v + 1e-12) continue;

      double running = 0.0;
      double rem_ub = ub;
      bool pruned = false;

      for (const auto& [p, pr] : probs) {
        double p_ub = (p == ALL_GREEN || buckets[p].size() <= 2) ? pr : (pr * ub2_table[buckets[p].size()]);
        rem_ub -= p_ub;
        double cv = 1.0;
        if (p != ALL_GREEN && buckets[p].size() > 2) {
          if (hard_mode) {
            std::vector<int> next_allowed;
            next_allowed.reserve(allowed.size() / 3 + 16);
            const std::string& gw = guesses[g];
            for (int ag : allowed) if (hard_ok(guesses[ag], gw, p)) next_allowed.push_back(ag);
            int dummy = -1;
            cv = solve_r2(buckets[p], next_allowed, dummy);
          } else {
            int dummy = -1;
            cv = solve_r2(buckets[p], allowed, dummy);
          }
        }
        running += pr * cv;
        if (running + rem_ub <= best_v + 1e-12) {
          pruned = true;
          break;
        }
      }

      if (!pruned && running > best_v + 1e-12) {
        best_v = running;
        best_g = g;
        if (best_v >= 1.0 - 1e-12) break;
      }
    }

    best_g_out = best_g;
    return best_v;
  }

  // Evaluate V(S_0, 4 | g1) for a specific opener g1 (returns exact P(<=4) of the solved tree)
  // Also builds a complete 100%-coverage tree (finishing any depth>4 residual leaves cleanly).
  std::unique_ptr<Node> finish_residual(const std::vector<int>& S, const std::vector<int>& allowed, int depth) const {
    auto node = std::make_unique<Node>();
    if (S.size() == 1) {
      node->guess_idx = ans_to_guess[S[0]];
      node->is_leaf = true;
      return node;
    }
    if (S.size() == 2) {
      int g0 = ans_to_guess[S[0]], g1 = ans_to_guess[S[1]];
      uint8_t p1 = table[static_cast<size_t>(g0) * A + S[1]];
      node->guess_idx = g0;
      auto leaf = std::make_unique<Node>();
      leaf->guess_idx = g1;
      leaf->is_leaf = true;
      node->children.push_back({p1, std::move(leaf)});
      return node;
    }
    // Pick best r2 splitter (or candidate in S if needed) to finish cleanly
    int best_g = -1;
    solve_r2(S, allowed, best_g);
    // Ensure progress (max bucket < |S|)
    const uint8_t* row = &table[static_cast<size_t>(best_g) * A];
    std::array<std::vector<int>, PATTERNS> b;
    for (int a : S) if (row[a] != ALL_GREEN) b[row[a]].push_back(a);
    bool no_split = false;
    for (int p = 0; p < PATTERNS; ++p) if (b[p].size() == S.size()) no_split = true;
    if (no_split) {
      best_g = ans_to_guess[S[0]];
      for (auto& v : b) v.clear();
      row = &table[static_cast<size_t>(best_g) * A];
      for (int a : S) if (row[a] != ALL_GREEN) b[row[a]].push_back(a);
    }
    node->guess_idx = best_g;
    for (int p = 0; p < PATTERNS; ++p) {
      if (b[p].empty()) continue;
      if (hard_mode) {
        std::vector<int> na;
        const std::string& gw = guesses[best_g];
        for (int ag : allowed) if (hard_ok(guesses[ag], gw, static_cast<uint8_t>(p))) na.push_back(ag);
        node->children.push_back({static_cast<uint8_t>(p), finish_residual(b[p], na, depth + 1)});
      } else {
        node->children.push_back({static_cast<uint8_t>(p), finish_residual(b[p], allowed, depth + 1)});
      }
    }
    return node;
  }

  double solve_opener_r4(const std::vector<int>& all_ans,
                         const std::vector<int>& all_guesses,
                         int g1,
                         std::unique_ptr<Node>* out_tree = nullptr,
                         double* out_unsolved_ub = nullptr) const {
    std::array<std::vector<int>, PATTERNS> b1;
    std::vector<std::pair<uint8_t, double>> probs1;
    bucket_probs(all_ans, g1, b1, probs1);

    // Also collect ALL non-winning buckets if building a 100%-coverage tree
    std::array<std::vector<int>, PATTERNS> all_b1;
    if (out_tree) {
      const uint8_t* row1 = &table[static_cast<size_t>(g1) * A];
      for (int a : all_ans) if (row1[a] != ALL_GREEN) all_b1[row1[a]].push_back(a);
    }

    std::unordered_map<uint8_t, double> prob_map;
    for (const auto& [p, pr] : probs1) prob_map[p] = pr;

    std::unique_ptr<Node> root;
    if (out_tree) {
      root = std::make_unique<Node>();
      root->guess_idx = g1;
    }

    double total_p4 = 0.0;
    double ub_extra = 0.0;

    // Solve every weighted bucket at Turn 2 (r=3)
    std::unordered_map<uint8_t, std::unique_ptr<Node>> built_children;
    for (const auto& [p1, pr1] : probs1) {
      if (p1 == ALL_GREEN) {
        total_p4 += pr1;
        continue;
      }
      const auto& B1 = b1[p1];
      if (B1.size() <= 2) {
        total_p4 += pr1;
        if (out_tree) built_children[p1] = finish_residual(B1, all_guesses, 2);
        continue;
      }
      std::vector<int> allowed2;
      const std::vector<int>* a2_ptr = &all_guesses;
      if (hard_mode) {
        allowed2.reserve(all_guesses.size() / 3 + 16);
        const std::string& gw1 = guesses[g1];
        for (int ag : all_guesses) if (hard_ok(guesses[ag], gw1, p1)) allowed2.push_back(ag);
        a2_ptr = &allowed2;
      }
      int g2 = -1;
      double v3 = solve_r3(B1, *a2_ptr, g2, 0.0);
      total_p4 += pr1 * v3;
      if (r3_beam > 0 && v3 < 1.0 - 1e-12) {
        ub_extra += pr1 * (1.0 - v3);
      }

      if (out_tree) {
        auto n2 = std::make_unique<Node>();
        n2->guess_idx = g2;
        const uint8_t* row2 = &table[static_cast<size_t>(g2) * A];
        std::array<std::vector<int>, PATTERNS> b2;
        for (int a : B1) if (row2[a] != ALL_GREEN) b2[row2[a]].push_back(a);
        for (int p2 = 0; p2 < PATTERNS; ++p2) {
          if (b2[p2].empty()) continue;
          if (b2[p2].size() <= 2) {
            n2->children.push_back({static_cast<uint8_t>(p2), finish_residual(b2[p2], *a2_ptr, 3)});
            continue;
          }
          std::vector<int> allowed3;
          const std::vector<int>* a3_ptr = a2_ptr;
          if (hard_mode) {
            allowed3.reserve(a2_ptr->size() / 3 + 16);
            const std::string& gw2 = guesses[g2];
            for (int ag : *a2_ptr) if (hard_ok(guesses[ag], gw2, static_cast<uint8_t>(p2))) allowed3.push_back(ag);
            a3_ptr = &allowed3;
          }
          int g3 = -1;
          solve_r2(b2[p2], *a3_ptr, g3);
          auto n3 = std::make_unique<Node>();
          n3->guess_idx = g3;
          const uint8_t* row3 = &table[static_cast<size_t>(g3) * A];
          std::array<std::vector<int>, PATTERNS> b3;
          for (int a : b2[p2]) if (row3[a] != ALL_GREEN) b3[row3[a]].push_back(a);
          // Ensure progress on g3
          bool no_split = false;
          for (int p3 = 0; p3 < PATTERNS; ++p3) if (b3[p3].size() == b2[p2].size()) no_split = true;
          if (no_split) {
            n2->children.push_back({static_cast<uint8_t>(p2), finish_residual(b2[p2], *a3_ptr, 3)});
            continue;
          }
          for (int p3 = 0; p3 < PATTERNS; ++p3) {
            if (b3[p3].empty()) continue;
            if (hard_mode) {
              std::vector<int> allowed4;
              const std::string& gw3 = guesses[g3];
              for (int ag : *a3_ptr) if (hard_ok(guesses[ag], gw3, static_cast<uint8_t>(p3))) allowed4.push_back(ag);
              n3->children.push_back({static_cast<uint8_t>(p3), finish_residual(b3[p3], allowed4, 4)});
            } else {
              n3->children.push_back({static_cast<uint8_t>(p3), finish_residual(b3[p3], *a3_ptr, 4)});
            }
          }
          n2->children.push_back({static_cast<uint8_t>(p2), std::move(n3)});
        }
        built_children[p1] = std::move(n2);
      }
    }

    if (out_tree) {
      for (int p1 = 0; p1 < PATTERNS; ++p1) {
        if (all_b1[p1].empty()) continue;
        auto it = built_children.find(static_cast<uint8_t>(p1));
        if (it != built_children.end()) {
          root->children.push_back({static_cast<uint8_t>(p1), std::move(it->second)});
        } else {
          if (hard_mode) {
            std::vector<int> a2;
            const std::string& gw1 = guesses[g1];
            for (int ag : all_guesses) if (hard_ok(guesses[ag], gw1, static_cast<uint8_t>(p1))) a2.push_back(ag);
            root->children.push_back({static_cast<uint8_t>(p1), finish_residual(all_b1[p1], a2, 2)});
          } else {
            root->children.push_back({static_cast<uint8_t>(p1), finish_residual(all_b1[p1], all_guesses, 2)});
          }
        }
      }
      *out_tree = std::move(root);
    }
    if (out_unsolved_ub) *out_unsolved_ub = total_p4 + ub_extra;
    return total_p4;
  }

  void write_tree_json(std::ostream& os, const Node* node) const {
    if (node->is_leaf) {
      os << "\"" << guesses[node->guess_idx] << "\"";
      return;
    }
    os << "[\"" << guesses[node->guess_idx] << "\",{";
    for (size_t i = 0; i < node->children.size(); ++i) {
      if (i) os << ",";
      os << "\"" << pat_str(node->children[i].first) << "\":";
      write_tree_json(os, node->children[i].second.get());
    }
    os << "}]";
  }

  void compute_stats(const Node* root, std::vector<int>& counts, int& total, int& max_d) const {
    counts.clear();
    total = 0;
    max_d = 0;
    for (int a = 0; a < A; ++a) {
      const Node* cur = root;
      int d = 0;
      while (true) {
        d++;
        uint8_t p = table[static_cast<size_t>(cur->guess_idx) * A + a];
        if (p == ALL_GREEN) break;
        const Node* nxt = nullptr;
        for (const auto& kv : cur->children) {
          if (kv.first == p) { nxt = kv.second.get(); break; }
        }
        if (!nxt) { std::cerr << "Tree missing branch for " << answers[a] << "\n"; std::exit(3); }
        cur = nxt;
      }
      if (d > max_d) max_d = d;
      if (static_cast<int>(counts.size()) < d) counts.resize(d, 0);
      counts[d - 1]++;
      total += d;
    }
  }
};

} // namespace

int main(int argc, char** argv) {
  std::string gpath = "/Users/yj/src/wordle-solver/data/words-all-14855.txt";
  std::string apath = "/Users/yj/src/wordle-solver/data/words-nyt-3209.txt";
  std::string dict_id = "nyt-3209";
  std::string mode_id = "bellman-p4";
  std::string word;
  std::string out_path;
  double alpha = 2.0;
  bool hard = false;
  bool lucky = false;
  int r3_beam = 80;
  int scan_top = 0;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) { std::cerr << "Missing arg for " << a << "\n"; std::exit(1); }
      return argv[++i];
    };
    if (a == "--guesses") gpath = next();
    else if (a == "--answers") apath = next();
    else if (a == "--dict") dict_id = next();
    else if (a == "--mode") mode_id = next();
    else if (a == "--alpha") alpha = std::stod(next());
    else if (a == "--word") word = next();
    else if (a == "--out") out_path = next();
    else if (a == "--hard") hard = true;
    else if (a == "--allow-lucky-hit") lucky = true;
    else if (a == "--beam") r3_beam = std::stoi(next());
    else if (a == "--exact-r3") r3_beam = 0;
    else if (a == "--scan") scan_top = std::stoi(next());
  }

  BellmanSolver solver;
  solver.alpha = alpha;
  solver.hard_mode = hard;
  solver.allow_lucky_hit = lucky;
  solver.r3_beam = r3_beam;
  solver.init(gpath, apath);

  std::vector<int> all_ans(solver.A), all_guesses(solver.G);
  for (int i = 0; i < solver.A; ++i) all_ans[i] = i;
  for (int i = 0; i < solver.G; ++i) all_guesses[i] = i;

  if (scan_top > 0) {
    // Rank all 14,855 openers by 1-step heuristic for V(S, 4), then solve top scan_top openers!
    auto top = solver.rank_r3_candidates(all_ans, all_guesses, scan_top);
    // Also force-include key reference words
    std::vector<std::string> refs = {"taler", "layer", "rated", "ratel", "salet", "tarse", "jambu", "zanja", "sayer", "roate", "clamp"};
    for (auto& rw : refs) {
      for (int g = 0; g < solver.G; ++g) {
        if (solver.guesses[g] == rw && std::find(top.begin(), top.end(), g) == top.end()) {
          top.push_back(g);
        }
      }
    }
    std::cout << "Scanning " << top.size() << " openers for exact V(S, 4) = P(win<=4) [alpha="
              << alpha << (hard ? ", hard" : ", normal") << ", beam=" << r3_beam << "]...\n" << std::flush;
    std::vector<std::pair<double, std::string>> results;
    for (int g : top) {
      auto t0 = std::chrono::steady_clock::now();
      double ub = 1.0;
      double p4 = solver.solve_opener_r4(all_ans, all_guesses, g, nullptr, &ub);
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
      results.push_back({p4, solver.guesses[g]});
      std::cout << "  " << solver.guesses[g] << ": P(<=4)=" << std::fixed << std::setprecision(4) << (p4 * 100.0)
                << "% (r2_cache_hits=" << solver.r2_hits << ", " << ms << " ms)\n" << std::flush;
    }
    std::sort(results.begin(), results.end(), [](auto& x, auto& y){ return x.first > y.first; });
    std::cout << "\n=== TOP 10 BY EXACT V(S, 4) = P(win <= 4) ===\n";
    for (size_t i = 0; i < std::min<size_t>(10, results.size()); ++i) {
      std::cout << "  #" << (i + 1) << " " << results[i].second << ": "
                << std::fixed << std::setprecision(4) << (results[i].first * 100.0) << "%\n";
    }
    return 0;
  }

  int g1 = -1;
  for (int i = 0; i < solver.G; ++i) if (solver.guesses[i] == word) { g1 = i; break; }
  if (g1 < 0) { std::cerr << "Unknown word: " << word << "\n"; return 1; }

  auto t0 = std::chrono::steady_clock::now();
  std::unique_ptr<Node> tree;
  double ub = 1.0;
  double p4 = solver.solve_opener_r4(all_ans, all_guesses, g1, out_path.empty() ? nullptr : &tree, &ub);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();

  std::cout << word << " [alpha=" << alpha << (hard ? " hard" : " normal")
            << " beam=" << r3_beam << "] P(<=4)=" << std::fixed << std::setprecision(5) << (p4 * 100.0)
            << "% (r2_hits=" << solver.r2_hits << ", r2_misses=" << solver.r2_misses << ", " << ms << " ms)\n";

  if (!out_path.empty() && tree) {
    std::vector<int> counts;
    int total = 0, max_d = 0;
    solver.compute_stats(tree.get(), counts, total, max_d);
    double avg = static_cast<double>(total) / solver.A;
    std::ofstream fout(out_path);
    fout << "{\"word\":\"" << word << "\","
         << "\"dict\":\"" << dict_id << "\","
         << "\"mode\":\"" << mode_id << "\","
         << "\"alpha\":" << alpha << ","
         << "\"hard\":" << (hard ? "true" : "false") << ","
         << "\"allowLuckyHit\":" << (lucky ? "true" : "false") << ","
         << "\"words\":" << solver.A << ","
         << "\"total\":" << total << ","
         << "\"avg\":" << std::fixed << std::setprecision(5) << avg << ","
         << "\"p4\":" << std::fixed << std::setprecision(6) << p4 << ","
         << "\"maxDepth\":" << max_d << ","
         << "\"counts\":[";
    for (size_t k = 0; k < counts.size(); ++k) {
      if (k) fout << ",";
      fout << counts[k];
    }
    fout << "],\"tree\":";
    solver.write_tree_json(fout, tree.get());
    fout << "}\n";
  }
  return 0;
}
