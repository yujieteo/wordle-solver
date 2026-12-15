#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int PATTERNS = 243;
constexpr int ALL_GREEN = 242;

struct WordChars {
  uint8_t c[5];
  uint8_t cnt[26];
  uint32_t mask;
};

struct HardConstraint {
  uint8_t green_mask;
  uint8_t green_ch[5];
  uint8_t req_n;
  uint8_t req_ch[5];
  uint8_t req_cnt[5];
  uint32_t req_bits;

  static inline HardConstraint from(const uint8_t* g, uint8_t pat) {
    HardConstraint hc{};
    int tmp = pat;
    uint8_t need[26] = {0};
    for (int i = 0; i < 5; ++i) {
      int t = tmp % 3;
      tmp /= 3;
      if (t == 2) {
        hc.green_mask |= static_cast<uint8_t>(1u << i);
        hc.green_ch[i] = g[i];
        need[g[i]]++;
      } else if (t == 1) {
        need[g[i]]++;
      }
    }
    for (int i = 0; i < 5; ++i) {
      uint8_t ch = g[i];
      if (need[ch] > 0) {
        hc.req_ch[hc.req_n] = ch;
        hc.req_cnt[hc.req_n] = need[ch];
        hc.req_bits |= (1u << ch);
        hc.req_n++;
        need[ch] = 0;
      }
    }
    return hc;
  }
};

inline bool matches_hard(const WordChars& w, const HardConstraint& hc) {
  if ((w.mask & hc.req_bits) != hc.req_bits) return false;
  uint8_t gm = hc.green_mask;
  if (gm) {
    for (int i = 0; i < 5; ++i) {
      if ((gm & (1u << i)) && w.c[i] != hc.green_ch[i]) return false;
    }
  }
  for (int i = 0; i < hc.req_n; ++i) {
    if (w.cnt[hc.req_ch[i]] < hc.req_cnt[i]) return false;
  }
  return true;
}

inline uint8_t score_word(const uint8_t* a, const uint8_t* g) {
  int res[5] = {0, 0, 0, 0, 0};
  int rem[26] = {0};
  for (int i = 0; i < 5; ++i) {
    if (g[i] == a[i]) res[i] = 2;
    else rem[a[i]]++;
  }
  for (int i = 0; i < 5; ++i) {
    if (res[i] == 0 && rem[g[i]] > 0) {
      res[i] = 1;
      rem[g[i]]--;
    }
  }
  return static_cast<uint8_t>(res[0] + 3 * res[1] + 9 * res[2] + 27 * res[3] + 81 * res[4]);
}

struct TreeStats {
  int total = 0;
  int max_d = 0;
  int dist[20] = {0};
};

struct Scanner {
  std::vector<std::string> words;
  std::vector<WordChars> wc;
  std::vector<uint8_t> table; // table[g * N + a]
  int N = 0;
  std::vector<int> top_pool; // all N guesses ordered by 1-ply entropy
  std::vector<int> diverse_pool; // 1024 letter-diverse 5-unique-letter probe words for fast var_mask matching!

  void init(const std::string& path, int threads) {
    std::ifstream fin(path);
    if (!fin) { std::cerr << "Failed to open " << path << "\n"; std::exit(1); }
    std::string line;
    while (std::getline(fin, line)) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (line.size() == 5) words.push_back(line);
    }
    N = static_cast<int>(words.size());
    wc.resize(N);
    for (int i = 0; i < N; ++i) {
      std::memset(&wc[i], 0, sizeof(WordChars));
      for (int p = 0; p < 5; ++p) {
        uint8_t ch = static_cast<uint8_t>(words[i][p] - 'a');
        wc[i].c[p] = ch;
        wc[i].cnt[ch]++;
        wc[i].mask |= (1u << ch);
      }
    }

    table.resize(static_cast<size_t>(N) * static_cast<size_t>(N));
    std::vector<double> ent1(N, 0.0);
    std::atomic<int> next_g{0};
    std::vector<std::thread> ths;
    for (int t = 0; t < threads; ++t) {
      ths.emplace_back([&]() {
        int cnt[PATTERNS];
        const double inv_n = 1.0 / static_cast<double>(N);
        while (true) {
          int g = next_g.fetch_add(1, std::memory_order_relaxed);
          if (g >= N) break;
          uint8_t* row = &table[static_cast<size_t>(g) * N];
          const uint8_t* gc = wc[g].c;
          std::memset(cnt, 0, sizeof(cnt));
          for (int a = 0; a < N; ++a) {
            uint8_t p = score_word(wc[a].c, gc);
            row[a] = p;
            cnt[p]++;
          }
          double e = 0.0;
          for (int p = 0; p < PATTERNS; ++p) {
            if (cnt[p] > 0) {
              double pr = cnt[p] * inv_n;
              e -= pr * std::log2(pr);
            }
          }
          ent1[g] = e;
        }
      });
    }
    for (auto& th : ths) th.join();

    top_pool.resize(N);
    std::iota(top_pool.begin(), top_pool.end(), 0);
    std::sort(top_pool.begin(), top_pool.end(), [&](int a, int b) { return ent1[a] > ent1[b]; });

    // Build a 1024-word diverse probe pool: top 256 by entropy + up to 48 distinct-letter words per rare/common letter!
    std::vector<uint8_t> in_div(N, 0);
    for (int i = 0; i < std::min(N, 256); ++i) {
      in_div[top_pool[i]] = 1;
      diverse_pool.push_back(top_pool[i]);
    }
    for (int ch = 0; ch < 26; ++ch) {
      int added = 0;
      for (int i = 0; i < N && added < 36; ++i) {
        int g = top_pool[i];
        if (!in_div[g] && (wc[g].mask & (1u << ch)) && __builtin_popcount(wc[g].mask) == 5) {
          in_div[g] = 1;
          diverse_pool.push_back(g);
          added++;
        }
      }
    }
  }

  // Recursive greedy tree evaluation (100% verified depth/total, Normal or Hard Mode)
  void eval_subtree(const std::vector<int>& S,
                    const std::vector<int>* allowed, // nullptr => Normal Mode
                    int depth,
                    bool minimax_obj,
                    int pool_k,
                    TreeStats& out) const {
    const int n = static_cast<int>(S.size());
    if (n == 0) return;
    if (n == 1) {
      out.total += depth;
      if (depth > out.max_d) out.max_d = depth;
      out.dist[std::min(depth, 19)]++;
      return;
    }
    if (n == 2) {
      out.total += depth + (depth + 1);
      if (depth + 1 > out.max_d) out.max_d = depth + 1;
      out.dist[std::min(depth, 19)]++;
      out.dist[std::min(depth + 1, 19)]++;
      return;
    }

    // Choose best guess from candidate set
    int best_g = S[0];
    int best_max_b = n + 1;
    double best_score = -1e18;

    int cnt[PATTERNS];
    uint8_t ap[PATTERNS];
    std::memset(cnt, 0, sizeof(cnt));
    const double inv_n = 1.0 / static_cast<double>(n);

    auto test_guess = [&](int g, bool is_ans) {
      const uint8_t* row = &table[static_cast<size_t>(g) * N];
      int np = 0;
      int max_b = 0;
      for (int a : S) {
        uint8_t p = row[a];
        if (cnt[p] == 0) ap[np++] = p;
        int c = ++cnt[p];
        if (p != ALL_GREEN && c > max_b) max_b = c;
      }
      double sc = 0.0;
      if (max_b < n) {
        double ent = 0.0;
        for (int i = 0; i < np; ++i) {
          int c = cnt[ap[i]];
          double pr = c * inv_n;
          ent -= pr * std::log2(pr);
          cnt[ap[i]] = 0;
        }
        sc = ent + (is_ans ? inv_n : 0.0);
        if (minimax_obj) {
          if (max_b < best_max_b || (max_b == best_max_b && sc > best_score)) {
            best_max_b = max_b;
            best_score = sc;
            best_g = g;
          }
        } else {
          if (sc > best_score) {
            best_max_b = max_b;
            best_score = sc;
            best_g = g;
          }
        }
      } else {
        for (int i = 0; i < np; ++i) cnt[ap[i]] = 0;
      }
    };

    // Always test answers in S (up to 64 when S is large; all when S <= 64)
    if (n <= 64) {
      for (int a : S) test_guess(a, true);
    } else {
      int step = std::max(1, n / 48);
      for (int i = 0; i < n; i += step) test_guess(S[i], true);
    }

    if (best_max_b > 1) {
      // Compute 26-bit mask of letters that vary across S (present in some but not all words of S)
      uint32_t or_m = 0, and_m = 0x3FFFFFFu;
      for (int a : S) { or_m |= wc[a].mask; and_m &= wc[a].mask; }
      uint32_t var_m = or_m & ~and_m;
      if (var_m == 0) var_m = or_m;

      if (!allowed) {
        // Normal Mode: test top pool_k/2 entropy words + top pool_k/2 var_m-covering words from diverse_pool!
        int ent_lim = std::min(N, (n >= 40) ? pool_k : (pool_k / 2));
        for (int i = 0; i < ent_lim; ++i) {
          test_guess(top_pool[i], false);
          if (best_max_b <= 1) break;
        }
        if (best_max_b > 1) {
          // Bucket diverse_pool words by popcount(mask & var_m) (0..5) and test highest-overlap first!
          int b_idx[6][64];
          int b_cnt[6] = {0, 0, 0, 0, 0, 0};
          for (int g : diverse_pool) {
            int ov = __builtin_popcount(wc[g].mask & var_m);
            if (ov > 0 && b_cnt[ov] < 64) b_idx[ov][b_cnt[ov]++] = g;
          }
          int tested = 0;
          int lim_v = (n <= 24) ? pool_k : (pool_k / 2);
          for (int ov = 5; ov >= 1 && tested < lim_v && best_max_b > 1; --ov) {
            for (int j = 0; j < b_cnt[ov] && tested < lim_v && best_max_b > 1; ++j) {
              test_guess(b_idx[ov][j], false);
              tested++;
            }
          }
        }
      } else {
        // Hard Mode: test ALL legal words if <= pool_k*2, else top pool_k/2 entropy + top pool_k/2 var_m overlap!
        const int na = static_cast<int>(allowed->size());
        if (na <= pool_k * 2) {
          for (int g : *allowed) {
            test_guess(g, false);
            if (best_max_b <= 1) break;
          }
        } else {
          int lim_e = std::min(na, pool_k / 2);
          for (int i = 0; i < lim_e && best_max_b > 1; ++i) {
            test_guess((*allowed)[i], false);
          }
          if (best_max_b > 1) {
            int b_idx[6][64];
            int b_cnt[6] = {0, 0, 0, 0, 0, 0};
            for (int i = lim_e; i < na; ++i) {
              int g = (*allowed)[i];
              int ov = __builtin_popcount(wc[g].mask & var_m);
              if (ov > 0 && b_cnt[ov] < 64) b_idx[ov][b_cnt[ov]++] = g;
            }
            int tested = 0;
            int lim_v = pool_k / 2;
            for (int ov = 5; ov >= 1 && tested < lim_v && best_max_b > 1; --ov) {
              for (int j = 0; j < b_cnt[ov] && tested < lim_v && best_max_b > 1; ++j) {
                test_guess(b_idx[ov][j], false);
                tested++;
              }
            }
          }
        }
      }
    }

    // Partition S by best_g
    const uint8_t* row = &table[static_cast<size_t>(best_g) * N];
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active;
    for (int a : S) {
      uint8_t p = row[a];
      if (p == ALL_GREEN) {
        out.total += depth;
        if (depth > out.max_d) out.max_d = depth;
        out.dist[std::min(depth, 19)]++;
        continue;
      }
      if (buckets[p].empty()) active.push_back(p);
      buckets[p].push_back(a);
    }

    for (uint8_t p : active) {
      if (!allowed) {
        eval_subtree(buckets[p], nullptr, depth + 1, minimax_obj, pool_k, out);
      } else if (buckets[p].size() <= 2) {
        eval_subtree(buckets[p], nullptr, depth + 1, minimax_obj, pool_k, out);
      } else if (p == 0) {
        eval_subtree(buckets[p], allowed, depth + 1, minimax_obj, pool_k, out);
      } else {
        HardConstraint hc = HardConstraint::from(wc[best_g].c, p);
        std::vector<int> next_all;
        next_all.reserve(allowed->size() / 3 + 16);
        for (int g : *allowed) {
          if (matches_hard(wc[g], hc)) next_all.push_back(g);
        }
        eval_subtree(buckets[p], &next_all, depth + 1, minimax_obj, pool_k, out);
      }
    }
  }

  TreeStats eval_starter(int start_g, bool hard, bool minimax_obj, int pool_k) const {
    TreeStats out;
    const uint8_t* row = &table[static_cast<size_t>(start_g) * N];
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active;
    for (int a = 0; a < N; ++a) {
      uint8_t p = row[a];
      if (p == ALL_GREEN) {
        out.total += 1;
        if (1 > out.max_d) out.max_d = 1;
        out.dist[1]++;
        continue;
      }
      if (buckets[p].empty()) active.push_back(p);
      buckets[p].push_back(a);
    }
    for (uint8_t p : active) {
      if (!hard || buckets[p].size() <= 2) {
        eval_subtree(buckets[p], nullptr, 2, minimax_obj, pool_k, out);
      } else if (p == 0) {
        eval_subtree(buckets[p], &top_pool, 2, minimax_obj, pool_k, out);
      } else {
        HardConstraint hc = HardConstraint::from(wc[start_g].c, p);
        std::vector<int> next_all;
        next_all.reserve(N / 3 + 16);
        // Keep top_pool order so striding hits highest-entropy legal words!
        for (int g : top_pool) {
          if (matches_hard(wc[g], hc)) next_all.push_back(g);
        }
        eval_subtree(buckets[p], &next_all, 2, minimax_obj, pool_k, out);
      }
    }
    return out;
  }
};

} // namespace

int main(int argc, char** argv) {
  std::string path = "data/words-all-14855.txt";
  bool hard = false;
  bool minimax_obj = false;
  int pool_k = 128;
  std::string out_path;
  int threads = static_cast<int>(std::thread::hardware_concurrency());
  if (threads < 1) threads = 4;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--words" && i + 1 < argc) path = argv[++i];
    else if (a == "--hard") hard = true;
    else if (a == "--minimax") minimax_obj = true;
    else if (a == "--pool" && i + 1 < argc) pool_k = std::stoi(argv[++i]);
    else if (a == "--out" && i + 1 < argc) out_path = argv[++i];
    else if (a == "--threads" && i + 1 < argc) threads = std::stoi(argv[++i]);
  }

  auto t0 = std::chrono::steady_clock::now();
  Scanner sc;
  sc.init(path, threads);
  double t_init = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::cout << "Initialized " << sc.N << "x" << sc.N << " table in " << std::fixed << std::setprecision(2)
            << t_init << "s; scanning ALL " << sc.N << " starters ("
            << (hard ? "HARD" : "NORMAL") << " " << (minimax_obj ? "MINIMAX" : "AVG")
            << " pool=" << pool_k << ")...\n" << std::flush;

  std::vector<TreeStats> res(sc.N);
  std::atomic<int> next_i{0};
  std::atomic<int> done_i{0};
  std::mutex io_mu;
  std::vector<std::thread> ths;
  for (int t = 0; t < threads; ++t) {
    ths.emplace_back([&]() {
      while (true) {
        int i = next_i.fetch_add(1, std::memory_order_relaxed);
        if (i >= sc.N) break;
        int g = sc.top_pool[i];
        res[g] = sc.eval_starter(g, hard, minimax_obj, pool_k);
        int d = done_i.fetch_add(1, std::memory_order_relaxed) + 1;
        if (d % 1500 == 0 || d == sc.N) {
          std::lock_guard<std::mutex> lk(io_mu);
          double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
          std::cout << "  ... scanned " << d << "/" << sc.N << " (" << std::fixed << std::setprecision(1) << el << "s)\n" << std::flush;
        }
      }
    });
  }
  for (auto& th : ths) th.join();

  std::vector<int> ord(sc.N);
  std::iota(ord.begin(), ord.end(), 0);
  if (minimax_obj) {
    std::sort(ord.begin(), ord.end(), [&](int a, int b) {
      if (res[a].max_d != res[b].max_d) return res[a].max_d < res[b].max_d;
      int wa = res[a].dist[std::min(res[a].max_d, 19)];
      int wb = res[b].dist[std::min(res[b].max_d, 19)];
      if (wa != wb) return wa < wb;
      return res[a].total < res[b].total;
    });
  } else {
    std::sort(ord.begin(), ord.end(), [&](int a, int b) {
      return res[a].total < res[b].total;
    });
  }

  auto write_row = [&](std::ostream& os, int g) {
    const auto& r = res[g];
    os << sc.words[g] << " total=" << r.total
       << " avg=" << std::fixed << std::setprecision(5) << (static_cast<double>(r.total) / sc.N)
       << " max=" << r.max_d << " dist=[";
    for (int d = 1; d <= std::min(r.max_d, 19); ++d) {
      if (d > 1) os << ",";
      os << r.dist[d];
    }
    os << "]\n";
  };

  if (!out_path.empty()) {
    std::ofstream fout(out_path);
    for (int g : ord) write_row(fout, g);
  }
  double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::cout << "ALL-" << sc.N << " SCAN DONE in " << std::fixed << std::setprecision(2) << el << "s! Top 30:\n";
  for (int i = 0; i < 30 && i < sc.N; ++i) write_row(std::cout, ord[i]);
  return 0;
}
