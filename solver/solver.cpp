#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

constexpr int PATTERNS = 243;
constexpr int ALL_GREEN = 242; // 2 + 6 + 18 + 54 + 162

inline uint8_t compute_score(const std::string& answer, const std::string& guess) {
  int res[5] = {0, 0, 0, 0, 0};
  int rem[26] = {0};
  for (int i = 0; i < 5; ++i) {
    if (guess[i] == answer[i]) {
      res[i] = 2;
    } else {
      rem[answer[i] - 'a']++;
    }
  }
  for (int i = 0; i < 5; ++i) {
    if (res[i] == 0) {
      int c = guess[i] - 'a';
      if (rem[c] > 0) {
        res[i] = 1;
        rem[c]--;
      }
    }
  }
  return static_cast<uint8_t>(res[0] + 3 * res[1] + 9 * res[2] + 27 * res[3] + 81 * res[4]);
}

std::string pattern_to_str(uint8_t pat) {
  std::string s(5, '0');
  int v = pat;
  for (int i = 0; i < 5; ++i) {
    s[i] = static_cast<char>('0' + (v % 3));
    v /= 3;
  }
  return s;
}

// NYT Wordle Hard Mode legality check:
// Every green letter in `prev_guess` must stay at the exact same position in `cand`.
// For every letter `c`, `cand` must contain at least as many `c` as the number of
// green + yellow occurrences of `c` in `(prev_guess, pat)`.
inline bool hard_compatible(const std::string& cand, const std::string& prev_guess, uint8_t pat) {
  int needed[26] = {0};
  int v = pat;
  for (int i = 0; i < 5; ++i) {
    int t = v % 3;
    v /= 3;
    if (t == 2) {
      if (cand[i] != prev_guess[i]) return false;
      needed[prev_guess[i] - 'a']++;
    } else if (t == 1) {
      needed[prev_guess[i] - 'a']++;
    }
  }
  int have[26] = {0};
  for (int i = 0; i < 5; ++i) have[cand[i] - 'a']++;
  for (int i = 0; i < 5; ++i) {
    int c = prev_guess[i] - 'a';
    if (have[c] < needed[c]) return false;
  }
  return true;
}

std::vector<std::string> load_words(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    std::cerr << "Failed to open word list: " << path << "\n";
    std::exit(1);
  }
  std::vector<std::string> words;
  std::string line;
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
      line.pop_back();
    }
    if (line.size() == 5) words.push_back(line);
  }
  return words;
}

enum class Objective { Avg, Few5, Minimax, LuckP3 };
enum class StochModel { None, Greedy, Top3, Weighted, UniformPat };

// Lexicographic cost:
// - Avg:     (fail [> max_depth], 0, total)
// - Few5:    (fail [> max_depth], count[>= 5], total)
// - Minimax: (fail [> max_depth], count[== max_depth], total)
//   Strict minimax guarantees zero words exceed max_depth whenever feasible, and
//   secondarily minimizes the number of worst-case leaves (for adversaries that
//   randomly pick among worst-case branches), then total guesses.
struct ScoreCost {
  int64_t fail = 0;
  int64_t worst = 0;
  int64_t total = 0;

  bool operator<(const ScoreCost& o) const {
    if (fail != o.fail) return fail < o.fail;
    if (worst != o.worst) return worst < o.worst;
    return total < o.total;
  }
  ScoreCost operator+(const ScoreCost& o) const {
    return {fail + o.fail, worst + o.worst, total + o.total};
  }
};

constexpr ScoreCost INF_COST = {1000000000LL, 1000000000LL, 1000000000LL};

struct TreeNode {
  int guess_idx = -1;
  bool is_leaf = false;
  std::vector<std::pair<uint8_t, std::unique_ptr<TreeNode>>> children;
};

struct Solver {
  std::vector<std::string> guesses;
  std::vector<std::string> answers;
  std::vector<int> ans_to_guess;
  std::vector<uint8_t> table; // table[g * A + a]
  int G = 0;
  int A = 0;
  Objective objective = Objective::Avg;
  StochModel stoch_model = StochModel::None;
  bool hard_mode = false;
  int max_depth = 6;
  int beam = 60;
  int deep_beam = 25;
  bool strict_depth = false; // If true, hard-reject any branch exceeding max_depth
  bool fast_feasible = false; // If true with strict_depth, stop as soon as a fail==0 subtree is found (enables huge beams on 14,855 words!)

  std::array<uint8_t, PATTERNS> pat_greens{};

  void init(const std::string& guess_path, const std::string& ans_path) {
    for (int p = 0; p < PATTERNS; ++p) {
      int tmp = p, ng = 0;
      for (int k = 0; k < 5; ++k) { if (tmp % 3 == 2) ng++; tmp /= 3; }
      pat_greens[p] = static_cast<uint8_t>(ng);
    }
    guesses = load_words(guess_path);
    answers = load_words(ans_path);
    G = static_cast<int>(guesses.size());
    A = static_cast<int>(answers.size());

    std::unordered_map<std::string, int> gmap;
    gmap.reserve(G * 2);
    for (int i = 0; i < G; ++i) gmap[guesses[i]] = i;

    ans_to_guess.resize(A, -1);
    for (int a = 0; a < A; ++a) {
      auto it = gmap.find(answers[a]);
      if (it == gmap.end()) {
        std::cerr << "Answer not in guess list: " << answers[a] << "\n";
        std::exit(1);
      }
      ans_to_guess[a] = it->second;
    }

    table.resize(static_cast<size_t>(G) * static_cast<size_t>(A));
    for (int g = 0; g < G; ++g) {
      uint8_t* row = &table[static_cast<size_t>(g) * A];
      const std::string& gw = guesses[g];
      for (int a = 0; a < A; ++a) {
        row[a] = compute_score(answers[a], gw);
      }
    }
  }

  inline bool counts_as_worst(int depth) const {
    if (objective == Objective::Few5) return depth >= 5;
    if (objective == Objective::Minimax) return depth == max_depth;
    if (objective == Objective::LuckP3) return depth >= 4;
    return false;
  }

  struct Cand {
    int max_b;
    int trap_risk;
    double score;
    int g;
  };

  std::unique_ptr<TreeNode> make_leaf(int ans_idx) const {
    auto node = std::make_unique<TreeNode>();
    node->guess_idx = ans_to_guess[ans_idx];
    node->is_leaf = true;
    return node;
  }

  std::unique_ptr<TreeNode> make_pair_node(const std::vector<int>& S) const {
    int g0 = ans_to_guess[S[0]];
    uint8_t p1 = table[static_cast<size_t>(g0) * A + S[1]];
    auto node = std::make_unique<TreeNode>();
    node->guess_idx = g0;
    node->children.push_back({p1, make_leaf(S[1])});
    return node;
  }

  static void sort_children(TreeNode& node) {
    std::sort(node.children.begin(), node.children.end(),
              [](const auto& x, const auto& y) { return x.first < y.first; });
  }

  std::vector<int> filter_hard_allowed(const std::vector<int>& allowed, int g, uint8_t pat) const {
    std::vector<int> next_allowed;
    next_allowed.reserve(allowed.size() / 3 + 16);
    const std::string& gw = guesses[g];
    for (int ag : allowed) {
      if (hard_compatible(guesses[ag], gw, pat)) next_allowed.push_back(ag);
    }
    return next_allowed;
  }

  bool try_build_perfect_split(const std::vector<int>& S,
                               int g,
                               bool skip_all_green,
                               uint8_t seen[PATTERNS],
                               std::unique_ptr<TreeNode>& out_node) const {
    const uint8_t* row = &table[static_cast<size_t>(g) * A];
    std::fill(seen, seen + PATTERNS, 0);
    for (int a : S) {
      uint8_t p = row[a];
      if (skip_all_green && p == ALL_GREEN) continue;
      if (seen[p]) return false;
      seen[p] = 1;
    }
    out_node = std::make_unique<TreeNode>();
    out_node->guess_idx = g;
    for (int a : S) {
      uint8_t p = row[a];
      if (skip_all_green && p == ALL_GREEN) continue;
      out_node->children.push_back({p, make_leaf(a)});
    }
    sort_children(*out_node);
    return true;
  }

  bool score_candidate(const std::vector<int>& S,
                       int g,
                       const std::vector<uint8_t>& in_S,
                       int counts[PATTERNS],
                       double inv_n,
                       Cand& out) const {
    const int n = static_cast<int>(S.size());
    const uint8_t* row = &table[static_cast<size_t>(g) * A];
    std::fill(counts, counts + PATTERNS, 0);
    int max_b = 0;
    int big_buckets = 0;
    for (int a : S) {
      uint8_t p = row[a];
      int c = ++counts[p];
      if (c == 2) big_buckets++;
      if (p != ALL_GREEN && c > max_b) max_b = c;
    }
    if (max_b == n) return false;

    if (stoch_model == StochModel::UniformPat) {
      int nw = 0;
      double est = 0.0;
      for (int a : S) {
        uint8_t p = row[a];
        if (p == ALL_GREEN || counts[p] <= 0) continue;
        int c = counts[p];
        nw++;
        if (c == 1) est += 1.0;
        else if (c == 2) est += 2.0;
        else est += 2.15 + 0.06 * std::log2(static_cast<double>(c));
        counts[p] = -c;
      }
      if (nw == 0) return false;
      // Negate expected remaining guesses so higher score = better; tiny tie-break on more patterns
      double s = -(est / static_cast<double>(nw)) + 1e-5 * std::log2(static_cast<double>(nw + 1));
      out = {0, 0, s, g};
      return true;
    }

    if (stoch_model == StochModel::Weighted) {
      double ent = 0.0, wsum = 0.0, num = 0.0;
      for (int a : S) {
        uint8_t p = row[a];
        int c = counts[p];
        if (c <= 0) continue;
        double pr = c * inv_n;
        ent -= pr * std::log2(pr);
        if (p != ALL_GREEN) {
          double w = static_cast<double>(c) * static_cast<double>(c);
          wsum += w;
          double rem = (c == 1) ? 1.0 : (c == 2 ? 2.0 : 1.0 + 0.36 * std::log2(static_cast<double>(c)));
          num += w * rem;
        }
        counts[p] = -c;
      }
      double bonus = in_S[g] ? (1.0 * inv_n) : 0.0;
      // Blend entropy (for deep-tree balance) with 1-step |B|^2 cost (for crushing largest buckets)
      double b2_pen = (wsum > 0.0) ? (0.8 * (num / wsum)) : 0.0;
      out = {0, 0, ent + bonus - b2_pen, g};
      return true;
    }

    double ent = 0.0;
    int trap_risk = 0;
    for (int a : S) {
      uint8_t p = row[a];
      int c = counts[p];
      if (c <= 0) continue;
      double pr = c * inv_n;
      ent -= pr * std::log2(pr);
      if (hard_mode && p != ALL_GREEN && p != 0) {
        int ng = pat_greens[p];
        int risk = (ng == 4) ? (c * 1000) : (ng == 3 ? (c * 200) : (ng == 2 ? (c * 30) : (c * 4)));
        if (risk > trap_risk) trap_risk = risk;
      }
      counts[p] = -c;
    }
    // Reject zero-progress dead-letter words (like zhuzh/muvva leaving >78% in 00000) from topping by_trap!
    if (hard_mode && n >= 16 && max_b * 100 > n * 78) trap_risk += 10000000;
    double bonus = in_S[g] ? (1.0 * inv_n) : 0.0;
    if (objective == Objective::Minimax) {
      out = {max_b, trap_risk, ent + bonus - 0.015 * big_buckets, g};
    } else {
      double max_pen = (objective == Objective::Few5) ? (0.04 * std::log2(static_cast<double>(std::max(1, max_b)))) : 0.0;
      out = {0, trap_risk, ent + bonus - max_pen, g};
    }
    return true;
  }

  std::vector<int> select_minimax_candidates(std::vector<Cand>& cands, int limit) const {
    int half = std::max(1, limit / 2);
    auto cmp_maxb = [](const Cand& x, const Cand& y) {
      if (x.max_b != y.max_b) return x.max_b < y.max_b;
      if (x.trap_risk != y.trap_risk) return x.trap_risk < y.trap_risk;
      return x.score > y.score;
    };
    auto cmp_trap = [](const Cand& x, const Cand& y) {
      if (x.trap_risk != y.trap_risk) return x.trap_risk < y.trap_risk;
      return x.score > y.score;
    };
    auto cmp_ent = [](const Cand& x, const Cand& y) { return x.score > y.score; };

    std::vector<Cand> by_ent = cands;
    std::vector<Cand> by_trap;
    if (hard_mode) {
      by_trap = cands;
      int tk = std::max(1, (limit * 2) / 3);
      if (static_cast<int>(by_trap.size()) > tk) {
        std::nth_element(by_trap.begin(), by_trap.begin() + tk, by_trap.end(), cmp_trap);
        by_trap.resize(tk);
      }
      std::sort(by_trap.begin(), by_trap.end(), cmp_trap);
    }

    if (static_cast<int>(cands.size()) > half) {
      std::nth_element(cands.begin(), cands.begin() + half, cands.end(), cmp_maxb);
      cands.resize(half);
    }
    std::sort(cands.begin(), cands.end(), cmp_maxb);

    if (static_cast<int>(by_ent.size()) > limit) {
      std::nth_element(by_ent.begin(), by_ent.begin() + limit, by_ent.end(), cmp_ent);
      by_ent.resize(limit);
    }
    std::sort(by_ent.begin(), by_ent.end(), cmp_ent);

    std::vector<int> out;
    out.reserve(limit);
    std::vector<uint8_t> added(G, 0);
    size_t ie = 0, im = 0, it = 0;
    auto push_unique = [&](int g) {
      if (!added[g]) {
        added[g] = 1;
        out.push_back(g);
      }
    };
    while (static_cast<int>(out.size()) < limit &&
           (it < by_trap.size() || ie < by_ent.size() || im < cands.size())) {
      if (it < by_trap.size()) push_unique(by_trap[it++].g);
      if (static_cast<int>(out.size()) < limit && im < cands.size()) push_unique(cands[im++].g);
      if (static_cast<int>(out.size()) < limit && ie < by_ent.size()) push_unique(by_ent[ie++].g);
    }
    return out;
  }

  // Candidate ranker: entropy-based for Avg/Few5, minimax (smallest max-bucket) for Minimax
  std::vector<int> rank_candidates(const std::vector<int>& S, const std::vector<int>& allowed, int limit) const {
    const int n = static_cast<int>(S.size());
    std::vector<uint8_t> in_S(G, 0);
    for (int a : S) in_S[ans_to_guess[a]] = 1;

    std::vector<Cand> cands;
    cands.reserve(allowed.size());
    int counts[PATTERNS];
    const double inv_n = 1.0 / static_cast<double>(n);

    for (int g : allowed) {
      Cand cand;
      if (score_candidate(S, g, in_S, counts, inv_n, cand)) cands.push_back(cand);
    }

    if (objective == Objective::Minimax) return select_minimax_candidates(cands, limit);

    auto cmp = [](const Cand& x, const Cand& y) { return x.score > y.score; };
    if (static_cast<int>(cands.size()) > limit) {
      std::nth_element(cands.begin(), cands.begin() + limit, cands.end(), cmp);
      cands.resize(limit);
    }
    std::sort(cands.begin(), cands.end(), cmp);

    std::vector<int> out;
    out.reserve(cands.size());
    for (const auto& c : cands) out.push_back(c.g);
    return out;
  }

  ScoreCost lower_bound_bucket(int b, int next_depth) const {
    ScoreCost c;
    if (b == 1) {
      c.total = 1;
      if (next_depth > max_depth) c.fail = 1;
      if (counts_as_worst(next_depth)) c.worst = 1;
      return c;
    }
    c.total = 2 * b - 1;
    if (next_depth > max_depth) {
      c.fail = b;
    } else if (next_depth + 1 > max_depth) {
      c.fail = b - 1;
    }
    if (counts_as_worst(next_depth)) {
      c.worst += 1;
    }
    if (counts_as_worst(next_depth + 1)) {
      c.worst += (b - 1);
    }
    return c;
  }

  bool try_perfect_split_solve(const std::vector<int>& S,
                               const std::vector<int>& allowed,
                               int depth,
                               int rem_depth,
                               std::unique_ptr<TreeNode>& out_node,
                               ScoreCost& cost_out) const {
    const int n = static_cast<int>(S.size());
    uint8_t seen[PATTERNS];
    for (int a_cand : S) {
      int g = ans_to_guess[a_cand];
      std::unique_ptr<TreeNode> candidate_node;
      if (!try_build_perfect_split(S, g, true, seen, candidate_node)) continue;
      ScoreCost c;
      c.total = 2 * n - 1;
      if (depth > max_depth) c.fail = n;
      else if (depth + 1 > max_depth) c.fail = n - 1;
      if (counts_as_worst(depth)) c.worst += 1;
      if (counts_as_worst(depth + 1)) c.worst += (n - 1);
      if (strict_depth && c.fail > 0) {
        cost_out = INF_COST;
        return true;
      }
      out_node = std::move(candidate_node);
      cost_out = c;
      return true;
    }

    // When rem_depth == 2 (strict) or n <= 16, check all allowed guesses for an exact 2-step split.
    if (!((strict_depth && rem_depth == 2) || n <= 16)) return false;
    for (int g : allowed) {
      std::unique_ptr<TreeNode> candidate_node;
      if (!try_build_perfect_split(S, g, false, seen, candidate_node)) continue;
      ScoreCost c;
      c.total = 2 * n;
      if (depth + 1 > max_depth) c.fail = n;
      if (counts_as_worst(depth + 1)) c.worst += n;
      if (strict_depth && c.fail > 0) {
        cost_out = INF_COST;
        return true;
      }
      out_node = std::move(candidate_node);
      cost_out = c;
      return true;
    }
    // If strict_depth and rem_depth == 2 and no allowed guess splits S completely, S is provably unsolvable in 2.
    if (strict_depth && rem_depth == 2) {
      cost_out = INF_COST;
      return true;
    }
    return false;
  }

  static bool compute_child_alpha(const ScoreCost& best,
                                  const ScoreCost& running,
                                  const ScoreCost& remaining_lb,
                                  ScoreCost& child_alpha) {
    child_alpha.fail = best.fail - running.fail - remaining_lb.fail;
    child_alpha.worst = best.worst - running.worst - remaining_lb.worst;
    child_alpha.total = best.total - running.total - remaining_lb.total;
    if (child_alpha.fail > 0) {
      child_alpha.worst = 1000000000LL;
      child_alpha.total = 1000000000LL;
      return true;
    }
    if (child_alpha.worst > 0) {
      child_alpha.total = 1000000000LL;
      return true;
    }
    return !(child_alpha.fail < 0 || child_alpha.worst < 0 || child_alpha.total <= 0);
  }

  ScoreCost solve(const std::vector<int>& S,
                  const std::vector<int>& allowed,
                  int depth,
                  ScoreCost alpha,
                  std::unique_ptr<TreeNode>& out_node,
                  int forced_guess = -1) const {
    const int n = static_cast<int>(S.size());
    const int rem_depth = max_depth - depth + 1;

    if (strict_depth && rem_depth <= 0) return INF_COST;

    if (n == 1) {
      ScoreCost c;
      c.total = 1;
      if (depth > max_depth) c.fail = 1;
      if (counts_as_worst(depth)) c.worst = 1;
      if (strict_depth && c.fail > 0) return INF_COST;
      out_node = make_leaf(S[0]);
      return c;
    }

    if (strict_depth && rem_depth == 1) return INF_COST;

    if (n == 2 && forced_guess < 0) {
      ScoreCost c;
      c.total = 3;
      if (depth > max_depth) c.fail = 2;
      else if (depth + 1 > max_depth) c.fail = 1;
      if (counts_as_worst(depth)) c.worst += 1;
      if (counts_as_worst(depth + 1)) c.worst += 1;
      if (strict_depth && c.fail > 0) return INF_COST;
      out_node = make_pair_node(S);
      return c;
    }

    if (depth > 16) return INF_COST;

    if (forced_guess < 0) {
      ScoreCost exact_cost;
      if (try_perfect_split_solve(S, allowed, depth, rem_depth, out_node, exact_cost)) {
        return exact_cost;
      }
    }

    std::vector<int> cands;
    if (forced_guess >= 0) {
      cands.push_back(forced_guess);
    } else {
      int k = (depth <= 2) ? beam : deep_beam;
      if (n <= 8) k = std::max(k, std::min(beam, 24));
      cands = rank_candidates(S, allowed, k);
    }

    ScoreCost best = alpha;
    if (strict_depth && best.fail > 0) {
      best.fail = 0;
      best.worst = 1000000000LL;
      best.total = 1000000000LL;
    }
    std::unique_ptr<TreeNode> best_node;

    for (int g : cands) {
      const uint8_t* row = &table[static_cast<size_t>(g) * A];
      std::array<std::vector<int>, PATTERNS> buckets;
      std::vector<uint8_t> active_pats;
      active_pats.reserve(64);
      int max_non_green = 0;
      for (int a : S) {
        uint8_t p = row[a];
        if (buckets[p].empty()) active_pats.push_back(p);
        buckets[p].push_back(a);
        if (p != ALL_GREEN && static_cast<int>(buckets[p].size()) > max_non_green) {
          max_non_green = static_cast<int>(buckets[p].size());
        }
      }
      if (active_pats.size() == 1 && active_pats[0] != ALL_GREEN) continue;
      if (strict_depth && rem_depth == 2 && max_non_green > 1) continue;
      if (strict_depth && rem_depth == 3 && max_non_green > 243) continue;

      ScoreCost base;
      base.total = n;
      if (!buckets[ALL_GREEN].empty()) {
        if (depth > max_depth) base.fail += 1;
        if (counts_as_worst(depth)) base.worst += 1;
      }

      ScoreCost lb_sum = base;
      bool hard_trap_fail = false;
      for (uint8_t p : active_pats) {
        if (p == ALL_GREEN) continue;
        int bsz = static_cast<int>(buckets[p].size());
        if (hard_mode && strict_depth && pat_greens[p] == 4 && bsz > rem_depth - 1) {
          hard_trap_fail = true;
          break;
        }
        lb_sum = lb_sum + lower_bound_bucket(bsz, depth + 1);
      }
      if (hard_trap_fail) continue;
      if (strict_depth && lb_sum.fail > 0) continue;
      if (!(lb_sum < best)) continue;

      // Process Hard Mode green traps and largest buckets first for immediate fail-fast pruning in minimax
      std::sort(active_pats.begin(), active_pats.end(), [&](uint8_t a, uint8_t b) {
        if (hard_mode) {
          int ga = (pat_greens[a] >= 3 && buckets[a].size() >= 4) ? pat_greens[a] : 0;
          int gb = (pat_greens[b] >= 3 && buckets[b].size() >= 4) ? pat_greens[b] : 0;
          if (ga != gb) return ga > gb;
        }
        return buckets[a].size() > buckets[b].size();
      });

      ScoreCost running = base;
      ScoreCost remaining_lb = {lb_sum.fail - base.fail, lb_sum.worst - base.worst, lb_sum.total - base.total};
      auto node = std::make_unique<TreeNode>();
      node->guess_idx = g;
      bool pruned = false;

      for (uint8_t p : active_pats) {
        if (p == ALL_GREEN) continue;
        ScoreCost b_lb = lower_bound_bucket(static_cast<int>(buckets[p].size()), depth + 1);
        remaining_lb.fail -= b_lb.fail;
        remaining_lb.worst -= b_lb.worst;
        remaining_lb.total -= b_lb.total;

        ScoreCost child_alpha;
        if (!compute_child_alpha(best, running, remaining_lb, child_alpha)) {
          pruned = true;
          break;
        }

        std::vector<int> filtered_allowed;
        const std::vector<int>& next_allowed =
            hard_mode ? (filtered_allowed = filter_hard_allowed(allowed, g, p)) : allowed;

        std::unique_ptr<TreeNode> child_node;
        ScoreCost child_cost = solve(buckets[p], next_allowed, depth + 1, child_alpha, child_node);
        if (child_cost.fail >= INF_COST.fail || (strict_depth && child_cost.fail > 0)) {
          pruned = true;
          break;
        }
        running = running + child_cost;
        if (!((running + remaining_lb) < best)) {
          pruned = true;
          break;
        }
        node->children.push_back({p, std::move(child_node)});
      }

      if (!pruned && running < best) {
        best = running;
        sort_children(*node);
        best_node = std::move(node);
        if (fast_feasible && strict_depth && best.fail == 0) break;
      }
    }

    if (!best_node) return INF_COST;
    out_node = std::move(best_node);
    return best;
  }

  std::vector<std::pair<uint8_t, double>> compute_stochastic_weights(
      const std::array<std::vector<int>, PATTERNS>& buckets,
      const std::vector<uint8_t>& non_win) const {
    std::vector<std::pair<uint8_t, double>> weighted;
    if (stoch_model == StochModel::Greedy) {
      size_t max_sz = buckets[non_win[0]].size();
      size_t ties = 0;
      while (ties < non_win.size() && buckets[non_win[ties]].size() == max_sz) ties++;
      double w = 1.0 / static_cast<double>(ties);
      for (size_t i = 0; i < ties; ++i) weighted.push_back({non_win[i], w});
      return weighted;
    }
    if (stoch_model == StochModel::Top3) {
      size_t k3 = std::min<size_t>(3, non_win.size());
      double w = 1.0 / static_cast<double>(k3);
      for (size_t i = 0; i < k3; ++i) weighted.push_back({non_win[i], w});
      return weighted;
    }
    if (stoch_model == StochModel::UniformPat) {
      double w = 1.0 / static_cast<double>(non_win.size());
      for (uint8_t p : non_win) weighted.push_back({p, w});
      return weighted;
    }
    double sum_w = 0.0;
    for (uint8_t p : non_win) {
      double sz = static_cast<double>(buckets[p].size());
      sum_w += sz * sz;
    }
    for (uint8_t p : non_win) {
      double sz = static_cast<double>(buckets[p].size());
      weighted.push_back({p, (sz * sz) / sum_w});
    }
    return weighted;
  }

  void complete_stochastic_children(const std::vector<int>& S,
                                    const std::vector<int>& allowed,
                                    int depth,
                                    int best_g,
                                    TreeNode& best_node) const {
    const uint8_t* row = &table[static_cast<size_t>(best_g) * A];
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> non_win;
    for (int a : S) {
      uint8_t p = row[a];
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) non_win.push_back(p);
      buckets[p].push_back(a);
    }
    std::unordered_map<uint8_t, std::unique_ptr<TreeNode>> built;
    for (auto& [p, ch] : best_node.children) built[p] = std::move(ch);
    best_node.children.clear();

    for (uint8_t p : non_win) {
      std::vector<int> filtered_allowed;
      const std::vector<int>& next_allowed =
          hard_mode ? (filtered_allowed = filter_hard_allowed(allowed, best_g, p)) : allowed;
      auto it = built.find(p);
      int child_forced = (it != built.end() && it->second) ? it->second->guess_idx : -1;
      std::unique_ptr<TreeNode> full_child;
      solve_stochastic(buckets[p], next_allowed, depth + 1, 1e9, full_child, child_forced, true);
      best_node.children.push_back({p, std::move(full_child)});
    }
    sort_children(best_node);
  }

  // Exact stochastic expected guesses against a randomized adversarial Wordle:
  //   - Greedy:   uniform random over tied maximum-size non-winning buckets (Absurdle tie-break)
  //   - Top3:     uniform random over the 3 largest non-winning buckets
  //   - Weighted: random over all non-winning buckets with probability proportional to |B|^2
  // Also fills in every unweighted bucket cleanly so the returned tree covers 100% of words.
  double solve_stochastic(const std::vector<int>& S,
                          const std::vector<int>& allowed,
                          int depth,
                          double alpha,
                          std::unique_ptr<TreeNode>& out_node,
                          int forced_guess = -1,
                          bool build_all_children = true) const {
    const int n = static_cast<int>(S.size());
    if (n == 1) {
      out_node = make_leaf(S[0]);
      return 1.0;
    }
    if (n == 2 && forced_guess < 0) {
      out_node = make_pair_node(S);
      return 2.0; // adversary picks the non-winning word -> 2 guesses
    }
    if (depth > 22) return 1e9;

    // Fast exact 2-guess split check (every non-winning bucket has size 1 -> exact 2.00 remaining)
    if (forced_guess < 0) {
      uint8_t seen[PATTERNS];
      for (int a_cand : S) {
        if (try_build_perfect_split(S, ans_to_guess[a_cand], true, seen, out_node)) return 2.0;
      }
      if (n <= 40) {
        for (int g : allowed) {
          if (try_build_perfect_split(S, g, true, seen, out_node)) return 2.0;
        }
      }
    }

    std::vector<int> cands;
    if (forced_guess >= 0) {
      cands.push_back(forced_guess);
    } else {
      int k = (depth <= 2) ? beam : deep_beam;
      if (n <= 8) k = std::max(k, std::min(beam, 12));
      cands = rank_candidates(S, allowed, k);
    }

    double best = alpha;
    int best_g = -1;
    std::unique_ptr<TreeNode> best_node;

    for (int g : cands) {
      const uint8_t* row = &table[static_cast<size_t>(g) * A];
      std::array<std::vector<int>, PATTERNS> buckets;
      std::vector<uint8_t> non_win;
      non_win.reserve(64);
      for (int a : S) {
        uint8_t p = row[a];
        if (p == ALL_GREEN) continue;
        if (buckets[p].empty()) non_win.push_back(p);
        buckets[p].push_back(a);
      }
      if (non_win.empty()) {
        out_node = std::make_unique<TreeNode>();
        out_node->guess_idx = g;
        out_node->is_leaf = true;
        return 1.0;
      }
      if (non_win.size() == 1 && static_cast<int>(buckets[non_win[0]].size()) == n) continue;

      std::sort(non_win.begin(), non_win.end(), [&](uint8_t a, uint8_t b) {
        if (buckets[a].size() != buckets[b].size()) return buckets[a].size() > buckets[b].size();
        return a < b;
      });

      auto weighted = compute_stochastic_weights(buckets, non_win);

      double lb = 1.0;
      for (const auto& [p, w] : weighted) {
        int bsz = static_cast<int>(buckets[p].size());
        lb += w * (bsz == 1 ? 1.0 : 2.0);
      }
      if (lb >= best - 1e-9) continue;

      double running = 1.0;
      double rem_lb = lb - 1.0;
      auto node = std::make_unique<TreeNode>();
      node->guess_idx = g;
      bool pruned = false;

      for (const auto& [p, w] : weighted) {
        int bsz = static_cast<int>(buckets[p].size());
        double b_lb = w * (bsz == 1 ? 1.0 : 2.0);
        rem_lb -= b_lb;

        double child_alpha = (best - running - rem_lb) / w;
        if (child_alpha <= (bsz == 1 ? 1.0 : 2.0) - 1e-9) {
          pruned = true;
          break;
        }

        std::vector<int> filtered_allowed;
        const std::vector<int>& next_allowed =
            hard_mode ? (filtered_allowed = filter_hard_allowed(allowed, g, p)) : allowed;

        std::unique_ptr<TreeNode> child_node;
        double child_exp = solve_stochastic(buckets[p], next_allowed, depth + 1, child_alpha, child_node, -1, false);
        running += w * child_exp;
        if (running + rem_lb >= best - 1e-9) {
          pruned = true;
          break;
        }
        node->children.push_back({p, std::move(child_node)});
      }

      if (!pruned && running < best - 1e-9) {
        best = running;
        best_g = g;
        best_node = std::move(node);
      }
    }

    if (!best_node || best_g < 0) return 1e9;
    if (build_all_children) complete_stochastic_children(S, allowed, depth, best_g, *best_node);

    out_node = std::move(best_node);
    return best;
  }

  static void assert_hard_history(const std::string& gw,
                                  const std::vector<std::pair<std::string, uint8_t>>& history) {
    for (const auto& [pg, pp] : history) {
      if (!hard_compatible(gw, pg, pp)) {
        std::cerr << "VERIFY FAIL: hard mode violation " << gw << " after " << pg << "\n";
        std::exit(2);
      }
    }
  }

  static const TreeNode* find_child(const TreeNode* node, uint8_t pat) {
    for (const auto& [cp, cn] : node->children) {
      if (cp == pat) return cn.get();
    }
    return nullptr;
  }

  void verify_and_stats(const TreeNode* root, std::vector<int>& counts, int& total_guesses, int& max_d) const {
    counts.clear();
    total_guesses = 0;
    max_d = 0;
    for (int a = 0; a < A; ++a) {
      const TreeNode* cur = root;
      int d = 0;
      std::vector<std::pair<std::string, uint8_t>> history;
      while (true) {
        if (!cur) {
          std::cerr << "VERIFY FAIL: null node for " << answers[a] << "\n";
          std::exit(2);
        }
        d++;
        const std::string& gw = guesses[cur->guess_idx];
        if (hard_mode) assert_hard_history(gw, history);
        uint8_t p = table[static_cast<size_t>(cur->guess_idx) * A + a];
        if (p == ALL_GREEN) break;
        history.push_back({gw, p});
        cur = find_child(cur, p);
        if (!cur) {
          std::cerr << "VERIFY FAIL: missing branch " << pattern_to_str(p) << " at " << gw << " for " << answers[a] << "\n";
          std::exit(2);
        }
      }
      if (d > static_cast<int>(counts.size())) counts.resize(d, 0);
      counts[d - 1]++;
      total_guesses += d;
      if (d > max_d) max_d = d;
    }
  }

  void write_tree_json(std::ostream& out, const TreeNode* node) const {
    if (node->is_leaf) {
      out << "\"" << guesses[node->guess_idx] << "\"";
      return;
    }
    out << "[\"" << guesses[node->guess_idx] << "\",{";
    bool first = true;
    for (const auto& [pat, child] : node->children) {
      if (!first) out << ",";
      first = false;
      out << "\"" << pattern_to_str(pat) << "\":";
      write_tree_json(out, child.get());
    }
    out << "}]";
  }
};

} // namespace

int main(int argc, char** argv) {
  std::string guess_path;
  std::string ans_path;
  std::string word;
  std::string out_path;
  std::string mode = "avg";
  std::string dict_id = "nyt-3209";
  bool hard = false;
  bool strict_depth = false;
  bool fast_feasible = false;
  int max_depth = 6;
  int beam = 60;
  int deep_beam = 25;
  int top_scan = 0;
  std::string word_file;
  std::string scan_out;
  int threads = static_cast<int>(std::thread::hardware_concurrency());
  if (threads < 1) threads = 1;

  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--guesses" && i + 1 < argc) guess_path = argv[++i];
    else if (arg == "--answers" && i + 1 < argc) ans_path = argv[++i];
    else if (arg == "--word" && i + 1 < argc) word = argv[++i];
    else if (arg == "--out" && i + 1 < argc) out_path = argv[++i];
    else if (arg == "--mode" && i + 1 < argc) mode = argv[++i];
    else if (arg == "--dict" && i + 1 < argc) dict_id = argv[++i];
    else if (arg == "--hard") hard = true;
    else if (arg == "--strict") strict_depth = true;
    else if (arg == "--fast-feasible") fast_feasible = true;
    else if (arg == "--max-depth" && i + 1 < argc) max_depth = std::stoi(argv[++i]);
    else if (arg == "--beam" && i + 1 < argc) beam = std::stoi(argv[++i]);
    else if (arg == "--deep-beam" && i + 1 < argc) deep_beam = std::stoi(argv[++i]);
    else if (arg == "--scan" && i + 1 < argc) top_scan = std::stoi(argv[++i]);
    else if (arg == "--word-file" && i + 1 < argc) word_file = argv[++i];
    else if (arg == "--scan-out" && i + 1 < argc) scan_out = argv[++i];
    else if (arg == "--threads" && i + 1 < argc) threads = std::max(1, std::stoi(argv[++i]));
    else {
      std::cerr << "Unknown arg: " << arg << "\n";
      return 1;
    }
  }

  Solver solver;
  if (mode == "few5") solver.objective = Objective::Few5;
  else if (mode == "minimax") solver.objective = Objective::Minimax;
  else if (mode == "luck-p3") solver.objective = Objective::LuckP3;
  else if (mode == "luck-greedy") {
    solver.objective = Objective::Minimax;
    solver.stoch_model = StochModel::Greedy;
  } else if (mode == "luck-top3") {
    solver.objective = Objective::Minimax;
    solver.stoch_model = StochModel::Top3;
  } else if (mode == "luck-weighted") {
    solver.objective = Objective::Minimax;
    solver.stoch_model = StochModel::Weighted;
  } else if (mode == "luck-uniform") {
    solver.objective = Objective::Minimax;
    solver.stoch_model = StochModel::UniformPat;
  } else solver.objective = Objective::Avg;
  solver.hard_mode = hard;
  solver.strict_depth = strict_depth;
  solver.fast_feasible = fast_feasible;
  solver.max_depth = max_depth;
  solver.beam = beam;
  solver.deep_beam = deep_beam;
  solver.init(guess_path, ans_path);

  std::vector<int> all_ans(solver.A);
  for (int i = 0; i < solver.A; ++i) all_ans[i] = i;
  std::vector<int> all_guesses(solver.G);
  for (int i = 0; i < solver.G; ++i) all_guesses[i] = i;

  if (top_scan > 0 || !word_file.empty()) {
    std::vector<int> starters;
    if (!word_file.empty()) {
      std::unordered_map<std::string, int> w2g;
      w2g.reserve(solver.G * 2);
      for (int i = 0; i < solver.G; ++i) w2g[solver.guesses[i]] = i;
      std::ifstream fin(word_file);
      if (!fin) { std::cerr << "Failed to open --word-file: " << word_file << "\n"; return 1; }
      std::string line;
      while (std::getline(fin, line)) {
        std::istringstream iss(line);
        std::string w;
        if (iss >> w) {
          auto it = w2g.find(w);
          if (it != w2g.end()) starters.push_back(it->second);
        }
      }
    } else if (top_scan >= solver.G) {
      starters = solver.rank_candidates(all_ans, all_guesses, solver.G);
    } else {
      starters = solver.rank_candidates(all_ans, all_guesses, top_scan);
    }

    struct ScanRes {
      int g = -1;
      bool feas = false;
      int tot = 0;
      int md = 0;
      int64_t fail = 0;
      int64_t worst = 0;
      std::vector<int> counts;
    };
    const size_t N = starters.size();
    std::vector<ScanRes> results(N);
    std::atomic<size_t> next_i{0};
    std::atomic<size_t> done_i{0};
    std::atomic<size_t> feas_cnt{0};
    std::mutex io_mu;
    auto t_scan0 = std::chrono::steady_clock::now();

    int nthreads = std::min<int>(threads, std::max<int>(1, static_cast<int>(N)));
    std::vector<std::thread> workers;
    workers.reserve(nthreads);
    for (int t = 0; t < nthreads; ++t) {
      workers.emplace_back([&]() {
        while (true) {
          size_t idx = next_i.fetch_add(1, std::memory_order_relaxed);
          if (idx >= N) break;
          int g = starters[idx];
          std::unique_ptr<TreeNode> root;
          ScoreCost c = solver.solve(all_ans, all_guesses, 1, INF_COST, root, g);
          ScanRes r;
          r.g = g;
          if (root) {
            r.feas = true;
            r.fail = c.fail;
            r.worst = c.worst;
            solver.verify_and_stats(root.get(), r.counts, r.tot, r.md);
            feas_cnt.fetch_add(1, std::memory_order_relaxed);
          }
          results[idx] = std::move(r);
          size_t d = done_i.fetch_add(1, std::memory_order_relaxed) + 1;
          if (N > 200 && (d % 500 == 0 || d == N)) {
            std::lock_guard<std::mutex> lk(io_mu);
            double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_scan0).count();
            std::cerr << "  ... scan progress " << d << "/" << N
                      << " (feasible=" << feas_cnt.load() << ", " << std::fixed << std::setprecision(1) << el << "s)\n" << std::flush;
          }
        }
      });
    }
    for (auto& th : workers) th.join();

    double total_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_scan0).count();
    std::vector<size_t> order(N);
    for (size_t i = 0; i < N; ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
      const auto& x = results[a];
      const auto& y = results[b];
      if (x.feas != y.feas) return x.feas > y.feas;
      if (!x.feas) return x.g < y.g;
      if (x.fail != y.fail) return x.fail < y.fail;
      if (solver.objective == Objective::Minimax) {
        if (x.md != y.md) return x.md < y.md;
        if (x.worst != y.worst) return x.worst < y.worst;
      } else if (solver.objective == Objective::Few5 || solver.objective == Objective::LuckP3) {
        if (x.worst != y.worst) return x.worst < y.worst;
      }
      return x.tot < y.tot;
    });

    auto write_row = [&](std::ostream& os, const ScanRes& r) {
      if (!r.feas) {
        os << solver.guesses[r.g] << " INFEASIBLE\n";
        return;
      }
      double avg = static_cast<double>(r.tot) / solver.A;
      os << solver.guesses[r.g]
         << " total=" << r.tot
         << " avg=" << std::fixed << std::setprecision(5) << avg
         << " max=" << r.md
         << " fail=" << r.fail
         << " worst=" << r.worst
         << " dist=[";
      for (size_t k = 0; k < r.counts.size(); ++k) {
        if (k) os << ",";
        os << r.counts[k];
      }
      os << "]\n";
    };

    if (!scan_out.empty()) {
      std::ofstream fout(scan_out);
      for (size_t idx : order) write_row(fout, results[idx]);
    }
    size_t show = (N > 60) ? 40 : N;
    std::cout << "SCAN DONE [" << dict_id << " " << mode << (hard ? " hard" : " normal")
              << " max=" << max_depth << " beam=" << beam << "/" << deep_beam
              << "]: checked=" << N << " feasible=" << feas_cnt.load()
              << " wall=" << std::fixed << std::setprecision(2) << total_s << "s\n";
    for (size_t i = 0; i < show; ++i) {
      if (!results[order[i]].feas && i > 0) break;
      write_row(std::cout, results[order[i]]);
    }
    return 0;
  }

  int start_idx = -1;
  for (int i = 0; i < solver.G; ++i) {
    if (solver.guesses[i] == word) {
      start_idx = i;
      break;
    }
  }
  if (start_idx < 0) {
    std::cerr << "Word not found in guesses: " << word << "\n";
    return 1;
  }

  auto t0 = std::chrono::steady_clock::now();
  std::unique_ptr<TreeNode> root;
  ScoreCost cost;
  double stoch_exp = 0.0;
  if (solver.stoch_model != StochModel::None) {
    stoch_exp = solver.solve_stochastic(all_ans, all_guesses, 1, 1e9, root, start_idx, true);
  } else {
    cost = solver.solve(all_ans, all_guesses, 1, INF_COST, root, start_idx);
  }
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  if (!root) {
    std::cerr << "INFEASIBLE for " << word << " at max-depth " << max_depth << " (" << ms << " ms)\n";
    return 2;
  }

  std::vector<int> counts;
  int total_guesses = 0, max_d = 0;
  solver.verify_and_stats(root.get(), counts, total_guesses, max_d);
  double avg = static_cast<double>(total_guesses) / solver.A;

  std::cout << word << " [" << dict_id << " " << mode << (hard ? " hard" : " normal") << "]"
            << " total=" << total_guesses
            << " avg=" << std::fixed << std::setprecision(4) << avg
            << " max=" << max_d;
  if (solver.stoch_model != StochModel::None) {
    std::cout << " stoch_exp=" << std::fixed << std::setprecision(4) << stoch_exp;
  } else {
    std::cout << " fail=" << cost.fail << " worst=" << cost.worst;
  }
  std::cout << " dist=[";
  for (size_t k = 0; k < counts.size(); ++k) {
    if (k) std::cout << ",";
    std::cout << counts[k];
  }
  std::cout << "] (" << ms << " ms)\n";

  if (!out_path.empty()) {
    std::ofstream fout(out_path);
    fout << "{\"word\":\"" << word << "\","
         << "\"dict\":\"" << dict_id << "\","
         << "\"mode\":\"" << mode << "\","
         << "\"hard\":" << (hard ? "true" : "false") << ","
         << "\"words\":" << solver.A << ","
         << "\"total\":" << total_guesses << ","
         << "\"avg\":" << std::fixed << std::setprecision(5) << avg << ",";
    if (solver.stoch_model != StochModel::None) {
      fout << "\"stochExp\":" << std::fixed << std::setprecision(5) << stoch_exp << ",";
    }
    fout << "\"maxDepth\":" << max_d << ","
         << "\"counts\":[";
    for (size_t k = 0; k < counts.size(); ++k) {
      if (k) fout << ",";
      fout << counts[k];
    }
    fout << "],\"tree\":";
    solver.write_tree_json(fout, root.get());
    fout << "}\n";
  }

  return 0;
}
