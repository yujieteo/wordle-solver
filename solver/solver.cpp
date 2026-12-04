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

enum class Objective { Avg, Few5 };

// Lexicographic cost:
// For Avg: primary = total guesses (with fail penalty if max_depth exceeded)
// For Few5: heavily penalize depth >= 6, then depth >= 5, then tie-break by total guesses
struct ScoreCost {
  int64_t fail = 0;   // words > max_depth
  int64_t deep5 = 0;  // words at depth >= 5 (used in Few5)
  int64_t total = 0;  // sum of guesses

  bool operator<(const ScoreCost& o) const {
    if (fail != o.fail) return fail < o.fail;
    if (deep5 != o.deep5) return deep5 < o.deep5;
    return total < o.total;
  }
  bool operator<=(const ScoreCost& o) const {
    return !(o < *this);
  }
  ScoreCost operator+(const ScoreCost& o) const {
    return {fail + o.fail, deep5 + o.deep5, total + o.total};
  }
};

constexpr ScoreCost INF_COST = {1000000000LL, 1000000000LL, 1000000000LL};

struct TreeNode {
  int guess_idx = -1; // index into guesses[]
  bool is_leaf = false;
  std::vector<std::pair<uint8_t, std::unique_ptr<TreeNode>>> children;
};

struct Solver {
  std::vector<std::string> guesses;
  std::vector<std::string> answers;
  std::vector<int> ans_to_guess;
  std::vector<int> guess_to_ans;
  std::vector<uint8_t> table; // table[g * A + a]
  int G = 0;
  int A = 0;
  Objective objective = Objective::Avg;
  bool hard_mode = false;
  int max_depth = 6;
  int beam = 60;
  int deep_beam = 25;

  void init(const std::string& guess_path, const std::string& ans_path) {
    guesses = load_words(guess_path);
    answers = load_words(ans_path);
    G = static_cast<int>(guesses.size());
    A = static_cast<int>(answers.size());

    std::unordered_map<std::string, int> gmap;
    gmap.reserve(G * 2);
    for (int i = 0; i < G; ++i) gmap[guesses[i]] = i;

    ans_to_guess.resize(A, -1);
    guess_to_ans.resize(G, -1);
    for (int a = 0; a < A; ++a) {
      auto it = gmap.find(answers[a]);
      if (it == gmap.end()) {
        std::cerr << "Answer not in guess list: " << answers[a] << "\n";
        std::exit(1);
      }
      ans_to_guess[a] = it->second;
      guess_to_ans[it->second] = a;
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

  // Fast heuristic ranker for candidate guesses on state S
  std::vector<int> rank_candidates(const std::vector<int>& S, const std::vector<int>& allowed, int limit) const {
    const int n = static_cast<int>(S.size());
    std::vector<uint8_t> in_S(G, 0);
    for (int a : S) in_S[ans_to_guess[a]] = 1;

    struct Cand {
      double score;
      int g;
    };
    std::vector<Cand> cands;
    cands.reserve(allowed.size());

    int counts[PATTERNS];
    const double inv_n = 1.0 / static_cast<double>(n);

    for (int g : allowed) {
      const uint8_t* row = &table[static_cast<size_t>(g) * A];
      std::fill(std::begin(counts), std::end(counts), 0);
      int max_b = 0;
      int non_empty = 0;
      for (int a : S) {
        uint8_t p = row[a];
        int c = ++counts[p];
        if (c == 1) non_empty++;
        if (c > max_b) max_b = c;
      }
      if (max_b == n) continue; // useless guess, makes no split

      // Exact expected entropy (higher is better)
      double ent = 0.0;
      for (int a : S) {
        uint8_t p = row[a];
        int c = counts[p];
        if (c > 0) {
          double pr = c * inv_n;
          ent -= pr * std::log2(pr);
          counts[p] = -c; // mark visited
        }
      }
      // Bonus for being a possible answer itself (saves 1 guess when solved immediately)
      double bonus = in_S[g] ? (1.0 * inv_n) : 0.0;
      // For Few5 mode, slightly favor smaller max bucket
      double max_pen = (objective == Objective::Few5) ? (0.04 * std::log2(static_cast<double>(max_b))) : 0.0;
      cands.push_back({ent + bonus - max_pen, g});
    }

    if (static_cast<int>(cands.size()) > limit) {
      std::nth_element(cands.begin(), cands.begin() + limit, cands.end(),
                       [](const Cand& x, const Cand& y) { return x.score > y.score; });
      cands.resize(limit);
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.score > y.score; });

    std::vector<int> out;
    out.reserve(cands.size());
    for (const auto& c : cands) out.push_back(c.g);
    return out;
  }

  ScoreCost lower_bound_bucket(int b, int next_depth, bool exact_hit) const {
    if (exact_hit) {
      ScoreCost c;
      c.total = 0; // already counted the guess itself at parent
      return c;
    }
    ScoreCost c;
    if (b == 1) {
      c.total = 1;
      if (next_depth > max_depth) c.fail = 1;
      if (objective == Objective::Few5 && next_depth >= 5) c.deep5 = 1;
      return c;
    }
    // At least 1 word solved at next_depth, and b-1 words solved at >= next_depth + 1
    c.total = 2 * b - 1;
    if (next_depth > max_depth) {
      c.fail = b;
    } else if (next_depth + 1 > max_depth) {
      c.fail = b - 1;
    }
    if (objective == Objective::Few5) {
      if (next_depth >= 5) c.deep5 = b;
      else if (next_depth + 1 >= 5) c.deep5 = b - 1;
    }
    return c;
  }

  // Solve state S at `depth` (1-indexed: depth=1 is the first guess).
  // Returns optimal (or beam-optimal) cost and optional TreeNode.
  ScoreCost solve(const std::vector<int>& S,
                  const std::vector<int>& allowed,
                  int depth,
                  ScoreCost alpha,
                  std::unique_ptr<TreeNode>& out_node,
                  int forced_guess = -1) const {
    const int n = static_cast<int>(S.size());

    // Base case: 1 word left
    if (n == 1) {
      ScoreCost c;
      c.total = 1;
      if (depth > max_depth) c.fail = 1;
      if (objective == Objective::Few5 && depth >= 5) c.deep5 = 1;
      out_node = std::make_unique<TreeNode>();
      out_node->guess_idx = ans_to_guess[S[0]];
      out_node->is_leaf = true;
      return c;
    }

    // Base case: 2 words left (unless forced_guess is set at root)
    if (n == 2 && forced_guess < 0) {
      ScoreCost c;
      c.total = 3; // 1 for S[0], 2 for S[1]
      if (depth > max_depth) c.fail = 2;
      else if (depth + 1 > max_depth) c.fail = 1;
      if (objective == Objective::Few5) {
        if (depth >= 5) c.deep5 = 2;
        else if (depth + 1 >= 5) c.deep5 = 1;
      }
      int g0 = ans_to_guess[S[0]];
      int g1 = ans_to_guess[S[1]];
      uint8_t p1 = table[static_cast<size_t>(g0) * A + S[1]];
      out_node = std::make_unique<TreeNode>();
      out_node->guess_idx = g0;
      auto leaf1 = std::make_unique<TreeNode>();
      leaf1->guess_idx = g1;
      leaf1->is_leaf = true;
      out_node->children.push_back({p1, std::move(leaf1)});
      return c;
    }

    // Safety cap to prevent infinite recursion on degenerate hard-mode trees
    if (depth > 16) return INF_COST;

    std::vector<int> cands;
    if (forced_guess >= 0) {
      cands.push_back(forced_guess);
    } else {
      // Fast exact check: can any word in S perfectly partition S?
      // Every non-ALL_GREEN bucket size == 1 -> cost = 2*n - 1 (provably optimal!)
      uint8_t seen[PATTERNS];
      for (int a_cand : S) {
        int g = ans_to_guess[a_cand];
        // In hard mode, check if g is in allowed (note: every answer consistent with clues IS hard-mode legal!)
        const uint8_t* row = &table[static_cast<size_t>(g) * A];
        std::fill(std::begin(seen), std::end(seen), 0);
        bool perfect = true;
        for (int a : S) {
          uint8_t p = row[a];
          if (seen[p]) {
            perfect = false;
            break;
          }
          seen[p] = 1;
        }
        if (perfect) {
          ScoreCost c;
          c.total = 2 * n - 1;
          if (depth > max_depth) c.fail = n;
          else if (depth + 1 > max_depth) c.fail = n - 1;
          if (objective == Objective::Few5) {
            if (depth >= 5) c.deep5 = n;
            else if (depth + 1 >= 5) c.deep5 = n - 1;
          }
          out_node = std::make_unique<TreeNode>();
          out_node->guess_idx = g;
          for (int a : S) {
            uint8_t p = row[a];
            if (p == ALL_GREEN) continue;
            auto leaf = std::make_unique<TreeNode>();
            leaf->guess_idx = ans_to_guess[a];
            leaf->is_leaf = true;
            out_node->children.push_back({p, std::move(leaf)});
          }
          std::sort(out_node->children.begin(), out_node->children.end(),
                    [](const auto& x, const auto& y) { return x.first < y.first; });
          return c;
        }
      }

      // Next fast check: for small sets (n <= 12), if a non-S guess partitions S completely, cost = 2*n (optimal!)
      if (n <= 12) {
        for (int g : allowed) {
          const uint8_t* row = &table[static_cast<size_t>(g) * A];
          std::fill(std::begin(seen), std::end(seen), 0);
          bool perfect = true;
          for (int a : S) {
            uint8_t p = row[a];
            if (seen[p]) {
              perfect = false;
              break;
            }
            seen[p] = 1;
          }
          if (perfect) {
            ScoreCost c;
            c.total = 2 * n;
            if (depth + 1 > max_depth) c.fail = n;
            if (objective == Objective::Few5 && depth + 1 >= 5) c.deep5 = n;
            out_node = std::make_unique<TreeNode>();
            out_node->guess_idx = g;
            for (int a : S) {
              uint8_t p = row[a];
              auto leaf = std::make_unique<TreeNode>();
              leaf->guess_idx = ans_to_guess[a];
              leaf->is_leaf = true;
              out_node->children.push_back({p, std::move(leaf)});
            }
            std::sort(out_node->children.begin(), out_node->children.end(),
                      [](const auto& x, const auto& y) { return x.first < y.first; });
            return c;
          }
        }
      }

      int k = (depth <= 2) ? beam : deep_beam;
      if (n <= 8) k = std::max(k, 40);
      cands = rank_candidates(S, allowed, k);
    }

    ScoreCost best = alpha;
    std::unique_ptr<TreeNode> best_node;

    for (int g : cands) {
      const uint8_t* row = &table[static_cast<size_t>(g) * A];
      std::array<std::vector<int>, PATTERNS> buckets;
      std::vector<uint8_t> active_pats;
      active_pats.reserve(64);
      for (int a : S) {
        uint8_t p = row[a];
        if (buckets[p].empty()) active_pats.push_back(p);
        buckets[p].push_back(a);
      }
      if (active_pats.size() == 1 && active_pats[0] != ALL_GREEN) continue;

      // Base cost for making this guess at `depth`: every word in S pays +1 guess.
      ScoreCost base;
      base.total = n;
      if (depth > max_depth) {
        if (!buckets[ALL_GREEN].empty()) base.fail += 1;
      }
      if (objective == Objective::Few5 && depth >= 5) {
        if (!buckets[ALL_GREEN].empty()) base.deep5 += 1;
      }

      // Compute sum of optimistic lower bounds across all non-ALL_GREEN buckets
      ScoreCost lb_sum = base;
      for (uint8_t p : active_pats) {
        if (p == ALL_GREEN) continue;
        lb_sum = lb_sum + lower_bound_bucket(static_cast<int>(buckets[p].size()), depth + 1, false);
      }
      if (!(lb_sum < best)) continue; // prune!

      // Process largest buckets first for tighter pruning
      std::sort(active_pats.begin(), active_pats.end(), [&](uint8_t a, uint8_t b) {
        return buckets[a].size() > buckets[b].size();
      });

      ScoreCost running = base;
      ScoreCost remaining_lb = lb_sum;
      remaining_lb.fail -= base.fail;
      remaining_lb.deep5 -= base.deep5;
      remaining_lb.total -= base.total;

      auto node = std::make_unique<TreeNode>();
      node->guess_idx = g;
      bool pruned = false;

      for (uint8_t p : active_pats) {
        if (p == ALL_GREEN) continue;
        ScoreCost b_lb = lower_bound_bucket(static_cast<int>(buckets[p].size()), depth + 1, false);
        remaining_lb.fail -= b_lb.fail;
        remaining_lb.deep5 -= b_lb.deep5;
        remaining_lb.total -= b_lb.total;

        // Remaining budget for this bucket: child_cost + running + remaining_lb < best
        ScoreCost child_alpha;
        child_alpha.fail = best.fail - running.fail - remaining_lb.fail;
        child_alpha.deep5 = best.deep5 - running.deep5 - remaining_lb.deep5;
        child_alpha.total = best.total - running.total - remaining_lb.total;
        // Note: lexicographic subtraction only tightens the first differing component cleanly;
        // pass generous secondary bounds when primary has slack!
        if (child_alpha.fail > 0) {
          child_alpha.deep5 = 1000000000LL;
          child_alpha.total = 1000000000LL;
        } else if (child_alpha.deep5 > 0) {
          child_alpha.total = 1000000000LL;
        } else if (child_alpha.fail < 0 || child_alpha.deep5 < 0 || child_alpha.total <= 0) {
          pruned = true;
          break;
        }

        std::vector<int> next_allowed;
        const std::vector<int>* next_allowed_ptr = &allowed;
        if (hard_mode) {
          next_allowed.reserve(allowed.size() / 3 + 16);
          const std::string& gw = guesses[g];
          for (int ag : allowed) {
            if (hard_compatible(guesses[ag], gw, p)) next_allowed.push_back(ag);
          }
          next_allowed_ptr = &next_allowed;
        }

        std::unique_ptr<TreeNode> child_node;
        ScoreCost child_cost = solve(buckets[p], *next_allowed_ptr, depth + 1, child_alpha, child_node);
        if (child_cost.fail >= INF_COST.fail) {
          pruned = true;
          break;
        }
        running = running + child_cost;
        ScoreCost optimistic = running + remaining_lb;
        if (!(optimistic < best)) {
          pruned = true;
          break;
        }
        node->children.push_back({p, std::move(child_node)});
      }

      if (!pruned && running < best) {
        best = running;
        std::sort(node->children.begin(), node->children.end(),
                  [](const auto& x, const auto& y) { return x.first < y.first; });
        best_node = std::move(node);
      }
    }

    if (!best_node) return INF_COST;
    out_node = std::move(best_node);
    return best;
  }

  // Verify tree against every answer in `answers` and collect exact histogram!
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
        if (hard_mode) {
          for (const auto& [pg, pp] : history) {
            if (!hard_compatible(gw, pg, pp)) {
              std::cerr << "VERIFY FAIL: hard mode violation " << gw << " after " << pg << "\n";
              std::exit(2);
            }
          }
        }
        uint8_t p = table[static_cast<size_t>(cur->guess_idx) * A + a];
        if (p == ALL_GREEN) break;
        history.push_back({gw, p});
        const TreeNode* next = nullptr;
        for (const auto& [cp, cn] : cur->children) {
          if (cp == p) {
            next = cn.get();
            break;
          }
        }
        if (!next) {
          std::cerr << "VERIFY FAIL: missing branch " << pattern_to_str(p) << " at " << gw << " for " << answers[a] << "\n";
          std::exit(2);
        }
        cur = next;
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
  int max_depth = 6;
  int beam = 60;
  int deep_beam = 25;
  int top_scan = 0;

  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--guesses" && i + 1 < argc) guess_path = argv[++i];
    else if (arg == "--answers" && i + 1 < argc) ans_path = argv[++i];
    else if (arg == "--word" && i + 1 < argc) word = argv[++i];
    else if (arg == "--out" && i + 1 < argc) out_path = argv[++i];
    else if (arg == "--mode" && i + 1 < argc) mode = argv[++i];
    else if (arg == "--dict" && i + 1 < argc) dict_id = argv[++i];
    else if (arg == "--hard") hard = true;
    else if (arg == "--max-depth" && i + 1 < argc) max_depth = std::stoi(argv[++i]);
    else if (arg == "--beam" && i + 1 < argc) beam = std::stoi(argv[++i]);
    else if (arg == "--deep-beam" && i + 1 < argc) deep_beam = std::stoi(argv[++i]);
    else if (arg == "--scan" && i + 1 < argc) top_scan = std::stoi(argv[++i]);
    else {
      std::cerr << "Unknown arg: " << arg << "\n";
      return 1;
    }
  }

  Solver solver;
  solver.objective = (mode == "few5") ? Objective::Few5 : Objective::Avg;
  solver.hard_mode = hard;
  solver.max_depth = max_depth;
  solver.beam = beam;
  solver.deep_beam = deep_beam;
  solver.init(guess_path, ans_path);

  std::vector<int> all_ans(solver.A);
  for (int i = 0; i < solver.A; ++i) all_ans[i] = i;
  std::vector<int> all_guesses(solver.G);
  for (int i = 0; i < solver.G; ++i) all_guesses[i] = i;

  if (top_scan > 0) {
    auto starters = solver.rank_candidates(all_ans, all_guesses, top_scan);
    for (int g : starters) {
      std::unique_ptr<TreeNode> root;
      auto t0 = std::chrono::steady_clock::now();
      ScoreCost c = solver.solve(all_ans, all_guesses, 1, INF_COST, root, g);
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
      if (!root) {
        std::cout << solver.guesses[g] << " FAILED (" << ms << " ms)\n";
        continue;
      }
      std::vector<int> counts;
      int tot = 0, md = 0;
      solver.verify_and_stats(root.get(), counts, tot, md);
      double avg = static_cast<double>(tot) / solver.A;
      std::cout << solver.guesses[g]
                << " total=" << tot
                << " avg=" << std::fixed << std::setprecision(4) << avg
                << " max=" << md
                << " fail=" << c.fail
                << " ge5=" << c.deep5
                << " dist=[";
      for (size_t k = 0; k < counts.size(); ++k) {
        if (k) std::cout << ",";
        std::cout << counts[k];
      }
      std::cout << "] (" << ms << " ms)\n" << std::flush;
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
  ScoreCost cost = solver.solve(all_ans, all_guesses, 1, INF_COST, root, start_idx);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  if (!root) {
    std::cerr << "Failed to find valid tree for " << word << "\n";
    return 1;
  }

  std::vector<int> counts;
  int total_guesses = 0, max_d = 0;
  solver.verify_and_stats(root.get(), counts, total_guesses, max_d);
  double avg = static_cast<double>(total_guesses) / solver.A;

  std::cout << word << " [" << dict_id << " " << mode << (hard ? " hard" : " normal") << "]"
            << " total=" << total_guesses
            << " avg=" << std::fixed << std::setprecision(4) << avg
            << " max=" << max_d
            << " fail=" << cost.fail
            << " dist=[";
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
         << "\"avg\":" << std::fixed << std::setprecision(5) << avg << ","
         << "\"maxDepth\":" << max_d << ","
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
