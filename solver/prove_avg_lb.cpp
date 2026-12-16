#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

constexpr int PATTERNS = 243;
constexpr uint8_t ALL_GREEN = 242;
constexpr int INF = 1000000000;

inline uint8_t score_word(const char* a, const char* g) {
  int res[5] = {0, 0, 0, 0, 0};
  int rem[26] = {0};
  for (int i = 0; i < 5; ++i) {
    if (g[i] == a[i]) res[i] = 2;
    else rem[a[i] - 'a']++;
  }
  for (int i = 0; i < 5; ++i) {
    if (res[i] == 0) {
      int c = g[i] - 'a';
      if (rem[c] > 0) {
        res[i] = 1;
        rem[c]--;
      }
    }
  }
  return static_cast<uint8_t>(res[0] + 3 * res[1] + 9 * res[2] + 27 * res[3] + 81 * res[4]);
}

inline bool hard_compat(const char* cand, const char* prev, uint8_t pat) {
  int needed[26] = {0};
  int tmp = pat;
  for (int p = 0; p < 5; ++p) {
    int t = tmp % 3;
    tmp /= 3;
    if (t == 2) {
      if (cand[p] != prev[p]) return false;
      needed[prev[p] - 'a']++;
    } else if (t == 1) {
      needed[prev[p] - 'a']++;
    }
  }
  int have[26] = {0};
  for (int p = 0; p < 5; ++p) have[cand[p] - 'a']++;
  for (int p = 0; p < 5; ++p) {
    int c = prev[p] - 'a';
    if (have[c] < needed[c]) return false;
  }
  return true;
}

// 100%-sound size lower bound on minimum total guesses to solve m words when ANY single guess
// produces at most K distinct patterns (K <= 243; in Normal Mode K=243 is always sound;
// with 4 greens fixed, K <= 6 -> actually exact m*(m+1)/2 in Hard Mode!).
inline int lb_size_norm(int m, int K = 243) {
  if (m <= 0) return 0;
  if (m == 1) return 1;
  if (m == 2) return 3;
  if (m <= K) return 2 * m - 1;
  // At most 1 word in 1 guess, at most K-1 buckets summing to >= m-1, each bucket of size c >= 1
  // has cost >= 2c - 1 -> sum >= 2(m-1) - (K-1) = 2m - K - 1; plus m for current guess = 3m - K - 1.
  // For very large m > K*(K-1) + 1, bound is even larger, recursively:
  int rem = m - 1;
  int b = K - 1;
  int q = rem / b;
  int r = rem % b;
  // Convexity (Jensen): splitting rem as evenly as possible across b buckets minimizes total cost!
  int lb_sub = r * lb_size_norm(q + 1, K) + (b - r) * lb_size_norm(q, K);
  return m + lb_sub;
}

// Hard Mode lower bound with `ng` greens already locked:
// 4 greens: exact m*(m+1)/2 (at most 1 word separated per turn when all 4 fixed positions match!).
// Otherwise K_hard <= 3^(5 - ng) patterns (actually strictly <= 3^(5-ng) since greens stay green!).
inline int lb_size_hard(int m, int ng) {
  if (m <= 0) return 0;
  if (m == 1) return 1;
  if (m == 2) return 3;
  if (ng >= 4) return m * (m + 1) / 2;
  int K = 243;
  if (ng == 3) K = 9;
  else if (ng == 2) K = 27;
  else if (ng == 1) K = 81;
  return lb_size_norm(m, K);
}

struct Solver {
  int G = 0;
  int A = 0;
  std::vector<std::string> guesses;
  std::vector<std::string> answers;
  std::vector<int> ans_to_guess;
  std::vector<uint8_t> table; // table[a * G + g]
  std::array<uint8_t, PATTERNS> pat_gmask{};

  void init(const std::string& gpath, const std::string& apath, int threads) {
    auto load = [](const std::string& p) {
      std::ifstream fin(p);
      if (!fin) { std::cerr << "Failed to open " << p << "\n"; std::exit(1); }
      std::vector<std::string> v;
      std::string s;
      while (std::getline(fin, s)) {
        while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back();
        if (s.size() == 5) v.push_back(s);
      }
      return v;
    };
    guesses = load(gpath);
    answers = load(apath);
    G = static_cast<int>(guesses.size());
    A = static_cast<int>(answers.size());
    std::unordered_map<std::string, int> gmap;
    gmap.reserve(G * 2);
    for (int g = 0; g < G; ++g) gmap[guesses[g]] = g;
    ans_to_guess.resize(A, -1);
    for (int a = 0; a < A; ++a) ans_to_guess[a] = gmap.at(answers[a]);

    for (int p = 0; p < PATTERNS; ++p) {
      int tmp = p;
      uint8_t gm = 0;
      for (int k = 0; k < 5; ++k) { if (tmp % 3 == 2) gm |= (1u << k); tmp /= 3; }
      pat_gmask[p] = gm;
    }

    table.resize(static_cast<size_t>(A) * static_cast<size_t>(G));
    std::atomic<int> next_a{0};
    std::vector<std::thread> ths;
    for (int t = 0; t < threads; ++t) {
      ths.emplace_back([&]() {
        while (true) {
          int a0 = next_a.fetch_add(64, std::memory_order_relaxed);
          if (a0 >= A) break;
          int a1 = std::min(A, a0 + 64);
          for (int a = a0; a < a1; ++a) {
            uint8_t* row = &table[static_cast<size_t>(a) * G];
            const char* aw = answers[a].c_str();
            for (int g = 0; g < G; ++g) row[g] = score_word(aw, guesses[g].c_str());
          }
        }
      });
    }
    for (auto& th : ths) th.join();
  }

  // Exact O(n^2) check: does ANY answer a in S split S with zero collisions (achieving 2n - 1)?
  // If NOT, then opt(S) >= 2n is 100% mathematically proven (for both Normal & Hard Mode)!
  inline int lb_small_exact_zero_col(const int* S, int n, int ng_hard, bool hard_mode) const {
    if (n <= 0) return 0;
    if (n == 1) return 1;
    if (n == 2) return 3;
    if (hard_mode && ng_hard >= 4) return n * (n + 1) / 2;
    int base = hard_mode ? lb_size_hard(n, ng_hard) : lb_size_norm(n, 243);
    if (n <= 12 && base == 2 * n - 1) {
      uint64_t seen[4];
      for (int i = 0; i < n; ++i) {
        int gi = ans_to_guess[S[i]];
        seen[0] = seen[1] = seen[2] = seen[3] = 0;
        bool col = false;
        for (int j = 0; j < n; ++j) {
          uint8_t p = table[static_cast<size_t>(S[j]) * G + gi];
          uint64_t bit = 1ULL << (p & 63);
          uint64_t& w = seen[p >> 6];
          if (w & bit) { col = true; break; }
          w |= bit;
        }
        if (!col) return 2 * n - 1;
      }
      return 2 * n;
    }
    return base;
  }

  // Exact 1-ply lower bound on bucket S (scanning ALL allowed guesses with zero pruning!).
  // Every child bucket of size c gets lb_size_norm(c) (or lb_size_hard(c, ng_child) in Hard Mode),
  // PLUS exact zero-col check on c == 3, 4!
  int lb_1ply_bucket(const int* S, int n, const std::vector<int>& allowed, uint8_t gmask, bool hard_mode) const {
    if (n <= 4) return lb_small_exact_zero_col(S, n, __builtin_popcount(gmask), hard_mode);
    if (hard_mode && __builtin_popcount(gmask) >= 4) return n * (n + 1) / 2;

    const int n_all = static_cast<int>(allowed.size());
    constexpr int TILE = 64;
    int tcnt[TILE * PATTERNS];
    uint8_t tap[TILE * PATTERNS];
    int tnp[TILE];
    int g_tile[TILE];

    int best = INF;
    // Lower bound floor: even a perfect answer split achieves 2n - 1 (or lb_size_hard)
    const int floor_lb = hard_mode ? lb_size_hard(n, __builtin_popcount(gmask)) : (2 * n - 1);

    for (int j0 = 0; j0 < n_all; j0 += TILE) {
      int cnt = std::min(TILE, n_all - j0);
      for (int j = 0; j < cnt; ++j) {
        g_tile[j] = allowed[j0 + j];
        tnp[j] = 0;
        std::memset(&tcnt[j * PATTERNS], 0, PATTERNS * sizeof(int));
      }
      for (int i = 0; i < n; ++i) {
        const uint8_t* row = &table[static_cast<size_t>(S[i]) * G];
        for (int j = 0; j < cnt; ++j) {
          uint8_t p = row[g_tile[j]];
          if (p == ALL_GREEN) continue;
          int& c = tcnt[j * PATTERNS + p];
          if (c == 0) tap[j * PATTERNS + tnp[j]++] = p;
          c++;
        }
      }
      for (int j = 0; j < cnt; ++j) {
        int np = tnp[j];
        int* cs = &tcnt[j * PATTERNS];
        uint8_t* ps = &tap[j * PATTERNS];
        if (np == 1 && cs[ps[0]] == n) continue; // useless guess (no split at all)
        int lb = n;
        if (!hard_mode) {
          for (int k = 0; k < np; ++k) {
            int c = cs[ps[k]];
            lb += (c <= 243) ? (2 * c - 1) : lb_size_norm(c, 243);
            if (lb >= best) break;
          }
        } else {
          for (int k = 0; k < np; ++k) {
            uint8_t p = ps[k];
            int c = cs[p];
            if (c == 1) lb += 1;
            else if (c == 2) lb += 3;
            else {
              int ng = __builtin_popcount(gmask | pat_gmask[p]);
              lb += lb_size_hard(c, ng);
            }
            if (lb >= best) break;
          }
        }
        if (lb < best) {
          best = lb;
          if (best <= floor_lb) return best;
        }
      }
    }
    return best;
  }

  // Exact 2-ply lower bound on bucket S (for tightening top starters!):
  // Scans ALL allowed guesses g, and for every guess whose 1-ply LB < best,
  // tightens each child bucket of size >= 5 via lb_1ply_bucket (and c == 3..12 via exact zero-col)!
  int lb_2ply_bucket(const int* S, int n, const std::vector<int>& allowed, uint8_t gmask, bool hard_mode, int beta) const {
    if (n <= 4) return lb_small_exact_zero_col(S, n, __builtin_popcount(gmask), hard_mode);
    if (hard_mode && __builtin_popcount(gmask) >= 4) return n * (n + 1) / 2;

    const int n_all = static_cast<int>(allowed.size());
    constexpr int TILE = 64;
    std::vector<int> tcnt_v(TILE * PATTERNS);
    std::vector<uint8_t> tap_v(TILE * PATTERNS);
    int* tcnt = tcnt_v.data();
    uint8_t* tap = tap_v.data();
    int tnp[TILE];
    int g_tile[TILE];

    struct Cand { int lb1; int g; };
    std::vector<Cand> cands;
    cands.reserve(256);

    for (int j0 = 0; j0 < n_all; j0 += TILE) {
      int cnt = std::min(TILE, n_all - j0);
      for (int j = 0; j < cnt; ++j) {
        g_tile[j] = allowed[j0 + j];
        tnp[j] = 0;
        std::memset(&tcnt[j * PATTERNS], 0, PATTERNS * sizeof(int));
      }
      for (int i = 0; i < n; ++i) {
        const uint8_t* row = &table[static_cast<size_t>(S[i]) * G];
        for (int j = 0; j < cnt; ++j) {
          uint8_t p = row[g_tile[j]];
          if (p == ALL_GREEN) continue;
          int& c = tcnt[j * PATTERNS + p];
          if (c == 0) tap[j * PATTERNS + tnp[j]++] = p;
          c++;
        }
      }
      for (int j = 0; j < cnt; ++j) {
        int np = tnp[j];
        int* cs = &tcnt[j * PATTERNS];
        uint8_t* ps = &tap[j * PATTERNS];
        if (np == 1 && cs[ps[0]] == n) continue;
        int lb = n;
        if (!hard_mode) {
          for (int k = 0; k < np; ++k) {
            int c = cs[ps[k]];
            lb += (c <= 243) ? (2 * c - 1) : lb_size_norm(c, 243);
            if (lb >= beta) break;
          }
        } else {
          for (int k = 0; k < np; ++k) {
            uint8_t p = ps[k];
            int c = cs[p];
            if (c == 1) lb += 1;
            else if (c == 2) lb += 3;
            else lb += lb_size_hard(c, __builtin_popcount(gmask | pat_gmask[p]));
            if (lb >= beta) break;
          }
        }
        if (lb < beta) cands.push_back({lb, g_tile[j]});
      }
    }
    if (cands.empty()) return beta;
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.lb1 < b.lb1; });

    int best = beta;
    std::array<std::vector<int>, PATTERNS> b_arr;
    uint8_t ap[PATTERNS];
    int b_lb0[PATTERNS];
    std::vector<int> child_allowed;

    for (const auto& cand : cands) {
      if (cand.lb1 >= best) break;
      int g = cand.g;
      int nb = 0;
      for (int i = 0; i < n; ++i) {
        uint8_t p = table[static_cast<size_t>(S[i]) * G + g];
        if (p == ALL_GREEN) continue;
        if (b_arr[p].empty()) ap[nb++] = p;
        b_arr[p].push_back(S[i]);
      }
      int running = n;
      for (int k = 0; k < nb; ++k) {
        uint8_t p = ap[k];
        int sz = static_cast<int>(b_arr[p].size());
        int ng = __builtin_popcount(gmask | pat_gmask[p]);
        int l0 = hard_mode ? lb_size_hard(sz, ng) : lb_size_norm(sz, 243);
        b_lb0[k] = l0;
        running += l0;
      }
      // Sort largest buckets first so tightening breaks out early!
      std::vector<int> ord(nb);
      std::iota(ord.begin(), ord.end(), 0);
      std::sort(ord.begin(), ord.end(), [&](int x, int y) { return b_arr[ap[x]].size() > b_arr[ap[y]].size(); });

      for (int idx : ord) {
        if (running >= best) break;
        uint8_t p = ap[idx];
        const auto& B = b_arr[p];
        int sz = static_cast<int>(B.size());
        if (sz <= 2) continue;
        uint8_t ngm = gmask | pat_gmask[p];
        int tighter = b_lb0[idx];
        if (sz <= 4) {
          tighter = lb_small_exact_zero_col(B.data(), sz, __builtin_popcount(ngm), hard_mode);
        } else {
          if (hard_mode && p != 0) {
            child_allowed.clear();
            const char* gw = guesses[g].c_str();
            for (int w : allowed) {
              if (hard_compat(guesses[w].c_str(), gw, p)) child_allowed.push_back(w);
            }
            tighter = lb_1ply_bucket(B.data(), sz, child_allowed, ngm, true);
          } else {
            tighter = lb_1ply_bucket(B.data(), sz, allowed, ngm, hard_mode);
          }
        }
        if (tighter > b_lb0[idx]) running += (tighter - b_lb0[idx]);
      }
      for (int k = 0; k < nb; ++k) b_arr[ap[k]].clear();
      if (running < best) best = running;
    }
    return best;
  }

  // Exact brute-force minisum on tiny test set (for --self-test verification!)
  int brute_exact(const std::vector<int>& S, const std::vector<int>& allowed, uint8_t gmask, bool hard_mode) const {
    int n = static_cast<int>(S.size());
    if (n <= 0) return 0;
    if (n == 1) return 1;
    if (n == 2) return 3;
    int best = INF;
    for (int g : allowed) {
      std::unordered_map<uint8_t, std::vector<int>> mp;
      for (int a : S) {
        uint8_t p = table[static_cast<size_t>(a) * G + g];
        if (p != ALL_GREEN) mp[p].push_back(a);
      }
      if (mp.size() == 1 && static_cast<int>(mp.begin()->second.size()) == n) continue;
      int tot = n;
      for (auto& [p, B] : mp) {
        std::vector<int> nxt = allowed;
        if (hard_mode && p != 0) {
          nxt.clear();
          for (int w : allowed) if (hard_compat(guesses[w].c_str(), guesses[g].c_str(), p)) nxt.push_back(w);
        }
        tot += brute_exact(B, nxt, gmask | pat_gmask[p], hard_mode);
        if (tot >= best) break;
      }
      if (tot < best) best = tot;
    }
    return best;
  }
};

} // namespace

int main(int argc, char** argv) {
  std::string gpath = "data/words-all-14855.txt";
  std::string apath = "data/words-all-14855.txt";
  bool hard_mode = false;
  bool self_test = false;
  int refine_top = 0; // if > 0, apply 3-ply (2-ply per root bucket) on all starters with LB2 < target_cap
  int target_cap = 0; // target total guesses to prove LB >= target_cap across all starters (0 = just compute LB2 for all G)
  int threads = static_cast<int>(std::thread::hardware_concurrency());
  if (threads < 1) threads = 4;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--guesses" && i + 1 < argc) gpath = argv[++i];
    else if (a == "--answers" && i + 1 < argc) apath = argv[++i];
    else if (a == "--hard") hard_mode = true;
    else if (a == "--self-test") self_test = true;
    else if (a == "--refine-top" && i + 1 < argc) refine_top = std::stoi(argv[++i]);
    else if (a == "--target-cap" && i + 1 < argc) target_cap = std::stoi(argv[++i]);
    else if (a == "--threads" && i + 1 < argc) threads = std::stoi(argv[++i]);
  }

  auto t0 = std::chrono::steady_clock::now();
  Solver solver;
  solver.init(gpath, apath, threads);
  double t_init = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::cout << "Initialized " << solver.G << " guesses x " << solver.A << " answers in "
            << std::fixed << std::setprecision(2) << t_init << "s\n" << std::flush;

  if (self_test) {
    // Verify lb_1ply_bucket and lb_2ply_bucket <= brute_exact on 100 random small subsets (Normal & Hard)
    uint64_t rng = 0x123456789ABCDEFULL;
    auto nxt_u = [&]() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; };
    for (int mode = 0; mode < 2; ++mode) {
      bool hm = (mode == 1);
      for (int trial = 0; trial < 50; ++trial) {
        int sub_g = 24;
        std::vector<int> allowed;
        for (int i = 0; i < sub_g; ++i) allowed.push_back(static_cast<int>(nxt_u() % solver.G));
        std::sort(allowed.begin(), allowed.end());
        allowed.erase(std::unique(allowed.begin(), allowed.end()), allowed.end());
        int n = 5 + static_cast<int>(nxt_u() % 5);
        std::vector<int> S;
        for (int i = 0; i < n && i < static_cast<int>(allowed.size()); ++i) S.push_back(allowed[i]);
        // Only valid if answers == guesses (here all-14855 or orig-2315)
        std::vector<int> S_ans;
        for (int g : S) if (g < solver.A) S_ans.push_back(g);
        if (S_ans.size() < 4) continue;
        int ex = solver.brute_exact(S_ans, allowed, 0, hm);
        int l1 = solver.lb_1ply_bucket(S_ans.data(), static_cast<int>(S_ans.size()), allowed, 0, hm);
        int l2 = solver.lb_2ply_bucket(S_ans.data(), static_cast<int>(S_ans.size()), allowed, 0, hm, INF);
        if (l1 > ex || l2 > ex || l1 > l2) {
          std::cerr << "SELF-TEST FAILED (hard=" << hm << "): l1=" << l1 << " l2=" << l2 << " exact=" << ex << "\n";
          return 1;
        }
      }
    }
    std::cout << "SELF-TEST PASSED: 100 Normal + Hard brute-force oracle soundness checks OK!\n";
    return 0;
  }

  std::vector<int> all_g(solver.G);
  std::iota(all_g.begin(), all_g.end(), 0);

  // Stage 1: Exact 2-ply lower bound (1-ply per root bucket) across ALL G starters with ZERO pruning!
  std::vector<int> lb2(solver.G, INF);
  std::atomic<int> next_g{0};
  std::atomic<int> done_g{0};
  std::mutex log_mu;
  auto t1 = std::chrono::steady_clock::now();

  std::vector<std::thread> ths;
  for (int t = 0; t < threads; ++t) {
    ths.emplace_back([&]() {
      std::array<std::vector<int>, PATTERNS> b_arr;
      uint8_t ap[PATTERNS];
      std::vector<int> allowed_p;
      allowed_p.reserve(solver.G);
      while (true) {
        int g = next_g.fetch_add(1, std::memory_order_relaxed);
        if (g >= solver.G) break;
        int nb = 0;
        for (int a = 0; a < solver.A; ++a) {
          uint8_t p = solver.table[static_cast<size_t>(a) * solver.G + g];
          if (p == ALL_GREEN) continue;
          if (b_arr[p].empty()) ap[nb++] = p;
          b_arr[p].push_back(a);
        }
        int tot = solver.A;
        if (nb == 1 && static_cast<int>(b_arr[ap[0]].size()) == solver.A) {
          tot = INF;
        } else {
          // Sort buckets largest-first so target_cap pruning (if set) cuts off immediately!
          std::vector<int> ord(nb);
          std::iota(ord.begin(), ord.end(), 0);
          std::sort(ord.begin(), ord.end(), [&](int x, int y) { return b_arr[ap[x]].size() > b_arr[ap[y]].size(); });
          // Pre-add base size LBs so running sum is already valid before tightening each bucket!
          std::vector<int> blb0(nb, 0);
          for (int k = 0; k < nb; ++k) {
            uint8_t p = ap[k];
            int sz = static_cast<int>(b_arr[p].size());
            int ng = __builtin_popcount(solver.pat_gmask[p]);
            blb0[k] = hard_mode ? lb_size_hard(sz, ng) : lb_size_norm(sz, 243);
            tot += blb0[k];
          }
          const char* gw = solver.guesses[g].c_str();
          for (int idx : ord) {
            if (target_cap > 0 && tot >= target_cap) break;
            uint8_t p = ap[idx];
            const auto& B = b_arr[p];
            int sz = static_cast<int>(B.size());
            if (sz <= 2) continue;
            uint8_t gm = solver.pat_gmask[p];
            int exact_b = blb0[idx];
            if (sz <= 4) {
              exact_b = solver.lb_small_exact_zero_col(B.data(), sz, __builtin_popcount(gm), hard_mode);
            } else if (hard_mode && p != 0) {
              allowed_p.clear();
              for (int w = 0; w < solver.G; ++w) {
                if (hard_compat(solver.guesses[w].c_str(), gw, p)) allowed_p.push_back(w);
              }
              exact_b = solver.lb_1ply_bucket(B.data(), sz, allowed_p, gm, true);
            } else {
              exact_b = solver.lb_1ply_bucket(B.data(), sz, all_g, gm, hard_mode);
            }
            if (exact_b > blb0[idx]) tot += (exact_b - blb0[idx]);
          }
        }
        for (int k = 0; k < nb; ++k) b_arr[ap[k]].clear();
        lb2[g] = tot;

        int dc = done_g.fetch_add(1, std::memory_order_relaxed) + 1;
        if (dc % 1000 == 0 || dc == solver.G) {
          std::lock_guard<std::mutex> lk(log_mu);
          double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
          std::cout << "  ... Stage 1 (exact 2-ply LB) " << dc << "/" << solver.G
                    << " (" << std::fixed << std::setprecision(1) << el << "s)\n" << std::flush;
        }
      }
    });
  }
  for (auto& th : ths) th.join();

  std::vector<std::pair<int, int>> ranked;
  ranked.reserve(solver.G);
  for (int g = 0; g < solver.G; ++g) ranked.push_back({lb2[g], g});
  std::sort(ranked.begin(), ranked.end());

  int min_lb2 = ranked[0].first;
  double el1 = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
  std::cout << "\nSTAGE 1 PROVEN ZERO-PRUNING 2-PLY GLOBAL AVG LOWER BOUND ["
            << (hard_mode ? "HARD" : "NORMAL") << "]: total >= " << min_lb2
            << " (avg >= " << std::fixed << std::setprecision(5) << (static_cast<double>(min_lb2) / solver.A)
            << ", argmin=" << solver.guesses[ranked[0].second] << ") in " << std::setprecision(1) << el1 << "s\n";
  std::cout << "Lowest 15 starters by exact 2-ply LB:\n";
  for (int i = 0; i < std::min(15, solver.G); ++i) {
    std::cout << "  " << std::setw(2) << (i + 1) << ". " << solver.guesses[ranked[i].second]
              << " total >= " << ranked[i].first
              << " (avg >= " << std::fixed << std::setprecision(5) << (static_cast<double>(ranked[i].first) / solver.A) << ")\n";
  }
  if (target_cap > 0) {
    int below = 0;
    for (const auto& kv : ranked) if (kv.first < target_cap) below++;
    std::cout << "Starters with LB2 < " << target_cap << ": " << below << "/" << solver.G << "\n" << std::flush;
  }

  // Optional Stage 2: Tighten all starters below target_cap (or top `refine_top`) via exact 3-ply LB!
  if (target_cap > 0 && refine_top != 0) {
    std::vector<int> cands;
    for (const auto& kv : ranked) {
      if (kv.first < target_cap) cands.push_back(kv.second);
    }
    if (refine_top > 0 && static_cast<int>(cands.size()) > refine_top) {
      std::cout << "Note: " << cands.size() << " starters < target_cap; refine_top=" << refine_top << " limits Stage 2.\n";
      cands.resize(refine_top);
    }
    std::cout << "\nStage 2: Running exact 3-ply LB tightening on " << cands.size()
              << " starter(s) against target_cap=" << target_cap << "...\n" << std::flush;
    auto t2 = std::chrono::steady_clock::now();
    std::vector<int> lb3 = lb2;
    std::atomic<size_t> next_c{0};
    std::atomic<size_t> done_c{0};
    std::atomic<int> survived{0};
    std::vector<std::thread> t2s;
    int nt = std::min<int>(threads, std::max<int>(1, static_cast<int>(cands.size())));
    for (int t = 0; t < nt; ++t) {
      t2s.emplace_back([&]() {
        std::array<std::vector<int>, PATTERNS> b_arr;
        uint8_t ap[PATTERNS];
        std::vector<int> allowed_p;
        allowed_p.reserve(solver.G);
        while (true) {
          size_t ci = next_c.fetch_add(1, std::memory_order_relaxed);
          if (ci >= cands.size()) break;
          int g = cands[ci];
          int nb = 0;
          for (int a = 0; a < solver.A; ++a) {
            uint8_t p = solver.table[static_cast<size_t>(a) * solver.G + g];
            if (p == ALL_GREEN) continue;
            if (b_arr[p].empty()) ap[nb++] = p;
            b_arr[p].push_back(a);
          }
          // Compute exact 1-ply LB for each bucket first, then upgrade largest buckets to exact 2-ply LB!
          std::vector<int> blb1(nb, 0);
          int running = solver.A;
          const char* gw = solver.guesses[g].c_str();
          for (int k = 0; k < nb; ++k) {
            uint8_t p = ap[k];
            const auto& B = b_arr[p];
            int sz = static_cast<int>(B.size());
            uint8_t gm = solver.pat_gmask[p];
            if (sz <= 4) blb1[k] = solver.lb_small_exact_zero_col(B.data(), sz, __builtin_popcount(gm), hard_mode);
            else if (hard_mode && p != 0) {
              allowed_p.clear();
              for (int w = 0; w < solver.G; ++w) if (hard_compat(solver.guesses[w].c_str(), gw, p)) allowed_p.push_back(w);
              blb1[k] = solver.lb_1ply_bucket(B.data(), sz, allowed_p, gm, true);
            } else {
              blb1[k] = solver.lb_1ply_bucket(B.data(), sz, all_g, gm, hard_mode);
            }
            running += blb1[k];
          }
          std::vector<int> ord(nb);
          std::iota(ord.begin(), ord.end(), 0);
          std::sort(ord.begin(), ord.end(), [&](int x, int y) { return b_arr[ap[x]].size() > b_arr[ap[y]].size(); });
          for (int idx : ord) {
            if (running >= target_cap) break;
            uint8_t p = ap[idx];
            const auto& B = b_arr[p];
            int sz = static_cast<int>(B.size());
            if (sz <= 4) continue;
            uint8_t gm = solver.pat_gmask[p];
            int slack = target_cap - running;
            int beta = blb1[idx] + slack;
            int tighter = blb1[idx];
            if (hard_mode && p != 0) {
              allowed_p.clear();
              for (int w = 0; w < solver.G; ++w) if (hard_compat(solver.guesses[w].c_str(), gw, p)) allowed_p.push_back(w);
              tighter = solver.lb_2ply_bucket(B.data(), sz, allowed_p, gm, true, beta);
            } else {
              tighter = solver.lb_2ply_bucket(B.data(), sz, all_g, gm, hard_mode, beta);
            }
            if (tighter > blb1[idx]) running += (tighter - blb1[idx]);
          }
          for (int k = 0; k < nb; ++k) b_arr[ap[k]].clear();
          lb3[g] = running;
          if (running < target_cap) survived.fetch_add(1, std::memory_order_relaxed);
          size_t dc = done_c.fetch_add(1, std::memory_order_relaxed) + 1;
          if (dc % 25 == 0 || dc == cands.size()) {
            std::lock_guard<std::mutex> lk(log_mu);
            double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t2).count();
            std::cout << "  ... Stage 2 (exact 3-ply LB) " << dc << "/" << cands.size()
                      << " (below_cap=" << survived.load() << ", " << std::fixed << std::setprecision(1) << el << "s)\n" << std::flush;
          }
        }
      });
    }
    for (auto& th : t2s) th.join();
    int min_all = INF, min_g = -1;
    for (int g = 0; g < solver.G; ++g) {
      if (lb3[g] < min_all) { min_all = lb3[g]; min_g = g; }
    }
    double el2 = std::chrono::duration<double>(std::chrono::steady_clock::now() - t2).count();
    std::cout << "\nSTAGE 2 PROVEN ZERO-PRUNING 3-PLY GLOBAL AVG LOWER BOUND ["
              << (hard_mode ? "HARD" : "NORMAL") << "]: total >= " << min_all
              << " (avg >= " << std::fixed << std::setprecision(5) << (static_cast<double>(min_all) / solver.A)
              << ", argmin=" << solver.guesses[min_g] << ", below_cap=" << survived.load()
              << ") in " << std::setprecision(1) << el2 << "s\n";
  }
  return 0;
}
