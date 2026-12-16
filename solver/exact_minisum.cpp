#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <numeric>
#include <random>
#include <string>
#include <thread>
#include <vector>

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#define HAS_NEON 1
#else
#define HAS_NEON 0
#endif

namespace {

constexpr int PATTERNS = 243;
constexpr int ALL_GREEN = 242;
constexpr int INF = 15000000;
constexpr int MAX_RECUR_DEPTH = 16;

inline uint64_t splitmix64(uint64_t x) {
  x += 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

inline uint8_t compute_score_ref(const std::string& answer, const std::string& guess) {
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

inline bool hard_compatible_str(const std::string& cand, const std::string& prev_guess, uint8_t pat) {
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

struct HardConstraint {
  int8_t green[5] = {-1, -1, -1, -1, -1};
  uint8_t req_letters[5] = {0, 0, 0, 0, 0};
  uint8_t req_counts[5] = {0, 0, 0, 0, 0};
  int n_req = 0;

  static HardConstraint from(const uint8_t pg[5], uint8_t pat) {
    HardConstraint hc;
    uint8_t need[26] = {0};
    int v = pat;
    for (int i = 0; i < 5; ++i) {
      int t = v % 3;
      v /= 3;
      if (t == 2) {
        hc.green[i] = static_cast<int8_t>(pg[i]);
        need[pg[i]]++;
      } else if (t == 1) {
        need[pg[i]]++;
      }
    }
    for (int i = 0; i < 5; ++i) {
      uint8_t ch = pg[i];
      if (need[ch] > 0) {
        hc.req_letters[hc.n_req] = ch;
        hc.req_counts[hc.n_req] = need[ch];
        hc.n_req++;
        need[ch] = 0;
      }
    }
    return hc;
  }
};

struct WordChars {
  uint8_t c[5];
  uint8_t cnt[26];
};

inline bool matches_hard(const WordChars& wc, const HardConstraint& hc) {
  for (int i = 0; i < 5; ++i) {
    if (hc.green[i] >= 0 && wc.c[i] != static_cast<uint8_t>(hc.green[i])) return false;
  }
  for (int k = 0; k < hc.n_req; ++k) {
    if (wc.cnt[hc.req_letters[k]] < hc.req_counts[k]) return false;
  }
  return true;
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

std::vector<std::string> load_words(const std::string& path) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) {
    std::cerr << "Failed to open word list: " << path << "\n";
    std::exit(1);
  }
  std::streamsize sz = in.tellg();
  in.seekg(0, std::ios::beg);
  std::string buf(static_cast<size_t>(sz), '\0');
  if (sz > 0) in.read(&buf[0], sz);

  std::vector<std::string> words;
  words.reserve(static_cast<size_t>(sz) / 6 + 16);
  size_t i = 0, n = buf.size();
  while (i < n) {
    while (i < n && (buf[i] == '\r' || buf[i] == '\n' || buf[i] == ' ' || buf[i] == '\t')) ++i;
    size_t start = i;
    while (i < n && buf[i] != '\r' && buf[i] != '\n' && buf[i] != ' ' && buf[i] != '\t') ++i;
    if (i - start == 5) words.emplace_back(buf.data() + start, 5);
  }
  return words;
}

class ThreadPool {
 public:
  explicit ThreadPool(int n_threads) : n_(std::max(1, n_threads)) {
    if (n_ <= 1) return;
    workers_.reserve(n_ - 1);
    for (int t = 1; t < n_; ++t) {
      workers_.emplace_back([this, t]() { loop(t); });
    }
  }

  ~ThreadPool() {
    if (n_ <= 1) return;
    {
      std::lock_guard<std::mutex> lk(mu_);
      stop_ = true;
      epoch_++;
    }
    cv_.notify_all();
    for (auto& w : workers_) w.join();
  }

  int size() const { return n_; }

  template <typename Fn>
  void run(Fn&& fn) {
    if (n_ <= 1) {
      fn(0);
      return;
    }
    {
      std::lock_guard<std::mutex> lk(mu_);
      task_ = [&](int tid) { fn(tid); };
      active_ = n_ - 1;
      epoch_++;
    }
    cv_.notify_all();
    fn(0);
    std::unique_lock<std::mutex> lk(mu_);
    done_cv_.wait(lk, [&]() { return active_ == 0; });
  }

 private:
  void loop(int tid) {
    uint64_t my_epoch = 0;
    while (true) {
      std::function<void(int)> fn;
      {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait(lk, [&]() { return epoch_ != my_epoch; });
        if (stop_) return;
        my_epoch = epoch_;
        fn = task_;
      }
      fn(tid);
      {
        std::lock_guard<std::mutex> lk(mu_);
        if (--active_ == 0) done_cv_.notify_one();
      }
    }
  }

  int n_;
  std::vector<std::thread> workers_;
  std::mutex mu_;
  std::condition_variable cv_;
  std::condition_variable done_cv_;
  std::function<void(int)> task_;
  uint64_t epoch_ = 0;
  int active_ = 0;
  bool stop_ = false;
};

struct Hash128 {
  uint64_t h1 = 0;
  uint64_t h2 = 0;
};

struct TTValue {
  int32_t value = 0;
  int32_t best_guess = -1;
  uint8_t bound = 0;
};

class SharedTT {
 public:
  explicit SharedTT(size_t pow2_size = 1u << 19)
      : mask_(pow2_size - 1), table_(std::make_unique<Slot[]>(pow2_size)), size_(pow2_size) {}

  void next_gen() {
    gen_ = (gen_ + 1) & 127u;
    if (gen_ == 0) {
      for (size_t i = 0; i < size_; ++i) {
        table_[i].w2.store(0, std::memory_order_relaxed);
      }
      gen_ = 1;
    }
  }

  static inline uint64_t pack(int32_t val, int32_t best_g, uint16_t sz, uint8_t d, uint8_t bound, uint8_t gen) {
    uint64_t v = static_cast<uint64_t>(std::min(val, INF)) & 0xFFFFFFULL;
    uint64_t bg = static_cast<uint64_t>(best_g + 1) & 0x7FFFULL;
    uint64_t s = static_cast<uint64_t>(sz) & 0xFFFULL;
    uint64_t dp = static_cast<uint64_t>(d) & 0xFULL;
    uint64_t bd = static_cast<uint64_t>(bound) & 0x3ULL;
    uint64_t gn = static_cast<uint64_t>(gen) & 0x7FULL;
    return v | (bg << 24) | (s << 39) | (dp << 51) | (bd << 55) | (gn << 57);
  }

  inline bool probe(uint64_t h1, uint64_t h2, uint16_t sz, uint8_t d, TTValue& out) const {
    uint64_t key = h1 ^ (static_cast<uint64_t>(d) * 0x9e3779b97f4a7c15ULL);
    size_t idx = static_cast<size_t>(key) & mask_;
    uint64_t want_meta = (static_cast<uint64_t>(sz) & 0xFFFULL) |
                         ((static_cast<uint64_t>(d) & 0xFULL) << 12);
    for (int k = 0; k < 2; ++k) {
      const Slot& s = table_[(idx + k) & mask_];
      uint64_t data = s.w2.load(std::memory_order_relaxed);
      if ((data >> 57) != gen_) continue;
      if (((data >> 39) & 0xFFFFULL) != want_meta) continue;
      uint64_t k0 = s.w0.load(std::memory_order_relaxed) ^ data;
      uint64_t k1 = s.w1.load(std::memory_order_relaxed) ^ data;
      if (k0 == h1 && k1 == h2) {
        out.value = static_cast<int32_t>(data & 0xFFFFFFULL);
        out.best_guess = static_cast<int32_t>((data >> 24) & 0x7FFFULL) - 1;
        out.bound = static_cast<uint8_t>((data >> 55) & 0x3ULL);
        return true;
      }
    }
    return false;
  }

  inline void store(uint64_t h1, uint64_t h2, uint16_t sz, uint8_t d, uint8_t bound, int32_t val, int32_t best_g) {
    uint64_t key = h1 ^ (static_cast<uint64_t>(d) * 0x9e3779b97f4a7c15ULL);
    size_t idx0 = static_cast<size_t>(key) & mask_;
    size_t idx1 = (idx0 + 1) & mask_;
    Slot& s0 = table_[idx0];
    Slot& s1 = table_[idx1];

    uint64_t d0 = s0.w2.load(std::memory_order_relaxed);
    uint64_t d1 = s1.w2.load(std::memory_order_relaxed);
    uint64_t want_meta = (static_cast<uint64_t>(sz) & 0xFFFULL) |
                         ((static_cast<uint64_t>(d) & 0xFULL) << 12);

    auto same_key = [&](const Slot& s, uint64_t data) {
      if ((data >> 57) != gen_) return false;
      if (((data >> 39) & 0xFFFFULL) != want_meta) return false;
      return ((s.w0.load(std::memory_order_relaxed) ^ data) == h1) &&
             ((s.w1.load(std::memory_order_relaxed) ^ data) == h2);
    };

    auto write_slot = [&](Slot& s, uint64_t existing, bool is_same) {
      if (is_same) {
        uint8_t old_b = static_cast<uint8_t>((existing >> 55) & 0x3ULL);
        int32_t old_v = static_cast<int32_t>(existing & 0xFFFFFFULL);
        if (old_b == 1 && bound != 1) return;
        if (old_b == 2 && bound == 2 && val <= old_v) return;
      }
      uint64_t nd = pack(val, best_g, sz, d, bound, gen_);
      s.w2.store(nd, std::memory_order_relaxed);
      s.w0.store(h1 ^ nd, std::memory_order_relaxed);
      s.w1.store(h2 ^ nd, std::memory_order_relaxed);
    };

    if (same_key(s0, d0)) { write_slot(s0, d0, true); return; }
    if (same_key(s1, d1)) { write_slot(s1, d1, true); return; }

    if ((d0 >> 57) != gen_) { write_slot(s0, d0, false); return; }
    if ((d1 >> 57) != gen_) { write_slot(s1, d1, false); return; }
    uint8_t b0 = static_cast<uint8_t>((d0 >> 55) & 0x3ULL);
    uint8_t b1 = static_cast<uint8_t>((d1 >> 55) & 0x3ULL);
    if (b0 == 1 && b1 != 1) { write_slot(s1, d1, false); return; }
    if (b1 == 1 && b0 != 1) { write_slot(s0, d0, false); return; }
    uint16_t sz0 = static_cast<uint16_t>((d0 >> 39) & 0xFFFULL);
    uint16_t sz1 = static_cast<uint16_t>((d1 >> 39) & 0xFFFULL);
    if (sz0 > sz1) write_slot(s1, d1, false);
    else write_slot(s0, d0, false);
  }

 private:
  struct alignas(32) Slot {
    std::atomic<uint64_t> w0{0};
    std::atomic<uint64_t> w1{0};
    std::atomic<uint64_t> w2{0};
  };
  size_t mask_;
  std::unique_ptr<Slot[]> table_;
  size_t size_;
  uint8_t gen_ = 1;
};

class FlatPartSet {
 public:
  explicit FlatPartSet(size_t pow2_cap = 1u << 14) : mask_(pow2_cap - 1), slots_(pow2_cap) {}

  inline void clear() {
    if (++gen_ == 0) {
      for (auto& s : slots_) s.gen = 0;
      gen_ = 1;
    }
  }

  inline bool insert(uint64_t h1, uint64_t h2, uint16_t np) {
    size_t idx = static_cast<size_t>(h1 ^ (static_cast<uint64_t>(np) * 0x9e3779b97f4a7c15ULL)) & mask_;
    while (true) {
      Slot& s = slots_[idx];
      if (s.gen != gen_) {
        s.h1 = h1;
        s.h2 = h2;
        s.np = np;
        s.gen = gen_;
        return true;
      }
      if (s.h1 == h1 && s.h2 == h2 && s.np == np) return false;
      idx = (idx + 1) & mask_;
    }
  }

 private:
  struct Slot {
    uint64_t h1 = 0;
    uint64_t h2 = 0;
    uint32_t gen = 0;
    uint16_t np = 0;
  };
  size_t mask_;
  uint32_t gen_ = 1;
  std::vector<Slot> slots_;
};

struct Cand {
  int lb;
  int col;
  float est;
  int g;
};

struct ThreadScratch {
  std::array<std::vector<Cand>, MAX_RECUR_DEPTH> cands;
  std::array<std::vector<Cand>, MAX_RECUR_DEPTH> ans_cands;
  std::array<std::vector<int>, MAX_RECUR_DEPTH> packed;
  std::array<FlatPartSet, 8> part_sets{
      FlatPartSet(1u << 12), FlatPartSet(1u << 12), FlatPartSet(1u << 12), FlatPartSet(1u << 12),
      FlatPartSet(1u << 12), FlatPartSet(1u << 12), FlatPartSet(1u << 12), FlatPartSet(1u << 12)};
  FlatPartSet compress_set{1u << 15};
  std::vector<int> pos_val;
  std::vector<uint32_t> pos_gen;
  uint32_t cur_pos_gen = 1;
  std::vector<uint8_t> in_B;
  std::vector<uint8_t> dp_arr;

  void ensure_G(int G) {
    if (static_cast<int>(pos_val.size()) < G) {
      pos_val.assign(G, -1);
      pos_gen.assign(G, 0);
    }
    if (static_cast<int>(dp_arr.size()) < G) {
      dp_arr.assign(G, 0);
    }
  }

  void ensure_A(int A) {
    if (static_cast<int>(in_B.size()) < A) {
      in_B.assign(A, 0);
    }
  }

  inline void next_pos_gen() {
    if (++cur_pos_gen == 0) {
      std::fill(pos_gen.begin(), pos_gen.end(), 0);
      cur_pos_gen = 1;
    }
  }
};

struct TreeNode {
  int guess_idx = -1;
  bool is_leaf = false;
  std::vector<std::pair<uint8_t, std::unique_ptr<TreeNode>>> children;
};

struct Stats {
  uint64_t nodes = 0;
  uint64_t tt_exact_hits = 0;
  uint64_t tt_lb_hits = 0;
  uint64_t base_exact = 0;
  uint64_t ans_exact = 0;
  uint64_t zero_col_exact = 0;
  uint64_t full_scans = 0;
  uint64_t cand_evals = 0;
  uint64_t cand_pruned_lb = 0;
  uint64_t cand_pruned_ab = 0;
  uint64_t cand_dedup = 0;
  uint64_t scans_by_depth[8] = {0};
  uint64_t evals_by_depth[8] = {0};
  void add(const Stats& o) {
    nodes += o.nodes;
    tt_exact_hits += o.tt_exact_hits;
    tt_lb_hits += o.tt_lb_hits;
    base_exact += o.base_exact;
    ans_exact += o.ans_exact;
    zero_col_exact += o.zero_col_exact;
    full_scans += o.full_scans;
    cand_evals += o.cand_evals;
    cand_pruned_lb += o.cand_pruned_lb;
    cand_pruned_ab += o.cand_pruned_ab;
    cand_dedup += o.cand_dedup;
    for (int i = 0; i < 8; ++i) {
      scans_by_depth[i] += o.scans_by_depth[i];
      evals_by_depth[i] += o.evals_by_depth[i];
    }
  }
};

struct CoreEngine {
  int A = 0;
  int G = 0;
  int G_pad = 0;
  int K_max = 238;

  std::vector<int> local_a_to_global_a;
  std::vector<int> local_g_to_global_g;

  const uint8_t* T_ptr = nullptr;
  std::unique_ptr<uint8_t[]> T_owned;
  std::unique_ptr<uint8_t[]> GT;
  bool has_GT = false;
  std::unique_ptr<uint8_t[]> AT;

  std::vector<uint64_t> z1;
  std::vector<uint64_t> z2;
  std::vector<float> est_cost;

  void init_aux() {
    z1.resize(A);
    z2.resize(A);
    for (int a = 0; a < A; ++a) {
      z1[a] = splitmix64(static_cast<uint64_t>(a) * 2 + 0x123456789abcdef0ULL);
      z2[a] = splitmix64(static_cast<uint64_t>(a) * 2 + 0xfedcba9876543211ULL);
    }
    est_cost.resize(std::max(A + 16, 512));
    est_cost[0] = 0.0f;
    est_cost[1] = 1.0f;
    est_cost[2] = 3.0f;
    est_cost[3] = 5.15f;
    for (size_t b = 4; b < est_cost.size(); ++b) {
      est_cost[b] = static_cast<float>(b) * (1.28f + 0.29f * std::log2(static_cast<float>(b)));
    }
  }

  inline uint8_t score(int a, int g) const {
    if (has_GT) return GT[static_cast<size_t>(g) * A + a];
    return T_ptr[static_cast<size_t>(a) * G_pad + g];
  }

  inline int lb_size(int b, int d, int k_cap) const {
    if (b <= 0) return 0;
    if (d <= 0) return INF;
    if (b == 1) return 1;
    if (d == 1) return INF;
    if (b == 2) return 3;
    if (d == 2 && b > k_cap) return INF;
    if (b <= k_cap) return 2 * b - 1;
    return 3 * b - k_cap - 1;
  }

  inline Hash128 hash_subset(const int* S, int n) const {
    uint64_t h1 = 0, h2 = 0;
    for (int i = 0; i < n; ++i) {
      h1 ^= z1[S[i]];
      h2 ^= z2[S[i]];
    }
    return {h1, h2};
  }

  inline int solve_n3_fast(const int* S, int d, int& out_g) const {
    int a0 = S[0], a1 = S[1], a2 = S[2];
    const uint8_t* r0 = &AT[static_cast<size_t>(a0) * A];
    if (r0[a1] != r0[a2]) { out_g = a0; return 5; }
    const uint8_t* r1 = &AT[static_cast<size_t>(a1) * A];
    if (r1[a0] != r1[a2]) { out_g = a1; return 5; }
    const uint8_t* r2 = &AT[static_cast<size_t>(a2) * A];
    if (r2[a0] != r2[a1]) { out_g = a2; return 5; }
    if (d >= 3) { out_g = a0; return 6; }
    return -1;
  }

  inline int solve_n4_fast(const int* S, int d, int& out_g) const {
    int pair_g = -1;
    for (int i = 0; i < 4; ++i) {
      int ai = S[i];
      const uint8_t* r = &AT[static_cast<size_t>(ai) * A];
      uint8_t p[3];
      int k = 0;
      for (int j = 0; j < 4; ++j) if (j != i) p[k++] = r[S[j]];
      int eq = (p[0] == p[1]) + (p[0] == p[2]) + (p[1] == p[2]);
      if (eq == 0) { out_g = ai; return 7; }
      if (eq == 1 && pair_g < 0) pair_g = ai;
    }
    if (d >= 3 && pair_g >= 0) { out_g = pair_g; return 8; }
    return -1;
  }

  inline int solve_small_ans_fast(const int* S, int n, int d, int& out_g) const {
    int one_col_g = -1;
    uint64_t seen[4];
    for (int i = 0; i < n; ++i) {
      int ai = S[i];
      const uint8_t* row = &AT[static_cast<size_t>(ai) * A];
      seen[0] = seen[1] = seen[2] = seen[3] = 0;
      int col = 0;
      for (int j = 0; j < n; ++j) {
        uint8_t p = row[S[j]];
        uint64_t bit = 1ULL << (p & 63);
        uint64_t& w = seen[p >> 6];
        if (w & bit) {
          if (++col > 1) goto next_a;
        } else {
          w |= bit;
        }
      }
      if (col == 0) { out_g = ai; return 2 * n - 1; }
      if (col == 1 && one_col_g < 0) one_col_g = ai;
    next_a:;
    }
    if (d >= 3 && one_col_g >= 0) { out_g = one_col_g; return 2 * n; }
    return -1;
  }

  int find_zero_collision(const int* S, int n) const {
#if HAS_NEON
    if (n <= 24) {
      const uint8_t* rows[24];
      for (int i = 0; i < n; ++i) rows[i] = &T_ptr[static_cast<size_t>(S[i]) * G_pad];
      uint8x16_t v[24];
      for (int g = 0; g < G; g += 16) {
        v[0] = vld1q_u8(rows[0] + g);
        uint8x16_t dead = vdupq_n_u8(0);
        bool all_dead = false;
        for (int i = 1; i < n; ++i) {
          uint8x16_t vi = vld1q_u8(rows[i] + g);
          for (int j = 0; j < i; ++j) {
            dead = vorrq_u8(dead, vceqq_u8(vi, v[j]));
          }
          if (vminvq_u8(dead) != 0) {
            all_dead = true;
            break;
          }
          v[i] = vi;
        }
        if (!all_dead) {
          alignas(16) uint8_t darr[16];
          vst1q_u8(darr, dead);
          int lim = std::min(16, G - g);
          for (int lane = 0; lane < lim; ++lane) {
            if (darr[lane] == 0) return g + lane;
          }
        }
      }
      return -1;
    }
#endif
    constexpr int TILE = 64;
    uint64_t seen[TILE][4];
    int active[TILE];
    for (int g0 = 0; g0 < G; g0 += TILE) {
      int cnt = std::min(TILE, G - g0);
      for (int j = 0; j < cnt; ++j) {
        active[j] = j;
        seen[j][0] = seen[j][1] = seen[j][2] = seen[j][3] = 0;
      }
      int acnt = cnt;
      for (int i = 0; i < n && acnt > 0; ++i) {
        const uint8_t* row = &T_ptr[static_cast<size_t>(S[i]) * G_pad + g0];
        int k = 0;
        while (k < acnt) {
          int j = active[k];
          uint8_t p = row[j];
          uint64_t bit = 1ULL << (p & 63);
          uint64_t& w = seen[j][p >> 6];
          if (w & bit) {
            active[k] = active[--acnt];
          } else {
            w |= bit;
            ++k;
          }
        }
      }
      if (acnt > 0) return g0 + active[0];
    }
    return -1;
  }

  void scan_all_guesses(const int* S, int n, int max_col, std::vector<Cand>& out, int& min_col_out) const {
    min_col_out = n;
    if (max_col < 0) return;
#if HAS_NEON
    if (n <= 48 && max_col <= 250) {
      const uint8_t* rows[48];
      for (int i = 0; i < n; ++i) rows[i] = &T_ptr[static_cast<size_t>(S[i]) * G_pad];
      uint8x16_t v[48];
      const uint8_t mc = static_cast<uint8_t>(max_col);
      for (int g = 0; g < G; g += 16) {
        v[0] = vld1q_u8(rows[0] + g);
        uint8x16_t col = vdupq_n_u8(0);
        bool all_dead = false;
        for (int i = 1; i < n; ++i) {
          uint8x16_t vi = vld1q_u8(rows[i] + g);
          uint8x16_t hit = vdupq_n_u8(0);
          for (int j = 0; j < i; ++j) {
            hit = vorrq_u8(hit, vceqq_u8(vi, v[j]));
          }
          col = vsubq_u8(col, hit);
          if (i > max_col && vminvq_u8(col) > mc) {
            all_dead = true;
            break;
          }
          v[i] = vi;
        }
        if (!all_dead) {
          alignas(16) uint8_t carr[16];
          vst1q_u8(carr, col);
          int lim = std::min(16, G - g);
          for (int lane = 0; lane < lim; ++lane) {
            int c = carr[lane];
            if (c <= max_col) {
              if (c < min_col_out) min_col_out = c;
              out.push_back({2 * n + c, c, 0.0f, g + lane});
            }
          }
        }
      }
      return;
    }
#endif
    constexpr int TILE = 64;
    uint64_t seen[TILE][4];
    int col[TILE];
    int active[TILE];
    for (int g0 = 0; g0 < G; g0 += TILE) {
      int cnt = std::min(TILE, G - g0);
      for (int j = 0; j < cnt; ++j) {
        active[j] = j;
        col[j] = 0;
        seen[j][0] = seen[j][1] = seen[j][2] = seen[j][3] = 0;
      }
      int acnt = cnt;
      for (int i = 0; i < n && acnt > 0; ++i) {
        const uint8_t* row = &T_ptr[static_cast<size_t>(S[i]) * G_pad + g0];
        int k = 0;
        while (k < acnt) {
          int j = active[k];
          uint8_t p = row[j];
          uint64_t bit = 1ULL << (p & 63);
          uint64_t& w = seen[j][p >> 6];
          if (w & bit) {
            if (++col[j] > max_col) {
              active[k] = active[--acnt];
              continue;
            }
          } else {
            w |= bit;
          }
          ++k;
        }
      }
      for (int k = 0; k < acnt; ++k) {
        int j = active[k];
        int c = col[j];
        if (c < min_col_out) min_col_out = c;
        out.push_back({2 * n + c, c, 0.0f, g0 + j});
      }
    }
  }

  // Ultra-fast sound upper-bound plunge (< 0.4 ms even for n=300!):
  // Samples a strided subset of G + all answers in S to get a valid tree within 0-2 of exact!
  int greedy_upper_bound(const int* S, int n, int d, SharedTT* tt = nullptr) const {
    if (n <= 0) return 0;
    if (d <= 0) return INF;
    if (n == 1) return 1;
    if (d == 1) return INF;
    if (n == 2) return 3;
    int dummy_g = -1;
    if (n == 3) {
      int r = solve_n3_fast(S, d, dummy_g);
      if (r >= 0) return r;
      int g0 = find_zero_collision(S, n);
      return (g0 >= 0) ? 6 : INF;
    }
    if (n == 4) {
      int r = solve_n4_fast(S, d, dummy_g);
      if (r >= 0) return r;
    }

    if (tt) {
      Hash128 h = hash_subset(S, n);
      TTValue e;
      if (tt->probe(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), e) && e.bound == 1) {
        return e.value;
      }
    }

    int counts[PATTERNS];
    uint8_t ap[PATTERNS];
    std::memset(counts, 0, sizeof(counts));

    int best_g = -1;
    float best_est = 1e30f;

    auto eval_one = [&](int g, bool is_ans) -> int {
      int np = 0;
      int max_b = 0;
      if (has_GT) {
        const uint8_t* grow = &GT[static_cast<size_t>(g) * A];
        for (int i = 0; i < n; ++i) {
          uint8_t p = grow[S[i]];
          if (p == ALL_GREEN) continue;
          if (counts[p] == 0) ap[np++] = p;
          int c = ++counts[p];
          if (c > max_b) max_b = c;
        }
      } else {
        for (int i = 0; i < n; ++i) {
          uint8_t p = T_ptr[static_cast<size_t>(S[i]) * G_pad + g];
          if (p == ALL_GREEN) continue;
          if (counts[p] == 0) ap[np++] = p;
          int c = ++counts[p];
          if (c > max_b) max_b = c;
        }
      }
      if (max_b == n) {
        counts[ap[0]] = 0;
        return -1;
      }
      if (max_b <= 1) {
        for (int k = 0; k < np; ++k) counts[ap[k]] = 0;
        return is_ans ? (2 * n - 1) : (2 * n);
      }
      float est = static_cast<float>(n) - (is_ans ? 0.6f : 0.0f);
      for (int k = 0; k < np; ++k) {
        int sz = counts[ap[k]];
        counts[ap[k]] = 0;
        est += est_cost[sz];
      }
      if (est < best_est) {
        best_est = est;
        best_g = g;
      }
      return -1;
    };

    // Always test all answers in S
    for (int i = 0; i < n; ++i) {
      int exact_ret = eval_one(S[i], true);
      if (exact_ret >= 0) return exact_ret;
    }

    if (d == 2) {
      int g0 = find_zero_collision(S, n);
      return (g0 >= 0) ? (2 * n) : INF;
    }

    // Strided sample of non-answers (fast! stride=1 for big root buckets? stride=2 for n>=80, stride=8 for medium, stride=32 for tiny)
    int stride = (n >= 100) ? 2 : (n >= 40 ? 4 : (n >= 16 ? 12 : 32));
    for (int g = A; g < G; g += stride) {
      int exact_ret = eval_one(g, false);
      if (exact_ret >= 0) return exact_ret;
    }

    if (best_g < 0) return INF;

    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active_pats;
    for (int i = 0; i < n; ++i) {
      uint8_t p = score(S[i], best_g);
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) active_pats.push_back(p);
      buckets[p].push_back(S[i]);
    }
    int tot = n;
    for (uint8_t p : active_pats) {
      int sub = greedy_upper_bound(buckets[p].data(), static_cast<int>(buckets[p].size()), d - 1, tt);
      if (sub >= INF) return INF;
      tot += sub;
    }
    return tot;
  }

  int eval_candidate(const int* S,
                     int n,
                     int d,
                     int g,
                     int best,
                     int child_k_cap,
                     SharedTT& tt,
                     ThreadScratch& sc,
                     int depth_slot,
                     Stats& st,
                     int* bucket_counts,
                     uint8_t* active_pats,
                     int* bucket_offsets,
                     int* bucket_write,
                     int* bucket_lbs,
                     int* order,
                     FlatPartSet* lazy_dedup = nullptr,
                     bool is_non_ans = false,
                     const std::atomic<int>* shared_best = nullptr) const {
    st.cand_evals++;
    if (d < 8) st.evals_by_depth[d]++;
    int num_pats = 0;
    if (has_GT) {
      const uint8_t* grow = &GT[static_cast<size_t>(g) * A];
      for (int i = 0; i < n; ++i) {
        uint8_t p = grow[S[i]];
        if (p == ALL_GREEN) continue;
        if (bucket_counts[p] == 0) active_pats[num_pats++] = p;
        bucket_counts[p]++;
      }
    } else {
      for (int i = 0; i < n; ++i) {
        uint8_t p = T_ptr[static_cast<size_t>(S[i]) * G_pad + g];
        if (p == ALL_GREEN) continue;
        if (bucket_counts[p] == 0) active_pats[num_pats++] = p;
        bucket_counts[p]++;
      }
    }

    if (num_pats == 0) return n;
    if (num_pats == 1 && bucket_counts[active_pats[0]] == n) {
      bucket_counts[active_pats[0]] = 0;
      return best;
    }

    int off = 0;
    bool impossible = false;
    int quick_lb = n;
    for (int k = 0; k < num_pats; ++k) {
      uint8_t p = active_pats[k];
      int sz = bucket_counts[p];
      int blb = lb_size(sz, d - 1, child_k_cap);
      if (blb >= INF) {
        impossible = true;
        break;
      }
      quick_lb += blb;
      bucket_offsets[k] = off;
      bucket_write[p] = off;
      off += sz;
    }

    if (impossible || quick_lb >= best) {
      st.cand_pruned_lb++;
      for (int k = 0; k < num_pats; ++k) bucket_counts[active_pats[k]] = 0;
      return best;
    }

    auto& packed_buckets = sc.packed[depth_slot];
    if (static_cast<int>(packed_buckets.size()) < n) packed_buckets.resize(n);

    if (has_GT) {
      const uint8_t* grow = &GT[static_cast<size_t>(g) * A];
      for (int i = 0; i < n; ++i) {
        uint8_t p = grow[S[i]];
        if (p == ALL_GREEN) continue;
        packed_buckets[bucket_write[p]++] = S[i];
      }
    } else {
      for (int i = 0; i < n; ++i) {
        uint8_t p = T_ptr[static_cast<size_t>(S[i]) * G_pad + g];
        if (p == ALL_GREEN) continue;
        packed_buckets[bucket_write[p]++] = S[i];
      }
    }

    // Refine bucket LBs + compute free lazy partition hash for non-answers!
    const bool do_lazy_dedup = (lazy_dedup != nullptr && is_non_ans);
    uint64_t ph1 = 0, ph2 = 0;
    int lb_sum = n;
    int unsolved_cnt = 0;

    for (int k = 0; k < num_pats; ++k) {
      uint8_t p = active_pats[k];
      int sz = bucket_counts[p];
      const int* B = &packed_buckets[bucket_offsets[k]];
      int ex = -1;
      int blb = lb_size(sz, d - 1, child_k_cap);

      Hash128 bh{};
      bool hashed = false;
      if (do_lazy_dedup) {
        bh = hash_subset(B, sz);
        hashed = true;
        ph1 += splitmix64(bh.h1 ^ static_cast<uint64_t>(sz));
        ph2 += splitmix64(bh.h2 ^ (static_cast<uint64_t>(sz) * 0x517cc1b727220a95ULL));
      }

      if (sz == 1) {
        ex = 1;
      } else if (sz == 2) {
        ex = 3;
      } else if (sz == 3) {
        int dg = -1;
        int r = solve_n3_fast(B, d - 1, dg);
        if (r >= 0) ex = r;
        else blb = 6;
      } else if (sz == 4) {
        int dg = -1;
        int r = solve_n4_fast(B, d - 1, dg);
        if (r >= 0) ex = r;
        else blb = 8;
      } else {
        if (!hashed) bh = hash_subset(B, sz);
        TTValue be;
        if (tt.probe(bh.h1, bh.h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(d - 1), be)) {
          if (be.bound == 1) {
            ex = be.value;
            st.tt_exact_hits++;
          } else if (be.bound == 2 && be.value > blb) {
            blb = be.value;
            st.tt_lb_hits++;
          }
        }
        if (ex < 0 && sz <= 8) {
          int dg = -1;
          int r = solve_small_ans_fast(B, sz, d - 1, dg);
          if (r >= 0) {
            ex = r;
            st.ans_exact++;
            tt.store(bh.h1, bh.h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(d - 1), 1, r, dg);
          } else if (2 * sz > blb) {
            blb = 2 * sz;
          }
        }
      }

      if (ex >= 0) {
        bucket_lbs[k] = ex;
        lb_sum += ex;
      } else {
        bucket_lbs[k] = blb;
        lb_sum += blb;
        order[unsolved_cnt++] = k;
      }
    }

    if (do_lazy_dedup) {
      if (!lazy_dedup->insert(ph1, ph2, static_cast<uint16_t>(num_pats))) {
        st.cand_dedup++;
        for (int k = 0; k < num_pats; ++k) bucket_counts[active_pats[k]] = 0;
        return best;
      }
    }

    if (lb_sum >= best) {
      st.cand_pruned_lb++;
      for (int k = 0; k < num_pats; ++k) bucket_counts[active_pats[k]] = 0;
      return best;
    }

    std::sort(order, order + unsolved_cnt, [&](int x, int y) {
      return bucket_counts[active_pats[x]] > bucket_counts[active_pats[y]];
    });

    int running = lb_sum;
    bool pruned = false;
    for (int ui = 0; ui < unsolved_cnt; ++ui) {
      if (shared_best) {
        int sb = shared_best->load(std::memory_order_relaxed);
        if (sb < best) best = sb;
        if (running >= best) { pruned = true; break; }
      }
      int k = order[ui];
      uint8_t p = active_pats[k];
      int sz = bucket_counts[p];
      const int* B = &packed_buckets[bucket_offsets[k]];
      int old_lb = bucket_lbs[k];
      int rem_other = running - old_lb;
      int child_beta = best - rem_other;
      if (child_beta <= old_lb) {
        pruned = true;
        break;
      }
      int child_g = -1;
      int child_cost = solve_exact(B, sz, d - 1, child_beta, child_k_cap, tt, sc, depth_slot + 1, child_g, st);
      if (child_cost >= child_beta) {
        pruned = true;
        break;
      }
      running = rem_other + child_cost;
      if (running >= best) {
        pruned = true;
        break;
      }
    }

    for (int k = 0; k < num_pats; ++k) bucket_counts[active_pats[k]] = 0;
    if (pruned) {
      st.cand_pruned_ab++;
      return best;
    }
    return running;
  }

  bool prepare_candidates(const int* S,
                          int n,
                          int d,
                          int& best,
                          int k_cap,
                          int tt_hint_g,
                          Hash128 h,
                          SharedTT& tt,
                          ThreadScratch& sc,
                          int depth_slot,
                          Stats& st,
                          int& child_k_cap,
                          int& min_qlb_out,
                          int& early_val,
                          int& early_g) const {
    child_k_cap = k_cap;
    min_qlb_out = lb_size(n, d, k_cap);
    int one_col_g = -1;
    int max_col_ans = (best < INF) ? ((best - 1) - (2 * n - 1)) : n;
    uint64_t seen[4];

    auto& ans_cands = sc.ans_cands[depth_slot];
    auto& cands = sc.cands[depth_slot];
    ans_cands.clear();
    cands.clear();

    for (int i = 0; i < n; ++i) {
      int ai = S[i];
      const uint8_t* row = &AT[static_cast<size_t>(ai) * A];
      seen[0] = seen[1] = seen[2] = seen[3] = 0;
      int col = 0;
      for (int j = 0; j < n; ++j) {
        uint8_t p = row[S[j]];
        uint64_t bit = 1ULL << (p & 63);
        uint64_t& w = seen[p >> 6];
        if (w & bit) {
          if (++col > max_col_ans) goto next_ans;
        } else {
          w |= bit;
        }
      }
      if (col == 0) {
        st.ans_exact++;
        early_g = ai;
        early_val = 2 * n - 1;
        tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, early_val, early_g);
        return true;
      }
      if (col == 1 && one_col_g < 0) {
        one_col_g = ai;
      }
      ans_cands.push_back({2 * n - 1 + col, col, 0.0f, ai});
    next_ans:;
    }

    if (one_col_g >= 0 && d >= 3) {
      st.ans_exact++;
      early_g = one_col_g;
      early_val = 2 * n;
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, early_val, early_g);
      return true;
    }

    if (best <= 2 * n) {
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, std::max(best, 2 * n), -1);
      early_g = -1;
      early_val = best;
      return true;
    }

    if (d == 2 || n <= 24) {
      int g0 = find_zero_collision(S, n);
      if (g0 >= 0) {
        st.zero_col_exact++;
        early_g = g0;
        early_val = 2 * n;
        tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, early_val, early_g);
        return true;
      }
      if (d == 2) {
        tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, INF, -1);
        early_g = -1;
        early_val = INF;
        return true;
      }
      if (best <= 2 * n + 1) {
        tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, 2 * n + 1, -1);
        early_g = -1;
        early_val = best;
        return true;
      }
    }

    if (best >= INF || (n >= 8 && best > 3 * n + 8)) {
      int ub = greedy_upper_bound(S, n, d, &tt);
      if (ub < best - 1) {
        best = ub + 1;
      }
    }

    st.full_scans++;
    if (d < 8) st.scans_by_depth[d]++;
    int max_col_all = (best < INF) ? ((best - 1) - 2 * n) : (n - 1);

    // Fast single-pass GT shortcut when max_col_all >= n - 1 (no guess can be pruned by collision count alone!)
    if (has_GT && max_col_all >= n - 1) {
      int cnts[PATTERNS];
      uint8_t aps[PATTERNS];
      std::memset(cnts, 0, sizeof(cnts));
      int max_pats_seen = 0;
      cands.reserve(G);
      // Pass 1: single pass over GT to compute exact max_pats_seen (= local K_max), qlb (with current k_cap), and est!
      // Also record max_b so we can tighten qlb with child_k_cap right after!
      int min_qlb = INF;
      for (int g = 0; g < G; ++g) {
        const uint8_t* grow = &GT[static_cast<size_t>(g) * A];
        int np = 0;
        int has_green = 0;
        for (int j = 0; j < n; ++j) {
          uint8_t p = grow[S[j]];
          if (p == ALL_GREEN) { has_green = 1; continue; }
          if (cnts[p] == 0) aps[np++] = p;
          cnts[p]++;
        }
        if (np + has_green > max_pats_seen) max_pats_seen = np + has_green;
        if (np == 1 && cnts[aps[0]] == n) {
          cnts[aps[0]] = 0;
          continue;
        }
        int qlb = n;
        bool imp = false;
        float est = static_cast<float>(n);
        for (int k = 0; k < np; ++k) {
          int sz = cnts[aps[k]];
          cnts[aps[k]] = 0;
          int blb = lb_size(sz, d - 1, k_cap);
          if (blb >= INF) imp = true;
          qlb += blb;
          est += est_cost[sz];
        }
        if (imp || qlb >= best) {
          st.cand_pruned_lb++;
          continue;
        }
        if (qlb < min_qlb) min_qlb = qlb;
        cands.push_back({qlb, n - (np + has_green), est, g});
      }
      if (max_pats_seen > 0 && max_pats_seen < child_k_cap) {
        child_k_cap = max_pats_seen;
        // Re-tighten survivors using newly tightened child_k_cap!
        size_t w = 0;
        min_qlb = INF;
        for (size_t i = 0; i < cands.size(); ++i) {
          Cand c = cands[i];
          const uint8_t* grow = &GT[static_cast<size_t>(c.g) * A];
          int np = 0;
          for (int j = 0; j < n; ++j) {
            uint8_t p = grow[S[j]];
            if (p == ALL_GREEN) continue;
            if (cnts[p] == 0) aps[np++] = p;
            cnts[p]++;
          }
          int qlb = n;
          bool imp = false;
          for (int k = 0; k < np; ++k) {
            int sz = cnts[aps[k]];
            cnts[aps[k]] = 0;
            int blb = lb_size(sz, d - 1, child_k_cap);
            if (blb >= INF) imp = true;
            qlb += blb;
          }
          if (imp || qlb >= best) {
            st.cand_pruned_lb++;
            continue;
          }
          if (qlb < min_qlb) min_qlb = qlb;
          c.lb = qlb;
          cands[w++] = c;
        }
        cands.resize(w);
      }
      if (cands.empty()) {
        tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, best, -1);
        early_g = -1;
        early_val = best;
        return true;
      }
      min_qlb_out = std::max(min_qlb_out, min_qlb);
      if (cands.size() > 1) {
        std::sort(cands.begin(), cands.end(), [tt_hint_g](const Cand& x, const Cand& y) {
          if (x.g == tt_hint_g) return true;
          if (y.g == tt_hint_g) return false;
          if (x.est != y.est) return x.est < y.est;
          return x.lb < y.lb;
        });
      }
      return false;
    }

    int min_col_all = n;
    scan_all_guesses(S, n, max_col_all, cands, min_col_all);

    if (!cands.empty()) {
      int local_k = n - min_col_all;
      if (local_k < child_k_cap) child_k_cap = local_k;
    }

    if (!ans_cands.empty()) {
      if (cands.size() > 32) {
        sc.ensure_G(G);
        sc.next_pos_gen();
        uint32_t pg = sc.cur_pos_gen;
        for (size_t i = 0; i < cands.size(); ++i) {
          sc.pos_val[cands[i].g] = static_cast<int>(i);
          sc.pos_gen[cands[i].g] = pg;
        }
        for (const auto& ac : ans_cands) {
          if (ac.lb < best) {
            if (sc.pos_gen[ac.g] == pg) cands[sc.pos_val[ac.g]].lb = ac.lb;
            else cands.push_back(ac);
          }
        }
      } else {
        for (const auto& ac : ans_cands) {
          if (ac.lb < best) {
            bool found = false;
            for (auto& c : cands) {
              if (c.g == ac.g) { c.lb = ac.lb; found = true; break; }
            }
            if (!found) cands.push_back(ac);
          }
        }
      }
    }

    if (cands.empty()) {
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, best, -1);
      early_g = -1;
      early_val = best;
      return true;
    }

    // Pure LB pre-filter + fast est_cost (ZERO partition hashing here — dedup happens lazily inside eval_candidate!)
    int cnts[PATTERNS];
    uint8_t aps[PATTERNS];
    std::memset(cnts, 0, sizeof(cnts));

    size_t write_idx = 0;
    int min_qlb = INF;
    for (size_t i = 0; i < cands.size(); ++i) {
      Cand c = cands[i];
      if (c.lb >= best) continue;
      int g = c.g;
      int np = 0;

      if (has_GT) {
        const uint8_t* grow = &GT[static_cast<size_t>(g) * A];
        for (int j = 0; j < n; ++j) {
          uint8_t p = grow[S[j]];
          if (p == ALL_GREEN) continue;
          if (cnts[p] == 0) aps[np++] = p;
          cnts[p]++;
        }
      } else {
        for (int j = 0; j < n; ++j) {
          uint8_t p = T_ptr[static_cast<size_t>(S[j]) * G_pad + g];
          if (p == ALL_GREEN) continue;
          if (cnts[p] == 0) aps[np++] = p;
          cnts[p]++;
        }
      }

      if (np == 1 && cnts[aps[0]] == n) {
        cnts[aps[0]] = 0;
        continue;
      }

      int qlb = n;
      bool imp = false;
      float est = static_cast<float>(n);
      for (int k = 0; k < np; ++k) {
        int sz = cnts[aps[k]];
        cnts[aps[k]] = 0;
        int blb = lb_size(sz, d - 1, child_k_cap);
        if (blb >= INF) imp = true;
        qlb += blb;
        est += est_cost[sz];
      }
      if (imp || qlb >= best) {
        st.cand_pruned_lb++;
        continue;
      }
      if (qlb < min_qlb) min_qlb = qlb;
      c.lb = qlb;
      c.est = est;
      cands[write_idx++] = c;
    }
    cands.resize(write_idx);

    if (cands.empty()) {
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, best, -1);
      early_g = -1;
      early_val = best;
      return true;
    }

    min_qlb_out = std::max(min_qlb_out, min_qlb);
    if (cands.size() > 1) {
      std::sort(cands.begin(), cands.end(), [tt_hint_g](const Cand& x, const Cand& y) {
        if (x.g == tt_hint_g) return true;
        if (y.g == tt_hint_g) return false;
        if (x.est != y.est) return x.est < y.est;
        return x.lb < y.lb;
      });
    }
    return false;
  }

  int solve_exact(const int* S,
                  int n,
                  int d,
                  int beta,
                  int k_cap,
                  SharedTT& tt,
                  ThreadScratch& sc,
                  int depth_slot,
                  int& out_g,
                  Stats& st) const {
    st.nodes++;
    if (n <= 0) { out_g = -1; return 0; }
    if (d <= 0) return INF;

    if (n == 1) { st.base_exact++; out_g = S[0]; return 1; }
    if (d == 1) return INF;
    if (n == 2) { st.base_exact++; out_g = S[0]; return 3; }
    if (n == 3) {
      int r = solve_n3_fast(S, d, out_g);
      if (r >= 0) { st.base_exact++; return r; }
      if (6 >= beta) return beta;
      int g0 = find_zero_collision(S, n);
      if (g0 >= 0) { st.base_exact++; out_g = g0; return 6; }
      return INF;
    }
    if (n == 4) {
      int r = solve_n4_fast(S, d, out_g);
      if (r >= 0) { st.base_exact++; return r; }
      if (d == 2) {
        if (8 >= beta) return beta;
        int g0 = find_zero_collision(S, n);
        if (g0 >= 0) { st.base_exact++; out_g = g0; return 8; }
        return INF;
      }
    }

    int base_lb = lb_size(n, d, k_cap);
    if (base_lb >= beta) return beta;

    Hash128 h = hash_subset(S, n);
    int tt_hint_g = -1;
    TTValue e;
    if (tt.probe(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), e)) {
      if (e.bound == 1) {
        st.tt_exact_hits++;
        out_g = e.best_guess;
        return e.value;
      }
      if (e.bound == 2) {
        if (e.value >= beta) {
          st.tt_lb_hits++;
          return beta;
        }
        tt_hint_g = e.best_guess;
      }
    }

    int best = beta;
    int child_k_cap = k_cap;
    int min_qlb = base_lb;
    int early_val = 0, early_g = -1;
    if (prepare_candidates(S, n, d, best, k_cap, tt_hint_g, h, tt, sc, depth_slot, st, child_k_cap, min_qlb, early_val, early_g)) {
      out_g = early_g;
      return early_val;
    }

    int bucket_counts[PATTERNS];
    std::memset(bucket_counts, 0, sizeof(bucket_counts));
    uint8_t active_pats[PATTERNS];
    int bucket_offsets[PATTERNS];
    int bucket_write[PATTERNS];
    int bucket_lbs[PATTERNS];
    int order[PATTERNS];

    int exact_floor = std::max(min_qlb, (n <= 24) ? (2 * n + 1) : (2 * n));
    int best_g = -1;

    const auto& cands = sc.cands[depth_slot];
    FlatPartSet* dedup_ptr = nullptr;
    uint8_t in_S_flag[512];
    if (depth_slot < 8 && cands.size() > 8 && A <= 512) {
      dedup_ptr = &sc.part_sets[depth_slot];
      dedup_ptr->clear();
      std::memset(in_S_flag, 0, A);
      for (int i = 0; i < n; ++i) in_S_flag[S[i]] = 1;
    }

    for (size_t ci = 0; ci < cands.size(); ++ci) {
      const auto& cand = cands[ci];
      if (cand.lb >= best) continue;
      bool is_non_ans = (dedup_ptr != nullptr) && !(cand.g < A && in_S_flag[cand.g]);
      int running = eval_candidate(S, n, d, cand.g, best, child_k_cap, tt, sc, depth_slot, st,
                                   bucket_counts, active_pats, bucket_offsets,
                                   bucket_write, bucket_lbs, order, dedup_ptr, is_non_ans, nullptr);
      if (running < best) {
        best = running;
        best_g = cand.g;
        if (best <= exact_floor) break;
      }
    }

    if (best_g >= 0) {
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, best, best_g);
      out_g = best_g;
      return best;
    }
    tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, beta, -1);
    return beta;
  }

  struct PreparedRoot {
    bool done = false;
    int early_val = 0;
    int early_g = -1;
    int init_best = INF;
    int child_k_cap = 238;
    int min_qlb = 0;
    std::vector<Cand> cands;
    Stats prep_st;
  };

  PreparedRoot prepare_root(int d, SharedTT& tt, ThreadScratch& sc) const {
    PreparedRoot pr;
    std::vector<int> all_s(A);
    std::iota(all_s.begin(), all_s.end(), 0);
    Hash128 h = hash_subset(all_s.data(), A);
    pr.init_best = INF;
    pr.done = prepare_candidates(all_s.data(), A, d, pr.init_best, K_max, -1, h, tt, sc, 0,
                                 pr.prep_st, pr.child_k_cap, pr.min_qlb, pr.early_val, pr.early_g);
    if (!pr.done) {
      // Deduplicate root non-answer candidates ONCE (only surviving cands, using compress_set!)
      if (sc.cands[0].size() > 32) {
        sc.compress_set.clear();
        uint64_t bh1[PATTERNS], bh2[PATTERNS];
        uint16_t bcnt[PATTERNS];
        uint8_t ap[PATTERNS];
        std::memset(bcnt, 0, sizeof(bcnt));
        pr.cands.reserve(sc.cands[0].size());
        for (const auto& c : sc.cands[0]) {
          if (c.g < A) {
            pr.cands.push_back(c);
            continue;
          }
          int np = 0;
          if (has_GT) {
            const uint8_t* grow = &GT[static_cast<size_t>(c.g) * A];
            for (int i = 0; i < A; ++i) {
              uint8_t p = grow[i];
              if (bcnt[p] == 0) { ap[np++] = p; bh1[p] = z1[i]; bh2[p] = z2[i]; }
              else { bh1[p] ^= z1[i]; bh2[p] ^= z2[i]; }
              bcnt[p]++;
            }
          } else {
            for (int i = 0; i < A; ++i) {
              uint8_t p = T_ptr[static_cast<size_t>(i) * G_pad + c.g];
              if (bcnt[p] == 0) { ap[np++] = p; bh1[p] = z1[i]; bh2[p] = z2[i]; }
              else { bh1[p] ^= z1[i]; bh2[p] ^= z2[i]; }
              bcnt[p]++;
            }
          }
          uint64_t ph1 = 0, ph2 = 0;
          for (int k = 0; k < np; ++k) {
            uint8_t p = ap[k];
            uint16_t sz = bcnt[p];
            bcnt[p] = 0;
            ph1 += splitmix64(bh1[p] ^ static_cast<uint64_t>(sz));
            ph2 += splitmix64(bh2[p] ^ (static_cast<uint64_t>(sz) * 0x517cc1b727220a95ULL));
          }
          if (sc.compress_set.insert(ph1, ph2, static_cast<uint16_t>(np))) {
            pr.cands.push_back(c);
          } else {
            pr.prep_st.cand_dedup++;
          }
        }
      } else {
        pr.cands = sc.cands[0];
      }
    }
    return pr;
  }

  int solve_prepared_parallel(const PreparedRoot& pr,
                              int d,
                              ThreadPool& pool,
                              SharedTT& shared_tt,
                              std::vector<ThreadScratch>& scratches,
                              int& out_g,
                              Stats& total_st) const {
    total_st.add(pr.prep_st);
    if (pr.done) {
      out_g = pr.early_g;
      return pr.early_val;
    }

    std::vector<int> all_s(A);
    std::iota(all_s.begin(), all_s.end(), 0);
    int exact_floor = std::max(pr.min_qlb, (A <= 24) ? (2 * A + 1) : (2 * A));

    std::atomic<int> shared_best{pr.init_best};
    std::atomic<size_t> next_ci{0};
    std::mutex best_mu;
    int global_best_g = -1;

    std::vector<Stats> tstats(pool.size());
    pool.run([&](int tid) {
      Stats st;
      ThreadScratch& sc = scratches[tid];
      int bucket_counts[PATTERNS];
      std::memset(bucket_counts, 0, sizeof(bucket_counts));
      uint8_t active_pats[PATTERNS];
      int bucket_offsets[PATTERNS];
      int bucket_write[PATTERNS];
      int bucket_lbs[PATTERNS];
      int order[PATTERNS];

      while (true) {
        int cur_best = shared_best.load(std::memory_order_relaxed);
        if (cur_best <= exact_floor) break;
        size_t ci = next_ci.fetch_add(1, std::memory_order_relaxed);
        if (ci >= pr.cands.size()) break;
        const auto& cand = pr.cands[ci];
        if (cand.lb >= cur_best) continue;
        int r = eval_candidate(all_s.data(), A, d, cand.g, cur_best, pr.child_k_cap, shared_tt, sc, 0, st,
                               bucket_counts, active_pats, bucket_offsets,
                               bucket_write, bucket_lbs, order, nullptr, false, &shared_best);
        if (r < cur_best) {
          std::lock_guard<std::mutex> lk(best_mu);
          if (r < shared_best.load(std::memory_order_relaxed)) {
            shared_best.store(r, std::memory_order_relaxed);
            global_best_g = cand.g;
          }
        }
      }
      tstats[tid] = st;
    });

    for (const auto& s : tstats) total_st.add(s);
    out_g = global_best_g;
    int final_best = shared_best.load();
    return (global_best_g >= 0) ? final_best : INF;
  }

  std::unique_ptr<TreeNode> reconstruct(const int* S, int n, int d, int k_cap, SharedTT& tt, ThreadScratch& sc, Stats& st, int forced_g = -1) const {
    auto node = std::make_unique<TreeNode>();
    if (n == 1) {
      node->guess_idx = local_g_to_global_g[S[0]];
      node->is_leaf = true;
      return node;
    }
    if (n == 2 && forced_g < 0) {
      int g0 = S[0];
      uint8_t p1 = AT[static_cast<size_t>(S[0]) * A + S[1]];
      node->guess_idx = local_g_to_global_g[g0];
      auto leaf = std::make_unique<TreeNode>();
      leaf->guess_idx = local_g_to_global_g[S[1]];
      leaf->is_leaf = true;
      node->children.push_back({p1, std::move(leaf)});
      return node;
    }

    int g = forced_g;
    if (g < 0) {
      if (n == 3) {
        int r = solve_n3_fast(S, d, g);
        if (r < 0) g = find_zero_collision(S, n);
      } else if (n == 4) {
        int r = solve_n4_fast(S, d, g);
        if (r < 0) {
          if (d == 2) g = find_zero_collision(S, n);
          else solve_exact(S, n, d, INF, k_cap, tt, sc, 0, g, st);
        }
      } else {
        Hash128 h = hash_subset(S, n);
        TTValue e;
        if (tt.probe(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), e) && e.bound == 1 && e.best_guess >= 0) {
          g = e.best_guess;
        } else {
          solve_exact(S, n, d, INF, k_cap, tt, sc, 0, g, st);
        }
      }
    }

    node->guess_idx = local_g_to_global_g[g];
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active_pats;
    for (int i = 0; i < n; ++i) {
      uint8_t p = score(S[i], g);
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) active_pats.push_back(p);
      buckets[p].push_back(S[i]);
    }
    std::sort(active_pats.begin(), active_pats.end());
    for (uint8_t p : active_pats) {
      auto ch = reconstruct(buckets[p].data(), static_cast<int>(buckets[p].size()), d - 1, k_cap, tt, sc, st);
      node->children.push_back({p, std::move(ch)});
    }
    return node;
  }

  int brute_force_exact(const std::vector<int>& S, int d) const {
    int n = static_cast<int>(S.size());
    if (n == 0) return 0;
    if (d <= 0) return INF;
    if (n == 1) return 1;
    if (d == 1) return INF;
    int best = INF;
    for (int g = 0; g < G; ++g) {
      std::array<std::vector<int>, PATTERNS> b;
      std::vector<uint8_t> ap;
      for (int a : S) {
        uint8_t p = score(a, g);
        if (p == ALL_GREEN) continue;
        if (b[p].empty()) ap.push_back(p);
        b[p].push_back(a);
      }
      if (ap.size() == 1 && static_cast<int>(b[ap[0]].size()) == n) continue;
      int tot = n;
      bool bad = false;
      for (uint8_t p : ap) {
        int c = brute_force_exact(b[p], d - 1);
        if (c >= INF) { bad = true; break; }
        tot += c;
      }
      if (!bad && tot < best) best = tot;
    }
    return best;
  }
};

struct ExactSolver {
  std::vector<std::string> guesses;
  std::vector<std::string> answers;
  std::vector<int> ans_to_guess;
  std::vector<int> guess_to_ans;

  std::unique_ptr<uint8_t[]> table_T;
  std::unique_ptr<uint8_t[]> ans_table;
  std::vector<int> dp_order;
  std::vector<uint8_t> dp_sorted;
  std::vector<int> dp_ans_idx;
  std::vector<std::array<uint8_t, 5>> dp_chars;
  std::vector<uint8_t> dp_dup_mask; // bit i = 1 if char at pos i appears >= 2 times in word
  std::unique_ptr<uint8_t[]> table_T_dp;
  std::unique_ptr<uint8_t[]> table_T_dp_col; // [pos * A + a], patterns remapped to 0..dp_sorted[pos]-1
  std::unique_ptr<uint16_t[]> grp_ans;       // [pos * A + idx]: answers grouped by pattern for register-only NEON!
  std::unique_ptr<uint16_t[]> grp_off;       // [pos * 244 + p]: group start/end offsets in grp_ans
  int K_absent[26] = {0};
  int K_green[5][26] = {{0}};
  int K_yellow[5][26] = {{0}};
  int K_absent2[26][26] = {{0}};
  int K_absent3[14][14][14] = {{{0}}};
  int K_gr_abs[5][26][12] = {{{0}}};
  int K_yl_abs[5][26][12] = {{{0}}};
  int letter_rank[26] = {0};
  bool has_K_atomic = false;
  std::vector<WordChars> word_chars;
  std::vector<uint64_t> z1, z2;
  std::vector<uint64_t> gz1, gz2;
  uint64_t all_g_h1 = 0, all_g_h2 = 0;
  std::vector<uint32_t> guess_letter_mask;
  uint8_t pat_green_mask_tbl[PATTERNS] = {0};
  std::vector<float> est_cost;
  int G = 0;
  int G_pad = 0;
  int A = 0;
  int max_depth = 6;
  bool hard_mode = false;
  int num_threads = 1;

  void init(const std::string& guess_path, const std::string& ans_path, ThreadPool& pool) {
    guesses = load_words(guess_path);
    answers = load_words(ans_path);
    G = static_cast<int>(guesses.size());
    G_pad = (G + 15) & ~15;
    A = static_cast<int>(answers.size());
    num_threads = pool.size();

    z1.resize(A); z2.resize(A);
    for (int a = 0; a < A; ++a) {
      z1[a] = splitmix64(static_cast<uint64_t>(a) * 2 + 0x123456789abcdef0ULL);
      z2[a] = splitmix64(static_cast<uint64_t>(a) * 2 + 0xfedcba9876543211ULL);
    }
    gz1.resize(G); gz2.resize(G);
    all_g_h1 = 0; all_g_h2 = 0;
    for (int g = 0; g < G; ++g) {
      gz1[g] = splitmix64(static_cast<uint64_t>(g) * 2 + 0x3141592653589793ULL);
      gz2[g] = splitmix64(static_cast<uint64_t>(g) * 2 + 0x2718281828459045ULL);
      all_g_h1 ^= gz1[g];
      all_g_h2 ^= gz2[g];
    }
    for (int p = 0; p < PATTERNS; ++p) {
      uint8_t gm = 0;
      int tmp = p;
      for (int i = 0; i < 5; ++i) { if (tmp % 3 == 2) gm |= (1u << i); tmp /= 3; }
      pat_green_mask_tbl[p] = gm;
    }
    est_cost.resize(std::max(A + 16, 512));
    est_cost[0] = 0.0f; est_cost[1] = 1.0f; est_cost[2] = 3.0f; est_cost[3] = 5.15f;
    for (size_t b = 4; b < est_cost.size(); ++b) {
      est_cost[b] = static_cast<float>(b) * (1.28f + 0.29f * std::log2(static_cast<float>(b)));
    }
    word_chars.resize(G);
    guess_letter_mask.assign(G, 0);
    for (int g = 0; g < G; ++g) {
      std::memset(word_chars[g].cnt, 0, 26);
      uint32_t lm = 0;
      for (int i = 0; i < 5; ++i) {
        uint8_t ch = static_cast<uint8_t>(guesses[g][i] - 'a');
        word_chars[g].c[i] = ch;
        word_chars[g].cnt[ch]++;
        lm |= (1u << ch);
      }
      guess_letter_mask[g] = lm;
    }

    auto code5 = [](const std::string& w) -> uint32_t {
      return static_cast<uint32_t>(w[0] - 'a') |
             (static_cast<uint32_t>(w[1] - 'a') << 5) |
             (static_cast<uint32_t>(w[2] - 'a') << 10) |
             (static_cast<uint32_t>(w[3] - 'a') << 15) |
             (static_cast<uint32_t>(w[4] - 'a') << 20);
    };
    constexpr uint32_t HT_SIZE = 1u << 16;
    constexpr uint32_t HT_MASK = HT_SIZE - 1;
    std::vector<uint32_t> ht_k(HT_SIZE, 0xFFFFFFFFu);
    std::vector<int> ht_v(HT_SIZE, -1);
    for (int i = 0; i < G; ++i) {
      uint32_t c = code5(guesses[i]);
      uint32_t idx = (c * 2654435761u) & HT_MASK;
      while (ht_k[idx] != 0xFFFFFFFFu) idx = (idx + 1) & HT_MASK;
      ht_k[idx] = c;
      ht_v[idx] = i;
    }

    ans_to_guess.assign(A, -1);
    guess_to_ans.assign(G, -1);
    for (int a = 0; a < A; ++a) {
      uint32_t c = code5(answers[a]);
      uint32_t idx = (c * 2654435761u) & HT_MASK;
      while (ht_k[idx] != 0xFFFFFFFFu && ht_k[idx] != c) idx = (idx + 1) & HT_MASK;
      if (ht_k[idx] != c) {
        std::cerr << "Answer not in guess list: " << answers[a] << "\n";
        std::exit(1);
      }
      ans_to_guess[a] = ht_v[idx];
      guess_to_ans[ht_v[idx]] = a;
    }

    std::vector<uint8_t> g_c0(G_pad, 0), g_c1(G_pad, 0), g_c2(G_pad, 0), g_c3(G_pad, 0), g_c4(G_pad, 0);
    struct DupGuess {
      uint8_t c[5];
      int g;
    };
    // Index duplicate-letter guesses by each letter they duplicate (cuts dup work by ~5x!)
    std::array<std::vector<DupGuess>, 26> dup_by_letter;

    for (int g = 0; g < G; ++g) {
      uint8_t c0 = static_cast<uint8_t>(guesses[g][0] - 'a');
      uint8_t c1 = static_cast<uint8_t>(guesses[g][1] - 'a');
      uint8_t c2 = static_cast<uint8_t>(guesses[g][2] - 'a');
      uint8_t c3 = static_cast<uint8_t>(guesses[g][3] - 'a');
      uint8_t c4 = static_cast<uint8_t>(guesses[g][4] - 'a');
      g_c0[g] = c0; g_c1[g] = c1; g_c2[g] = c2; g_c3[g] = c3; g_c4[g] = c4;
      uint32_t seen1 = 0, dup_mask = 0;
      uint8_t arr[5] = {c0, c1, c2, c3, c4};
      for (int i = 0; i < 5; ++i) {
        uint32_t bit = 1u << arr[i];
        dup_mask |= (seen1 & bit);
        seen1 |= bit;
      }
      if (dup_mask) {
        DupGuess dg{{c0, c1, c2, c3, c4}, g};
        while (dup_mask) {
          int ch = __builtin_ctz(dup_mask);
          dup_mask &= dup_mask - 1;
          dup_by_letter[ch].push_back(dg);
        }
      }
    }

    table_T = std::make_unique<uint8_t[]>(static_cast<size_t>(A) * static_cast<size_t>(G_pad));

    int chunk = (A + num_threads - 1) / num_threads;
    pool.run([&](int tid) {
      int a_begin = tid * chunk;
      int a_end = std::min(A, a_begin + chunk);
      for (int a = a_begin; a < a_end; ++a) {
        uint8_t* row = &table_T[static_cast<size_t>(a) * G_pad];
        const uint8_t a0 = static_cast<uint8_t>(answers[a][0] - 'a');
        const uint8_t a1 = static_cast<uint8_t>(answers[a][1] - 'a');
        const uint8_t a2 = static_cast<uint8_t>(answers[a][2] - 'a');
        const uint8_t a3 = static_cast<uint8_t>(answers[a][3] - 'a');
        const uint8_t a4 = static_cast<uint8_t>(answers[a][4] - 'a');

#if HAS_NEON
        alignas(16) uint8_t has_arr[32] = {0};
        has_arr[a0] = 1; has_arr[a1] = 1; has_arr[a2] = 1; has_arr[a3] = 1; has_arr[a4] = 1;
        uint8x16x2_t has_tbl;
        has_tbl.val[0] = vld1q_u8(has_arr);
        has_tbl.val[1] = vld1q_u8(has_arr + 16);
        const uint8x16_t va0 = vdupq_n_u8(a0);
        const uint8x16_t va1 = vdupq_n_u8(a1);
        const uint8x16_t va2 = vdupq_n_u8(a2);
        const uint8x16_t va3 = vdupq_n_u8(a3);
        const uint8x16_t va4 = vdupq_n_u8(a4);
        const uint8x16_t v2 = vdupq_n_u8(2);
        const uint8x16_t v3 = vdupq_n_u8(3);
        const uint8x16_t v9 = vdupq_n_u8(9);
        const uint8x16_t v27 = vdupq_n_u8(27);
        const uint8x16_t v81 = vdupq_n_u8(81);

        for (int g = 0; g < G_pad; g += 16) {
          uint8x16_t c0 = vld1q_u8(g_c0.data() + g);
          uint8x16_t c1 = vld1q_u8(g_c1.data() + g);
          uint8x16_t c2 = vld1q_u8(g_c2.data() + g);
          uint8x16_t c3 = vld1q_u8(g_c3.data() + g);
          uint8x16_t c4 = vld1q_u8(g_c4.data() + g);

          uint8x16_t p0 = vbslq_u8(vceqq_u8(c0, va0), v2, vqtbl2q_u8(has_tbl, c0));
          uint8x16_t p1 = vbslq_u8(vceqq_u8(c1, va1), v2, vqtbl2q_u8(has_tbl, c1));
          uint8x16_t p2 = vbslq_u8(vceqq_u8(c2, va2), v2, vqtbl2q_u8(has_tbl, c2));
          uint8x16_t p3 = vbslq_u8(vceqq_u8(c3, va3), v2, vqtbl2q_u8(has_tbl, c3));
          uint8x16_t p4 = vbslq_u8(vceqq_u8(c4, va4), v2, vqtbl2q_u8(has_tbl, c4));

          uint8x16_t res = vmlaq_u8(p0, p1, v3);
          res = vmlaq_u8(res, p2, v9);
          res = vmlaq_u8(res, p3, v27);
          res = vmlaq_u8(res, p4, v81);
          vst1q_u8(row + g, res);
        }
#else
        const uint32_t mask_a = (1u << a0) | (1u << a1) | (1u << a2) | (1u << a3) | (1u << a4);
        for (int g = 0; g < G; ++g) {
          int p0 = (g_c0[g] == a0) ? 2 : static_cast<int>((mask_a >> g_c0[g]) & 1u);
          int p1 = (g_c1[g] == a1) ? 2 : static_cast<int>((mask_a >> g_c1[g]) & 1u);
          int p2 = (g_c2[g] == a2) ? 2 : static_cast<int>((mask_a >> g_c2[g]) & 1u);
          int p3 = (g_c3[g] == a3) ? 2 : static_cast<int>((mask_a >> g_c3[g]) & 1u);
          int p4 = (g_c4[g] == a4) ? 2 : static_cast<int>((mask_a >> g_c4[g]) & 1u);
          row[g] = static_cast<uint8_t>(p0 + 3 * p1 + 9 * p2 + 27 * p3 + 81 * p4);
        }
#endif

        // ONLY fix duplicate-letter guesses whose duplicated letter actually appears in `answers[a]`!
        alignas(16) uint8_t base_cnt[32] = {0};
        base_cnt[a0]++; base_cnt[a1]++; base_cnt[a2]++; base_cnt[a3]++; base_cnt[a4]++;
        alignas(16) uint8_t cnt[32];
        uint32_t uniq_a = (1u << a0) | (1u << a1) | (1u << a2) | (1u << a3) | (1u << a4);
        while (uniq_a) {
          int ch = __builtin_ctz(uniq_a);
          uniq_a &= uniq_a - 1;
          for (const auto& dg : dup_by_letter[ch]) {
            std::memcpy(cnt, base_cnt, 32);
            int r0 = (dg.c[0] == a0) ? 2 : 0; cnt[a0] -= (r0 >> 1);
            int r1 = (dg.c[1] == a1) ? 2 : 0; cnt[a1] -= (r1 >> 1);
            int r2 = (dg.c[2] == a2) ? 2 : 0; cnt[a2] -= (r2 >> 1);
            int r3 = (dg.c[3] == a3) ? 2 : 0; cnt[a3] -= (r3 >> 1);
            int r4 = (dg.c[4] == a4) ? 2 : 0; cnt[a4] -= (r4 >> 1);
            if (!r0 && cnt[dg.c[0]]) { r0 = 1; cnt[dg.c[0]]--; }
            if (!r1 && cnt[dg.c[1]]) { r1 = 1; cnt[dg.c[1]]--; }
            if (!r2 && cnt[dg.c[2]]) { r2 = 1; cnt[dg.c[2]]--; }
            if (!r3 && cnt[dg.c[3]]) { r3 = 1; cnt[dg.c[3]]--; }
            if (!r4 && cnt[dg.c[4]]) { r4 = 1; cnt[dg.c[4]]--; }
            row[dg.g] = static_cast<uint8_t>(r0 + 3 * r1 + 9 * r2 + 27 * r3 + 81 * r4);
          }
        }
        for (int g = G; g < G_pad; ++g) row[g] = 0;
      }
    });
  }

  // Ultra-fast subproblem builder (0.3 ms!): copies T[n][G_pad] + optional tiled GT[G][n] with ZERO hashing!
  CoreEngine build_fast_subproblem(const std::vector<int>& B, bool build_gt) const {
    CoreEngine sub;
    const int n = static_cast<int>(B.size());
    sub.A = n;
    sub.G = G;
    sub.G_pad = G_pad;
    sub.local_a_to_global_a = B;
    sub.init_aux();

    sub.local_g_to_global_g.resize(G);
    std::vector<uint8_t> is_b_ans(G, 0);
    for (int i = 0; i < n; ++i) {
      int gg = ans_to_guess[B[i]];
      sub.local_g_to_global_g[i] = gg;
      is_b_ans[gg] = 1;
    }
    int w = n;
    for (int g = 0; g < G; ++g) {
      if (!is_b_ans[g]) sub.local_g_to_global_g[w++] = g;
    }

    sub.T_owned = std::make_unique<uint8_t[]>(static_cast<size_t>(n) * G_pad);
    sub.T_ptr = sub.T_owned.get();
    sub.AT = std::make_unique<uint8_t[]>(static_cast<size_t>(n) * n);

    for (int i = 0; i < n; ++i) {
      const uint8_t* src = &table_T[static_cast<size_t>(B[i]) * G_pad];
      uint8_t* dst = &sub.T_owned[static_cast<size_t>(i) * G_pad];
      for (int ag = 0; ag < n; ++ag) {
        uint8_t p = src[sub.local_g_to_global_g[ag]];
        dst[ag] = p;
        sub.AT[static_cast<size_t>(ag) * n + i] = p;
      }
      int dst_idx = n;
      for (int g = 0; g < G; ++g) {
        if (!is_b_ans[g]) dst[dst_idx++] = src[g];
      }
      for (int g = G; g < G_pad; ++g) dst[g] = 0;
    }

    if (build_gt) {
      sub.GT = std::make_unique<uint8_t[]>(static_cast<size_t>(G) * n);
      sub.has_GT = true;
      constexpr int TILE = 64;
      for (int g0 = 0; g0 < G; g0 += TILE) {
        int cnt = std::min(TILE, G - g0);
        for (int i = 0; i < n; ++i) {
          const uint8_t* row = &sub.T_owned[static_cast<size_t>(i) * G_pad + g0];
          for (int j = 0; j < cnt; ++j) {
            sub.GT[static_cast<size_t>(g0 + j) * n + i] = row[j];
          }
        }
      }
    }
    return sub;
  }

  // Compress an existing CoreEngine's guess set (only invoked for genuinely hard buckets!)
  // 1) Exact 128-bit partition deduplication
  // 2) Exact 1- and 2-dead-letter partition refinement dominance (verified word-by-word on B!)
  void compress_subproblem_in_place(CoreEngine& sub, FlatPartSet& part_set) const {
    const int n = sub.A;
    if (!sub.has_GT) {
      sub.GT = std::make_unique<uint8_t[]>(static_cast<size_t>(sub.G) * n);
      sub.has_GT = true;
      constexpr int BTILE = 64;
      for (int g0 = 0; g0 < sub.G; g0 += BTILE) {
        int cnt = std::min(BTILE, sub.G - g0);
        for (int i = 0; i < n; ++i) {
          const uint8_t* row = &sub.T_ptr[static_cast<size_t>(i) * sub.G_pad + g0];
          for (int j = 0; j < cnt; ++j) {
            sub.GT[static_cast<size_t>(g0 + j) * n + i] = row[j];
          }
        }
      }
    }
    std::vector<int> keep;
    keep.reserve(sub.G / 2);
    for (int i = 0; i < n; ++i) keep.push_back(i);

    part_set.clear();
    uint64_t bh1[PATTERNS], bh2[PATTERNS];
    uint16_t bcnt[PATTERNS];
    uint8_t ap[PATTERNS];
    std::memset(bcnt, 0, sizeof(bcnt));

    int max_pats_seen = 0;
    for (int lg = 0; lg < sub.G; ++lg) {
      const uint8_t* col = &sub.GT[static_cast<size_t>(lg) * n];
      int np = 0;
      for (int i = 0; i < n; ++i) {
        uint8_t p = col[i];
        if (bcnt[p] == 0) { ap[np++] = p; bh1[p] = sub.z1[i]; bh2[p] = sub.z2[i]; }
        else { bh1[p] ^= sub.z1[i]; bh2[p] ^= sub.z2[i]; }
        bcnt[p]++;
      }
      if (np > max_pats_seen) max_pats_seen = np;
      if (lg < n || np <= 1) {
        for (int k = 0; k < np; ++k) bcnt[ap[k]] = 0;
        continue;
      }
      uint64_t ph1 = 0, ph2 = 0;
      for (int k = 0; k < np; ++k) {
        uint8_t p = ap[k];
        uint16_t sz = bcnt[p];
        bcnt[p] = 0;
        ph1 += splitmix64(bh1[p] ^ static_cast<uint64_t>(sz));
        ph2 += splitmix64(bh2[p] ^ (static_cast<uint64_t>(sz) * 0x517cc1b727220a95ULL));
      }
      if (part_set.insert(ph1, ph2, static_cast<uint16_t>(np))) {
        keep.push_back(lg);
      }
    }

    // Compute bitmask of letters present in ANY answer of B (dead letters = ~present_mask)
    uint32_t present_mask = 0;
    for (int i = 0; i < n; ++i) {
      const std::string& w = answers[sub.local_a_to_global_a[i]];
      for (int k = 0; k < 5; ++k) present_mask |= 1u << (w[k] - 'a');
    }
    uint32_t dead_mask = ((1u << 26) - 1u) ^ present_mask;

    if (dead_mask != 0 && keep.size() > 256) {
      // Exact partition-refinement check: does col1 refine col2 on all n words of B?
      auto refines = [&](int lg1, int lg2) -> bool {
        const uint8_t* c1 = &sub.GT[static_cast<size_t>(lg1) * n];
        const uint8_t* c2 = &sub.GT[static_cast<size_t>(lg2) * n];
        int16_t mp[PATTERNS];
        std::memset(mp, -1, sizeof(mp));
        for (int i = 0; i < n; ++i) {
          uint8_t p1 = c1[i];
          uint8_t p2 = c2[i];
          if (mp[p1] < 0) mp[p1] = p2;
          else if (mp[p1] != p2) return false;
        }
        return true;
      };

      // Index guesses with 0 dead letters (and 1 dead letter) by 4-char and 3-char templates
      // Compact 24-bit keys: (pos << 20) | c0 | (c1<<5) | (c2<<10) | (c3<<15)
      struct SmallList {
        int ids[4];
        int cnt = 0;
        void push(int id) { if (cnt < 4) ids[cnt++] = id; }
      };
      // Use flat hash tables for 4-char templates (fast, ~2ms!)
      constexpr uint32_t T4_SZ = 1u << 17;
      constexpr uint32_t T4_MASK = T4_SZ - 1;
      std::vector<uint32_t> t4_key(T4_SZ, 0xFFFFFFFFu);
      std::vector<SmallList> t4_val(T4_SZ);

      auto t4_insert = [&](uint32_t k, int lg) {
        uint32_t idx = (k * 2654435761u) & T4_MASK;
        while (t4_key[idx] != 0xFFFFFFFFu && t4_key[idx] != k) idx = (idx + 1) & T4_MASK;
        t4_key[idx] = k;
        t4_val[idx].push(lg);
      };
      auto t4_find = [&](uint32_t k) -> const SmallList* {
        uint32_t idx = (k * 2654435761u) & T4_MASK;
        while (t4_key[idx] != 0xFFFFFFFFu) {
          if (t4_key[idx] == k) return &t4_val[idx];
          idx = (idx + 1) & T4_MASK;
        }
        return nullptr;
      };

      auto key4 = [](const uint8_t c[5], int skip) -> uint32_t {
        uint32_t k = static_cast<uint32_t>(skip) << 20;
        int sh = 0;
        for (int i = 0; i < 5; ++i) {
          if (i == skip) continue;
          k |= static_cast<uint32_t>(c[i]) << sh;
          sh += 5;
        }
        return k;
      };

      // Insert guesses with fewer dead letters first (0 dead, then 1 dead)
      std::vector<uint8_t> dead_cnt(keep.size(), 0);
      std::vector<std::array<uint8_t, 5>> chars(keep.size());
      for (size_t idx = 0; idx < keep.size(); ++idx) {
        const std::string& w = guesses[sub.local_g_to_global_g[keep[idx]]];
        uint8_t dc = 0;
        for (int i = 0; i < 5; ++i) {
          uint8_t ch = static_cast<uint8_t>(w[i] - 'a');
          chars[idx][i] = ch;
          if (dead_mask & (1u << ch)) dc++;
        }
        dead_cnt[idx] = dc;
      }

      // Insert 0-dead guesses first so they get priority in SmallList, then 1-dead guesses
      for (int target_dc = 0; target_dc <= 1; ++target_dc) {
        for (size_t idx = 0; idx < keep.size(); ++idx) {
          if (dead_cnt[idx] != target_dc) continue;
          int lg = keep[idx];
          for (int skip = 0; skip < 5; ++skip) {
            if (target_dc == 1 && (dead_mask & (1u << chars[idx][skip]))) continue; // don't drop the dead slot when indexing 1-dead
            t4_insert(key4(chars[idx].data(), skip), lg);
          }
        }
      }

      // Eliminate any non-answer guess `keep[idx]` (lg >= n) with >= 1 dead letter that is strictly refined!
      std::vector<int> filtered;
      filtered.reserve(keep.size());
      for (size_t idx = 0; idx < keep.size(); ++idx) {
        int lg = keep[idx];
        if (lg < n || dead_cnt[idx] == 0) {
          filtered.push_back(lg);
          continue;
        }
        bool dominated = false;
        // Try replacing ANY dead-letter position with a live letter from t4
        for (int pos = 0; pos < 5 && !dominated; ++pos) {
          if (!(dead_mask & (1u << chars[idx][pos]))) continue;
          const SmallList* sl = t4_find(key4(chars[idx].data(), pos));
          if (!sl) continue;
          for (int m = 0; m < sl->cnt; ++m) {
            int cand_lg = sl->ids[m];
            if (cand_lg != lg && refines(cand_lg, lg)) {
              dominated = true;
              break;
            }
          }
        }
        if (!dominated) filtered.push_back(lg);
      }
      keep.swap(filtered);
    }

    sub.K_max = std::max(1, max_pats_seen);
    int new_G = static_cast<int>(keep.size());
    int new_G_pad = (new_G + 15) & ~15;
    std::vector<int> new_map(new_G);
    auto new_T = std::make_unique<uint8_t[]>(static_cast<size_t>(n) * new_G_pad);
    auto new_GT = std::make_unique<uint8_t[]>(static_cast<size_t>(new_G) * n);

    for (int k = 0; k < new_G; ++k) {
      int old_lg = keep[k];
      new_map[k] = sub.local_g_to_global_g[old_lg];
      std::memcpy(&new_GT[static_cast<size_t>(k) * n], &sub.GT[static_cast<size_t>(old_lg) * n], n);
    }
    for (int i = 0; i < n; ++i) {
      uint8_t* dst = &new_T[static_cast<size_t>(i) * new_G_pad];
      for (int k = 0; k < new_G; ++k) dst[k] = new_GT[static_cast<size_t>(k) * n + i];
      for (int k = new_G; k < new_G_pad; ++k) dst[k] = 0;
    }

    sub.G = new_G;
    sub.G_pad = new_G_pad;
    sub.local_g_to_global_g = std::move(new_map);
    sub.T_owned = std::move(new_T);
    sub.T_ptr = sub.T_owned.get();
    sub.GT = std::move(new_GT);
  }

  int solve_fixed_starter(int start_g,
                          ThreadPool& pool,
                          SharedTT& shared_tt,
                          std::vector<ThreadScratch>& scratches,
                          std::unique_ptr<TreeNode>& out_root,
                          Stats& total_stats,
                          bool profile = false,
                          SharedTT* export_global_tt = nullptr) const {
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active_pats;
    for (int a = 0; a < A; ++a) {
      uint8_t p = table_T[static_cast<size_t>(a) * G_pad + start_g];
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) active_pats.push_back(p);
      buckets[p].push_back(a);
    }

    std::sort(active_pats.begin(), active_pats.end(), [&](uint8_t x, uint8_t y) {
      return buckets[x].size() > buckets[y].size();
    });

    const int nb = static_cast<int>(active_pats.size());
    std::vector<int> bucket_costs(nb, 0);
    std::vector<double> bucket_ms(nb, 0.0);
    std::vector<int> bucket_geff(nb, 0);
    std::vector<uint64_t> bucket_scans(nb, 0);
    std::vector<std::unique_ptr<TreeNode>> bucket_trees(nb);

    int large_end = 0;
    while (large_end < nb && buckets[active_pats[large_end]].size() >= 60) {
      large_end++;
    }

    std::atomic<bool> failed{false};

    // 1. Small/medium buckets [large_end .. nb) in parallel (ZERO compression overhead!)
    if (large_end < nb) {
      std::atomic<int> next_idx{large_end};
      std::vector<Stats> tstats(pool.size());
      pool.run([&](int tid) {
        SharedTT local_tt(1u << 14);
        ThreadScratch& sc = scratches[tid];
        Stats st;
        while (true) {
          int i = next_idx.fetch_add(1, std::memory_order_relaxed);
          if (i >= nb || failed.load(std::memory_order_relaxed)) break;
          uint8_t p = active_pats[i];
          const auto& B = buckets[p];
          int n = static_cast<int>(B.size());
          auto tb0 = std::chrono::steady_clock::now();
          uint64_t s0 = st.full_scans;

          if (n == 1) {
            bucket_costs[i] = 1;
            auto leaf = std::make_unique<TreeNode>();
            leaf->guess_idx = ans_to_guess[B[0]];
            leaf->is_leaf = true;
            bucket_trees[i] = std::move(leaf);
          } else if (n == 2) {
            bucket_costs[i] = 3;
            auto node = std::make_unique<TreeNode>();
            int g0 = ans_to_guess[B[0]];
            node->guess_idx = g0;
            uint8_t p1 = table_T[static_cast<size_t>(B[1]) * G_pad + g0];
            auto leaf = std::make_unique<TreeNode>();
            leaf->guess_idx = ans_to_guess[B[1]];
            leaf->is_leaf = true;
            node->children.push_back({p1, std::move(leaf)});
            bucket_trees[i] = std::move(node);
          } else {
            CoreEngine sub = build_fast_subproblem(B, false);
            bucket_geff[i] = sub.G;
            local_tt.next_gen();
            std::vector<int> all_s(n);
            std::iota(all_s.begin(), all_s.end(), 0);
            int bg = -1;
            int c = sub.solve_exact(all_s.data(), n, max_depth - 1, INF, sub.K_max, local_tt, sc, 0, bg, st);
            if (c >= INF) {
              failed.store(true, std::memory_order_relaxed);
              break;
            }
            bucket_costs[i] = c;
            bucket_trees[i] = sub.reconstruct(all_s.data(), n, max_depth - 1, sub.K_max, local_tt, sc, st, bg);
          }
          bucket_ms[i] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb0).count();
          bucket_scans[i] = st.full_scans - s0;
        }
        tstats[tid] = st;
      });
      for (const auto& s : tstats) total_stats.add(s);
    }

    // 2. Large buckets [0 .. large_end): fast build (0.3ms!) + prepare_root in parallel;
    //    easy buckets (<= 24 cands) finish inline in parallel; hard buckets compress + solve collaboratively!
    if (large_end > 0 && !failed.load()) {
      std::vector<CoreEngine> large_subs(large_end);
      std::vector<CoreEngine::PreparedRoot> preps(large_end);
      std::vector<uint8_t> solved_inline(large_end, 0);
      std::atomic<int> next_build{0};
      std::vector<Stats> prep_tstats(pool.size());

      pool.run([&](int tid) {
        SharedTT local_tt(1u << 14);
        ThreadScratch& sc = scratches[tid];
        Stats st;
        while (true) {
          int i = next_build.fetch_add(1, std::memory_order_relaxed);
          if (i >= large_end || failed.load(std::memory_order_relaxed)) break;
          auto tb0 = std::chrono::steady_clock::now();
          large_subs[i] = build_fast_subproblem(buckets[active_pats[i]], buckets[active_pats[i]].size() > 140);
          bucket_geff[i] = large_subs[i].G;
          local_tt.next_gen();
          preps[i] = large_subs[i].prepare_root(max_depth - 1, local_tt, sc);

          if (preps[i].done || preps[i].cands.size() <= 24) {
            solved_inline[i] = 1;
            int bg = -1;
            int c = 0;
            uint64_t s0 = st.full_scans;
            if (preps[i].done) {
              c = preps[i].early_val;
              bg = preps[i].early_g;
              st.add(preps[i].prep_st);
            } else {
              st.add(preps[i].prep_st);
              std::vector<int> all_s(large_subs[i].A);
              std::iota(all_s.begin(), all_s.end(), 0);
              int best = preps[i].init_best;
              int exact_floor = std::max(preps[i].min_qlb, 2 * large_subs[i].A);
              int bc[PATTERNS]; std::memset(bc, 0, sizeof(bc));
              uint8_t ap[PATTERNS]; int bo[PATTERNS], bw[PATTERNS], bl[PATTERNS], ord[PATTERNS];
              for (const auto& cand : preps[i].cands) {
                if (cand.lb >= best) continue;
                int r = large_subs[i].eval_candidate(all_s.data(), large_subs[i].A, max_depth - 1, cand.g, best,
                                                     preps[i].child_k_cap, local_tt, sc, 0, st, bc, ap, bo, bw, bl, ord, nullptr, false, nullptr);
                if (r < best) {
                  best = r; bg = cand.g;
                  if (best <= exact_floor) break;
                }
              }
              c = (bg >= 0) ? best : INF;
            }
            if (c >= INF) { failed.store(true, std::memory_order_relaxed); break; }
            bucket_costs[i] = c;
            std::vector<int> all_s(large_subs[i].A);
            std::iota(all_s.begin(), all_s.end(), 0);
            bucket_trees[i] = large_subs[i].reconstruct(all_s.data(), large_subs[i].A, max_depth - 1, large_subs[i].K_max, local_tt, sc, st, bg);
            bucket_ms[i] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb0).count();
            bucket_scans[i] = st.full_scans - s0;
          } else {
            // Only compress truly huge trapped buckets (> 1200 surviving cands) so medium buckets pay ZERO compression cost!
            if (preps[i].cands.size() > 1200) {
              // Remap candidate g indices after compression
              std::vector<int> old_to_global = large_subs[i].local_g_to_global_g;
              compress_subproblem_in_place(large_subs[i], sc.compress_set);
              bucket_geff[i] = large_subs[i].G;
              // Rebuild global->new_local lookup
              sc.ensure_G(G);
              sc.next_pos_gen();
              uint32_t pg = sc.cur_pos_gen;
              for (int lg = 0; lg < large_subs[i].G; ++lg) {
                int gg = large_subs[i].local_g_to_global_g[lg];
                sc.pos_val[gg] = lg;
                sc.pos_gen[gg] = pg;
              }
              size_t w = 0;
              for (auto c : preps[i].cands) {
                int gg = old_to_global[c.g];
                if (sc.pos_gen[gg] == pg) {
                  c.g = sc.pos_val[gg];
                  preps[i].cands[w++] = c;
                }
              }
              preps[i].cands.resize(w);
            }
            bucket_ms[i] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb0).count();
          }
        }
        prep_tstats[tid] = st;
      });
      for (const auto& s : prep_tstats) total_stats.add(s);

      // Step 2b: Collaboratively solve the genuinely hard buckets with ALL threads + SharedTT!
      for (int i = 0; i < large_end && !failed.load(); ++i) {
        if (solved_inline[i]) continue;
        auto tb0 = std::chrono::steady_clock::now();
        shared_tt.next_gen();
        Stats bst;
        int bg = -1;
        int c = large_subs[i].solve_prepared_parallel(preps[i], max_depth - 1, pool, shared_tt, scratches, bg, bst);
        if (c >= INF) {
          failed.store(true);
          break;
        }
        bucket_costs[i] = c;
        std::vector<int> all_s(large_subs[i].A);
        std::iota(all_s.begin(), all_s.end(), 0);
        bucket_trees[i] = large_subs[i].reconstruct(all_s.data(), large_subs[i].A, max_depth - 1, large_subs[i].K_max, shared_tt, scratches[0], bst, bg);
        bucket_ms[i] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb0).count();
        bucket_scans[i] = bst.full_scans;
        total_stats.add(bst);
      }
    }

    if (profile) {
      std::cout << "  By rem_depth (d=5 is depth-2, d=4 is depth-3, d=3 is depth-4):\n";
      for (int d = 5; d >= 2; --d) {
        std::cout << "    rem_d=" << d << ": scans=" << total_stats.scans_by_depth[d]
                  << " evals=" << total_stats.evals_by_depth[d] << "\n";
      }
      std::vector<int> idx(nb);
      std::iota(idx.begin(), idx.end(), 0);
      std::sort(idx.begin(), idx.end(), [&](int x, int y) { return bucket_ms[x] > bucket_ms[y]; });
      std::cout << "  Top 10 slowest depth-2 buckets:\n";
      for (int r = 0; r < std::min(10, nb); ++r) {
        int i = idx[r];
        std::cout << "    pat=" << pattern_to_str(active_pats[i])
                  << " size=" << buckets[active_pats[i]].size()
                  << " G_eff=" << bucket_geff[i]
                  << " cost=" << bucket_costs[i]
                  << " scans=" << bucket_scans[i]
                  << " time=" << std::fixed << std::setprecision(2) << bucket_ms[i] << " ms\n";
      }
    }

    if (failed.load()) return INF;

    int total = A;
    auto root = std::make_unique<TreeNode>();
    root->guess_idx = start_g;
    std::vector<std::pair<uint8_t, std::unique_ptr<TreeNode>>> ch;
    ch.reserve(nb);
    for (int i = 0; i < nb; ++i) {
      total += bucket_costs[i];
      if (export_global_tt != nullptr) {
        const auto& B = buckets[active_pats[i]];
        int sz = static_cast<int>(B.size());
        if (sz >= 5) {
          uint64_t h1 = 0, h2 = 0;
          for (int a : B) { h1 ^= z1[a]; h2 ^= z2[a]; }
          int best_g_idx = bucket_trees[i] ? bucket_trees[i]->guess_idx : -1;
          export_global_tt->store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1),
                                  1, bucket_costs[i], best_g_idx);
        }
      }
      ch.push_back({active_pats[i], std::move(bucket_trees[i])});
    }
    std::sort(ch.begin(), ch.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    root->children = std::move(ch);
    out_root = std::move(root);
    return total;
  }

  // Ultra-fast exact LB_2(B, d_rem) using dp_global-sorted table_T_dp + ub_trit + NEON/collision early-abort!
  //   F(B, d_rem) >= min_{g' in G} (|B| + sum_{p != 242} lb_size(|B_{g',p}|, d_rem - 1, local_k))
  // 100% sound, zero recursion!
  int compute_bucket_lb2(const std::vector<int>& B, int d_rem, int root_k_cap, int old_lb, int target_lb, ThreadScratch& sc) const {
    const int n = static_cast<int>(B.size());
    if (n <= 4) return old_lb;
    if (d_rem <= 1) return INF;

    // Small/medium bucket (n <= 40): 16-wide NEON early-aborting collision scan with dp_sorted early-break!
    if (n <= 40) {
      int min_ans_col = n;
      uint64_t seen_a[4];
      for (int i = 0; i < n; ++i) {
        int gi = ans_to_guess[B[i]];
        seen_a[0] = seen_a[1] = seen_a[2] = seen_a[3] = 0;
        int col = 0;
        for (int j = 0; j < n; ++j) {
          uint8_t p = table_T[static_cast<size_t>(B[j]) * G_pad + gi];
          uint64_t bit = 1ULL << (p & 63);
          uint64_t& w = seen_a[p >> 6];
          if (w & bit) {
            if (++col >= min_ans_col) goto next_lb2_a;
          } else {
            w |= bit;
          }
        }
        min_ans_col = col;
        if (2 * n - 1 + min_ans_col <= old_lb) return old_lb;
      next_lb2_a:;
      }

      int best_lb_simple = 2 * n - 1 + min_ans_col;
      int max_col = (best_lb_simple - 1) - 2 * n;
      if (max_col < 0) return std::max(old_lb, best_lb_simple);

      int min_non_ans_col = max_col + 1;
      const uint8_t* T_use = table_T_dp ? table_T_dp.get() : table_T.get();
      const bool use_dp = (table_T_dp != nullptr);
#if HAS_NEON
      const uint8_t* rows[40];
      for (int i = 0; i < n; ++i) rows[i] = &T_use[static_cast<size_t>(B[i]) * G_pad];
      uint8x16_t v[40];
      for (int g = 0; g < G && max_col >= 0; g += 16) {
        if (use_dp && static_cast<int>(dp_sorted[g]) < n - max_col) break;
        v[0] = vld1q_u8(rows[0] + g);
        uint8x16_t col = vdupq_n_u8(0);
        uint8_t mc = static_cast<uint8_t>(max_col);
        bool all_dead = false;
        for (int i = 1; i < n; ++i) {
          uint8x16_t vi = vld1q_u8(rows[i] + g);
          uint8x16_t hit = vdupq_n_u8(0);
          for (int j = 0; j < i; ++j) {
            hit = vorrq_u8(hit, vceqq_u8(vi, v[j]));
          }
          col = vsubq_u8(col, hit);
          if (i > max_col && vminvq_u8(col) > mc) {
            all_dead = true;
            break;
          }
          v[i] = vi;
        }
        if (!all_dead) {
          alignas(16) uint8_t carr[16];
          vst1q_u8(carr, col);
          int lim = std::min(16, G - g);
          for (int lane = 0; lane < lim; ++lane) {
            int c = carr[lane];
            if (c < min_non_ans_col) {
              min_non_ans_col = c;
              if (2 * n + c <= old_lb) return old_lb;
              max_col = c - 1;
            }
          }
        }
      }
#else
      constexpr int TILE = 64;
      uint64_t seen[TILE][4];
      int col[TILE];
      int active[TILE];
      for (int g0 = 0; g0 < G && max_col >= 0; g0 += TILE) {
        if (use_dp && static_cast<int>(dp_sorted[g0]) < n - max_col) break;
        int cnt = std::min(TILE, G - g0);
        for (int j = 0; j < cnt; ++j) {
          active[j] = j;
          col[j] = 0;
          seen[j][0] = seen[j][1] = seen[j][2] = seen[j][3] = 0;
        }
        int acnt = cnt;
        for (int i = 0; i < n && acnt > 0; ++i) {
          const uint8_t* row = &T_use[static_cast<size_t>(B[i]) * G_pad + g0];
          int k = 0;
          while (k < acnt) {
            int j = active[k];
            uint8_t p = row[j];
            uint64_t bit = 1ULL << (p & 63);
            uint64_t& w = seen[j][p >> 6];
            if (w & bit) {
              if (++col[j] > max_col) {
                active[k] = active[--acnt];
                continue;
              }
            } else {
              w |= bit;
            }
            ++k;
          }
        }
        for (int k = 0; k < acnt; ++k) {
          int c = col[active[k]];
          if (c < min_non_ans_col) {
            min_non_ans_col = c;
            if (2 * n + c <= old_lb) return old_lb;
            max_col = c - 1;
          }
        }
      }
#endif
      int exact_lb2 = std::min(best_lb_simple, 2 * n + min_non_ans_col);
      if (d_rem == 2 && exact_lb2 > 2 * n) return INF;
      return std::max(old_lb, exact_lb2);
    }

    // Large bucket (n > 40): Pass 1 finds EXACT local_k and has_ans_at_k using:
    //   1) First 128 highest-dp guesses seed local_k tightly
    //   2) ub_trit (dead letters + fixed greens + position masks) skips impossible guesses before reading table_T_dp
    //   3) Early-abort collision count for n <= 160 drops hopeless guesses after ~20-35 words
    //   4) Exact dp_sorted early-break exits as soon as dp_sorted[g0] < local_k
    sc.ensure_G(G);
    sc.ensure_A(A);
    uint8_t* in_B = sc.in_B.data();
    uint32_t live = 0, pmask[5] = {0, 0, 0, 0, 0}, all_have = 0x3FFFFFFu;
    for (int a : B) {
      in_B[a] = 1;
      const uint8_t* wc = word_chars[ans_to_guess[a]].c;
      uint32_t m = 0;
      for (int i = 0; i < 5; ++i) {
        uint32_t bit = 1u << wc[i];
        pmask[i] |= bit;
        m |= bit;
      }
      live |= m;
      all_have &= m;
    }

    auto ub_trit = [&](int pos) -> int {
      int ub = 1;
      const auto& ch = dp_chars[pos];
      uint8_t dm = dp_dup_mask[pos];
      for (int i = 0; i < 5; ++i) {
        uint32_t bit = 1u << ch[i];
        if (!(live & bit)) {
          // always gray -> *1
        } else if (pmask[i] == bit) {
          // always green -> *1
        } else if (!(pmask[i] & bit)) {
          ub <<= 1; // never green -> *2
        } else if ((all_have & bit) && !(dm & (1u << i))) {
          ub <<= 1; // never gray -> *2
        } else {
          ub *= 3;
        }
      }
      return ub;
    };

    constexpr int TILE = 64;
    uint64_t seen[TILE][4];
    int col_arr[TILE];
    int active[TILE];
    const uint8_t* T_dp = table_T_dp.get();

    int local_k = 0;
    bool has_ans_at_k = false;
    int top_pos[64];
    int n_top = 0;

    auto record_dp = [&](int pos, int dp) {
      if (dp > local_k) {
        local_k = dp;
        int aidx = dp_ans_idx[pos];
        has_ans_at_k = (aidx >= 0 && in_B[aidx] != 0);
        n_top = 1;
        top_pos[0] = pos;
      } else if (dp == local_k) {
        int aidx = dp_ans_idx[pos];
        if (aidx >= 0 && in_B[aidx] != 0) has_ans_at_k = true;
        if (n_top < 64) top_pos[n_top++] = pos;
      }
    };

    // Seed with top 2 tiles (128 guesses) to get a near-exact local_k immediately
    for (int g0 = 0; g0 < std::min(G, 128); g0 += TILE) {
      int tile_max_dp = static_cast<int>(dp_sorted[g0]);
      if (tile_max_dp < local_k || (tile_max_dp == local_k && has_ans_at_k)) break;
      int cnt = std::min(TILE, G - g0);
      std::memset(seen, 0, sizeof(uint64_t) * 4 * cnt);
      for (int a : B) {
        const uint8_t* row = &T_dp[static_cast<size_t>(a) * G_pad + g0];
        for (int j = 0; j < cnt; ++j) {
          uint8_t p = row[j];
          seen[j][p >> 6] |= 1ULL << (p & 63);
        }
      }
      for (int j = 0; j < cnt; ++j) {
        int dp = __builtin_popcountll(seen[j][0]) + __builtin_popcountll(seen[j][1]) +
                 __builtin_popcountll(seen[j][2]) + __builtin_popcountll(seen[j][3]);
        record_dp(g0 + j, dp);
      }
    }

    // Remaining tiles: ub_trit pre-filter + collision early-abort (for n <= 160) + dp_sorted early-break!
    const bool use_col_abort = (n <= 160);
    for (int g0 = 128; g0 < G; g0 += TILE) {
      int tile_max_dp = static_cast<int>(dp_sorted[g0]);
      if (tile_max_dp < local_k || (tile_max_dp == local_k && has_ans_at_k)) break;
      int cnt = std::min(TILE, G - g0);
      int acnt = 0;
      for (int j = 0; j < cnt; ++j) {
        int pos = g0 + j;
        int ub = ub_trit(pos);
        if (ub > local_k || (ub == local_k && !has_ans_at_k && dp_ans_idx[pos] >= 0 && in_B[dp_ans_idx[pos]] != 0)) {
          active[acnt++] = j;
          seen[j][0] = seen[j][1] = seen[j][2] = seen[j][3] = 0;
          col_arr[j] = 0;
        }
      }
      if (acnt == 0) continue;

      if (use_col_abort) {
        int max_col = n - local_k - (has_ans_at_k ? 1 : 0);
        if (max_col < 0) break;
        for (int i = 0; i < n && acnt > 0; ++i) {
          const uint8_t* row = &T_dp[static_cast<size_t>(B[i]) * G_pad + g0];
          int k = 0;
          while (k < acnt) {
            int j = active[k];
            uint8_t p = row[j];
            uint64_t bit = 1ULL << (p & 63);
            uint64_t& w = seen[j][p >> 6];
            if (w & bit) {
              if (++col_arr[j] > max_col) {
                active[k] = active[--acnt];
                continue;
              }
            } else {
              w |= bit;
            }
            ++k;
          }
        }
        for (int k = 0; k < acnt; ++k) {
          int j = active[k];
          int dp = n - col_arr[j];
          record_dp(g0 + j, dp);
        }
      } else {
        for (int a : B) {
          const uint8_t* row = &T_dp[static_cast<size_t>(a) * G_pad + g0];
          for (int k = 0; k < acnt; ++k) {
            int j = active[k];
            uint8_t p = row[j];
            seen[j][p >> 6] |= 1ULL << (p & 63);
          }
        }
        for (int k = 0; k < acnt; ++k) {
          int j = active[k];
          int dp = __builtin_popcountll(seen[j][0]) + __builtin_popcountll(seen[j][1]) +
                   __builtin_popcountll(seen[j][2]) + __builtin_popcountll(seen[j][3]);
          record_dp(g0 + j, dp);
        }
      }
    }

    if (local_k > root_k_cap) local_k = root_k_cap;
    if (d_rem == 2 && n > local_k) {
      for (int a : B) in_B[a] = 0;
      return INF;
    }

    int k_lb = 3 * n - local_k - (has_ans_at_k ? 1 : 0);
    int floor_lb = std::max(old_lb, k_lb);
    if (floor_lb >= target_lb || local_k >= n) {
      for (int a : B) in_B[a] = 0;
      return floor_lb;
    }

    // Pass 2: Full histogram LB_2 using exact local_k — seed with top_pos (96% exit immediately!)
    int best_lb = INF;
    int cnts[PATTERNS];
    uint8_t ap[PATTERNS];
    std::memset(cnts, 0, sizeof(cnts));

    auto eval_hist = [&](int pos) {
      int np = 0;
      for (int a : B) {
        uint8_t p = T_dp[static_cast<size_t>(a) * G_pad + pos];
        if (p == ALL_GREEN) continue;
        if (cnts[p] == 0) ap[np++] = p;
        cnts[p]++;
      }
      if (np == 1 && cnts[ap[0]] == n) {
        cnts[ap[0]] = 0;
        return;
      }
      int lb = n;
      bool ok = true;
      for (int k = 0; k < np; ++k) {
        int sz = cnts[ap[k]];
        cnts[ap[k]] = 0;
        int blb = lb_hard_size(sz, d_rem - 1, local_k);
        if (blb >= INF) ok = false;
        lb += blb;
      }
      if (ok && lb < best_lb) best_lb = lb;
    };

    for (int t = 0; t < n_top; ++t) {
      eval_hist(top_pos[t]);
      if (best_lb <= floor_lb) {
        for (int a : B) in_B[a] = 0;
        return floor_lb;
      }
    }

    // Rare fallback (< 1% of buckets, only huge n > 200 where EVERY dp == local_k guess leaves sub-buckets > local_k)
    for (int g0 = 0; g0 < G; g0 += TILE) {
      if (3 * n - 1 - static_cast<int>(dp_sorted[g0]) >= best_lb) break;
      int cnt = std::min(TILE, G - g0);
      int acnt = 0;
      for (int j = 0; j < cnt; ++j) {
        int pos = g0 + j;
        if (3 * n - 1 - ub_trit(pos) < best_lb) {
          active[acnt++] = j;
          seen[j][0] = seen[j][1] = seen[j][2] = seen[j][3] = 0;
        }
      }
      if (acnt == 0) continue;
      for (int a : B) {
        const uint8_t* row = &T_dp[static_cast<size_t>(a) * G_pad + g0];
        for (int k = 0; k < acnt; ++k) {
          int j = active[k];
          uint8_t p = row[j];
          seen[j][p >> 6] |= 1ULL << (p & 63);
        }
      }
      for (int k = 0; k < acnt; ++k) {
        int j = active[k];
        int dp = __builtin_popcountll(seen[j][0]) + __builtin_popcountll(seen[j][1]) +
                 __builtin_popcountll(seen[j][2]) + __builtin_popcountll(seen[j][3]);
        if (dp <= 1) continue;
        int pos = g0 + j;
        int aidx = dp_ans_idx[pos];
        int ans_bonus = (aidx >= 0 && in_B[aidx] != 0) ? 1 : 0;
        if (3 * n - ans_bonus - dp >= best_lb) continue;
        eval_hist(pos);
        if (best_lb <= floor_lb) {
          for (int a : B) in_B[a] = 0;
          return floor_lb;
        }
      }
    }

    for (int a : B) in_B[a] = 0;
    return std::max(floor_lb, best_lb);
  }

  // Phase 1 fast refuter for --global (1 starter per thread, NEVER enters huge >45-word buckets!):
  // Returns true if starter `start_g` is 100% MATHEMATICALLY REFUTED (>= beta_limit),
  // or false if it survived Phase 1 (setting `out_running_lb` and `out_remaining_buckets`).
  bool refute_starter_phase1(int start_g,
                             int beta_limit,
                             int root_k_cap,
                             SharedTT& shared_tt,
                             ThreadScratch& sc,
                             int& out_running_lb,
                             int& out_stage,
                             Stats& st) const {
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active_pats;
    active_pats.reserve(160);
    for (int a = 0; a < A; ++a) {
      uint8_t p = table_T[static_cast<size_t>(a) * G_pad + start_g];
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) active_pats.push_back(p);
      buckets[p].push_back(a);
    }
    if (active_pats.size() == 1 && static_cast<int>(buckets[active_pats[0]].size()) == A) {
      out_stage = 0;
      return true;
    }

    const int nb = static_cast<int>(active_pats.size());
    int bucket_lbs[PATTERNS];
    uint8_t bucket_exact[PATTERNS];
    int unsolved[PATTERNS];
    int nu = 0;
    int running = A;

    // Stage 0: O(1) base cases + K_atomic + TT probes
    const uint8_t* sg_c = word_chars[start_g].c;
    for (int i = 0; i < nb; ++i) {
      uint8_t pat = active_pats[i];
      const auto& B = buckets[pat];
      int sz = static_cast<int>(B.size());
      int ex = -1;
      int ku = root_k_cap;
      if (has_K_atomic && sz >= 5) {
        int t[5], tmp = pat;
        uint32_t has_gy = 0;
        int ngreen = 0;
        for (int k = 0; k < 5; ++k) {
          t[k] = tmp % 3;
          tmp /= 3;
          if (t[k] > 0) has_gy |= 1u << sg_c[k];
        }
        for (int k = 0; k < 5; ++k) {
          uint8_t ch = sg_c[k];
          if (t[k] == 2) { ku = std::min(ku, K_green[k][ch]); ngreen++; }
          else if (t[k] == 1) { ku = std::min(ku, K_yellow[k][ch]); }
          else if (!(has_gy & (1u << ch))) { ku = std::min(ku, K_absent[ch]); }
        }
        if (ngreen == 4) ku = std::min(ku, 6);
        else if (ngreen == 3) ku = std::min(ku, 36);
      }
      int blb = lb_hard_size(sz, max_depth - 1, ku);
      if (blb >= INF) { out_stage = 0; return true; }
      if (sz == 1) ex = 1;
      else if (sz == 2) ex = 3;
      else if (sz == 3) { int dg = -1; int r = solve_n3_hard_fast(B.data(), max_depth - 1, dg); if (r >= 0) ex = r; else blb = 6; }
      else if (sz == 4) { int dg = -1; int r = solve_n4_hard_fast(B.data(), max_depth - 1, dg); if (r >= 0) ex = r; else blb = 8; }
      else {
        uint64_t h1 = 0, h2 = 0;
        for (int a : B) { h1 ^= z1[a]; h2 ^= z2[a]; }
        TTValue e;
        if (shared_tt.probe(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), e)) {
          if (e.bound == 1) { ex = e.value; st.tt_exact_hits++; }
          else if (e.bound == 2 && e.value > blb) { blb = e.value; st.tt_lb_hits++; }
        }
      }
      if (ex >= 0) {
        bucket_lbs[i] = ex;
        bucket_exact[i] = 1;
        running += ex;
      } else {
        bucket_lbs[i] = blb;
        bucket_exact[i] = 0;
        running += blb;
        unsolved[nu++] = i;
      }
    }
    if (running >= beta_limit) { out_stage = 0; return true; }

    // Sort unsolved buckets LARGEST-FIRST for LB_2 (biggest buckets yield huge +50..+300 LB gains immediately!)
    std::sort(unsolved, unsolved + nu, [&](int x, int y) {
      return buckets[active_pats[x]].size() > buckets[active_pats[y]].size();
    });

    // Stage 1: Zero-recursion exact LB_2 on all unsolved buckets (largest-first!)
    for (int ui = 0; ui < nu; ++ui) {
      int i = unsolved[ui];
      const auto& B = buckets[active_pats[i]];
      int sz = static_cast<int>(B.size());
      if (sz < 5) continue;
      int target_lb = bucket_lbs[i] + (beta_limit - running);
      int lb2 = compute_bucket_lb2(B, max_depth - 1, root_k_cap, bucket_lbs[i], target_lb, sc);
      if (lb2 > bucket_lbs[i]) {
        running += (lb2 - bucket_lbs[i]);
        bucket_lbs[i] = lb2;
        uint64_t h1 = 0, h2 = 0;
        for (int a : B) { h1 ^= z1[a]; h2 ^= z2[a]; }
        shared_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 2, lb2, -1);
        if (running >= beta_limit) { out_stage = 1; return true; }
      }
    }

    // Stage 2: Exact solve ONLY cheap small buckets (sz <= 30, SMALLEST-FIRST so tiny buckets eat slack in microseconds!)
    SharedTT local_tt(1u << 14);
    for (int ui = nu - 1; ui >= 0; --ui) {
      int i = unsolved[ui];
      const auto& B = buckets[active_pats[i]];
      int sz = static_cast<int>(B.size());
      if (sz > 30) break;
      int old_lb = bucket_lbs[i];
      int rem_other = running - old_lb;
      int child_beta = beta_limit - rem_other;
      if (child_beta <= old_lb) { out_stage = 2; return true; }

      CoreEngine sub = build_fast_subproblem(B, false);
      local_tt.next_gen();
      std::vector<int> all_s(sz);
      std::iota(all_s.begin(), all_s.end(), 0);
      int bg = -1;
      int c = sub.solve_exact(all_s.data(), sz, max_depth - 1, child_beta, std::min(sub.K_max, root_k_cap), local_tt, sc, 0, bg, st);

      uint64_t h1 = 0, h2 = 0;
      for (int a : B) { h1 ^= z1[a]; h2 ^= z2[a]; }
      if (c < child_beta) {
        shared_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 1, c,
                        (bg >= 0) ? sub.local_g_to_global_g[bg] : -1);
        bucket_lbs[i] = c;
        bucket_exact[i] = 1;
        running = rem_other + c;
      } else {
        shared_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 2, child_beta, -1);
        out_stage = 2;
        return true;
      }
      if (running >= beta_limit) { out_stage = 2; return true; }
    }

    out_running_lb = running;
    return false; // Survived Phase 1 -> pass to Phase 2 collaborative multi-core solver!
  }

  // Phase 2 exact solver for a Phase-1 survivor starter using ALL threads collaboratively!
  // Solves remaining buckets SMALLEST-FIRST (tightening slack fast!) and aborts the instant running >= beta_limit!
  int solve_survivor_collaborative(int start_g,
                                   int beta_limit,
                                   int root_k_cap,
                                   ThreadPool& pool,
                                   SharedTT& global_tt,
                                   SharedTT& collab_tt,
                                   std::vector<ThreadScratch>& scratches,
                                   Stats& total_stats) const {
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active_pats;
    for (int a = 0; a < A; ++a) {
      uint8_t p = table_T[static_cast<size_t>(a) * G_pad + start_g];
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) active_pats.push_back(p);
      buckets[p].push_back(a);
    }
    const int nb = static_cast<int>(active_pats.size());
    std::vector<int> bucket_lbs(nb, 0);
    std::vector<int> unsolved;
    int running = A;

    for (int i = 0; i < nb; ++i) {
      const auto& B = buckets[active_pats[i]];
      int sz = static_cast<int>(B.size());
      int ex = -1;
      int blb = lb_hard_size(sz, max_depth - 1, root_k_cap);
      if (sz == 1) ex = 1;
      else if (sz == 2) ex = 3;
      else if (sz == 3) { int dg = -1; int r = solve_n3_hard_fast(B.data(), max_depth - 1, dg); if (r >= 0) ex = r; else blb = 6; }
      else if (sz == 4) { int dg = -1; int r = solve_n4_hard_fast(B.data(), max_depth - 1, dg); if (r >= 0) ex = r; else blb = 8; }
      else {
        uint64_t h1 = 0, h2 = 0;
        for (int a : B) { h1 ^= z1[a]; h2 ^= z2[a]; }
        TTValue e;
        if (global_tt.probe(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), e)) {
          if (e.bound == 1) ex = e.value;
          else if (e.bound == 2 && e.value > blb) blb = e.value;
        }
      }
      if (ex >= 0) { bucket_lbs[i] = ex; running += ex; }
      else { bucket_lbs[i] = blb; running += blb; unsolved.push_back(i); }
    }
    if (running >= beta_limit) return beta_limit;

    // Sort unsolved buckets SMALLEST-FIRST so medium buckets eat remaining slack before giant 00000 buckets!
    std::sort(unsolved.begin(), unsolved.end(), [&](int x, int y) {
      return buckets[active_pats[x]].size() < buckets[active_pats[y]].size();
    });

    for (int i : unsolved) {
      const auto& B = buckets[active_pats[i]];
      int sz = static_cast<int>(B.size());
      int old_lb = bucket_lbs[i];
      int rem_other = running - old_lb;
      int child_beta = beta_limit - rem_other;
      if (child_beta <= old_lb) return beta_limit;

      CoreEngine sub = build_fast_subproblem(B, sz > 140);
      collab_tt.next_gen();
      std::vector<int> all_s(sz);
      std::iota(all_s.begin(), all_s.end(), 0);
      Hash128 h = sub.hash_subset(all_s.data(), sz);
      Stats bst;
      int best = child_beta;
      int child_k_cap = std::min(sub.K_max, root_k_cap);
      int min_qlb = sub.lb_size(sz, max_depth - 1, child_k_cap);
      int early_val = 0, early_g = -1;
      bool done = sub.prepare_candidates(all_s.data(), sz, max_depth - 1, best, child_k_cap, -1, h, collab_tt,
                                         scratches[0], 0, bst, child_k_cap, min_qlb, early_val, early_g);
      int c = child_beta;
      int bg = -1;
      if (done) {
        c = early_val;
        bg = early_g;
      } else {
        CoreEngine::PreparedRoot pr;
        pr.done = false;
        pr.init_best = best;
        pr.child_k_cap = child_k_cap;
        pr.min_qlb = min_qlb;
        pr.cands = scratches[0].cands[0];
        if (pr.cands.size() > 1200) {
          std::vector<int> old_to_global = sub.local_g_to_global_g;
          compress_subproblem_in_place(sub, scratches[0].compress_set);
          scratches[0].ensure_G(G);
          scratches[0].next_pos_gen();
          uint32_t pg = scratches[0].cur_pos_gen;
          for (int lg = 0; lg < sub.G; ++lg) {
            int gg = sub.local_g_to_global_g[lg];
            scratches[0].pos_val[gg] = lg;
            scratches[0].pos_gen[gg] = pg;
          }
          size_t w = 0;
          for (auto cand : pr.cands) {
            int gg = old_to_global[cand.g];
            if (scratches[0].pos_gen[gg] == pg) {
              cand.g = scratches[0].pos_val[gg];
              pr.cands[w++] = cand;
            }
          }
          pr.cands.resize(w);
        }
        int res = sub.solve_prepared_parallel(pr, max_depth - 1, pool, collab_tt, scratches, bg, bst);
        c = (bg >= 0 && res < child_beta) ? res : child_beta;
      }
      total_stats.add(bst);

      uint64_t gh1 = 0, gh2 = 0;
      for (int a : B) { gh1 ^= z1[a]; gh2 ^= z2[a]; }
      if (c < child_beta) {
        global_tt.store(gh1, gh2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 1, c,
                        (bg >= 0) ? sub.local_g_to_global_g[bg] : -1);
        running = rem_other + c;
      } else {
        global_tt.store(gh1, gh2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 2, child_beta, -1);
        return beta_limit;
      }
      if (running >= beta_limit) return beta_limit;
    }
    return running;
  }

  // Fast single-thread survivor refuter for parallel Phase 2a:
  // Solves unsolved buckets with sz <= max_single_sz (largest-first) on 1 thread;
  // returns:
  //   - beta_limit (or >= cur_best) if REFUTED
  //   - exact total (< cur_best) if ALL buckets solved (new global best!)
  //   - -1 if giant buckets (> max_single_sz) remain -> defer to collaborative Phase 2b!
  int solve_survivor_fast(int start_g,
                          std::atomic<int>& best_tot_atomic,
                          int root_k_cap,
                          int max_single_sz,
                          SharedTT& global_tt,
                          SharedTT& local_tt,
                          ThreadScratch& sc,
                          int& out_running_lb,
                          Stats& st) const {
    int beta_limit = best_tot_atomic.load(std::memory_order_relaxed);
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active_pats;
    active_pats.reserve(160);
    for (int a = 0; a < A; ++a) {
      uint8_t p = table_T[static_cast<size_t>(a) * G_pad + start_g];
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) active_pats.push_back(p);
      buckets[p].push_back(a);
    }
    const int nb = static_cast<int>(active_pats.size());
    int bucket_lbs[PATTERNS];
    int unsolved[PATTERNS];
    int nu = 0;
    int running = A;

    for (int i = 0; i < nb; ++i) {
      const auto& B = buckets[active_pats[i]];
      int sz = static_cast<int>(B.size());
      int ex = -1;
      int blb = lb_hard_size(sz, max_depth - 1, root_k_cap);
      if (sz == 1) ex = 1;
      else if (sz == 2) ex = 3;
      else if (sz == 3) { int dg = -1; int r = solve_n3_hard_fast(B.data(), max_depth - 1, dg); if (r >= 0) ex = r; else blb = 6; }
      else if (sz == 4) { int dg = -1; int r = solve_n4_hard_fast(B.data(), max_depth - 1, dg); if (r >= 0) ex = r; else blb = 8; }
      else {
        uint64_t h1 = 0, h2 = 0;
        for (int a : B) { h1 ^= z1[a]; h2 ^= z2[a]; }
        TTValue e;
        if (global_tt.probe(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), e)) {
          if (e.bound == 1) ex = e.value;
          else if (e.bound == 2 && e.value > blb) blb = e.value;
        }
      }
      if (ex >= 0) { bucket_lbs[i] = ex; running += ex; }
      else { bucket_lbs[i] = blb; running += blb; unsolved[nu++] = i; }
    }
    if (running >= beta_limit) return beta_limit;

    // Sort unsolved buckets SMALLEST-FIRST so cheap 31..65 buckets eat slack in microseconds before 70..105 buckets!
    std::sort(unsolved, unsolved + nu, [&](int x, int y) {
      return buckets[active_pats[x]].size() < buckets[active_pats[y]].size();
    });

    bool has_giant = false;
    for (int ui = 0; ui < nu; ++ui) {
      beta_limit = best_tot_atomic.load(std::memory_order_relaxed);
      if (running >= beta_limit) return beta_limit;
      int i = unsolved[ui];
      const auto& B = buckets[active_pats[i]];
      int sz = static_cast<int>(B.size());
      if (sz > max_single_sz) {
        has_giant = true;
        continue;
      }
      int old_lb = bucket_lbs[i];

      uint64_t gh1 = 0, gh2 = 0;
      for (int a : B) { gh1 ^= z1[a]; gh2 ^= z2[a]; }
      TTValue e;
      if (global_tt.probe(gh1, gh2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), e)) {
        if (e.bound == 1) {
          running += (e.value - old_lb);
          if (running >= beta_limit) return beta_limit;
          continue;
        } else if (e.bound == 2 && e.value > old_lb) {
          running += (e.value - old_lb);
          old_lb = e.value;
          bucket_lbs[i] = e.value;
          if (running >= beta_limit) return beta_limit;
        }
      }

      int rem_other = running - old_lb;
      int child_beta = beta_limit - rem_other;
      if (child_beta <= old_lb) return beta_limit;

      CoreEngine sub = build_fast_subproblem(B, false);
      local_tt.next_gen();
      std::vector<int> all_s(sz);
      std::iota(all_s.begin(), all_s.end(), 0);
      int bg = -1;
      int c = child_beta;
      if (sz >= 50) {
        Hash128 h = sub.hash_subset(all_s.data(), sz);
        int best = child_beta;
        int ck = std::min(sub.K_max, root_k_cap);
        int min_qlb = sub.lb_size(sz, max_depth - 1, ck);
        int ev = 0, eg = -1;
        bool done = sub.prepare_candidates(all_s.data(), sz, max_depth - 1, best, ck, -1, h, local_tt, sc, 0, st, ck, min_qlb, ev, eg);
        if (done) {
          c = ev;
          bg = eg;
        } else if (sc.cands[0].size() > 1200) {
          // Hard trapped bucket: defer to collaborative 10-thread + compression Phase 2b!
          if (min_qlb > old_lb) {
            global_tt.store(gh1, gh2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 2, min_qlb, -1);
            running += (min_qlb - old_lb);
            bucket_lbs[i] = min_qlb;
            if (running >= beta_limit) return beta_limit;
          }
          has_giant = true;
          continue;
        } else {
          int exact_floor = std::max(min_qlb, 2 * sz);
          int bc[PATTERNS]; std::memset(bc, 0, sizeof(bc));
          uint8_t ap[PATTERNS]; int bo[PATTERNS], bw[PATTERNS], bl[PATTERNS], ord[PATTERNS];
          auto cands_copy = sc.cands[0];
          for (const auto& cand : cands_copy) {
            if (cand.lb >= best) continue;
            int r = sub.eval_candidate(all_s.data(), sz, max_depth - 1, cand.g, best, ck, local_tt, sc, 0, st,
                                       bc, ap, bo, bw, bl, ord, nullptr, false, nullptr);
            if (r < best) {
              best = r;
              bg = cand.g;
              if (best <= exact_floor) break;
            }
          }
          c = (bg >= 0 && best < child_beta) ? best : child_beta;
        }
      } else {
        c = sub.solve_exact(all_s.data(), sz, max_depth - 1, child_beta, std::min(sub.K_max, root_k_cap), local_tt, sc, 0, bg, st);
      }

      if (c < child_beta) {
        global_tt.store(gh1, gh2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 1, c,
                        (bg >= 0) ? sub.local_g_to_global_g[bg] : -1);
        running = rem_other + c;
      } else {
        global_tt.store(gh1, gh2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 2, child_beta, -1);
        return beta_limit;
      }
      if (running >= best_tot_atomic.load(std::memory_order_relaxed)) return beta_limit;
    }
    out_running_lb = running;
    return has_giant ? -1 : running;
  }

#if HAS_NEON
  static inline void csa128(uint8x16_t& h, uint8x16_t& l, uint8x16_t a, uint8x16_t b, uint8x16_t c) {
    uint8x16_t u = veorq_u8(a, b);
    h = vorrq_u8(vandq_u8(a, b), vandq_u8(u, c));
    l = veorq_u8(u, c);
  }

  static inline void vpopcount_128(const uint8x16_t* vecs, int cnt, uint8x16_t out[8]) {
    uint8x16_t ones = vdupq_n_u8(0), twos = vdupq_n_u8(0), fours = vdupq_n_u8(0),
               eights = vdupq_n_u8(0), sixteens = vdupq_n_u8(0), t32 = vdupq_n_u8(0),
               t64 = vdupq_n_u8(0), t128 = vdupq_n_u8(0);
    auto add_bit = [](uint8x16_t& acc, uint8x16_t& carry, uint8x16_t x) {
      carry = vandq_u8(acc, x);
      acc = veorq_u8(acc, x);
    };
    int i = 0;
    for (; i + 8 <= cnt; i += 8) {
      uint8x16_t c2a, c2b, c2c, c2d, c4a, c4b, c8;
      csa128(c2a, ones, ones, vecs[i], vecs[i + 1]);
      csa128(c2b, ones, ones, vecs[i + 2], vecs[i + 3]);
      csa128(c4a, twos, twos, c2a, c2b);
      csa128(c2c, ones, ones, vecs[i + 4], vecs[i + 5]);
      csa128(c2d, ones, ones, vecs[i + 6], vecs[i + 7]);
      csa128(c4b, twos, twos, c2c, c2d);
      csa128(c8, fours, fours, c4a, c4b);
      uint8x16_t c16, c32, c64, c128;
      add_bit(eights, c16, c8);
      add_bit(sixteens, c32, c16);
      add_bit(t32, c64, c32);
      add_bit(t64, c128, c64);
      t128 = veorq_u8(t128, c128);
    }
    for (; i < cnt; ++i) {
      uint8x16_t c = vecs[i], nc;
      add_bit(ones, nc, c); c = nc;
      add_bit(twos, nc, c); c = nc;
      add_bit(fours, nc, c); c = nc;
      add_bit(eights, nc, c); c = nc;
      add_bit(sixteens, nc, c); c = nc;
      add_bit(t32, nc, c); c = nc;
      add_bit(t64, nc, c); c = nc;
      t128 = veorq_u8(t128, c);
    }
    out[0] = ones; out[1] = twos; out[2] = fours; out[3] = eights;
    out[4] = sixteens; out[5] = t32; out[6] = t64; out[7] = t128;
  }

  static inline void vpopcount_128_strided(const uint8x16_t (*seen)[8], int r, int cnt, uint8x16_t out[8]) {
    uint8x16_t ones = vdupq_n_u8(0), twos = vdupq_n_u8(0), fours = vdupq_n_u8(0),
               eights = vdupq_n_u8(0), sixteens = vdupq_n_u8(0), t32 = vdupq_n_u8(0),
               t64 = vdupq_n_u8(0), t128 = vdupq_n_u8(0);
    auto add_bit = [](uint8x16_t& acc, uint8x16_t& carry, uint8x16_t x) {
      carry = vandq_u8(acc, x);
      acc = veorq_u8(acc, x);
    };
    int i = 0;
    for (; i + 8 <= cnt; i += 8) {
      uint8x16_t c2a, c2b, c2c, c2d, c4a, c4b, c8;
      csa128(c2a, ones, ones, seen[i][r], seen[i + 1][r]);
      csa128(c2b, ones, ones, seen[i + 2][r], seen[i + 3][r]);
      csa128(c4a, twos, twos, c2a, c2b);
      csa128(c2c, ones, ones, seen[i + 4][r], seen[i + 5][r]);
      csa128(c2d, ones, ones, seen[i + 6][r], seen[i + 7][r]);
      csa128(c4b, twos, twos, c2c, c2d);
      csa128(c8, fours, fours, c4a, c4b);
      uint8x16_t c16, c32, c64, c128;
      add_bit(eights, c16, c8);
      add_bit(sixteens, c32, c16);
      add_bit(t32, c64, c32);
      add_bit(t64, c128, c64);
      t128 = veorq_u8(t128, c128);
    }
    for (; i < cnt; ++i) {
      uint8x16_t c = seen[i][r], nc;
      add_bit(ones, nc, c); c = nc;
      add_bit(twos, nc, c); c = nc;
      add_bit(fours, nc, c); c = nc;
      add_bit(eights, nc, c); c = nc;
      add_bit(sixteens, nc, c); c = nc;
      add_bit(t32, nc, c); c = nc;
      add_bit(t64, nc, c); c = nc;
      t128 = veorq_u8(t128, c);
    }
    out[0] = ones; out[1] = twos; out[2] = fours; out[3] = eights;
    out[4] = sixteens; out[5] = t32; out[6] = t64; out[7] = t128;
  }

  static inline void vmax_bitsliced_128_ans(uint8x16_t best[8], uint8x16_t& best_ans,
                                            const uint8x16_t cur[8], uint8x16_t is_ans) {
    uint8x16_t gt = vdupq_n_u8(0);
    uint8x16_t eq = vdupq_n_u8(0xFF);
    for (int b = 7; b >= 0; --b) {
      gt = vorrq_u8(gt, vandq_u8(eq, vbicq_u8(cur[b], best[b])));
      eq = vbicq_u8(eq, veorq_u8(cur[b], best[b]));
    }
    for (int b = 0; b < 8; ++b) {
      best[b] = vbslq_u8(gt, cur[b], best[b]);
    }
    best_ans = vbslq_u8(gt, is_ans, vorrq_u8(best_ans, vandq_u8(eq, is_ans)));
  }

  static inline int unpack_min_128(const uint8x16_t best[8], uint8x16_t best_ans,
                                   int n_valid, uint8_t out_k[128], uint8_t out_ans[128]) {
    alignas(16) uint8_t bp[8][16], ba[16];
    for (int b = 0; b < 8; ++b) vst1q_u8(bp[b], best[b]);
    vst1q_u8(ba, best_ans);
    int mn = 255;
    for (int k = 0; k < n_valid; ++k) {
      int byte = k >> 3, bit = k & 7;
      int val = 0;
      for (int b = 0; b < 8; ++b) val |= ((bp[b][byte] >> bit) & 1) << b;
      out_k[k] = static_cast<uint8_t>(val);
      out_ans[k] = static_cast<uint8_t>((ba[byte] >> bit) & 1);
      if (val < mn) mn = val;
    }
    return mn;
  }
#endif

  // Compute 100% EXACT (local_k, has_ans_at_k) for a batch of buckets simultaneously using
  // 1024-bucket (8x128) bit-sliced NEON CSA vertical popcount + dp_sorted early-break!
  void compute_batch_local_k(const std::vector<std::vector<int>>& buckets,
                             ThreadPool& pool,
                             std::vector<uint8_t>& out_k,
                             std::vector<uint8_t>& out_ans) const {
    const int NB = static_cast<int>(buckets.size());
    out_k.assign(NB, 0);
    out_ans.assign(NB, 0);
    if (NB == 0) return;

    std::vector<int> ord(NB);
    std::iota(ord.begin(), ord.end(), 0);
    std::sort(ord.begin(), ord.end(), [&](int x, int y) { return buckets[x].size() > buckets[y].size(); });

    const uint8_t* T_col = table_T_dp_col.get();
#if HAS_NEON
    const uint16_t* g_ans = grp_ans.get();
    const uint16_t* g_off = grp_off.get();
    int step = 1024;
    if (NB < pool.size() * 1024) {
      step = std::max(128, ((NB + pool.size() - 1) / pool.size() + 127) & ~127);
      if (step > 1024) step = 1024;
    }
    int n_batches = (NB + step - 1) / step;
    std::atomic<int> next_b{0};
    pool.run([&](int) {
      std::vector<uint8x16_t> mem(static_cast<size_t>(A) * 8);
      // 128-byte aligned cache-line layout: seen[p][0..7] is ONE single Apple Silicon cache line!
      alignas(128) uint8x16_t seen[PATTERNS][8];
      while (true) {
        int bidx = next_b.fetch_add(1, std::memory_order_relaxed);
        if (bidx >= n_batches) break;
        int b0 = bidx * step;
        int bcnt = std::min(step, NB - b0);
        int nregs = (bcnt + 127) / 128;
        std::memset(mem.data(), 0, sizeof(uint8x16_t) * static_cast<size_t>(A) * nregs);
        for (int k = 0; k < bcnt; ++k) {
          int r = k >> 7;
          int byte = (k & 127) >> 3;
          uint8_t mask = static_cast<uint8_t>(1u << (k & 7));
          for (int a : buckets[ord[b0 + k]]) {
            reinterpret_cast<uint8_t*>(&mem[static_cast<size_t>(a) * nregs + r])[byte] |= mask;
          }
        }

        uint8x16_t best[8][8];
        uint8x16_t best_ans[8];
        for (int r = 0; r < nregs; ++r) {
          best_ans[r] = vdupq_n_u8(0);
          for (int b = 0; b < 8; ++b) best[r][b] = vdupq_n_u8(0);
        }

        int reg_min_k[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        uint8x16_t zero = vdupq_n_u8(0);
        const uint8x16_t* mem_ptr = mem.data();
        for (int pos = 0; pos < G; ++pos) {
          int dp_lim = static_cast<int>(dp_sorted[pos]);
          int max_needed_r = -1;
          for (int r = 0; r < nregs; ++r) {
            if (dp_lim >= reg_min_k[r]) max_needed_r = r;
          }
          if (max_needed_r < 0) break;
          int nr = max_needed_r + 1;
          const uint16_t* off = &g_off[static_cast<size_t>(pos) * 244];
          const uint16_t* ga = &g_ans[static_cast<size_t>(pos) * A];

          // Pattern-grouped register-only OR accumulation (ZERO scatter-writes to seen, ZERO memset(seen)!)
          if (nregs == 8 && nr > 4) {
            for (int p = 0; p < dp_lim; ++p) {
              int i0 = off[p], i1 = off[p + 1];
              const uint8x16_t* m0 = &mem_ptr[static_cast<size_t>(ga[i0]) * 8];
              uint8x16_t s0 = m0[0], s1 = m0[1], s2 = m0[2], s3 = m0[3],
                         s4 = m0[4], s5 = m0[5], s6 = m0[6], s7 = m0[7];
              for (int i = i0 + 1; i < i1; ++i) {
                const uint8x16_t* m = &mem_ptr[static_cast<size_t>(ga[i]) * 8];
                s0 = vorrq_u8(s0, m[0]); s1 = vorrq_u8(s1, m[1]);
                s2 = vorrq_u8(s2, m[2]); s3 = vorrq_u8(s3, m[3]);
                s4 = vorrq_u8(s4, m[4]); s5 = vorrq_u8(s5, m[5]);
                s6 = vorrq_u8(s6, m[6]); s7 = vorrq_u8(s7, m[7]);
              }
              seen[p][0] = s0; seen[p][1] = s1; seen[p][2] = s2; seen[p][3] = s3;
              seen[p][4] = s4; seen[p][5] = s5; seen[p][6] = s6; seen[p][7] = s7;
            }
          } else if (nr <= 4 && nregs >= 4) {
            for (int p = 0; p < dp_lim; ++p) {
              int i0 = off[p], i1 = off[p + 1];
              const uint8x16_t* m0 = &mem_ptr[static_cast<size_t>(ga[i0]) * nregs];
              uint8x16_t s0 = m0[0], s1 = m0[1], s2 = m0[2], s3 = m0[3];
              for (int i = i0 + 1; i < i1; ++i) {
                const uint8x16_t* m = &mem_ptr[static_cast<size_t>(ga[i]) * nregs];
                s0 = vorrq_u8(s0, m[0]); s1 = vorrq_u8(s1, m[1]);
                s2 = vorrq_u8(s2, m[2]); s3 = vorrq_u8(s3, m[3]);
              }
              seen[p][0] = s0; seen[p][1] = s1; seen[p][2] = s2; seen[p][3] = s3;
            }
          } else if (nregs == 1) {
            for (int p = 0; p < dp_lim; ++p) {
              int i0 = off[p], i1 = off[p + 1];
              uint8x16_t s0 = mem_ptr[ga[i0]];
              for (int i = i0 + 1; i < i1; ++i) s0 = vorrq_u8(s0, mem_ptr[ga[i]]);
              seen[p][0] = s0;
            }
          } else {
            for (int p = 0; p < dp_lim; ++p) {
              int i0 = off[p], i1 = off[p + 1];
              const uint8x16_t* m0 = &mem_ptr[static_cast<size_t>(ga[i0]) * nregs];
              for (int r = 0; r < nr; ++r) seen[p][r] = m0[r];
              for (int i = i0 + 1; i < i1; ++i) {
                const uint8x16_t* m = &mem_ptr[static_cast<size_t>(ga[i]) * nregs];
                for (int r = 0; r < nr; ++r) seen[p][r] = vorrq_u8(seen[p][r], m[r]);
              }
            }
          }
          int aidx = dp_ans_idx[pos];
          uint8x16_t cur[8];
          for (int r = 0; r < nr; ++r) {
            if (dp_lim >= reg_min_k[r]) {
              vpopcount_128_strided(seen, r, dp_lim, cur);
              uint8x16_t is_a = (aidx >= 0) ? mem_ptr[static_cast<size_t>(aidx) * nregs + r] : zero;
              vmax_bitsliced_128_ans(best[r], best_ans[r], cur, is_a);
            }
          }
          if ((pos & 63) == 63) {
            uint8_t tk[128], ta[128];
            for (int r = 0; r < nr; ++r) {
              int cnt_r = std::min(128, bcnt - r * 128);
              reg_min_k[r] = unpack_min_128(best[r], best_ans[r], cnt_r, tk, ta);
            }
          }
        }
        uint8_t tk[128], ta[128];
        for (int r = 0; r < nregs; ++r) {
          int cnt_r = std::min(128, bcnt - r * 128);
          unpack_min_128(best[r], best_ans[r], cnt_r, tk, ta);
          for (int k = 0; k < cnt_r; ++k) {
            out_k[ord[b0 + r * 128 + k]] = tk[k];
            out_ans[ord[b0 + r * 128 + k]] = ta[k];
          }
        }
      }
    });
    (void)T_col;
#else
    std::atomic<int> next_i{0};
    pool.run([&](int) {
      std::vector<uint8_t> in_B(A, 0);
      while (true) {
        int idx = next_i.fetch_add(1, std::memory_order_relaxed);
        if (idx >= NB) break;
        const auto& B = buckets[ord[idx]];
        for (int a : B) in_B[a] = 1;
        int lk = 0;
        bool ha = false;
        uint64_t seen[4];
        for (int pos = 0; pos < G; ++pos) {
          if (static_cast<int>(dp_sorted[pos]) < lk || (static_cast<int>(dp_sorted[pos]) == lk && ha)) break;
          seen[0] = seen[1] = seen[2] = seen[3] = 0;
          const uint8_t* col = &T_col[static_cast<size_t>(pos) * A];
          for (int a : B) { uint8_t p = col[a]; seen[p >> 6] |= 1ULL << (p & 63); }
          int dp = __builtin_popcountll(seen[0]) + __builtin_popcountll(seen[1]) +
                   __builtin_popcountll(seen[2]) + __builtin_popcountll(seen[3]);
          int aidx = dp_ans_idx[pos];
          bool is_a = (aidx >= 0 && in_B[aidx] != 0);
          if (dp > lk) { lk = dp; ha = is_a; }
          else if (dp == lk && is_a) ha = true;
        }
        for (int a : B) in_B[a] = 0;
        out_k[ord[idx]] = static_cast<uint8_t>(lk);
        out_ans[ord[idx]] = ha ? 1 : 0;
      }
    });
#endif
  }

  // Fast Pass-2 histogram LB for giant buckets (sz > 160) given exact (local_k, has_ans_at_k)!
  // 100% sound; exits in microseconds whenever any high-dp guess has all sub-buckets <= local_k.
  int compute_giant_hist_lb2(const std::vector<int>& B,
                             int d_rem,
                             int local_k,
                             int has_ans_at_k,
                             ThreadScratch& sc) const {
    const int n = static_cast<int>(B.size());
    int floor_lb = 3 * n - local_k - has_ans_at_k;
    if (n <= local_k || d_rem <= 2) return (d_rem == 2 && n > local_k) ? INF : floor_lb;

    sc.ensure_A(A);
    uint8_t* in_B = sc.in_B.data();
    for (int a : B) in_B[a] = 1;

    int best_lb = INF;
    int cnts[PATTERNS];
    uint8_t ap[PATTERNS];
    std::memset(cnts, 0, sizeof(cnts));
    const uint8_t* T_dp = table_T_dp.get();

    auto eval_pos = [&](int pos) {
      int np = 0;
      for (int a : B) {
        uint8_t p = T_dp[static_cast<size_t>(a) * G_pad + pos];
        if (p == ALL_GREEN) continue;
        if (cnts[p] == 0) ap[np++] = p;
        cnts[p]++;
      }
      if (np == 1 && cnts[ap[0]] == n) {
        cnts[ap[0]] = 0;
        return;
      }
      int lb = n;
      bool ok = true;
      for (int k = 0; k < np; ++k) {
        int sz = cnts[ap[k]];
        cnts[ap[k]] = 0;
        int blb = lb_hard_size(sz, d_rem - 1, local_k);
        if (blb >= INF) ok = false;
        lb += blb;
      }
      if (ok && lb < best_lb) best_lb = lb;
    };

    // Quick seed with top 16 highest-dp guesses (most giant buckets hit floor_lb or near-tight best_lb immediately!)
    for (int pos = 0; pos < std::min(G, 16); ++pos) {
      eval_pos(pos);
      if (best_lb <= floor_lb) {
        for (int a : B) in_B[a] = 0;
        return floor_lb;
      }
    }

    // Check remaining guesses while 3*n - 1 - dp_sorted[pos] < best_lb
    const uint8_t* T_col = table_T_dp_col.get();
    uint64_t seen[4];
    for (int pos = 16; pos < G; ++pos) {
      if (3 * n - 1 - static_cast<int>(dp_sorted[pos]) >= best_lb) break;
      seen[0] = seen[1] = seen[2] = seen[3] = 0;
      const uint8_t* col = &T_col[static_cast<size_t>(pos) * A];
      for (int a : B) { uint8_t p = col[a]; seen[p >> 6] |= 1ULL << (p & 63); }
      int dp = __builtin_popcountll(seen[0]) + __builtin_popcountll(seen[1]) +
               __builtin_popcountll(seen[2]) + __builtin_popcountll(seen[3]);
      if (dp <= 1) continue;
      int aidx = dp_ans_idx[pos];
      int ab = (aidx >= 0 && in_B[aidx] != 0) ? 1 : 0;
      if (3 * n - ab - dp >= best_lb) continue;
      eval_pos(pos);
      if (best_lb <= floor_lb) {
        for (int a : B) in_B[a] = 0;
        return floor_lb;
      }
    }

    for (int a : B) in_B[a] = 0;
    return std::max(floor_lb, best_lb);
  }

  int init_dp_order(ThreadPool& pool) {
    std::vector<uint8_t> dp_all(G, 0);
    int chunk = ((G + pool.size() - 1) / pool.size() + 63) & ~63;
    pool.run([&](int tid) {
      int g_begin = tid * chunk;
      int g_end = std::min(G, g_begin + chunk);
      constexpr int TILE = 64;
      uint64_t seen[TILE][4];
      for (int g0 = g_begin; g0 < g_end; g0 += TILE) {
        int cnt = std::min(TILE, g_end - g0);
        std::memset(seen, 0, sizeof(uint64_t) * 4 * cnt);
        for (int a = 0; a < A; ++a) {
          const uint8_t* row = &table_T[static_cast<size_t>(a) * G_pad + g0];
          for (int j = 0; j < cnt; ++j) {
            uint8_t p = row[j];
            seen[j][p >> 6] |= 1ULL << (p & 63);
          }
        }
        for (int j = 0; j < cnt; ++j) {
          int d = __builtin_popcountll(seen[j][0]) + __builtin_popcountll(seen[j][1]) +
                  __builtin_popcountll(seen[j][2]) + __builtin_popcountll(seen[j][3]);
          dp_all[g0 + j] = static_cast<uint8_t>(d);
        }
      }
    });
    dp_order.resize(G);
    std::iota(dp_order.begin(), dp_order.end(), 0);
    std::sort(dp_order.begin(), dp_order.end(), [&](int x, int y) {
      if (dp_all[x] != dp_all[y]) return dp_all[x] > dp_all[y];
      return x < y;
    });
    dp_sorted.resize(G);
    dp_ans_idx.resize(G);
    dp_chars.resize(G);
    dp_dup_mask.resize(G);
    for (int pos = 0; pos < G; ++pos) {
      int g = dp_order[pos];
      dp_sorted[pos] = dp_all[g];
      dp_ans_idx[pos] = guess_to_ans[g];
      uint8_t dm = 0;
      for (int i = 0; i < 5; ++i) {
        uint8_t ch = word_chars[g].c[i];
        dp_chars[pos][i] = ch;
        if (word_chars[g].cnt[ch] > 1) dm |= static_cast<uint8_t>(1u << i);
      }
      dp_dup_mask[pos] = dm;
    }
    table_T_dp = std::make_unique<uint8_t[]>(static_cast<size_t>(A) * G_pad);
    table_T_dp_col = std::make_unique<uint8_t[]>(static_cast<size_t>(G) * A);
    grp_ans = std::make_unique<uint16_t[]>(static_cast<size_t>(G) * A);
    grp_off = std::make_unique<uint16_t[]>(static_cast<size_t>(G) * 244);
    int achunk = (A + pool.size() - 1) / pool.size();
    pool.run([&](int tid) {
      int a0 = tid * achunk;
      int a1 = std::min(A, a0 + achunk);
      for (int a = a0; a < a1; ++a) {
        const uint8_t* src = &table_T[static_cast<size_t>(a) * G_pad];
        uint8_t* dst = &table_T_dp[static_cast<size_t>(a) * G_pad];
        for (int pos = 0; pos < G; ++pos) dst[pos] = src[dp_order[pos]];
      }
    });
    // Build column-major remapped table_T_dp_col + pattern-grouped grp_ans/grp_off in parallel (~12 ms!)
    int pchunk = (G + pool.size() - 1) / pool.size();
    pool.run([&](int tid) {
      int p0 = tid * pchunk;
      int p1 = std::min(G, p0 + pchunk);
      int16_t remap[PATTERNS];
      int cnt[PATTERNS], wr[PATTERNS];
      for (int pos = p0; pos < p1; ++pos) {
        int g = dp_order[pos];
        uint8_t* dst = &table_T_dp_col[static_cast<size_t>(pos) * A];
        std::memset(remap, -1, sizeof(remap));
        int nxt = 0;
        for (int a = 0; a < A; ++a) {
          uint8_t p = table_T[static_cast<size_t>(a) * G_pad + g];
          if (remap[p] < 0) { remap[p] = static_cast<int16_t>(nxt); cnt[nxt] = 0; nxt++; }
          uint8_t rp = static_cast<uint8_t>(remap[p]);
          dst[a] = rp;
          cnt[rp]++;
        }
        uint16_t* off = &grp_off[static_cast<size_t>(pos) * 244];
        int acc = 0;
        for (int k = 0; k < nxt; ++k) { off[k] = static_cast<uint16_t>(acc); wr[k] = acc; acc += cnt[k]; }
        off[nxt] = static_cast<uint16_t>(acc);
        uint16_t* ga = &grp_ans[static_cast<size_t>(pos) * A];
        for (int a = 0; a < A; ++a) ga[wr[dst[a]]++] = static_cast<uint16_t>(a);
      }
    });

    // Precompute exact K_atomic2 (1-letter + all 325 absent2 + 364 top-14 absent3 + green/yellow+absent top-12)
    // using our 1024-bucket bit-sliced NEON batch kernel (~75 ms -> refutes >6,100 starters in O(1) Stage 0!)
    std::vector<uint32_t> ans_mask(A, 0);
    int lfreq[26] = {0};
    for (int a = 0; a < A; ++a) {
      const WordChars& wc = word_chars[ans_to_guess[a]];
      uint32_t m = 0;
      for (int i = 0; i < 5; ++i) m |= 1u << wc.c[i];
      ans_mask[a] = m;
      for (int c = 0; c < 26; ++c) if (m & (1u << c)) lfreq[c]++;
    }
    int top_l[26];
    std::iota(top_l, top_l + 26, 0);
    std::sort(top_l, top_l + 26, [&](int x, int y) { return lfreq[x] > lfreq[y]; });
    for (int i = 0; i < 26; ++i) letter_rank[top_l[i]] = i;

    std::vector<std::vector<int>> sets;
    sets.reserve(4100);
    int idx_abs[26], idx_gr[5][26], idx_yl[5][26], idx_abs2[26][26];
    int idx_abs3[14][14][14], idx_gr_abs[5][26][12], idx_yl_abs[5][26][12];
    std::memset(idx_abs2, -1, sizeof(idx_abs2));
    std::memset(idx_abs3, -1, sizeof(idx_abs3));
    std::memset(idx_gr_abs, -1, sizeof(idx_gr_abs));
    std::memset(idx_yl_abs, -1, sizeof(idx_yl_abs));

    for (int c = 0; c < 26; ++c) {
      idx_abs[c] = static_cast<int>(sets.size());
      std::vector<int> s;
      for (int a = 0; a < A; ++a) if (!(ans_mask[a] & (1u << c))) s.push_back(a);
      sets.push_back(std::move(s));
    }
    for (int i = 0; i < 5; ++i) for (int c = 0; c < 26; ++c) {
      idx_gr[i][c] = static_cast<int>(sets.size());
      std::vector<int> s;
      for (int a = 0; a < A; ++a) if (word_chars[ans_to_guess[a]].c[i] == c) s.push_back(a);
      sets.push_back(std::move(s));
    }
    for (int i = 0; i < 5; ++i) for (int c = 0; c < 26; ++c) {
      idx_yl[i][c] = static_cast<int>(sets.size());
      std::vector<int> s;
      for (int a = 0; a < A; ++a) if (word_chars[ans_to_guess[a]].c[i] != c && (ans_mask[a] & (1u << c))) s.push_back(a);
      sets.push_back(std::move(s));
    }
    for (int c1 = 0; c1 < 26; ++c1) for (int c2 = c1 + 1; c2 < 26; ++c2) {
      idx_abs2[c1][c2] = idx_abs2[c2][c1] = static_cast<int>(sets.size());
      uint32_t m = (1u << c1) | (1u << c2);
      std::vector<int> s;
      for (int a = 0; a < A; ++a) if (!(ans_mask[a] & m)) s.push_back(a);
      sets.push_back(std::move(s));
    }
    for (int r1 = 0; r1 < 14; ++r1) for (int r2 = r1 + 1; r2 < 14; ++r2) for (int r3 = r2 + 1; r3 < 14; ++r3) {
      idx_abs3[r1][r2][r3] = static_cast<int>(sets.size());
      uint32_t m = (1u << top_l[r1]) | (1u << top_l[r2]) | (1u << top_l[r3]);
      std::vector<int> s;
      for (int a = 0; a < A; ++a) if (!(ans_mask[a] & m)) s.push_back(a);
      sets.push_back(std::move(s));
    }
    for (int i = 0; i < 5; ++i) for (int c = 0; c < 26; ++c) for (int r = 0; r < 12; ++r) {
      int ac = top_l[r];
      if (ac == c) continue;
      idx_gr_abs[i][c][r] = static_cast<int>(sets.size());
      std::vector<int> s;
      for (int a = 0; a < A; ++a) if (word_chars[ans_to_guess[a]].c[i] == c && !(ans_mask[a] & (1u << ac))) s.push_back(a);
      sets.push_back(std::move(s));
      idx_yl_abs[i][c][r] = static_cast<int>(sets.size());
      std::vector<int> s2;
      for (int a = 0; a < A; ++a) if (word_chars[ans_to_guess[a]].c[i] != c && (ans_mask[a] & (1u << c)) && !(ans_mask[a] & (1u << ac))) s2.push_back(a);
      sets.push_back(std::move(s2));
    }

    std::vector<uint8_t> k_atoms, k_atoms_ans;
    compute_batch_local_k(sets, pool, k_atoms, k_atoms_ans);
    for (int c = 0; c < 26; ++c) {
      K_absent[c] = k_atoms[idx_abs[c]];
      for (int i = 0; i < 5; ++i) {
        K_green[i][c] = k_atoms[idx_gr[i][c]];
        K_yellow[i][c] = k_atoms[idx_yl[i][c]];
      }
    }
    for (int c1 = 0; c1 < 26; ++c1) {
      K_absent2[c1][c1] = K_absent[c1];
      for (int c2 = c1 + 1; c2 < 26; ++c2) {
        K_absent2[c1][c2] = K_absent2[c2][c1] = k_atoms[idx_abs2[c1][c2]];
      }
    }
    for (int r1 = 0; r1 < 14; ++r1)
      for (int r2 = r1 + 1; r2 < 14; ++r2)
        for (int r3 = r2 + 1; r3 < 14; ++r3)
          K_absent3[r1][r2][r3] = k_atoms[idx_abs3[r1][r2][r3]];
    for (int i = 0; i < 5; ++i)
      for (int c = 0; c < 26; ++c)
        for (int r = 0; r < 12; ++r) {
          K_gr_abs[i][c][r] = (idx_gr_abs[i][c][r] >= 0) ? k_atoms[idx_gr_abs[i][c][r]] : dp_sorted[0];
          K_yl_abs[i][c][r] = (idx_yl_abs[i][c][r] >= 0) ? k_atoms[idx_yl_abs[i][c][r]] : dp_sorted[0];
        }
    has_K_atomic = true;
    return static_cast<int>(dp_sorted[0]);
  }
  // =========================================================================
  // EXACT HARD MODE SOLVER (100% sound; TT keyed by hash(S) ^ hash(allowed))
  // =========================================================================
  std::vector<int> filter_hard(const std::vector<int>& allowed, int g, uint8_t pat) const {
    if (pat == 0) return allowed;
    HardConstraint hc = HardConstraint::from(word_chars[g].c, pat);
    std::vector<int> out;
    out.reserve(allowed.size() / 3 + 16);
    for (int ag : allowed) {
      if (matches_hard(word_chars[ag], hc)) out.push_back(ag);
    }
    return out;
  }

  // Returns false when pat==0 (allowed & hash unchanged — caller reuses allowed/ah1/ah2 directly!).
  bool filter_hard_hash(const std::vector<int>& allowed, int g, uint8_t pat,
                        std::vector<int>& out, uint64_t& oh1, uint64_t& oh2) const {
    if (pat == 0) return false;
    HardConstraint hc = HardConstraint::from(word_chars[g].c, pat);
    out.clear();
    out.reserve(allowed.size() / 3 + 16);
    uint64_t h1 = 0, h2 = 0;
    for (int ag : allowed) {
      if (matches_hard(word_chars[ag], hc)) {
        out.push_back(ag);
        h1 ^= gz1[ag];
        h2 ^= gz2[ag];
      }
    }
    oh1 = h1;
    oh2 = h2;
    return true;
  }

  inline void hash_allowed_vec(const std::vector<int>& allowed, uint64_t& h1, uint64_t& h2) const {
    h1 = 0; h2 = 0;
    for (int g : allowed) { h1 ^= gz1[g]; h2 ^= gz2[g]; }
  }

  inline Hash128 hash_hard_state_fast(const int* S, int n, uint64_t ah1, uint64_t ah2) const {
    uint64_t h1 = ah1, h2 = ah2;
    for (int i = 0; i < n; ++i) { h1 ^= z1[S[i]]; h2 ^= z2[S[i]]; }
    return {h1, h2};
  }

  inline Hash128 hash_hard_state(const int* S, int n, const std::vector<int>& allowed) const {
    uint64_t ah1 = 0, ah2 = 0;
    hash_allowed_vec(allowed, ah1, ah2);
    return hash_hard_state_fast(S, n, ah1, ah2);
  }

  static inline int hard_k_cap_from_gm(uint8_t gm) {
    static constexpr int CAPS[6] = {238, 81, 27, 7, 2, 1};
    return CAPS[__builtin_popcount(gm)];
  }

  // 100%-sound 1-ply Hard Mode lower bound on (B, allowed, green_mask, d) using 64-wide tiled scan
  // and exact 4-green cost/infeasibility! Returns INF if provably infeasible in d guesses!
  int lb_hard_1ply(const std::vector<int>& B,
                   const std::vector<int>& allowed,
                   uint8_t green_mask,
                   int d,
                   int k_cap) const {
    const int n = static_cast<int>(B.size());
    if (n <= 0) return 0;
    if (d <= 0) return INF;
    if (n == 1) return 1;
    if (d == 1) return INF;
    if (n == 2) return 3;
    if (__builtin_popcount(green_mask) == 4) return (n > d) ? INF : (n * (n + 1) / 2);
    k_cap = std::min(k_cap, hard_k_cap_from_gm(green_mask));

    const int n_all = static_cast<int>(allowed.size());
    int min_lb = INF;
    constexpr int TILE = 64;
    int tcnt[TILE * PATTERNS];
    uint8_t tap[TILE * PATTERNS];
    int tnp[TILE];
    int g_tile[TILE];

    for (int j0 = 0; j0 < n_all; j0 += TILE) {
      int cnt = std::min(TILE, n_all - j0);
      for (int j = 0; j < cnt; ++j) {
        g_tile[j] = allowed[j0 + j];
        tnp[j] = 0;
        std::memset(&tcnt[j * PATTERNS], 0, PATTERNS * sizeof(int));
      }
      for (int i = 0; i < n; ++i) {
        const uint8_t* row = &table_T[static_cast<size_t>(B[i]) * G_pad];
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
        int qlb = n;
        bool imp = false;
        for (int k = 0; k < np; ++k) {
          uint8_t p = ps[k];
          int sz = cs[p];
          if (sz == 1) { qlb += 1; continue; }
          if (d - 1 < 2) { imp = true; break; }
          if (sz == 2) { qlb += 3; continue; }
          uint8_t ngm = green_mask | pat_green_mask_tbl[p];
          if (__builtin_popcount(ngm) == 4) {
            if (sz > d - 1) { imp = true; break; }
            qlb += sz * (sz + 1) / 2;
          } else {
            int blb = lb_hard_size(sz, d - 1, std::min(k_cap, hard_k_cap_from_gm(ngm)));
            if (blb >= INF) { imp = true; break; }
            qlb += blb;
          }
          if (qlb >= min_lb) break;
        }
        if (!imp && qlb < min_lb) min_lb = qlb;
      }
    }
    return min_lb;
  }

  // Exact zero-collision check over all G guesses (16-wide NEON early-abort for m >= 8)!
  bool has_zero_col_neon(const int* C, int m, int max_k) const {
    if (m <= 2) return true;
    if (m > max_k) return false;
#if HAS_NEON
    if (m >= 8) {
      const uint8_t* r[16];
      const int m16 = std::min(m, 16);
      for (int i = 0; i < m16; ++i) r[i] = &table_T[static_cast<size_t>(C[i]) * G_pad];
      const int g_vec_end = (G / 16) * 16;
      for (int g = 0; g < g_vec_end; g += 16) {
        uint8x16_t v0 = vld1q_u8(r[0] + g), v1 = vld1q_u8(r[1] + g);
        uint8x16_t v2 = vld1q_u8(r[2] + g), v3 = vld1q_u8(r[3] + g);
        uint8x16_t v4 = vld1q_u8(r[4] + g), v5 = vld1q_u8(r[5] + g);
        uint8x16_t v6 = vld1q_u8(r[6] + g), v7 = vld1q_u8(r[7] + g);
        uint8x16_t col = vceqq_u8(v0, v1);
        col = vorrq_u8(col, vceqq_u8(v0, v2)); col = vorrq_u8(col, vceqq_u8(v0, v3));
        col = vorrq_u8(col, vceqq_u8(v0, v4)); col = vorrq_u8(col, vceqq_u8(v0, v5));
        col = vorrq_u8(col, vceqq_u8(v0, v6)); col = vorrq_u8(col, vceqq_u8(v0, v7));
        col = vorrq_u8(col, vceqq_u8(v1, v2)); col = vorrq_u8(col, vceqq_u8(v1, v3));
        col = vorrq_u8(col, vceqq_u8(v1, v4)); col = vorrq_u8(col, vceqq_u8(v1, v5));
        col = vorrq_u8(col, vceqq_u8(v1, v6)); col = vorrq_u8(col, vceqq_u8(v1, v7));
        col = vorrq_u8(col, vceqq_u8(v2, v3)); col = vorrq_u8(col, vceqq_u8(v2, v4));
        col = vorrq_u8(col, vceqq_u8(v2, v5)); col = vorrq_u8(col, vceqq_u8(v2, v6));
        col = vorrq_u8(col, vceqq_u8(v2, v7));
        col = vorrq_u8(col, vceqq_u8(v3, v4)); col = vorrq_u8(col, vceqq_u8(v3, v5));
        col = vorrq_u8(col, vceqq_u8(v3, v6)); col = vorrq_u8(col, vceqq_u8(v3, v7));
        col = vorrq_u8(col, vceqq_u8(v4, v5)); col = vorrq_u8(col, vceqq_u8(v4, v6));
        col = vorrq_u8(col, vceqq_u8(v4, v7));
        col = vorrq_u8(col, vceqq_u8(v5, v6)); col = vorrq_u8(col, vceqq_u8(v5, v7));
        col = vorrq_u8(col, vceqq_u8(v6, v7));
        if (vminvq_u8(col) == 0xFF) continue;
        // At least one lane survived first 8 words — check full C scalar for surviving lanes!
        alignas(16) uint8_t cmask[16];
        vst1q_u8(cmask, col);
        for (int lane = 0; lane < 16; ++lane) {
          if (cmask[lane] != 0) continue;
          int gg = g + lane;
          uint64_t seen[4] = {0, 0, 0, 0};
          bool ok = true;
          for (int i = 0; i < m; ++i) {
            uint8_t p = table_T[static_cast<size_t>(C[i]) * G_pad + gg];
            uint64_t bit = 1ULL << (p & 63);
            uint64_t& w = seen[p >> 6];
            if (w & bit) { ok = false; break; }
            w |= bit;
          }
          if (ok) return true;
        }
      }
      for (int gg = g_vec_end; gg < G; ++gg) {
        uint64_t seen[4] = {0, 0, 0, 0};
        bool ok = true;
        for (int i = 0; i < m; ++i) {
          uint8_t p = table_T[static_cast<size_t>(C[i]) * G_pad + gg];
          uint64_t bit = 1ULL << (p & 63);
          uint64_t& w = seen[p >> 6];
          if (w & bit) { ok = false; break; }
          w |= bit;
        }
        if (ok) return true;
      }
      return false;
    }
#endif
    // Fast 64-wide tiled bitmask check for small m (3..7) or non-NEON
    constexpr int TILE = 64;
    uint64_t seen[TILE][4];
    for (int g0 = 0; g0 < G; g0 += TILE) {
      int cnt = std::min(TILE, G - g0);
      uint64_t alive = (cnt == 64) ? ~0ULL : ((1ULL << cnt) - 1ULL);
      std::memset(seen, 0, static_cast<size_t>(cnt) * 4 * sizeof(uint64_t));
      for (int i = 0; i < m && alive; ++i) {
        const uint8_t* row = &table_T[static_cast<size_t>(C[i]) * G_pad + g0];
        uint64_t mask = alive;
        while (mask) {
          int j = __builtin_ctzll(mask);
          mask &= mask - 1;
          uint8_t p = row[j];
          uint64_t bit = 1ULL << (p & 63);
          uint64_t& w = seen[j][p >> 6];
          if (w & bit) alive &= ~(1ULL << j);
          else w |= bit;
        }
      }
      if (alive) return true;
    }
    return false;
  }

  // Exact feasibility check at remaining depth d=3 (Normal mode):
  // Returns true iff there exists g2 in 0..G-1 whose every non-green sub-bucket C is feasible at d=2.
  bool is_feasible_d3_fast(const std::vector<int>& B, int local_k_B, SharedTT& zc_tt) const {
    const int n = static_cast<int>(B.size());
    if (n <= 3) return true;

    // Exact 1-position family constraints inside B:
    // Any family F of words matching on 4 positions has at most 6 distinct patterns under any single guess g3!
    // So any g2 must hit at least |F| - 6 of F's varying letters; if |F| >= 12, B is immediately infeasible!
    struct FamReq { uint32_t mask; int min_hits; };
    std::vector<FamReq> fam_reqs;
    if (n >= 7) {
      for (int pos = 0; pos < 5; ++pos) {
        // Key = 4 fixed letters (20 bits)
        std::vector<std::pair<uint32_t, uint8_t>> items;
        items.reserve(n);
        for (int a : B) {
          const uint8_t* wc = word_chars[ans_to_guess[a]].c;
          uint32_t key = 0;
          int sh = 0;
          for (int k = 0; k < 5; ++k) {
            if (k == pos) continue;
            key |= static_cast<uint32_t>(wc[k]) << sh;
            sh += 5;
          }
          items.push_back({key, wc[pos]});
        }
        std::sort(items.begin(), items.end());
        size_t i = 0;
        while (i < items.size()) {
          size_t j = i + 1;
          uint32_t lmask = 1u << items[i].second;
          while (j < items.size() && items[j].first == items[i].first) {
            lmask |= 1u << items[j].second;
            ++j;
          }
          int fsz = static_cast<int>(j - i);
          if (fsz >= 12) return false; // 100% impossible at d=3!
          if (fsz >= 7) fam_reqs.push_back({lmask, fsz - 6});
          i = j;
        }
      }
    }

    constexpr int TILE = 64;
    int tcnt[TILE * PATTERNS];
    uint8_t tap[TILE * PATTERNS];
    int tnp[TILE];
    int g_surv[TILE];

    std::vector<int> sub_buf;
    sub_buf.reserve(n);
    std::array<std::vector<int>, PATTERNS> sb;

    for (int g0 = 0; g0 < G; g0 += TILE) {
      int cnt = std::min(TILE, G - g0);
      int nsurv = 0;
      for (int j = 0; j < cnt; ++j) {
        int g2 = g0 + j;
        uint32_t gm = guess_letter_mask[g2];
        bool ok = true;
        for (const auto& fr : fam_reqs) {
          if (__builtin_popcount(gm & fr.mask) < fr.min_hits) { ok = false; break; }
        }
        if (ok) {
          g_surv[nsurv] = g2;
          tnp[nsurv] = 0;
          std::memset(&tcnt[nsurv * PATTERNS], 0, PATTERNS * sizeof(int));
          nsurv++;
        }
      }
      if (nsurv == 0) continue;

      for (int i = 0; i < n; ++i) {
        const uint8_t* row = &table_T[static_cast<size_t>(B[i]) * G_pad];
        for (int j = 0; j < nsurv; ++j) {
          uint8_t p = row[g_surv[j]];
          if (p == ALL_GREEN) continue;
          int& c = tcnt[j * PATTERNS + p];
          if (c == 0) tap[j * PATTERNS + tnp[j]++] = p;
          c++;
        }
      }

      for (int j = 0; j < nsurv; ++j) {
        int g2 = g_surv[j];
        int np = tnp[j];
        int* cs = &tcnt[j * PATTERNS];
        uint8_t* ps = &tap[j * PATTERNS];
        int max_sz = 0;
        for (int k = 0; k < np; ++k) {
          if (cs[ps[k]] > max_sz) max_sz = cs[ps[k]];
        }
        if (max_sz <= 2) return true; // Feasible!
        if (max_sz > local_k_B) continue; // Guaranteed collision at d=2!

        // Collect all sub-buckets of size >= 3 and test LARGEST FIRST!
        std::vector<std::pair<int, uint8_t>> big;
        for (int k = 0; k < np; ++k) {
          if (cs[ps[k]] >= 3) {
            big.push_back({cs[ps[k]], ps[k]});
            sb[ps[k]].clear();
          }
        }
        std::sort(big.begin(), big.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        for (int a : B) {
          uint8_t p = table_T[static_cast<size_t>(a) * G_pad + g2];
          if (p != ALL_GREEN && cs[p] >= 3) sb[p].push_back(a);
        }
        bool all_ok = true;
        for (const auto& [sz, pat] : big) {
          const auto& C = sb[pat];
          uint64_t h1 = 0, h2 = 0;
          for (int a : C) { h1 ^= z1[a]; h2 ^= z2[a]; }
          TTValue e;
          if (zc_tt.probe(h1, h2, static_cast<uint16_t>(sz), 2, e)) {
            if (e.value == 0) { all_ok = false; break; }
            continue;
          }
          bool ok = has_zero_col_neon(C.data(), sz, local_k_B);
          zc_tt.store(h1, h2, static_cast<uint16_t>(sz), 2, 1, ok ? 1 : 0, -1);
          if (!ok) { all_ok = false; break; }
        }
        if (all_ok) return true;
      }
    }
    return false;
  }

  inline int lb_hard_size(int b, int d, int k_cap) const {
    if (b <= 0) return 0;
    if (d <= 0) return INF;
    if (b == 1) return 1;
    if (d == 1) return INF;
    if (b == 2) return 3;
    if (d == 2 && b > k_cap) return INF;
    if (b <= k_cap) return 2 * b - 1;
    return 3 * b - k_cap - 1;
  }

  inline int solve_n3_hard_fast(const int* S, int d, int& out_g) const {
    int a0 = S[0], a1 = S[1], a2 = S[2];
    int g0 = ans_to_guess[a0], g1 = ans_to_guess[a1], g2 = ans_to_guess[a2];
    if (table_T[static_cast<size_t>(a1) * G_pad + g0] != table_T[static_cast<size_t>(a2) * G_pad + g0]) { out_g = g0; return 5; }
    if (table_T[static_cast<size_t>(a0) * G_pad + g1] != table_T[static_cast<size_t>(a2) * G_pad + g1]) { out_g = g1; return 5; }
    if (table_T[static_cast<size_t>(a0) * G_pad + g2] != table_T[static_cast<size_t>(a1) * G_pad + g2]) { out_g = g2; return 5; }
    if (d >= 3) { out_g = g0; return 6; }
    return -1;
  }

  inline int solve_n4_hard_fast(const int* S, int d, int& out_g) const {
    int pair_g = -1;
    for (int i = 0; i < 4; ++i) {
      int gi = ans_to_guess[S[i]];
      uint8_t p[3];
      int k = 0;
      for (int j = 0; j < 4; ++j) if (j != i) p[k++] = table_T[static_cast<size_t>(S[j]) * G_pad + gi];
      int eq = (p[0] == p[1]) + (p[0] == p[2]) + (p[1] == p[2]);
      if (eq == 0) { out_g = gi; return 7; }
      if (eq == 1 && pair_g < 0) pair_g = gi;
    }
    if (d >= 3 && pair_g >= 0) { out_g = pair_g; return 8; }
    return -1;
  }

  int find_zero_col_allowed(const int* S, int n, const std::vector<int>& allowed) const {
    uint64_t seen[4];
    for (int g : allowed) {
      seen[0] = seen[1] = seen[2] = seen[3] = 0;
      bool ok = true;
      for (int i = 0; i < n; ++i) {
        uint8_t p = table_T[static_cast<size_t>(S[i]) * G_pad + g];
        uint64_t bit = 1ULL << (p & 63);
        uint64_t& w = seen[p >> 6];
        if (w & bit) { ok = false; break; }
        w |= bit;
      }
      if (ok) return g;
    }
    return -1;
  }

  bool has_zero_col_hard_child(const int* B, int sz, const std::vector<int>& allowed, int g, uint8_t pat, uint8_t ngm) const {
    if (sz <= 2) return true;
    int ng = __builtin_popcount(ngm);
    if (ng == 4) return sz <= 2;
    if (sz > hard_k_cap_from_gm(ngm)) return false;
    int dg = -1;
    if (sz == 3 && solve_n3_hard_fast(B, 2, dg) >= 0) return true;
    if (sz == 4 && solve_n4_hard_fast(B, 2, dg) >= 0) return true;
    if (pat == 0) return find_zero_col_allowed(B, sz, allowed) >= 0;
    HardConstraint hc = HardConstraint::from(word_chars[g].c, pat);
    uint64_t seen[4];
    for (int ag : allowed) {
      if (!matches_hard(word_chars[ag], hc)) continue;
      seen[0] = seen[1] = seen[2] = seen[3] = 0;
      bool ok = true;
      for (int i = 0; i < sz; ++i) {
        uint8_t p = table_T[static_cast<size_t>(B[i]) * G_pad + ag];
        uint64_t bit = 1ULL << (p & 63);
        uint64_t& w = seen[p >> 6];
        if (w & bit) { ok = false; break; }
        w |= bit;
      }
      if (ok) return true;
    }
    return false;
  }

  int greedy_upper_bound_hard(const int* S, int n, const std::vector<int>& allowed, int d, uint8_t green_mask = 0) const {
    if (n <= 0) return 0;
    if (d <= 0) return INF;
    if (n == 1) return 1;
    if (d == 1) return INF;
    if (n == 2) return 3;
    if (__builtin_popcount(green_mask) == 4) return (n > d) ? INF : (n * (n + 1) / 2);
    int dg = -1;
    if (n == 3) {
      int r = solve_n3_hard_fast(S, d, dg);
      if (r >= 0) return r;
      return (find_zero_col_allowed(S, n, allowed) >= 0) ? 6 : INF;
    }
    if (n == 4) {
      int r = solve_n4_hard_fast(S, d, dg);
      if (r >= 0) return r;
    }
    if (d == 2) {
      return (find_zero_col_allowed(S, n, allowed) >= 0) ? (2 * n) : INF;
    }

    int counts[PATTERNS];
    uint8_t ap[PATTERNS];
    std::memset(counts, 0, sizeof(counts));
    int best_g = -1;
    float best_est = 1e30f;

    int stride = (allowed.size() > 2000 && n < 40) ? 4 : 1;
    auto eval_g = [&](int g, bool is_ans) -> int {
      int np = 0, max_b = 0;
      for (int i = 0; i < n; ++i) {
        uint8_t p = table_T[static_cast<size_t>(S[i]) * G_pad + g];
        if (p == ALL_GREEN) continue;
        if (counts[p] == 0) ap[np++] = p;
        int c = ++counts[p];
        if (c > max_b) max_b = c;
      }
      if (max_b == n) { counts[ap[0]] = 0; return -1; }
      if (max_b <= 1) {
        for (int k = 0; k < np; ++k) counts[ap[k]] = 0;
        return is_ans ? (2 * n - 1) : (2 * n);
      }
      float est = static_cast<float>(n) - (is_ans ? 0.6f : 0.0f);
      bool bad = false;
      for (int k = 0; k < np; ++k) {
        uint8_t p = ap[k];
        int sz = counts[p];
        counts[p] = 0;
        uint8_t ngm = green_mask | pat_green_mask_tbl[p];
        int ng = __builtin_popcount(ngm);
        if (ng == 4) {
          if (sz > d - 1) bad = true;
          else est += static_cast<float>(sz * (sz + 1) / 2);
        } else {
          if (d - 1 == 2 && sz > hard_k_cap_from_gm(ngm)) bad = true;
          est += est_cost[sz];
          if (ng == 3 && sz >= 5) est += static_cast<float>(sz * 2); // penalize 3-green traps!
        }
      }
      if (!bad && est < best_est) { best_est = est; best_g = g; }
      return -1;
    };

    for (int i = 0; i < n; ++i) {
      int r = eval_g(ans_to_guess[S[i]], true);
      if (r >= 0) return r;
    }
    for (size_t idx = 0; idx < allowed.size(); idx += stride) {
      int r = eval_g(allowed[idx], false);
      if (r >= 0) return r;
    }
    if (best_g < 0) return INF;

    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active_pats;
    for (int i = 0; i < n; ++i) {
      uint8_t p = table_T[static_cast<size_t>(S[i]) * G_pad + best_g];
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) active_pats.push_back(p);
      buckets[p].push_back(S[i]);
    }
    int tot = n;
    for (uint8_t p : active_pats) {
      auto next_all = filter_hard(allowed, best_g, p);
      int sub = greedy_upper_bound_hard(buckets[p].data(), static_cast<int>(buckets[p].size()), next_all, d - 1, green_mask | pat_green_mask_tbl[p]);
      if (sub >= INF) return INF;
      tot += sub;
    }
    return tot;
  }

  // Pure-feasibility Hard Mode oracle (100% sound; short-circuits immediately on first feasible guess!).
  // Returns true iff (S, allowed, green_mask) can be solved in <= d guesses under NYT Hard Mode.
  bool is_feasible_hard_core(const int* S,
                             int n,
                             const std::vector<int>& allowed,
                             uint64_t ah1,
                             uint64_t ah2,
                             uint8_t green_mask,
                             int d,
                             SharedTT& feas_tt,
                             bool allow_trap_sub = true) const {
    if (n <= 0) return true;
    if (d <= 0) return false;
    if (n == 1) return true;
    if (d == 1) return false;
    if (n == 2) return true;
    if (__builtin_popcount(green_mask) == 4) return n <= d;
    int k_cap = hard_k_cap_from_gm(green_mask);
    if (lb_hard_size(n, d, k_cap) >= INF) return false;
    int dg = -1;
    if (n == 3) {
      if (solve_n3_hard_fast(S, d, dg) >= 0) return true;
      return find_zero_col_allowed(S, n, allowed) >= 0;
    }
    if (n == 4) {
      if (solve_n4_hard_fast(S, d, dg) >= 0) return true;
      if (d == 2) return find_zero_col_allowed(S, n, allowed) >= 0;
    }
    if (d == 2) {
      return find_zero_col_allowed(S, n, allowed) >= 0;
    }

    Hash128 h = hash_hard_state_fast(S, n, ah1, ah2);
    TTValue e;
    if (feas_tt.probe(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), e)) {
      return e.value != 0;
    }

    // Fast answer zero-col / one-col check (if feasible in 2-3 guesses, return true immediately!)
    uint64_t seen[4];
    for (int i = 0; i < n; ++i) {
      int gi = ans_to_guess[S[i]];
      seen[0] = seen[1] = seen[2] = seen[3] = 0;
      int col = 0;
      for (int j = 0; j < n; ++j) {
        uint8_t p = table_T[static_cast<size_t>(S[j]) * G_pad + gi];
        uint64_t bit = 1ULL << (p & 63);
        uint64_t& w = seen[p >> 6];
        if (w & bit) { if (++col > 1) goto next_fa; }
        else w |= bit;
      }
      if (col == 0 || (col == 1 && d >= 3)) {
        feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 1, gi);
        return true;
      }
    next_fa:;
    }

    // 100%-sound subset-trap pre-check (U subset S => infeasible(U) => infeasible(S)):
    // Extract 1-position word families inside S in O(n log n) and test compact trap subsets
    // before spending time scanning all allowed guesses on a large infeasible bucket!
    if (allow_trap_sub && d >= 3 && n >= 12) {
      struct FamItem { uint32_t key; int a; };
      std::vector<FamItem> items;
      items.reserve(static_cast<size_t>(n) * 5);
      for (int i = 0; i < n; ++i) {
        int a = S[i];
        const uint8_t* c = word_chars[ans_to_guess[a]].c;
        for (int slot = 0; slot < 5; ++slot) {
          uint32_t key = static_cast<uint32_t>(slot) << 20;
          int sh = 0;
          for (int p = 0; p < 5; ++p) {
            if (p == slot) continue;
            key |= static_cast<uint32_t>(c[p]) << sh;
            sh += 5;
          }
          items.push_back({key, a});
        }
      }
      std::sort(items.begin(), items.end(), [](const FamItem& x, const FamItem& y) {
        return x.key < y.key;
      });
      std::vector<std::vector<int>> traps;
      size_t idx = 0;
      const int min_f_collect = (d >= 4 && n >= 40) ? 3 : (d + 1);
      while (idx < items.size()) {
        size_t j = idx + 1;
        while (j < items.size() && items[j].key == items[idx].key) ++j;
        int len = static_cast<int>(j - idx);
        if (len >= min_f_collect && len < n) {
          std::vector<int> f;
          f.reserve(len);
          for (size_t k = idx; k < j; ++k) f.push_back(items[k].a);
          std::sort(f.begin(), f.end());
          traps.push_back(std::move(f));
        }
        idx = j;
      }
      if (!traps.empty()) {
        std::sort(traps.begin(), traps.end(), [](const auto& x, const auto& y) { return x.size() > y.size(); });
        // 1) Test individual families of size >= d + 1 (up to top 4)
        int tested_single = 0;
        for (const auto& f : traps) {
          if (static_cast<int>(f.size()) < d + 1) break;
          if (++tested_single > 4) break;
          if (!is_feasible_hard_core(f.data(), static_cast<int>(f.size()),
                                     allowed, ah1, ah2, green_mask, d, feas_tt, false)) {
            feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 0, -1);
            return false;
          }
        }
        // 2) For d >= 4 and larger buckets, test progressive unions of the largest families (100% sound: U subset S!)
        auto test_trap_union = [&](int min_len, int max_union_sz) -> bool {
          std::vector<int> u;
          u.reserve(max_union_sz);
          for (const auto& f : traps) {
            if (static_cast<int>(f.size()) < min_len) break;
            if (static_cast<int>(u.size() + f.size()) > max_union_sz && !u.empty()) continue;
            u.insert(u.end(), f.begin(), f.end());
            std::sort(u.begin(), u.end());
            u.erase(std::unique(u.begin(), u.end()), u.end());
            if (static_cast<int>(u.size()) >= max_union_sz) break;
          }
          if (static_cast<int>(u.size()) > static_cast<int>(traps[0].size()) &&
              static_cast<int>(u.size()) < n) {
            if (!is_feasible_hard_core(u.data(), static_cast<int>(u.size()),
                                       allowed, ah1, ah2, green_mask, d, feas_tt, false)) {
              return false;
            }
          }
          return true;
        };
        if (d >= 4 && n >= 24) {
          if (traps.size() >= 2 && static_cast<int>(traps[0].size()) >= 5) {
            if (!test_trap_union(5, 48)) {
              feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 0, -1);
              return false;
            }
          }
          if (n >= 70 && static_cast<int>(traps[0].size()) >= 4) {
            if (!test_trap_union(4, 96)) {
              feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 0, -1);
              return false;
            }
          }
          if (n >= 160) {
            if (!test_trap_union(3, 160)) {
              feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 0, -1);
              return false;
            }
          }
        } else if (traps.size() >= 2 && static_cast<int>(traps[0].size()) >= d + 1) {
          if (!test_trap_union(d + 1, 24)) {
            feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 0, -1);
            return false;
          }
        }
      }
    }

    // Fast greedy feasibility shortcut: succeeds in ~0.1 ms on feasible buckets!
    if (greedy_upper_bound_hard(S, n, allowed, d, green_mask) < INF) {
      feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 1, -1);
      return true;
    }

    // 64-wide tiled scan over allowed guesses, keeping only locally feasible candidates sorted by (max_sub, est)
    struct FCand { int max_sub; float est; int g; };
    std::vector<FCand> cands;
    cands.reserve(std::min<size_t>(allowed.size(), 512));

    const int n_all = static_cast<int>(allowed.size());
    constexpr int TILE = 64;
    std::vector<int> tcnt_vec(TILE * PATTERNS);
    std::vector<uint8_t> tap_vec(TILE * PATTERNS);
    int* tcnt = tcnt_vec.data();
    uint8_t* tap = tap_vec.data();
    int tnp[TILE];
    int g_tile[TILE];

    for (int j0 = 0; j0 < n_all; j0 += TILE) {
      int cnt = std::min(TILE, n_all - j0);
      for (int j = 0; j < cnt; ++j) {
        g_tile[j] = allowed[j0 + j];
        tnp[j] = 0;
        std::memset(&tcnt[j * PATTERNS], 0, PATTERNS * sizeof(int));
      }
      for (int i = 0; i < n; ++i) {
        const uint8_t* row = &table_T[static_cast<size_t>(S[i]) * G_pad];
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
        int max_sub = 0;
        float est = 0.0f;
        bool imp = false;
        for (int k = 0; k < np; ++k) {
          uint8_t p = ps[k];
          int sz = cs[p];
          if (sz > max_sub) max_sub = sz;
          if (sz >= 3) {
            uint8_t ngm = green_mask | pat_green_mask_tbl[p];
            int ng = __builtin_popcount(ngm);
            if (ng == 4) {
              if (sz > d - 1) { imp = true; break; }
            } else if (lb_hard_size(sz, d - 1, hard_k_cap_from_gm(ngm)) >= INF) {
              imp = true; break;
            }
          }
          est += est_cost[sz];
        }
        if (imp) continue;
        if (max_sub <= 2) {
          feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 1, g_tile[j]);
          return true;
        }
        cands.push_back({max_sub, est, g_tile[j]});
      }
    }

    if (cands.empty()) {
      feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 0, -1);
      return false;
    }
    std::sort(cands.begin(), cands.end(), [](const FCand& x, const FCand& y) {
      if (x.max_sub != y.max_sub) return x.max_sub < y.max_sub;
      return x.est < y.est;
    });

    int bucket_counts[PATTERNS]; std::memset(bucket_counts, 0, sizeof(bucket_counts));
    uint8_t active_pats[PATTERNS];
    int bucket_offsets[PATTERNS], bucket_write[PATTERNS], order[PATTERNS];
    uint8_t bucket_ngm[PATTERNS];
    std::vector<int> packed(n);
    std::vector<int> next_all_buf;

    for (const auto& cand : cands) {
      int g = cand.g;
      int num_pats = 0;
      for (int i = 0; i < n; ++i) {
        uint8_t p = table_T[static_cast<size_t>(S[i]) * G_pad + g];
        if (p == ALL_GREEN) continue;
        if (bucket_counts[p] == 0) active_pats[num_pats++] = p;
        bucket_counts[p]++;
      }
      int off = 0, unsolved_cnt = 0;
      for (int k = 0; k < num_pats; ++k) {
        uint8_t p = active_pats[k];
        int sz = bucket_counts[p];
        uint8_t ngm = green_mask | pat_green_mask_tbl[p];
        bucket_ngm[k] = ngm;
        bucket_offsets[k] = off;
        bucket_write[p] = off;
        off += sz;
        if (sz >= 3 && __builtin_popcount(ngm) < 4) order[unsolved_cnt++] = k;
      }
      for (int i = 0; i < n; ++i) {
        uint8_t p = table_T[static_cast<size_t>(S[i]) * G_pad + g];
        if (p == ALL_GREEN) continue;
        packed[bucket_write[p]++] = S[i];
      }
      // Test trap-prone 3-green & 2-green buckets first, then non-zero patterns, then largest buckets!
      std::sort(order, order + unsolved_cnt, [&](int x, int y) {
        int gx = __builtin_popcount(bucket_ngm[x]);
        int gy = __builtin_popcount(bucket_ngm[y]);
        if (gx != gy) return gx > gy;
        bool nz_x = (active_pats[x] != 0);
        bool nz_y = (active_pats[y] != 0);
        if (nz_x != nz_y) return nz_x;
        return bucket_counts[active_pats[x]] > bucket_counts[active_pats[y]];
      });

      bool all_ok = true;
      if (d == 3) {
        for (int ui = 0; ui < unsolved_cnt; ++ui) {
          int k = order[ui];
          uint8_t p = active_pats[k];
          int sz = bucket_counts[p];
          const int* B = &packed[bucket_offsets[k]];
          if (!has_zero_col_hard_child(B, sz, allowed, g, p, bucket_ngm[k])) {
            all_ok = false;
            break;
          }
        }
      } else {
        for (int ui = 0; ui < unsolved_cnt; ++ui) {
          int k = order[ui];
          uint8_t p = active_pats[k];
          int sz = bucket_counts[p];
          const int* B = &packed[bucket_offsets[k]];
          uint64_t nh1 = ah1, nh2 = ah2;
          bool filt = filter_hard_hash(allowed, g, p, next_all_buf, nh1, nh2);
          const auto& child_all = filt ? next_all_buf : allowed;
          if (!is_feasible_hard_core(B, sz, child_all, nh1, nh2, bucket_ngm[k], d - 1, feas_tt)) {
            all_ok = false;
            break;
          }
        }
      }
      for (int k = 0; k < num_pats; ++k) bucket_counts[active_pats[k]] = 0;
      if (all_ok) {
        feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 1, g);
        return true;
      }
    }
    feas_tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, 0, -1);
    return false;
  }

  int solve_exact_hard_core(const int* S,
                            int n,
                            const std::vector<int>& allowed,
                            uint64_t ah1,
                            uint64_t ah2,
                            uint8_t green_mask,
                            int d,
                            int beta,
                            int k_cap,
                            SharedTT& tt,
                            int& out_g,
                            Stats& st) const {
    st.nodes++;
    if (n <= 0) { out_g = -1; return 0; }
    if (d <= 0) return INF;
    if (n == 1) { st.base_exact++; out_g = ans_to_guess[S[0]]; return 1; }
    if (d == 1) return INF;
    if (n == 2) { st.base_exact++; out_g = ans_to_guess[S[0]]; return 3; }
    if (__builtin_popcount(green_mask) == 4) {
      if (n > d) return INF;
      st.base_exact++;
      out_g = ans_to_guess[S[0]];
      return n * (n + 1) / 2;
    }
    if (n == 3) {
      int r = solve_n3_hard_fast(S, d, out_g);
      if (r >= 0) { st.base_exact++; return r; }
      if (6 >= beta) return beta;
      int g0 = find_zero_col_allowed(S, n, allowed);
      if (g0 >= 0) { st.base_exact++; out_g = g0; return 6; }
      return INF;
    }
    if (n == 4) {
      int r = solve_n4_hard_fast(S, d, out_g);
      if (r >= 0) { st.base_exact++; return r; }
      if (d == 2) {
        if (8 >= beta) return beta;
        int g0 = find_zero_col_allowed(S, n, allowed);
        if (g0 >= 0) { st.base_exact++; out_g = g0; return 8; }
        return INF;
      }
    }

    k_cap = std::min(k_cap, hard_k_cap_from_gm(green_mask));
    int base_lb = lb_hard_size(n, d, k_cap);
    if (base_lb >= beta) return beta;

    Hash128 h = hash_hard_state_fast(S, n, ah1, ah2);
    int tt_hint_g = -1;
    TTValue e;
    if (tt.probe(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), e)) {
      if (e.bound == 1) { st.tt_exact_hits++; out_g = e.best_guess; return e.value; }
      if (e.bound == 2) {
        if (e.value >= beta) { st.tt_lb_hits++; return beta; }
        tt_hint_g = e.best_guess;
      }
    }

    int best = beta;
    int one_col_g = -1;
    int max_col_ans = (best < INF) ? ((best - 1) - (2 * n - 1)) : n;
    uint64_t seen[4];
    for (int i = 0; i < n; ++i) {
      int gi = ans_to_guess[S[i]];
      seen[0] = seen[1] = seen[2] = seen[3] = 0;
      int col = 0;
      for (int j = 0; j < n; ++j) {
        uint8_t p = table_T[static_cast<size_t>(S[j]) * G_pad + gi];
        uint64_t bit = 1ULL << (p & 63);
        uint64_t& w = seen[p >> 6];
        if (w & bit) { if (++col > max_col_ans) goto next_ha; }
        else w |= bit;
      }
      if (col == 0) {
        st.ans_exact++;
        out_g = gi;
        int val = 2 * n - 1;
        tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, val, gi);
        return val;
      }
      if (col == 1 && one_col_g < 0) one_col_g = gi;
    next_ha:;
    }
    if (one_col_g >= 0 && d >= 3) {
      st.ans_exact++;
      out_g = one_col_g;
      int val = 2 * n;
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, val, one_col_g);
      return val;
    }
    if (best <= 2 * n) {
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, std::max(best, 2 * n), -1);
      return beta;
    }
    if (d == 2) {
      int g0 = find_zero_col_allowed(S, n, allowed);
      if (g0 >= 0) {
        out_g = g0;
        int val = 2 * n;
        tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, val, g0);
        return val;
      }
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, INF, -1);
      return INF;
    }

    if (best >= INF || (n >= 30 && best > 3 * n + 10)) {
      int ub = greedy_upper_bound_hard(S, n, allowed, d, green_mask);
      if (ub < best - 1) best = ub + 1;
    }

    st.full_scans++;
    // 64-wide cache-friendly row-tiled scan over allowed guesses + exact 4-green sub-bucket costs!
    std::vector<Cand> cands;
    cands.reserve(std::min<size_t>(allowed.size(), 512));
    int max_pats_seen = 0;

    const int n_all = static_cast<int>(allowed.size());
    constexpr int TILE = 64;
    int tcnt[TILE * PATTERNS];
    uint8_t tap[TILE * PATTERNS];
    int tnp[TILE];
    int thg[TILE];
    int g_tile[TILE];

    for (int j0 = 0; j0 < n_all; j0 += TILE) {
      int cnt = std::min(TILE, n_all - j0);
      for (int j = 0; j < cnt; ++j) {
        g_tile[j] = allowed[j0 + j];
        tnp[j] = 0;
        thg[j] = 0;
        std::memset(&tcnt[j * PATTERNS], 0, PATTERNS * sizeof(int));
      }
      for (int i = 0; i < n; ++i) {
        const uint8_t* row = &table_T[static_cast<size_t>(S[i]) * G_pad];
        for (int j = 0; j < cnt; ++j) {
          uint8_t p = row[g_tile[j]];
          if (p == ALL_GREEN) { thg[j] = 1; continue; }
          int& c = tcnt[j * PATTERNS + p];
          if (c == 0) tap[j * PATTERNS + tnp[j]++] = p;
          c++;
        }
      }
      for (int j = 0; j < cnt; ++j) {
        int np = tnp[j];
        int has_green = thg[j];
        if (np + has_green > max_pats_seen) max_pats_seen = np + has_green;
        int* cs = &tcnt[j * PATTERNS];
        uint8_t* ps = &tap[j * PATTERNS];
        if (np == 1 && cs[ps[0]] == n) continue;
        int qlb = n;
        bool imp = false;
        float est = static_cast<float>(n) - (has_green ? 0.6f : 0.0f);
        for (int k = 0; k < np; ++k) {
          uint8_t p = ps[k];
          int sz = cs[p];
          uint8_t ngm = green_mask | pat_green_mask_tbl[p];
          if (sz >= 3 && __builtin_popcount(ngm) == 4) {
            if (sz > d - 1) { imp = true; break; }
            int ex4 = sz * (sz + 1) / 2;
            qlb += ex4;
            est += static_cast<float>(ex4);
          } else {
            int blb = lb_hard_size(sz, d - 1, std::min(k_cap, hard_k_cap_from_gm(ngm)));
            if (blb >= INF) { imp = true; break; }
            qlb += blb;
            est += est_cost[sz];
          }
        }
        if (imp || qlb >= best) { st.cand_pruned_lb++; continue; }
        cands.push_back({qlb, n - (np + has_green), est, g_tile[j]});
      }
    }

    int child_k_cap = (max_pats_seen > 0 && max_pats_seen < k_cap) ? max_pats_seen : k_cap;
    if (cands.empty()) {
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, best, -1);
      return beta;
    }

    std::sort(cands.begin(), cands.end(), [tt_hint_g](const Cand& x, const Cand& y) {
      if (x.g == tt_hint_g) return true;
      if (y.g == tt_hint_g) return false;
      if (x.est != y.est) return x.est < y.est;
      return x.lb < y.lb;
    });

    int min_qlb = INF;
    for (const auto& c : cands) if (c.lb < min_qlb) min_qlb = c.lb;
    int exact_floor = std::max(min_qlb, 2 * n);

    int bucket_counts[PATTERNS]; std::memset(bucket_counts, 0, sizeof(bucket_counts));
    uint8_t active_pats[PATTERNS];
    int bucket_offsets[PATTERNS], bucket_write[PATTERNS], bucket_lbs[PATTERNS], order[PATTERNS];
    uint8_t bucket_ngm[PATTERNS];
    std::vector<int> packed(n);
    std::vector<int> next_all_buf;
    int best_g = -1;

    for (const auto& cand : cands) {
      if (cand.lb >= best) continue;
      st.cand_evals++;
      int g = cand.g;
      int num_pats = 0;
      for (int i = 0; i < n; ++i) {
        uint8_t p = table_T[static_cast<size_t>(S[i]) * G_pad + g];
        if (p == ALL_GREEN) continue;
        if (bucket_counts[p] == 0) active_pats[num_pats++] = p;
        bucket_counts[p]++;
      }
      int off = 0, quick_lb = n;
      bool imp = false;
      for (int k = 0; k < num_pats; ++k) {
        uint8_t p = active_pats[k];
        int sz = bucket_counts[p];
        uint8_t ngm = green_mask | pat_green_mask_tbl[p];
        bucket_ngm[k] = ngm;
        int blb;
        if (sz >= 3 && __builtin_popcount(ngm) == 4) {
          blb = (sz > d - 1) ? INF : (sz * (sz + 1) / 2);
        } else {
          blb = lb_hard_size(sz, d - 1, std::min(child_k_cap, hard_k_cap_from_gm(ngm)));
        }
        if (blb >= INF) { imp = true; break; }
        quick_lb += blb;
        bucket_offsets[k] = off;
        bucket_write[p] = off;
        off += sz;
      }
      if (imp || quick_lb >= best) {
        for (int k = 0; k < num_pats; ++k) bucket_counts[active_pats[k]] = 0;
        continue;
      }
      for (int i = 0; i < n; ++i) {
        uint8_t p = table_T[static_cast<size_t>(S[i]) * G_pad + g];
        if (p == ALL_GREEN) continue;
        packed[bucket_write[p]++] = S[i];
      }

      int lb_sum = n, unsolved_cnt = 0;
      for (int k = 0; k < num_pats; ++k) {
        uint8_t p = active_pats[k];
        int sz = bucket_counts[p];
        const int* B = &packed[bucket_offsets[k]];
        uint8_t ngm = bucket_ngm[k];
        int ex = -1, blb = lb_hard_size(sz, d - 1, std::min(child_k_cap, hard_k_cap_from_gm(ngm)));
        if (sz == 1) ex = 1;
        else if (sz == 2) ex = 3;
        else if (__builtin_popcount(ngm) == 4) ex = sz * (sz + 1) / 2;
        else if (sz == 3) { int dg = -1; int r = solve_n3_hard_fast(B, d - 1, dg); if (r >= 0) ex = r; else blb = 6; }
        else if (sz == 4) { int dg = -1; int r = solve_n4_hard_fast(B, d - 1, dg); if (r >= 0) ex = r; else blb = 8; }
        if (ex >= 0) { bucket_lbs[k] = ex; lb_sum += ex; }
        else { bucket_lbs[k] = blb; lb_sum += blb; order[unsolved_cnt++] = k; }
      }
      if (lb_sum >= best) {
        for (int k = 0; k < num_pats; ++k) bucket_counts[active_pats[k]] = 0;
        continue;
      }
      // Solve trap-prone 3-green buckets first, then largest buckets first!
      std::sort(order, order + unsolved_cnt, [&](int x, int y) {
        int gx = (__builtin_popcount(bucket_ngm[x]) == 3) ? 1 : 0;
        int gy = (__builtin_popcount(bucket_ngm[y]) == 3) ? 1 : 0;
        if (gx != gy) return gx > gy;
        return bucket_counts[active_pats[x]] > bucket_counts[active_pats[y]];
      });

      int running = lb_sum;
      bool pruned = false;
      for (int ui = 0; ui < unsolved_cnt; ++ui) {
        int k = order[ui];
        uint8_t p = active_pats[k];
        int sz = bucket_counts[p];
        const int* B = &packed[bucket_offsets[k]];
        int old_lb = bucket_lbs[k];
        int rem_other = running - old_lb;
        int child_beta = best - rem_other;
        if (child_beta <= old_lb) { pruned = true; break; }
        uint64_t nh1 = ah1, nh2 = ah2;
        bool filtered = filter_hard_hash(allowed, g, p, next_all_buf, nh1, nh2);
        const auto& child_all = filtered ? next_all_buf : allowed;
        int cg = -1;
        int cc = solve_exact_hard_core(B, sz, child_all, nh1, nh2, bucket_ngm[k], d - 1, child_beta,
                                       std::min(child_k_cap, hard_k_cap_from_gm(bucket_ngm[k])), tt, cg, st);
        if (cc >= child_beta) { pruned = true; break; }
        running = rem_other + cc;
        if (running >= best) { pruned = true; break; }
      }
      for (int k = 0; k < num_pats; ++k) bucket_counts[active_pats[k]] = 0;
      if (!pruned && running < best) {
        best = running;
        best_g = g;
        if (best <= exact_floor) break;
      }
    }

    if (best_g >= 0) {
      tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 1, best, best_g);
      out_g = best_g;
      return best;
    }
    tt.store(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), 2, beta, -1);
    return beta;
  }

  int solve_exact_hard(const int* S,
                       int n,
                       const std::vector<int>& allowed,
                       int d,
                       int beta,
                       int k_cap,
                       SharedTT& tt,
                       int& out_g,
                       Stats& st,
                       uint8_t green_mask = 0) const {
    uint64_t ah1 = 0, ah2 = 0;
    hash_allowed_vec(allowed, ah1, ah2);
    return solve_exact_hard_core(S, n, allowed, ah1, ah2, green_mask, d, beta, k_cap, tt, out_g, st);
  }

  std::unique_ptr<TreeNode> reconstruct_hard(const int* S, int n, const std::vector<int>& allowed, int d, int k_cap, SharedTT& tt, Stats& st, int forced_g = -1, uint8_t green_mask = 0) const {
    auto node = std::make_unique<TreeNode>();
    if (n == 1) { node->guess_idx = ans_to_guess[S[0]]; node->is_leaf = true; return node; }
    if (n == 2 && forced_g < 0) {
      int g0 = ans_to_guess[S[0]];
      uint8_t p1 = table_T[static_cast<size_t>(S[1]) * G_pad + g0];
      node->guess_idx = g0;
      auto leaf = std::make_unique<TreeNode>();
      leaf->guess_idx = ans_to_guess[S[1]];
      leaf->is_leaf = true;
      node->children.push_back({p1, std::move(leaf)});
      return node;
    }
    if (forced_g < 0 && __builtin_popcount(green_mask) == 4) {
      int g0 = ans_to_guess[S[0]];
      node->guess_idx = g0;
      uint8_t p_rem = table_T[static_cast<size_t>(S[1]) * G_pad + g0];
      node->children.push_back({p_rem, reconstruct_hard(S + 1, n - 1, allowed, d - 1, k_cap, tt, st, -1, green_mask)});
      return node;
    }
    int g = forced_g;
    if (g < 0) {
      if (n == 3) {
        int r = solve_n3_hard_fast(S, d, g);
        if (r < 0) g = find_zero_col_allowed(S, n, allowed);
      } else if (n == 4) {
        int r = solve_n4_hard_fast(S, d, g);
        if (r < 0) {
          if (d == 2) g = find_zero_col_allowed(S, n, allowed);
          else solve_exact_hard(S, n, allowed, d, INF, k_cap, tt, g, st, green_mask);
        }
      } else {
        Hash128 h = hash_hard_state(S, n, allowed);
        TTValue e;
        if (tt.probe(h.h1, h.h2, static_cast<uint16_t>(n), static_cast<uint8_t>(d), e) && e.bound == 1 && e.best_guess >= 0) {
          g = e.best_guess;
        } else {
          solve_exact_hard(S, n, allowed, d, INF, k_cap, tt, g, st, green_mask);
        }
      }
    }
    node->guess_idx = g;
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active_pats;
    for (int i = 0; i < n; ++i) {
      uint8_t p = table_T[static_cast<size_t>(S[i]) * G_pad + g];
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) active_pats.push_back(p);
      buckets[p].push_back(S[i]);
    }
    std::sort(active_pats.begin(), active_pats.end());
    for (uint8_t p : active_pats) {
      auto next_all = filter_hard(allowed, g, p);
      node->children.push_back({p, reconstruct_hard(buckets[p].data(), static_cast<int>(buckets[p].size()), next_all, d - 1, k_cap, tt, st, -1, green_mask | pat_green_mask_tbl[p])});
    }
    return node;
  }

  int solve_fixed_starter_hard(int start_g,
                               ThreadPool& pool,
                               SharedTT& shared_tt,
                               std::unique_ptr<TreeNode>& out_root,
                               Stats& total_stats,
                               bool profile = false) const {
    std::array<std::vector<int>, PATTERNS> buckets;
    std::vector<uint8_t> active_pats;
    for (int a = 0; a < A; ++a) {
      uint8_t p = table_T[static_cast<size_t>(a) * G_pad + start_g];
      if (p == ALL_GREEN) continue;
      if (buckets[p].empty()) active_pats.push_back(p);
      buckets[p].push_back(a);
    }
    std::sort(active_pats.begin(), active_pats.end(), [&](uint8_t x, uint8_t y) {
      return buckets[x].size() > buckets[y].size();
    });
    std::vector<int> all_g(G);
    std::iota(all_g.begin(), all_g.end(), 0);

    const int nb = static_cast<int>(active_pats.size());
    std::vector<int> bucket_costs(nb, 0);
    std::vector<double> bucket_ms(nb, 0.0);
    std::vector<std::unique_ptr<TreeNode>> bucket_trees(nb);
    std::atomic<int> next_idx{0};
    std::atomic<bool> failed{false};
    std::vector<Stats> tstats(pool.size());
    shared_tt.next_gen();

    pool.run([&](int tid) {
      Stats st;
      std::vector<int> allowed_buf;
      while (true) {
        int i = next_idx.fetch_add(1, std::memory_order_relaxed);
        if (i >= nb || failed.load(std::memory_order_relaxed)) break;
        uint8_t p = active_pats[i];
        const auto& B = buckets[p];
        auto tb0 = std::chrono::steady_clock::now();
        uint64_t ah1 = all_g_h1, ah2 = all_g_h2;
        bool filt = filter_hard_hash(all_g, start_g, p, allowed_buf, ah1, ah2);
        const auto& allowed_p = filt ? allowed_buf : all_g;
        uint8_t gm = pat_green_mask_tbl[p];
        int bg = -1;
        int c = solve_exact_hard_core(B.data(), static_cast<int>(B.size()), allowed_p, ah1, ah2, gm, max_depth - 1, INF, 238, shared_tt, bg, st);
        if (c >= INF) { failed.store(true, std::memory_order_relaxed); break; }
        bucket_costs[i] = c;
        bucket_trees[i] = reconstruct_hard(B.data(), static_cast<int>(B.size()), allowed_p, max_depth - 1, 238, shared_tt, st, bg, gm);
        bucket_ms[i] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb0).count();
      }
      tstats[tid] = st;
    });

    for (const auto& s : tstats) total_stats.add(s);
    if (profile) {
      std::vector<int> idx(nb);
      std::iota(idx.begin(), idx.end(), 0);
      std::sort(idx.begin(), idx.end(), [&](int x, int y) { return bucket_ms[x] > bucket_ms[y]; });
      std::cout << "  Top 10 slowest hard-mode depth-2 buckets:\n";
      for (int r = 0; r < std::min(10, nb); ++r) {
        int i = idx[r];
        std::cout << "    pat=" << pattern_to_str(active_pats[i])
                  << " size=" << buckets[active_pats[i]].size()
                  << " cost=" << bucket_costs[i]
                  << " time=" << std::fixed << std::setprecision(2) << bucket_ms[i] << " ms\n";
      }
    }
    if (failed.load()) return INF;

    int total = A;
    auto root = std::make_unique<TreeNode>();
    root->guess_idx = start_g;
    std::vector<std::pair<uint8_t, std::unique_ptr<TreeNode>>> ch;
    ch.reserve(nb);
    for (int i = 0; i < nb; ++i) {
      total += bucket_costs[i];
      ch.push_back({active_pats[i], std::move(bucket_trees[i])});
    }
    std::sort(ch.begin(), ch.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    root->children = std::move(ch);
    out_root = std::move(root);
    return total;
  }

  int brute_force_exact_hard(const std::vector<int>& S, const std::vector<int>& allowed, int d) const {
    int n = static_cast<int>(S.size());
    if (n == 0) return 0;
    if (d <= 0) return INF;
    if (n == 1) return 1;
    if (d == 1) return INF;
    int best = INF;
    for (int g : allowed) {
      std::array<std::vector<int>, PATTERNS> b;
      std::vector<uint8_t> ap;
      for (int a : S) {
        uint8_t p = table_T[static_cast<size_t>(a) * G_pad + g];
        if (p == ALL_GREEN) continue;
        if (b[p].empty()) ap.push_back(p);
        b[p].push_back(a);
      }
      if (ap.size() == 1 && static_cast<int>(b[ap[0]].size()) == n) continue;
      int tot = n;
      bool bad = false;
      for (uint8_t p : ap) {
        auto next_all = filter_hard(allowed, g, p);
        int c = brute_force_exact_hard(b[p], next_all, d - 1);
        if (c >= INF) { bad = true; break; }
        tot += c;
      }
      if (!bad && tot < best) best = tot;
    }
    return best;
  }

  // Rank all G starters by fast 1-ply expected cost (parallel, ~3 ms!)
  std::vector<std::pair<float, int>> rank_all_starters(ThreadPool& pool) const {
    std::vector<std::pair<float, int>> ranked(G);
    int chunk = (G + pool.size() - 1) / pool.size();
    pool.run([&](int tid) {
      int g_begin = tid * chunk;
      int g_end = std::min(G, g_begin + chunk);
      constexpr int TILE = 64;
      std::vector<int> cnts(TILE * PATTERNS, 0);
      for (int g0 = g_begin; g0 < g_end; g0 += TILE) {
        int cnt = std::min(TILE, g_end - g0);
        std::fill(cnts.begin(), cnts.begin() + cnt * PATTERNS, 0);
        for (int a = 0; a < A; ++a) {
          const uint8_t* row = &table_T[static_cast<size_t>(a) * G_pad + g0];
          for (int j = 0; j < cnt; ++j) cnts[j * PATTERNS + row[j]]++;
        }
        for (int j = 0; j < cnt; ++j) {
          int g = g0 + j;
          float est = static_cast<float>(A) - (guess_to_ans[g] >= 0 ? 0.6f : 0.0f);
          const int* c = &cnts[j * PATTERNS];
          for (int p = 0; p < ALL_GREEN; ++p) {
            if (c[p] > 0) est += est_cost[c[p]];
          }
          ranked[g] = {est, g};
        }
      }
    });
    std::sort(ranked.begin(), ranked.end());
    return ranked;
  }

  void verify_and_stats(const TreeNode* root, std::vector<int>& counts, int& total_guesses, int& max_d, bool check_hard = false) const {
    counts.clear();
    total_guesses = 0;
    max_d = 0;
    for (int a = 0; a < A; ++a) {
      const TreeNode* cur = root;
      int d = 0;
      std::vector<std::pair<int, uint8_t>> history;
      while (true) {
        if (!cur) {
          std::cerr << "VERIFY FAIL: null node for " << answers[a] << "\n";
          std::exit(2);
        }
        d++;
        if (check_hard) {
          for (const auto& [pg, pp] : history) {
            if (!hard_compatible_str(guesses[cur->guess_idx], guesses[pg], pp)) {
              std::cerr << "HARD MODE VERIFY FAIL: " << guesses[cur->guess_idx]
                        << " after (" << guesses[pg] << ", " << pattern_to_str(pp) << ") for " << answers[a] << "\n";
              std::exit(2);
            }
          }
        }
        uint8_t p = table_T[static_cast<size_t>(a) * G_pad + cur->guess_idx];
        uint8_t pref = compute_score_ref(answers[a], guesses[cur->guess_idx]);
        if (p != pref) {
          std::cerr << "SCORE TABLE BUG\n";
          std::exit(2);
        }
        if (p == ALL_GREEN) break;
        if (check_hard) history.push_back({cur->guess_idx, p});
        const TreeNode* next = nullptr;
        for (const auto& [cp, cn] : cur->children) {
          if (cp == p) { next = cn.get(); break; }
        }
        if (!next) {
          std::cerr << "VERIFY FAIL: missing branch\n";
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
  std::string dict_id = "orig-2315";
  int max_depth = 6;
  int threads = static_cast<int>(std::thread::hardware_concurrency());
  if (threads <= 0) threads = 4;
  bool self_test = false;
  bool profile = false;
  bool hard_mode = false;
  bool global_mode = false;
  int scan_top = 0;
  std::string hard_filter_in;
  std::string hard_filter_out;
  int hard_filter_cap = INF;
  bool hard_filter_p2a_only = false;
  bool feas_only = false;
  int hard_feas_min_bucket = 0;
  int hard_feas_max_bucket = 0;

  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--guesses" && i + 1 < argc) guess_path = argv[++i];
    else if (arg == "--answers" && i + 1 < argc) ans_path = argv[++i];
    else if (arg == "--word" && i + 1 < argc) word = argv[++i];
    else if (arg == "--out" && i + 1 < argc) out_path = argv[++i];
    else if (arg == "--dict" && i + 1 < argc) dict_id = argv[++i];
    else if (arg == "--max-depth" && i + 1 < argc) max_depth = std::stoi(argv[++i]);
    else if (arg == "--threads" && i + 1 < argc) threads = std::stoi(argv[++i]);
    else if (arg == "--scan" && i + 1 < argc) scan_top = std::stoi(argv[++i]);
    else if (arg == "--hard-filter-in" && i + 1 < argc) hard_filter_in = argv[++i];
    else if (arg == "--hard-filter-out" && i + 1 < argc) hard_filter_out = argv[++i];
    else if (arg == "--hard-filter-cap" && i + 1 < argc) hard_filter_cap = std::stoi(argv[++i]);
    else if (arg == "--hard-filter-phase2a-only") hard_filter_p2a_only = true;
    else if (arg == "--feas-only") feas_only = true;
    else if (arg == "--hard-feas-min-bucket" && i + 1 < argc) hard_feas_min_bucket = std::stoi(argv[++i]);
    else if (arg == "--hard-feas-max-bucket" && i + 1 < argc) hard_feas_max_bucket = std::stoi(argv[++i]);
    else if (arg == "--global") global_mode = true;
    else if (arg == "--hard") hard_mode = true;
    else if (arg == "--self-test") self_test = true;
    else if (arg == "--profile") profile = true;
    else {
      std::cerr << "Unknown arg: " << arg << "\n";
      return 1;
    }
  }

  auto t_wall0 = std::chrono::steady_clock::now();
  ThreadPool pool(threads);
  SharedTT shared_tt(1u << 19);
  std::vector<ThreadScratch> scratches(threads);
  ExactSolver solver;
  solver.max_depth = max_depth;
  solver.hard_mode = hard_mode;
  solver.init(guess_path, ans_path, pool);
  auto t_init = std::chrono::steady_clock::now();
  double init_ms = std::chrono::duration<double, std::milli>(t_init - t_wall0).count();

  if (self_test) {
    std::mt19937 rng(42);
    for (int k = 0; k < 200000; ++k) {
      int a = rng() % solver.A;
      int g = rng() % solver.G;
      uint8_t got = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
      uint8_t exp = compute_score_ref(solver.answers[a], solver.guesses[g]);
      if (got != exp) {
        std::cerr << "FAIL table_T mismatch at (" << solver.answers[a] << ", " << solver.guesses[g] << ")\n";
        return 1;
      }
    }

    int checks = 0;
    for (int trial = 0; trial < 60; ++trial) {
      std::vector<int> pick_a;
      std::vector<uint8_t> used(solver.A, 0);
      int na = 3 + (trial % 7);
      if (trial % 2 == 0) {
        while (static_cast<int>(pick_a.size()) < na) {
          int x = rng() % solver.A;
          if (!used[x]) { used[x] = 1; pick_a.push_back(x); }
        }
      } else {
        int anchor = rng() % solver.A;
        used[anchor] = 1;
        pick_a.push_back(anchor);
        for (int a = 0; a < solver.A && static_cast<int>(pick_a.size()) < na; ++a) {
          if (!used[a] && solver.answers[a][1] == solver.answers[anchor][1] &&
              solver.answers[a][3] == solver.answers[anchor][3]) {
            used[a] = 1;
            pick_a.push_back(a);
          }
        }
        while (static_cast<int>(pick_a.size()) < na) {
          int x = rng() % solver.A;
          if (!used[x]) { used[x] = 1; pick_a.push_back(x); }
        }
      }

      CoreEngine mini;
      mini.A = na;
      mini.local_a_to_global_a = pick_a;
      mini.init_aux();
      for (int a : pick_a) mini.local_g_to_global_g.push_back(solver.ans_to_guess[a]);
      for (int k = 0; k < 30; ++k) {
        int gg = rng() % solver.G;
        if (std::find(mini.local_g_to_global_g.begin(), mini.local_g_to_global_g.end(), gg) == mini.local_g_to_global_g.end()) {
          mini.local_g_to_global_g.push_back(gg);
        }
      }
      mini.G = static_cast<int>(mini.local_g_to_global_g.size());
      mini.G_pad = (mini.G + 15) & ~15;
      mini.T_owned = std::make_unique<uint8_t[]>(static_cast<size_t>(na) * mini.G_pad);
      std::memset(mini.T_owned.get(), 0, static_cast<size_t>(na) * mini.G_pad);
      mini.T_ptr = mini.T_owned.get();
      mini.GT = std::make_unique<uint8_t[]>(static_cast<size_t>(mini.G) * na);
      mini.AT = std::make_unique<uint8_t[]>(static_cast<size_t>(na) * na);
      mini.has_GT = true;
      for (int i = 0; i < na; ++i) {
        for (int lg = 0; lg < mini.G; ++lg) {
          uint8_t p = solver.table_T[static_cast<size_t>(pick_a[i]) * solver.G_pad + mini.local_g_to_global_g[lg]];
          mini.T_owned[static_cast<size_t>(i) * mini.G_pad + lg] = p;
          mini.GT[static_cast<size_t>(lg) * na + i] = p;
        }
        for (int ag = 0; ag < na; ++ag) {
          mini.AT[static_cast<size_t>(ag) * na + i] = mini.T_owned[static_cast<size_t>(i) * mini.G_pad + ag];
        }
      }

      std::vector<int> all_s(na);
      std::iota(all_s.begin(), all_s.end(), 0);
      ThreadScratch sc;
      for (int d = 2; d <= 5; ++d) {
        int bf = mini.brute_force_exact(all_s, d);
        SharedTT tt(1u << 12);
        Stats st;
        for (int beta : {INF, bf + 1, bf, std::max(1, bf - 1)}) {
          int bg = -1;
          int got = mini.solve_exact(all_s.data(), na, d, beta, mini.K_max, tt, sc, 0, bg, st);
          bool ok = (bf < beta) ? (got == bf) : (got >= beta);
          if (!ok) {
            std::cerr << "ORACLE MISMATCH trial=" << trial << " n=" << na << " d=" << d
                      << " beta=" << beta << " bf=" << bf << " got=" << got << "\n";
            return 1;
          }
          checks++;
        }
      }
    }

    // Also audit Exact Hard Mode against brute_force_exact_hard on 30 random subsets!
    int hard_checks = 0;
    for (int trial = 0; trial < 30; ++trial) {
      std::vector<int> pick_a;
      std::vector<uint8_t> used(solver.A, 0);
      int na = 3 + (trial % 6);
      while (static_cast<int>(pick_a.size()) < na) {
        int x = rng() % solver.A;
        if (!used[x]) { used[x] = 1; pick_a.push_back(x); }
      }
      std::vector<int> allowed_sub;
      for (int a : pick_a) allowed_sub.push_back(solver.ans_to_guess[a]);
      for (int k = 0; k < 20; ++k) {
        int gg = rng() % solver.G;
        if (std::find(allowed_sub.begin(), allowed_sub.end(), gg) == allowed_sub.end()) allowed_sub.push_back(gg);
      }
      for (int d = 2; d <= 5; ++d) {
        int bf = solver.brute_force_exact_hard(pick_a, allowed_sub, d);
        int lb1 = solver.lb_hard_1ply(pick_a, allowed_sub, 0, d, 238);
        if (lb1 > bf) {
          std::cerr << "HARD LB1 UNSOUND trial=" << trial << " n=" << na << " d=" << d
                    << " lb1=" << lb1 << " bf=" << bf << "\n";
          return 1;
        }
        SharedTT ftt(1u << 12);
        uint64_t fah1 = 0, fah2 = 0;
        solver.hash_allowed_vec(allowed_sub, fah1, fah2);
        bool fg = solver.is_feasible_hard_core(pick_a.data(), na, allowed_sub, fah1, fah2, 0, d, ftt);
        if (fg != (bf < INF)) {
          std::cerr << "HARD FEAS MISMATCH trial=" << trial << " n=" << na << " d=" << d
                    << " got=" << fg << " bf=" << bf << "\n";
          return 1;
        }
        SharedTT tt(1u << 12);
        Stats st;
        for (int beta : {INF, bf + 1, bf, std::max(1, bf - 1)}) {
          int bg = -1;
          int got = solver.solve_exact_hard(pick_a.data(), na, allowed_sub, d, beta, 238, tt, bg, st);
          bool ok = (bf < beta) ? (got == bf) : (got >= beta);
          if (!ok) {
            std::cerr << "HARD ORACLE MISMATCH trial=" << trial << " n=" << na << " d=" << d
                      << " beta=" << beta << " bf=" << bf << " got=" << got << "\n";
            return 1;
          }
          hard_checks++;
        }
      }
    }

    // Audit has_zero_col_neon against exact brute-force zero-collision check on 40 subsets!
    for (int trial = 0; trial < 40; ++trial) {
      int m = 3 + (trial % 16);
      std::vector<int> C;
      std::vector<uint8_t> used(solver.A, 0);
      while (static_cast<int>(C.size()) < m) {
        int x = rng() % solver.A;
        if (!used[x]) { used[x] = 1; C.push_back(x); }
      }
      bool got = solver.has_zero_col_neon(C.data(), m, 238);
      bool exp = false;
      for (int g = 0; g < solver.G; ++g) {
        uint64_t seen[4] = {0, 0, 0, 0};
        bool ok = true;
        for (int a : C) {
          uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
          uint64_t bit = 1ULL << (p & 63);
          if (seen[p >> 6] & bit) { ok = false; break; }
          seen[p >> 6] |= bit;
        }
        if (ok) { exp = true; break; }
      }
      if (got != exp) {
        std::cerr << "ZERO_COL_NEON MISMATCH trial=" << trial << " m=" << m << " got=" << got << " exp=" << exp << "\n";
        return 1;
      }
    }

    // Audit compute_bucket_lb2 AND bit-sliced compute_batch_local_k soundness on random subsets!
    int lb2_checks = 0;
    int root_k_test = solver.init_dp_order(pool);
    ThreadScratch lb2_sc;
    std::vector<std::vector<int>> batch_test_B;
    for (int trial = 0; trial < 20; ++trial) {
      int sz = (trial < 10) ? (5 + trial * 3) : (42 + (trial - 10) * 6);
      std::vector<int> B;
      std::vector<uint8_t> used(solver.A, 0);
      while (static_cast<int>(B.size()) < sz) {
        int x = rng() % solver.A;
        if (!used[x]) { used[x] = 1; B.push_back(x); }
      }
      batch_test_B.push_back(B);
      int old_lb = solver.lb_hard_size(sz, 5, root_k_test);
      int lb2 = solver.compute_bucket_lb2(B, 5, root_k_test, old_lb, INF, lb2_sc);
      CoreEngine sub = solver.build_fast_subproblem(B, sz >= 20);
      SharedTT stt(1u << 16);
      std::vector<int> all_s(sz);
      std::iota(all_s.begin(), all_s.end(), 0);
      int bg = -1;
      Stats st;
      int exact_c = sub.solve_exact(all_s.data(), sz, 5, INF, std::min(sub.K_max, root_k_test), stt, lb2_sc, 0, bg, st);
      if (lb2 > exact_c) {
        std::cerr << "LB2 UNSOUND trial=" << trial << " sz=" << sz << " lb2=" << lb2 << " exact=" << exact_c << "\n";
        return 1;
      }
      lb2_checks++;
    }
    std::vector<uint8_t> bk, ba;
    solver.compute_batch_local_k(batch_test_B, pool, bk, ba);
    for (size_t ti = 0; ti < batch_test_B.size(); ++ti) {
      const auto& B = batch_test_B[ti];
      std::vector<uint8_t> inB(solver.A, 0);
      for (int a : B) inB[a] = 1;
      int exp_k = 0;
      bool exp_a = false;
      for (int g = 0; g < solver.G; ++g) {
        uint64_t seen[4] = {0, 0, 0, 0};
        for (int a : B) { uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g]; seen[p >> 6] |= 1ULL << (p & 63); }
        int dp = __builtin_popcountll(seen[0]) + __builtin_popcountll(seen[1]) +
                 __builtin_popcountll(seen[2]) + __builtin_popcountll(seen[3]);
        int aidx = solver.guess_to_ans[g];
        bool isa = (aidx >= 0 && inB[aidx] != 0);
        if (dp > exp_k) { exp_k = dp; exp_a = isa; }
        else if (dp == exp_k && isa) exp_a = true;
      }
      if (static_cast<int>(bk[ti]) != exp_k || (ba[ti] != 0) != exp_a) {
        std::cerr << "BITSLICED LOCAL_K MISMATCH ti=" << ti << " got=(" << (int)bk[ti] << "," << (int)ba[ti]
                  << ") exp=(" << exp_k << "," << (int)exp_a << ")\n";
        return 1;
      }
      lb2_checks++;
    }

    std::cout << "SELF-TEST PASSED: 200,000 NEON table checks + " << checks
              << " normal oracle checks + " << hard_checks
              << " hard-mode oracle checks + " << lb2_checks
              << " LB2 soundness checks (init=" << std::fixed << std::setprecision(2) << init_ms << " ms)\n";
    return 0;
  }

  if (global_mode && hard_mode && feas_only) {
    auto tg0 = std::chrono::steady_clock::now();
    auto ranked = solver.rank_all_starters(pool);
    std::vector<int> all_g_vec(solver.G);
    std::iota(all_g_vec.begin(), all_g_vec.end(), 0);

    std::vector<bool> filter_in_allowed(solver.G, true);
    int filter_in_count = solver.G;
    if (!hard_filter_in.empty()) {
      filter_in_allowed.assign(solver.G, false);
      filter_in_count = 0;
      std::unordered_map<std::string, int> w2g;
      w2g.reserve(solver.G * 2);
      for (int g = 0; g < solver.G; ++g) w2g[solver.guesses[g]] = g;
      std::ifstream fin(hard_filter_in);
      if (!fin) { std::cerr << "Failed to open --hard-filter-in: " << hard_filter_in << "\n"; return 1; }
      std::string w;
      int off = 0;
      while (fin >> w >> off) {
        auto it = w2g.find(w);
        if (it != w2g.end()) { filter_in_allowed[it->second] = true; filter_in_count++; }
      }
      std::cout << "Loaded --hard-filter-in (" << filter_in_count << "/" << solver.G << " starters)\n" << std::flush;
    }

    const bool dump_all = !hard_filter_out.empty();
    SharedTT feas_tt(1u << 22);
    std::atomic<int> next_r{0};
    std::atomic<int> checked{0};
    std::atomic<int> found_g{-1};
    std::vector<int> feas_list;
    std::mutex out_mu;

    pool.run([&](int) {
      std::vector<int> allowed_buf;
      std::array<std::vector<int>, PATTERNS> b_arr;
      int cnt[PATTERNS];
      uint8_t ap[PATTERNS];
      while (true) {
        if (!dump_all && found_g.load(std::memory_order_relaxed) >= 0) break;
        int r = next_r.fetch_add(1, std::memory_order_relaxed);
        if (r >= solver.G) break;
        int g = ranked[r].second;
        if (!filter_in_allowed[g]) continue;

        std::memset(cnt, 0, sizeof(cnt));
        int nb = 0;
        for (int a = 0; a < solver.A; ++a) {
          uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
          if (p == ALL_GREEN) continue;
          if (cnt[p] == 0) ap[nb++] = p;
          cnt[p]++;
        }
        bool ok = !(nb == 1 && cnt[ap[0]] == solver.A);
        if (ok) {
          for (int i = 0; i < nb; ++i) {
            uint8_t pat = ap[i];
            int sz = cnt[pat];
            if (sz <= 2) continue;
            uint8_t gm = solver.pat_green_mask_tbl[pat];
            int ng = __builtin_popcount(gm);
            if (ng == 4 && sz > max_depth - 1) { ok = false; break; }
            if (max_depth - 1 == 2 && sz > solver.hard_k_cap_from_gm(gm)) { ok = false; break; }
          }
        }
        if (ok) {
          for (int i = 0; i < nb; ++i) if (cnt[ap[i]] >= 3) b_arr[ap[i]].clear();
          for (int a = 0; a < solver.A; ++a) {
            uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
            if (p != ALL_GREEN && cnt[p] >= 3) b_arr[p].push_back(a);
          }
          // Sort trap buckets (3-green, 2-green, 1-green/yellow) BEFORE giant 00000 so infeasible starters fail fast!
          std::vector<uint8_t> ord;
          ord.reserve(nb);
          for (int i = 0; i < nb; ++i) {
            uint8_t pat = ap[i];
            if (cnt[pat] >= 3 && __builtin_popcount(solver.pat_green_mask_tbl[pat]) < 4) ord.push_back(pat);
          }
          std::sort(ord.begin(), ord.end(), [&](uint8_t x, uint8_t y) {
            int gx = __builtin_popcount(solver.pat_green_mask_tbl[x]);
            int gy = __builtin_popcount(solver.pat_green_mask_tbl[y]);
            if (gx != gy) return gx > gy;
            // Non-zero pattern before 00000; smaller trap buckets first
            if ((x == 0) != (y == 0)) return x != 0;
            return cnt[x] < cnt[y];
          });
          for (uint8_t pat : ord) {
            if (pat == 0 || cnt[pat] < 5) continue;
            uint64_t ah1 = solver.all_g_h1, ah2 = solver.all_g_h2;
            bool filt = solver.filter_hard_hash(all_g_vec, g, pat, allowed_buf, ah1, ah2);
            const auto& allowed_p = filt ? allowed_buf : all_g_vec;
            uint8_t gm = solver.pat_green_mask_tbl[pat];
            if (solver.lb_hard_1ply(b_arr[pat], allowed_p, gm, max_depth - 1, 238) >= INF) {
              ok = false;
              break;
            }
          }
          if (ok) {
            for (uint8_t pat : ord) {
              uint8_t gm = solver.pat_green_mask_tbl[pat];
              int ng = __builtin_popcount(gm);
              if (hard_feas_min_bucket > 0 && (ng >= 2 || cnt[pat] < hard_feas_min_bucket)) {
                continue;
              }
              if (hard_feas_max_bucket > 0 && ng < 2 && cnt[pat] > hard_feas_max_bucket) {
                continue;
              }
              uint64_t ah1 = solver.all_g_h1, ah2 = solver.all_g_h2;
              bool filt = solver.filter_hard_hash(all_g_vec, g, pat, allowed_buf, ah1, ah2);
              const auto& allowed_p = filt ? allowed_buf : all_g_vec;
              if (!solver.is_feasible_hard_core(b_arr[pat].data(), cnt[pat], allowed_p, ah1, ah2, gm, max_depth - 1, feas_tt)) {
                ok = false;
                break;
              }
            }
          }
        }
        int dc = checked.fetch_add(1, std::memory_order_relaxed) + 1;
        if (ok) {
          std::lock_guard<std::mutex> lk(out_mu);
          feas_list.push_back(g);
          if (!dump_all) {
            int expected = -1;
            if (found_g.compare_exchange_strong(expected, g)) {
              double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
              std::cout << "FOUND FEASIBLE HARD STARTER [" << dict_id << " hard max-depth=" << max_depth
                        << "]: " << solver.guesses[g] << " (after " << dc << "/" << filter_in_count
                        << ", " << std::fixed << std::setprecision(2) << el << "s)\n" << std::flush;
            }
            break;
          }
        }
        int step_log = (filter_in_count <= 2000) ? 100 : 500;
        if (dc % step_log == 0) {
          std::lock_guard<std::mutex> lk(out_mu);
          double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
          std::cout << "  ... hard feasibility checked " << dc << "/" << filter_in_count
                    << " (feasible=" << feas_list.size() << ", " << std::fixed << std::setprecision(1) << el << "s)\n"
                    << std::flush;
        }
      }
    });

    double search_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tg0).count();
    double wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_wall0).count();
    if (dump_all) {
      std::ofstream fout(hard_filter_out);
      for (int g : feas_list) fout << solver.guesses[g] << " 0\n";
      std::cout << "HARD FEASIBILITY FILTER DONE [" << dict_id << " hard max-depth=" << max_depth
                << "]: feasible=" << feas_list.size() << "/" << filter_in_count
                << " -> " << hard_filter_out << " | wall=" << std::fixed << std::setprecision(1) << wall_ms << " ms\n";
      return 0;
    }
    if (found_g.load() >= 0) {
      std::cout << "FEASIBLE [" << dict_id << " hard max-depth=" << max_depth << "]: "
                << solver.guesses[found_g.load()] << " | wall=" << std::fixed << std::setprecision(1) << wall_ms << " ms\n";
      return 0;
    }
    std::cout << "PROVEN GLOBALLY INFEASIBLE [" << dict_id << " hard max-depth=" << max_depth
              << "]: 0/" << filter_in_count << " starters feasible (refuted=" << checked.load()
              << ") | init=" << std::fixed << std::setprecision(2) << init_ms
              << " ms search=" << search_ms << " ms wall=" << wall_ms << " ms\n";
    return 2;
  }

  if (global_mode && hard_mode) {
    auto tg0 = std::chrono::steady_clock::now();
    int root_k = solver.init_dp_order(pool);
    auto ranked = solver.rank_all_starters(pool);

    const bool filter_dump_mode = !hard_filter_out.empty();
    std::vector<int> filter_in_offset(solver.G, 0);
    std::vector<bool> filter_in_allowed(solver.G, true);
    int filter_in_count = solver.G;
    if (!hard_filter_in.empty()) {
      filter_in_allowed.assign(solver.G, false);
      filter_in_count = 0;
      std::unordered_map<std::string, int> w2g;
      w2g.reserve(solver.G * 2);
      for (int g = 0; g < solver.G; ++g) w2g[solver.guesses[g]] = g;
      std::ifstream fin(hard_filter_in);
      if (!fin) { std::cerr << "Failed to open --hard-filter-in: " << hard_filter_in << "\n"; return 1; }
      std::string w;
      int off = 0;
      while (fin >> w >> off) {
        auto it = w2g.find(w);
        if (it != w2g.end()) {
          filter_in_allowed[it->second] = true;
          filter_in_offset[it->second] = filter_dump_mode ? off : 0;
          filter_in_count++;
        }
      }
      std::cout << "Loaded --hard-filter-in (" << filter_in_count << "/" << solver.G << " starters)\n" << std::flush;
    }
    std::vector<std::pair<int, int>> filter_survivors;
    std::mutex filter_mu;

    int seed_g = -1;
    int best_g = -1;
    int best_tot = filter_dump_mode ? hard_filter_cap : INF;
    std::unique_ptr<TreeNode> best_root;

    // Optional explicit seed via --word, otherwise try top ranked starters only when max_depth >= 6 (not in filter_dump_mode)
    std::vector<int> seed_order;
    if (!filter_dump_mode) {
      if (!word.empty()) {
        for (int i = 0; i < solver.G; ++i) {
          if (solver.guesses[i] == word) { seed_order.push_back(i); break; }
        }
      } else if (max_depth >= 6) {
        int max_seed_tries = std::min(solver.G, 5);
        for (int r = 0; r < max_seed_tries; ++r) seed_order.push_back(ranked[r].second);
      }
    }

    std::vector<bool> tried_seed(solver.G, false);
    for (int cand_g : seed_order) {
      if (tried_seed[cand_g]) continue;
      tried_seed[cand_g] = true;
      Stats st;
      std::unique_ptr<TreeNode> cand_root;
      int tot = solver.solve_fixed_starter_hard(cand_g, pool, shared_tt, cand_root, st, false);
      if (tot < best_tot && cand_root) {
        best_tot = tot;
        best_g = cand_g;
        seed_g = cand_g;
        best_root = std::move(cand_root);
        double t_seed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tg0).count();
        std::cout << "Hard seed " << solver.guesses[best_g] << " exact total=" << best_tot
                  << " (max-depth=" << max_depth << ", " << std::fixed << std::setprecision(1) << t_seed << " ms)\n"
                  << std::flush;
        break;
      }
    }
    if (best_g < 0) {
      std::cout << "No initial hard-mode seed (max-depth=" << max_depth << "); scanning all " << solver.G << " starters...\n"
                << std::flush;
    }

    std::vector<int> all_g_vec(solver.G);
    std::iota(all_g_vec.begin(), all_g_vec.end(), 0);

    // Phase 1: Parallel exact hard-mode refutation across ALL G starters
    //   Stage 0: Exact 4-green hard check + atomic K_green/K_yellow/K_absent LB
    //   Stage 1: Sound Normal-mode Bit-Sliced NEON LB_2 (since Hard cost >= Normal cost!)
    //   Stage 2: Fast Hard-Mode trap-bucket exact check (3-green & small buckets)
    struct HP1Starter {
      int g;
      int running_lb;
      std::vector<uint8_t> pats;
      std::vector<std::vector<int>> buckets; // unsolved sz >= 3 (excluding 4-green) sorted largest-first
      std::vector<int> blbs;
      std::vector<int> ngrs;
      int next_large = 0;
    };
    std::atomic<int> best_tot_atomic{best_tot};
    int ref_4g = 0, ref_lb0 = 0, ref_lb2 = 0, ref_trap = 0;
    std::vector<HP1Starter> hp1_active;

    // Stage 0: Zero-alloc O(1) 4-green + atomic K_atomic2 bounds
    {
      std::vector<std::vector<HP1Starter>> local_act(pool.size());
      std::atomic<int> a4g{0}, alb0{0};
      int chunk = (solver.G + pool.size() - 1) / pool.size();
      pool.run([&](int tid) {
        int r0 = tid * chunk;
        int r1 = std::min(solver.G, r0 + chunk);
        int my_4g = 0, my_lb0 = 0;
        std::array<std::vector<int>, PATTERNS> b_arr;
        int cnt[PATTERNS];
        uint8_t ap[PATTERNS];
        int blb_p[PATTERNS];
        int ngr_p[PATTERNS];
        for (int r = r0; r < r1; ++r) {
          int g = ranked[r].second;
          if (tried_seed[g] || !filter_in_allowed[g]) continue;
          int cur_best = best_tot_atomic.load(std::memory_order_relaxed);
          std::memset(cnt, 0, sizeof(cnt));
          int nb = 0;
          for (int a = 0; a < solver.A; ++a) {
            uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
            if (p == ALL_GREEN) continue;
            if (cnt[p] == 0) ap[nb++] = p;
            cnt[p]++;
          }
          if (nb == 1 && cnt[ap[0]] == solver.A) { my_lb0++; continue; }

          const uint8_t* sg_c = solver.word_chars[g].c;
          int running = solver.A + filter_in_offset[g];
          bool killed_4g = false, killed_lb = false;
          for (int i = 0; i < nb; ++i) {
            uint8_t pat = ap[i];
            int sz = cnt[pat];
            int t[5], tmp = pat;
            uint32_t has_gy = 0;
            int ngreen = 0;
            for (int k = 0; k < 5; ++k) {
              t[k] = tmp % 3;
              tmp /= 3;
              if (t[k] > 0) has_gy |= 1u << sg_c[k];
              if (t[k] == 2) ngreen++;
            }
            ngr_p[pat] = ngreen;
            if (sz == 1) { blb_p[pat] = 1; running += 1; continue; }
            if (max_depth - 1 < 2) { killed_lb = true; break; }
            if (sz == 2) { blb_p[pat] = 3; running += 3; continue; }
            if (ngreen == 4) {
              if (sz > max_depth - 1) { killed_4g = true; break; }
              int exact4 = sz * (sz + 1) / 2;
              blb_p[pat] = exact4;
              running += exact4;
              continue;
            }
            if (sz <= 4) { blb_p[pat] = 2 * sz - 1; running += 2 * sz - 1; continue; }
            int ku = root_k;
            int abs_list[5], nabs = 0;
            for (int k = 0; k < 5; ++k) {
              uint8_t ch = sg_c[k];
              if (t[k] == 2) ku = std::min(ku, solver.K_green[k][ch]);
              else if (t[k] == 1) ku = std::min(ku, solver.K_yellow[k][ch]);
              else if (!(has_gy & (1u << ch))) {
                ku = std::min(ku, solver.K_absent[ch]);
                bool dup = false;
                for (int q = 0; q < nabs; ++q) if (abs_list[q] == ch) dup = true;
                if (!dup) abs_list[nabs++] = ch;
              }
            }
            if (ngreen == 3) ku = std::min(ku, 7);
            else if (ngreen == 2) ku = std::min(ku, 27);
            else if (ngreen == 1) ku = std::min(ku, 81);
            for (int a = 0; a < nabs; ++a)
              for (int b = a + 1; b < nabs; ++b)
                ku = std::min(ku, solver.K_absent2[abs_list[a]][abs_list[b]]);
            if (nabs >= 3) {
              int abs_r[5], nar = 0;
              for (int a = 0; a < nabs; ++a) {
                int rk = solver.letter_rank[abs_list[a]];
                if (rk < 14) abs_r[nar++] = rk;
              }
              std::sort(abs_r, abs_r + nar);
              for (int a = 0; a < nar; ++a)
                for (int b = a + 1; b < nar; ++b)
                  for (int c = b + 1; c < nar; ++c)
                    ku = std::min(ku, solver.K_absent3[abs_r[a]][abs_r[b]][abs_r[c]]);
            }
            for (int k = 0; k < 5; ++k) {
              uint8_t ch = sg_c[k];
              if (t[k] == 2) {
                for (int a = 0; a < nabs; ++a) {
                  int rk = solver.letter_rank[abs_list[a]];
                  if (rk < 12) ku = std::min(ku, solver.K_gr_abs[k][ch][rk]);
                }
              } else if (t[k] == 1) {
                for (int a = 0; a < nabs; ++a) {
                  int rk = solver.letter_rank[abs_list[a]];
                  if (rk < 12) ku = std::min(ku, solver.K_yl_abs[k][ch][rk]);
                }
              }
            }
            int blb = solver.lb_hard_size(sz, max_depth - 1, ku);
            if (blb >= INF) { killed_lb = true; break; }
            blb_p[pat] = blb;
            running += blb;
          }
          if (killed_4g) { my_4g++; continue; }
          if (killed_lb || (cur_best < INF && running >= cur_best)) { my_lb0++; continue; }

          for (int i = 0; i < nb; ++i) {
            uint8_t pat = ap[i];
            if (cnt[pat] >= 3 && ngr_p[pat] < 4) b_arr[pat].clear();
          }
          for (int a = 0; a < solver.A; ++a) {
            uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
            if (p != ALL_GREEN && cnt[p] >= 3 && ngr_p[p] < 4) b_arr[p].push_back(a);
          }
          std::vector<std::pair<int, uint8_t>> unsol;
          unsol.reserve(nb);
          for (int i = 0; i < nb; ++i) {
            uint8_t pat = ap[i];
            int sz = cnt[pat];
            if (sz >= 3 && ngr_p[pat] < 4) unsol.push_back({sz, pat});
          }
          std::sort(unsol.begin(), unsol.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
          HP1Starter ps;
          ps.g = g;
          ps.running_lb = running;
          ps.pats.reserve(unsol.size());
          ps.buckets.reserve(unsol.size());
          ps.blbs.reserve(unsol.size());
          ps.ngrs.reserve(unsol.size());
          for (const auto& [sz, pat] : unsol) {
            ps.pats.push_back(pat);
            ps.buckets.push_back(b_arr[pat]);
            ps.blbs.push_back(blb_p[pat]);
            ps.ngrs.push_back(ngr_p[pat]);
          }
          local_act[tid].push_back(std::move(ps));
        }
        a4g.fetch_add(my_4g, std::memory_order_relaxed);
        alb0.fetch_add(my_lb0, std::memory_order_relaxed);
      });
      ref_4g = a4g.load();
      ref_lb0 = alb0.load();
      for (auto& v : local_act) for (auto& x : v) hp1_active.push_back(std::move(x));
    }

    // Stage 1: Sound Bit-Sliced NEON LB_2 (only when we have a finite best_tot!)
    if (best_tot < INF && !hp1_active.empty()) {
      struct H128Key {
        uint64_t h1, h2;
        uint16_t sz;
        bool operator==(const H128Key& o) const { return h1 == o.h1 && h2 == o.h2 && sz == o.sz; }
      };
      struct H128Hash {
        size_t operator()(const H128Key& k) const { return static_cast<size_t>(k.h1 ^ (k.h2 * 0x9e3779b97f4a7c15ULL) ^ k.sz); }
      };
      std::unordered_map<H128Key, int, H128Hash> lb2_cache;
      lb2_cache.reserve(100000);
      const int round_takes[] = {1, 2, 3, 4, 6, 12, 24};
      for (int rnd = 0; rnd < 7 && !hp1_active.empty(); ++rnd) {
        int take = round_takes[rnd];
        std::vector<std::vector<int>> uniq_b;
        std::vector<H128Key> uniq_k;
        std::unordered_map<H128Key, int, H128Hash> key_to_u;
        struct Ref { int si; int bi; int uidx; int cached_lb; };
        std::vector<Ref> refs;
        refs.reserve(hp1_active.size() * take);
        for (int si = 0; si < static_cast<int>(hp1_active.size()); ++si) {
          auto& ps = hp1_active[si];
          int taken = 0;
          while (ps.next_large < static_cast<int>(ps.buckets.size()) && taken < take) {
            int bi = ps.next_large;
            const auto& B = ps.buckets[bi];
            if (B.size() < 18) break;
            ps.next_large++;
            taken++;
            uint64_t h1 = 0, h2 = 0;
            for (int a : B) { h1 ^= solver.z1[a]; h2 ^= solver.z2[a]; }
            H128Key hk{h1, h2, static_cast<uint16_t>(B.size())};
            auto it = lb2_cache.find(hk);
            if (it != lb2_cache.end()) {
              refs.push_back({si, bi, -1, it->second});
            } else {
              auto it2 = key_to_u.find(hk);
              int uidx;
              if (it2 != key_to_u.end()) uidx = it2->second;
              else {
                uidx = static_cast<int>(uniq_b.size());
                key_to_u[hk] = uidx;
                uniq_b.push_back(B);
                uniq_k.push_back(hk);
              }
              refs.push_back({si, bi, uidx, 0});
            }
          }
        }
        std::vector<int> uniq_lb(uniq_b.size(), 0);
        if (!uniq_b.empty()) {
          std::vector<uint8_t> out_k, out_ans;
          solver.compute_batch_local_k(uniq_b, pool, out_k, out_ans);
          for (size_t u = 0; u < uniq_b.size(); ++u) {
            int sz = static_cast<int>(uniq_b[u].size());
            int lk = std::min(static_cast<int>(out_k[u]), root_k);
            int ha = static_cast<int>(out_ans[u]);
            uniq_lb[u] = (sz <= lk) ? (2 * sz - ha) : (3 * sz - lk - ha);
          }
          if (rnd == 0) {
            std::vector<size_t> giants;
            for (size_t u = 0; u < uniq_b.size(); ++u) {
              if (static_cast<int>(uniq_b[u].size()) >= 120) giants.push_back(u);
            }
            if (!giants.empty()) {
              std::atomic<size_t> next_gi{0};
              pool.run([&](int tid) {
                ThreadScratch& sc = scratches[tid];
                while (true) {
                  size_t gi = next_gi.fetch_add(1, std::memory_order_relaxed);
                  if (gi >= giants.size()) break;
                  size_t u = giants[gi];
                  int lk = std::min(static_cast<int>(out_k[u]), root_k);
                  int hlb = solver.compute_giant_hist_lb2(uniq_b[u], max_depth - 1, lk, out_ans[u], sc);
                  if (hlb > uniq_lb[u]) uniq_lb[u] = hlb;
                }
              });
            }
          }
          for (size_t u = 0; u < uniq_b.size(); ++u) lb2_cache[uniq_k[u]] = uniq_lb[u];
        }
        for (const auto& rf : refs) {
          auto& ps = hp1_active[rf.si];
          int l2 = (rf.uidx >= 0) ? uniq_lb[rf.uidx] : rf.cached_lb;
          if (l2 > ps.blbs[rf.bi]) {
            ps.running_lb += (l2 - ps.blbs[rf.bi]);
            ps.blbs[rf.bi] = l2;
          }
        }
        std::vector<HP1Starter> next_act;
        next_act.reserve(hp1_active.size());
        for (auto& ps : hp1_active) {
          if (ps.running_lb >= best_tot) ref_lb2++;
          else next_act.push_back(std::move(ps));
        }
        hp1_active.swap(next_act);
      }
    }

    // Stage 1b: Exact 1-ply Hard-Mode LB (lb_hard_1ply) on all non-zero-pattern buckets (pat != 0, sz >= 5)!
    // Catches Hard-Mode 3-green/4-green traps AND tightens every green/yellow bucket by 10-40 guesses!
    int ref_h1ply = 0;
    if (!hp1_active.empty()) {
      std::atomic<size_t> next_s{0};
      std::atomic<int> a_h1{0};
      std::vector<HP1Starter> next_act;
      std::mutex na_mu;
      pool.run([&](int) {
        std::vector<int> allowed_buf;
        while (true) {
          size_t si = next_s.fetch_add(1, std::memory_order_relaxed);
          if (si >= hp1_active.size()) break;
          auto& ps = hp1_active[si];
          int cur_best = best_tot_atomic.load(std::memory_order_relaxed);
          if (cur_best < INF && ps.running_lb >= cur_best) { a_h1.fetch_add(1, std::memory_order_relaxed); continue; }
          int g = ps.g;
          int running = ps.running_lb;
          bool killed = false;
          // Test highest-green buckets first (fastest trap refutation + smallest allowed_p!)
          int nb = static_cast<int>(ps.buckets.size());
          std::vector<int> order(nb);
          std::iota(order.begin(), order.end(), 0);
          std::sort(order.begin(), order.end(), [&](int x, int y) {
            if (ps.ngrs[x] != ps.ngrs[y]) return ps.ngrs[x] > ps.ngrs[y];
            return ps.buckets[x].size() > ps.buckets[y].size();
          });
          for (int bi : order) {
            uint8_t pat = ps.pats[bi];
            if (pat == 0) continue; // pat==0 has allowed_p==all_g; already tightened by Normal LB_2 / Phase 2a-norm
            int sz = static_cast<int>(ps.buckets[bi].size());
            if (sz < 5) continue;
            uint64_t ah1 = solver.all_g_h1, ah2 = solver.all_g_h2;
            bool filt = solver.filter_hard_hash(all_g_vec, g, pat, allowed_buf, ah1, ah2);
            const auto& allowed_p = filt ? allowed_buf : all_g_vec;
            uint8_t gm = solver.pat_green_mask_tbl[pat];
            int lb1 = solver.lb_hard_1ply(ps.buckets[bi], allowed_p, gm, max_depth - 1, root_k);
            if (lb1 >= INF) { killed = true; break; }
            if (lb1 > ps.blbs[bi]) {
              running += (lb1 - ps.blbs[bi]);
              ps.blbs[bi] = lb1;
              if (cur_best < INF && running >= cur_best) { killed = true; break; }
            }
          }
          if (killed) { a_h1.fetch_add(1, std::memory_order_relaxed); continue; }
          ps.running_lb = running;
          std::lock_guard<std::mutex> lk(na_mu);
          next_act.push_back(std::move(ps));
        }
      });
      ref_h1ply = a_h1.load();
      hp1_active.swap(next_act);
    }

    // Stage 2a: Fast Hard-Mode refutation solving ONLY trap buckets (ngreen >= 2) and small buckets (sz <= 32)!
    // Eliminates 95%+ of mediocre starters without ever touching their giant 00000 buckets!
    std::sort(hp1_active.begin(), hp1_active.end(), [](const HP1Starter& x, const HP1Starter& y) {
      return x.running_lb < y.running_lb;
    });
    double t_p1 = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
    std::cout << "Hard Phase 1 done in " << std::fixed << std::setprecision(2) << t_p1 << "s: "
              << "refuted_4green=" << ref_4g
              << " refuted_lb0=" << ref_lb0
              << " refuted_lb2=" << ref_lb2
              << " refuted_h1ply=" << ref_h1ply
              << " | survivors=" << hp1_active.size() << "/" << solver.G << "\n" << std::flush;

    SharedTT global_hard_tt(1u << 21);
    std::vector<HP1Starter> hp2_active;
    std::mutex hp2_mu;
    std::mutex best_mu;
    {
      std::atomic<size_t> next_si{0};
      std::atomic<int> a_trap{0};
      pool.run([&](int) {
        Stats st;
        std::vector<int> allowed_buf;
        while (true) {
          size_t si = next_si.fetch_add(1, std::memory_order_relaxed);
          if (si >= hp1_active.size()) break;
          auto& ps = hp1_active[si];
          int cur_best = best_tot_atomic.load(std::memory_order_relaxed);
          if (cur_best < INF && ps.running_lb >= cur_best) {
            a_trap.fetch_add(1, std::memory_order_relaxed);
            continue;
          }
          int g = ps.g;
          int running = ps.running_lb;
          int nb = static_cast<int>(ps.buckets.size());
          std::vector<int> s2a_order;
          std::vector<int> rem_order;
          s2a_order.reserve(nb);
          rem_order.reserve(nb);
          for (int bi = 0; bi < nb; ++bi) {
            int sz = static_cast<int>(ps.buckets[bi].size());
            if (ps.ngrs[bi] >= 2 || sz <= 65) s2a_order.push_back(bi);
            else rem_order.push_back(bi);
          }
          std::sort(s2a_order.begin(), s2a_order.end(), [&](int x, int y) {
            int px = (ps.ngrs[x] >= 2) ? (3 - ps.ngrs[x]) : 2;
            int py = (ps.ngrs[y] >= 2) ? (3 - ps.ngrs[y]) : 2;
            if (px != py) return px < py;
            return ps.buckets[x].size() < ps.buckets[y].size();
          });

          bool killed = false;
          for (int bi : s2a_order) {
            cur_best = best_tot_atomic.load(std::memory_order_relaxed);
            int old_lb = ps.blbs[bi];
            int rem_other = running - old_lb;
            int child_beta = (cur_best >= INF) ? INF : (cur_best - rem_other);
            if (child_beta <= old_lb) { killed = true; break; }
            uint64_t ah1 = solver.all_g_h1, ah2 = solver.all_g_h2;
            bool filt = solver.filter_hard_hash(all_g_vec, g, ps.pats[bi], allowed_buf, ah1, ah2);
            const auto& allowed_p = filt ? allowed_buf : all_g_vec;
            uint8_t gm = solver.pat_green_mask_tbl[ps.pats[bi]];
            int bg = -1;
            int c = solver.solve_exact_hard_core(ps.buckets[bi].data(), static_cast<int>(ps.buckets[bi].size()),
                                                 allowed_p, ah1, ah2, gm, max_depth - 1, child_beta, 238, global_hard_tt, bg, st);
            if (c >= child_beta || c >= INF) { killed = true; break; }
            running = rem_other + c;
            ps.blbs[bi] = c;
            if (cur_best < INF && running >= cur_best) { killed = true; break; }
          }
          if (killed) {
            a_trap.fetch_add(1, std::memory_order_relaxed);
            continue;
          }
          if (rem_order.empty()) {
            if (filter_dump_mode) {
              if (running < hard_filter_cap) {
                std::lock_guard<std::mutex> lk(filter_mu);
                filter_survivors.push_back({g, running - filter_in_offset[g]});
              }
            } else if (running < best_tot_atomic.load(std::memory_order_relaxed)) {
              std::lock_guard<std::mutex> lk(best_mu);
              if (running < best_tot_atomic.load(std::memory_order_relaxed)) {
                best_tot_atomic.store(running, std::memory_order_relaxed);
                best_tot = running;
                best_g = g;
                std::cout << "  NEW GLOBAL HARD BEST " << solver.guesses[g] << " total=" << best_tot
                          << " avg=" << std::fixed << std::setprecision(5) << (static_cast<double>(best_tot) / solver.A)
                          << "\n" << std::flush;
              }
            }
            continue;
          }
          // Keep ONLY the unsolved remaining buckets for Stage 2b!
          HP1Starter next_ps;
          next_ps.g = g;
          next_ps.running_lb = running;
          for (int bi : rem_order) {
            next_ps.pats.push_back(ps.pats[bi]);
            next_ps.buckets.push_back(std::move(ps.buckets[bi]));
            next_ps.blbs.push_back(ps.blbs[bi]);
            next_ps.ngrs.push_back(ps.ngrs[bi]);
          }
          std::lock_guard<std::mutex> lk(hp2_mu);
          hp2_active.push_back(std::move(next_ps));
        }
      });
      ref_trap = a_trap.load();
    }
    hp1_active.clear();
    hp1_active.shrink_to_fit();

    std::sort(hp2_active.begin(), hp2_active.end(), [](const HP1Starter& x, const HP1Starter& y) {
      return x.running_lb < y.running_lb;
    });
    double t_p2a = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
    std::cout << "Hard Phase 2a done in " << std::fixed << std::setprecision(2) << t_p2a << "s: "
              << "refuted_trap_small=" << ref_trap
              << " | hard_survivors=" << hp2_active.size() << "\n" << std::flush;

    if (filter_dump_mode && hard_filter_p2a_only) {
      for (const auto& ps : hp2_active) {
        if (ps.running_lb < hard_filter_cap) {
          filter_survivors.push_back({ps.g, ps.running_lb - filter_in_offset[ps.g]});
        }
      }
      std::sort(filter_survivors.begin(), filter_survivors.end(), [](const auto& x, const auto& y) {
        return x.second < y.second;
      });
      std::ofstream fout(hard_filter_out);
      for (const auto& [g, lb] : filter_survivors) {
        fout << solver.guesses[g] << " " << lb << "\n";
      }
      std::cout << "HARD FILTER PHASE2A-ONLY DONE [" << dict_id << " hard max-depth=" << max_depth
                << " cap=" << hard_filter_cap << "]: survivors=" << filter_survivors.size() << "/" << filter_in_count
                << " -> " << hard_filter_out << "\n";
      return 0;
    }

    std::vector<HP1Starter> hp3_active;
    std::mutex hp3_mu;
    // Stage 2b-pre: 100%-sound Compressed NEON Normal-mode exact LB on remaining large buckets (c_normal_6 <= c_hard_d!)
    // Solves giant 00000 & large buckets in ~30ms via CoreEngine + partition-refinement compression instead of
    // spending 30s each in un-compressed Hard Mode, refuting ~85% of hp2_active and removing ~200 fake slack!
    if (best_tot_atomic.load() < INF && !hp2_active.empty()) {
      const int norm_d = (max_depth == 5) ? 5 : (max_depth - 1); // c_normal_6 <= c_hard_5 (100% sound!)
      SharedTT normal_tt(1u << 21);
      std::atomic<size_t> next_n{0};
      std::atomic<size_t> done_n{0};
      std::atomic<int> ref_norm{0};
      pool.run([&](int tid) {
        SharedTT local_tt(1u << 16);
        ThreadScratch& sc = scratches[tid];
        Stats st;
        while (true) {
          size_t si = next_n.fetch_add(1, std::memory_order_relaxed);
          if (si >= hp2_active.size()) break;
          auto& ps = hp2_active[si];
          int cur_best = best_tot_atomic.load(std::memory_order_relaxed);
          if (ps.running_lb >= cur_best) { ref_norm.fetch_add(1, std::memory_order_relaxed); done_n.fetch_add(1, std::memory_order_relaxed); continue; }
          int running = ps.running_lb;
          int nb = static_cast<int>(ps.buckets.size());
          std::vector<int> order(nb);
          std::iota(order.begin(), order.end(), 0);
          // Tighten largest buckets FIRST (especially 00000!) where LB_2 gap is 150-250 guesses!
          std::sort(order.begin(), order.end(), [&](int x, int y) {
            return ps.buckets[x].size() > ps.buckets[y].size();
          });
          bool killed = false;
          for (int bi : order) {
            const auto& B = ps.buckets[bi];
            int sz = static_cast<int>(B.size());
            cur_best = best_tot_atomic.load(std::memory_order_relaxed);
            int old_lb = ps.blbs[bi];
            int rem_other = running - old_lb;
            int child_beta = cur_best - rem_other;
            if (child_beta <= old_lb) { killed = true; break; }
            uint64_t h1 = 0, h2 = 0;
            for (int a : B) { h1 ^= solver.z1[a]; h2 ^= solver.z2[a]; }
            TTValue e;
            if (normal_tt.probe(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(norm_d), e)) {
              if (e.value > old_lb) {
                running = rem_other + e.value;
                ps.blbs[bi] = e.value;
                if (running >= cur_best) { killed = true; break; }
              }
              if (e.bound == 1) continue;
            }
            CoreEngine sub = solver.build_fast_subproblem(B, sz >= 80);
            if (sz >= 120) solver.compress_subproblem_in_place(sub, sc.compress_set);
            local_tt.next_gen();
            std::vector<int> all_s(sz);
            std::iota(all_s.begin(), all_s.end(), 0);
            Hash128 sh = sub.hash_subset(all_s.data(), sz);
            int ck = std::min(sub.K_max, root_k);
            int min_qlb = sub.lb_size(sz, norm_d, ck);
            int ev = 0, eg = -1;
            int best_loc = child_beta;
            bool done = sub.prepare_candidates(all_s.data(), sz, norm_d, best_loc, ck, -1, sh, local_tt, sc, 0, st, ck, min_qlb, ev, eg);
            if (done) {
              int c = ev;
              if (c < best_loc && c < child_beta) {
                normal_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(norm_d), 1, c,
                                (eg >= 0) ? sub.local_g_to_global_g[eg] : -1);
                if (c > ps.blbs[bi]) { running += (c - ps.blbs[bi]); ps.blbs[bi] = c; }
              } else {
                int lb_store = std::min(c, child_beta);
                normal_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(norm_d), 2, lb_store, -1);
                if (lb_store > ps.blbs[bi]) { running += (lb_store - ps.blbs[bi]); ps.blbs[bi] = lb_store; }
                if (running >= cur_best || lb_store >= child_beta) { killed = true; break; }
              }
            } else {
              if (min_qlb > ps.blbs[bi]) {
                normal_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(norm_d), 2, min_qlb, -1);
                running += (min_qlb - ps.blbs[bi]);
                ps.blbs[bi] = min_qlb;
                if (running >= cur_best) { killed = true; break; }
              }
              const size_t cand_lim = (ps.pats[bi] == 0) ? 2000u : 2500u;
              if (sc.cands[0].size() <= cand_lim) {
                int bg = -1;
                int exact_floor = std::max(min_qlb, 2 * sz);
                int bc[PATTERNS]; std::memset(bc, 0, sizeof(bc));
                uint8_t ap[PATTERNS]; int bo[PATTERNS], bw[PATTERNS], bl[PATTERNS], ord[PATTERNS];
                auto cands_copy = sc.cands[0];
                for (const auto& cand : cands_copy) {
                  if (cand.lb >= best_loc) continue;
                  int r = sub.eval_candidate(all_s.data(), sz, norm_d, cand.g, best_loc, ck, local_tt, sc, 0, st,
                                             bc, ap, bo, bw, bl, ord, nullptr, false, nullptr);
                  if (r < best_loc) { best_loc = r; bg = cand.g; if (best_loc <= exact_floor) break; }
                }
                if (bg >= 0 && best_loc < child_beta) {
                  normal_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(norm_d), 1, best_loc,
                                  sub.local_g_to_global_g[bg]);
                  if (best_loc > ps.blbs[bi]) { running += (best_loc - ps.blbs[bi]); ps.blbs[bi] = best_loc; }
                } else {
                  int lb_store = std::min(best_loc, child_beta);
                  normal_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(norm_d), 2, lb_store, -1);
                  if (lb_store > ps.blbs[bi]) { running += (lb_store - ps.blbs[bi]); ps.blbs[bi] = lb_store; }
                  if (running >= cur_best || lb_store >= child_beta) { killed = true; break; }
                }
              }
            }
            if (running >= cur_best) { killed = true; break; }
          }
          size_t dn = done_n.fetch_add(1, std::memory_order_relaxed) + 1;
          if (dn % 500 == 0) {
            std::lock_guard<std::mutex> lk(best_mu);
            double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
            std::cout << "  ... Hard Phase 2a-norm progress: " << dn << "/" << hp2_active.size()
                      << " (" << std::fixed << std::setprecision(1) << el << "s, refuted=" << ref_norm.load() << ")\n" << std::flush;
          }
          if (killed) { ref_norm.fetch_add(1, std::memory_order_relaxed); continue; }
          ps.running_lb = running;
          std::lock_guard<std::mutex> lk(hp3_mu);
          hp3_active.push_back(std::move(ps));
        }
      });
      hp2_active.swap(hp3_active);
      hp3_active.clear();
      std::sort(hp2_active.begin(), hp2_active.end(), [](const HP1Starter& x, const HP1Starter& y) {
        return x.running_lb < y.running_lb;
      });
      double t_p2n = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
      std::cout << "Hard Phase 2a-norm done in " << std::fixed << std::setprecision(2) << t_p2n << "s: "
                << "refuted_norm_lb=" << ref_norm.load()
                << " | hard_survivors=" << hp2_active.size() << "\n" << std::flush;
    }

    // Stage 2b: Exact Hard-Mode branch-and-bound on remaining large buckets!
    // When max_depth is 5 or 6 and best_tot < INF, first apply the 100%-sound (max_depth+1) relaxation
    // (total_hard_{d+1}(rem) <= total_hard_d(rem)) so infeasible giant buckets never stall,
    // then verify every surviving starter (< best_tot) at exact max_depth!
    const bool use_hard_relax = ((max_depth == 5 || max_depth == 6) && best_tot < INF && !filter_dump_mode);
    std::vector<HP1Starter> exact_relax_cands;
    std::mutex relax_mu;
    SharedTT relax_hard_tt(use_hard_relax ? (1u << 21) : 16u);
    {
      std::atomic<size_t> next_si{0};
      std::atomic<size_t> done_cnt{0};
      pool.run([&](int) {
        Stats st;
        std::vector<int> allowed_buf;
        while (true) {
          size_t si = next_si.fetch_add(1, std::memory_order_relaxed);
          if (si >= hp2_active.size()) break;
          auto& ps = hp2_active[si];
          int cur_best = best_tot_atomic.load(std::memory_order_relaxed);
          if (cur_best < INF && ps.running_lb >= cur_best) {
            done_cnt.fetch_add(1, std::memory_order_relaxed);
            continue;
          }
          int g = ps.g;
          int running = ps.running_lb;
          int nb = static_cast<int>(ps.buckets.size());
          std::vector<int> order(nb);
          std::iota(order.begin(), order.end(), 0);
          std::sort(order.begin(), order.end(), [&](int x, int y) {
            return ps.buckets[x].size() < ps.buckets[y].size();
          });

          const int solve_d = use_hard_relax ? max_depth : (max_depth - 1);
          SharedTT& use_tt = use_hard_relax ? relax_hard_tt : global_hard_tt;
          bool killed = false;
          for (int bi : order) {
            cur_best = best_tot_atomic.load(std::memory_order_relaxed);
            int old_lb = ps.blbs[bi];
            int rem_other = running - old_lb;
            int child_beta = (cur_best >= INF) ? INF : (cur_best - rem_other);
            if (child_beta <= old_lb) { killed = true; break; }
            uint64_t ah1 = solver.all_g_h1, ah2 = solver.all_g_h2;
            bool filt = solver.filter_hard_hash(all_g_vec, g, ps.pats[bi], allowed_buf, ah1, ah2);
            const auto& allowed_p = filt ? allowed_buf : all_g_vec;
            uint8_t gm = solver.pat_green_mask_tbl[ps.pats[bi]];
            int bg = -1;
            int c = solver.solve_exact_hard_core(ps.buckets[bi].data(), static_cast<int>(ps.buckets[bi].size()),
                                                 allowed_p, ah1, ah2, gm, solve_d, child_beta, 238, use_tt, bg, st);
            if (c >= child_beta || c >= INF) { killed = true; break; }
            running = rem_other + c;
            if (!use_hard_relax) ps.blbs[bi] = c;
            else if (c > ps.blbs[bi]) ps.blbs[bi] = c;
            if (cur_best < INF && running >= cur_best) { killed = true; break; }
          }
          size_t dc = done_cnt.fetch_add(1, std::memory_order_relaxed) + 1;
          if (!killed && use_hard_relax) {
            ps.running_lb = running;
            std::lock_guard<std::mutex> lk(relax_mu);
            exact_relax_cands.push_back(std::move(ps));
          } else if (!killed && filter_dump_mode && running < hard_filter_cap) {
            std::lock_guard<std::mutex> lk(filter_mu);
            filter_survivors.push_back({g, running - filter_in_offset[g]});
          } else if (!killed && !filter_dump_mode && running < best_tot_atomic.load(std::memory_order_relaxed)) {
            std::lock_guard<std::mutex> lk(best_mu);
            if (running < best_tot_atomic.load(std::memory_order_relaxed)) {
              best_tot_atomic.store(running, std::memory_order_relaxed);
              best_tot = running;
              best_g = g;
              std::cout << "  NEW GLOBAL HARD BEST " << solver.guesses[g] << " total=" << best_tot
                        << " avg=" << std::fixed << std::setprecision(5) << (static_cast<double>(best_tot) / solver.A)
                        << " (" << dc << "/" << hp2_active.size() << ")\n" << std::flush;
            }
          }
          if (dc % 50 == 0) {
            std::lock_guard<std::mutex> lk(best_mu);
            double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
            std::cout << "  ... Hard Phase 2b progress: " << dc << "/" << hp2_active.size()
                      << " (" << std::fixed << std::setprecision(1) << el << "s, best=" << best_tot
                      << (use_hard_relax ? (", relax_pass=" + std::to_string(exact_relax_cands.size())) : "") << ")\n"
                      << std::flush;
          }
        }
      });
    }
    if (use_hard_relax) {
      std::sort(exact_relax_cands.begin(), exact_relax_cands.end(), [](const HP1Starter& x, const HP1Starter& y) {
        return x.running_lb < y.running_lb;
      });
      std::cout << "Hard Phase 2b d=" << (max_depth + 1) << " relaxation done: " << exact_relax_cands.size()
                << " starter(s) beat " << best_tot << " at d=" << (max_depth + 1)
                << "; verifying at exact max-depth=" << max_depth << "...\n" << std::flush;
      std::atomic<size_t> next_v{0};
      pool.run([&](int) {
        Stats st;
        std::vector<int> allowed_buf;
        while (true) {
          size_t vi = next_v.fetch_add(1, std::memory_order_relaxed);
          if (vi >= exact_relax_cands.size()) break;
          auto& ps = exact_relax_cands[vi];
          int cur_best = best_tot_atomic.load(std::memory_order_relaxed);
          if (ps.running_lb >= cur_best) continue;
          int g = ps.g;
          int running = ps.running_lb;
          int nb = static_cast<int>(ps.buckets.size());
          std::vector<int> order(nb);
          std::iota(order.begin(), order.end(), 0);
          std::sort(order.begin(), order.end(), [&](int x, int y) {
            return ps.buckets[x].size() < ps.buckets[y].size();
          });
          bool killed = false;
          for (int bi : order) {
            cur_best = best_tot_atomic.load(std::memory_order_relaxed);
            int old_lb = ps.blbs[bi];
            int rem_other = running - old_lb;
            int child_beta = cur_best - rem_other;
            if (child_beta <= old_lb) { killed = true; break; }
            uint64_t ah1 = solver.all_g_h1, ah2 = solver.all_g_h2;
            bool filt = solver.filter_hard_hash(all_g_vec, g, ps.pats[bi], allowed_buf, ah1, ah2);
            const auto& allowed_p = filt ? allowed_buf : all_g_vec;
            uint8_t gm = solver.pat_green_mask_tbl[ps.pats[bi]];
            int bg = -1;
            int c = solver.solve_exact_hard_core(ps.buckets[bi].data(), static_cast<int>(ps.buckets[bi].size()),
                                                 allowed_p, ah1, ah2, gm, max_depth - 1, child_beta, 238, global_hard_tt, bg, st);
            if (c >= child_beta || c >= INF) { killed = true; break; }
            running = rem_other + c;
            if (running >= cur_best) { killed = true; break; }
          }
          if (!killed && running < best_tot_atomic.load(std::memory_order_relaxed)) {
            std::lock_guard<std::mutex> lk(best_mu);
            if (running < best_tot_atomic.load(std::memory_order_relaxed)) {
              best_tot_atomic.store(running, std::memory_order_relaxed);
              best_tot = running;
              best_g = g;
              std::cout << "  NEW GLOBAL HARD MAX-" << max_depth << " BEST " << solver.guesses[g] << " total=" << best_tot
                        << " avg=" << std::fixed << std::setprecision(5) << (static_cast<double>(best_tot) / solver.A)
                        << "\n" << std::flush;
            }
          }
        }
      });
    }

    double search_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tg0).count();
    double wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_wall0).count();
    if (filter_dump_mode) {
      std::sort(filter_survivors.begin(), filter_survivors.end(), [](const auto& x, const auto& y) {
        return x.second < y.second;
      });
      std::ofstream fout(hard_filter_out);
      for (const auto& [g, cost] : filter_survivors) {
        fout << solver.guesses[g] << " " << cost << "\n";
      }
      std::cout << "HARD FILTER DONE [" << dict_id << " hard max-depth=" << max_depth << " cap=" << hard_filter_cap
                << "]: survivors=" << filter_survivors.size() << "/" << filter_in_count
                << " -> " << hard_filter_out
                << " | search=" << std::fixed << std::setprecision(1) << search_ms << " ms\n";
      return 0;
    }
    if (best_g < 0 || best_tot >= INF) {
      std::cout << "PROVEN GLOBALLY INFEASIBLE [" << dict_id << " hard max-depth=" << max_depth
                << "]: 0/" << solver.G << " starters feasible | init=" << std::fixed << std::setprecision(2)
                << init_ms << " ms search=" << search_ms << " ms wall=" << wall_ms << " ms\n";
      return 2;
    }

    if (best_g != seed_g || !best_root) {
      Stats fin_st;
      best_tot = solver.solve_fixed_starter_hard(best_g, pool, shared_tt, best_root, fin_st, false);
    }
    std::vector<int> counts;
    int vtot = 0, md = 0;
    solver.verify_and_stats(best_root.get(), counts, vtot, md, true);
    if (vtot != best_tot) { std::cerr << "GLOBAL HARD VERIFY MISMATCH\n"; return 3; }
    double avg = static_cast<double>(best_tot) / solver.A;
    std::cout << "PROVEN GLOBAL OPTIMUM [" << dict_id << " hard max-depth=" << max_depth << "]: "
              << solver.guesses[best_g] << " total=" << best_tot << " avg=" << std::fixed << std::setprecision(5) << avg
              << " max=" << md << " dist=[";
    for (size_t k = 0; k < counts.size(); ++k) { if (k) std::cout << ","; std::cout << counts[k]; }
    std::cout << "] | total_checked=" << solver.G
              << " | init=" << std::setprecision(2) << init_ms << " ms"
              << " search=" << search_ms << " ms wall=" << wall_ms << " ms\n";
    if (!out_path.empty()) {
      std::ofstream fout(out_path);
      fout << "{\"word\":\"" << solver.guesses[best_g] << "\","
           << "\"dict\":\"" << dict_id << "\","
           << "\"mode\":\"avg-exact\","
           << "\"hard\":true,"
           << "\"words\":" << solver.A << ","
           << "\"total\":" << best_tot << ","
           << "\"avg\":" << std::fixed << std::setprecision(5) << avg << ","
           << "\"maxDepth\":" << md << ","
           << "\"counts\":[";
      for (size_t k = 0; k < counts.size(); ++k) { if (k) fout << ","; fout << counts[k]; }
      fout << "],\"tree\":";
      solver.write_tree_json(fout, best_root.get());
      fout << "}\n";
    }
    return 0;
  }

  if (global_mode) {
    auto tg0 = std::chrono::steady_clock::now();
    SharedTT global_tt(1u << 21);
    int root_k = solver.init_dp_order(pool);
    auto ranked = solver.rank_all_starters(pool);

    // Seed with --word if given, else scan top ranked starters for first feasible seed (or best_tot=INF for infeasibility proof!)
    int seed_g = -1;
    int best_g = -1;
    int best_tot = INF;
    std::unique_ptr<TreeNode> best_root;
    std::vector<int> seed_order;
    if (!word.empty()) {
      for (int i = 0; i < solver.G; ++i) {
        if (solver.guesses[i] == word) { seed_order.push_back(i); break; }
      }
    }
    int max_seed_tries = std::min(solver.G, (max_depth <= 4) ? 0 : 25);
    for (int r = 0; r < max_seed_tries; ++r) seed_order.push_back(ranked[r].second);
    std::vector<bool> tried_seed(solver.G, false);
    for (int cand_g : seed_order) {
      if (tried_seed[cand_g]) continue;
      tried_seed[cand_g] = true;
      Stats seed_st;
      std::unique_ptr<TreeNode> cand_root;
      int tot = solver.solve_fixed_starter(cand_g, pool, shared_tt, scratches, cand_root, seed_st, false, &global_tt);
      if (tot < best_tot && cand_root) {
        best_tot = tot;
        best_g = cand_g;
        seed_g = cand_g;
        best_root = std::move(cand_root);
        double t_seed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tg0).count();
        std::cout << "Seed #1 " << solver.guesses[best_g] << " exact total=" << best_tot
                  << " (K_max=" << root_k << ", " << std::fixed << std::setprecision(1) << t_seed << " ms)\n" << std::flush;
        break;
      }
    }
    if (best_g < 0) {
      std::cout << "No feasible seed in top " << max_seed_tries << " starters (max-depth=" << max_depth
                << "); running exhaustive largest-bucket-first feasibility check across all " << solver.G << " starters...\n"
                << std::flush;
      // Fast 100%-exact feasibility check across ALL G starters: test largest buckets first!
      // A starter is infeasible iff ANY single bucket is infeasible at d = max_depth - 1.
      SharedTT zc_tt(1u << 21);
      std::atomic<int> next_r{0};
      std::atomic<int> ref_infeas{0};
      std::atomic<int> found_g{-1};
      std::mutex log_mu;
      pool.run([&](int tid) {
        SharedTT local_tt(1u << 16);
        ThreadScratch& sc = scratches[tid];
        Stats st;
        std::array<std::vector<int>, PATTERNS> b_arr;
        int cnt[PATTERNS];
        uint8_t ap[PATTERNS];
        while (true) {
          if (found_g.load(std::memory_order_relaxed) >= 0) break;
          int r = next_r.fetch_add(1, std::memory_order_relaxed);
          if (r >= solver.G) break;
          int g = ranked[r].second;
          if (tried_seed[g]) { ref_infeas.fetch_add(1, std::memory_order_relaxed); continue; }
          std::memset(cnt, 0, sizeof(cnt));
          int nb = 0;
          for (int a = 0; a < solver.A; ++a) {
            uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
            if (p == ALL_GREEN) continue;
            if (cnt[p] == 0) ap[nb++] = p;
            cnt[p]++;
          }
          if (nb == 1 && cnt[ap[0]] == solver.A) { ref_infeas.fetch_add(1, std::memory_order_relaxed); continue; }
          for (int i = 0; i < nb; ++i) b_arr[ap[i]].clear();
          for (int a = 0; a < solver.A; ++a) {
            uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
            if (p != ALL_GREEN) b_arr[p].push_back(a);
          }
          // Sort buckets LARGEST-FIRST so infeasible giant buckets fail immediately!
          std::sort(ap, ap + nb, [&](uint8_t x, uint8_t y) { return cnt[x] > cnt[y]; });
          bool infeas = false;
          for (int i = 0; i < nb; ++i) {
            uint8_t pat = ap[i];
            int sz = cnt[pat];
            if (sz <= 1) continue;
            if (max_depth - 1 < 2) { infeas = true; break; }
            if (sz == 2) continue;
            const auto& B = b_arr[pat];
            uint64_t h1 = 0, h2 = 0;
            for (int a : B) { h1 ^= solver.z1[a]; h2 ^= solver.z2[a]; }
            TTValue e;
            if (global_tt.probe(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), e)) {
              if (e.value >= INF) { infeas = true; break; }
              if (e.bound == 1 && e.value < INF) continue;
            }
            if (max_depth == 4) {
              // Fast pure-feasibility d=3 check (no cost optimization!)
              bool ok = solver.is_feasible_d3_fast(B, root_k, zc_tt);
              if (!ok) {
                global_tt.store(h1, h2, static_cast<uint16_t>(sz), 3, 2, INF, -1);
                infeas = true;
                break;
              } else {
                global_tt.store(h1, h2, static_cast<uint16_t>(sz), 3, 1, 1, -1);
              }
              continue;
            }
            CoreEngine sub = solver.build_fast_subproblem(B, sz >= 40);
            local_tt.next_gen();
            std::vector<int> all_s(sz);
            std::iota(all_s.begin(), all_s.end(), 0);
            int bg = -1;
            int c = sub.solve_exact(all_s.data(), sz, max_depth - 1, INF,
                                    std::min(sub.K_max, root_k), local_tt, sc, 0, bg, st);
            if (c >= INF) {
              global_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 2, INF, -1);
              infeas = true;
              break;
            } else {
              global_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(max_depth - 1), 1, c,
                              (bg >= 0) ? sub.local_g_to_global_g[bg] : -1);
            }
          }
          if (infeas) {
            int done = ref_infeas.fetch_add(1, std::memory_order_relaxed) + 1;
            if (done % 1000 == 0) {
              std::lock_guard<std::mutex> lk(log_mu);
              double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
              std::cout << "  ... feasibility refuted " << done << "/" << solver.G
                        << " (" << std::fixed << std::setprecision(1) << el << "s)\n" << std::flush;
            }
          } else {
            int expected = -1;
            found_g.compare_exchange_strong(expected, g);
            break;
          }
        }
      });
      int fg = found_g.load();
      if (fg < 0) {
        double search_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tg0).count();
        double wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_wall0).count();
        std::cout << "PROVEN GLOBALLY INFEASIBLE [" << dict_id << " normal max-depth=" << max_depth
                  << "]: 0/" << solver.G << " starters feasible (refuted=" << ref_infeas.load()
                  << ") | init=" << std::fixed << std::setprecision(2)
                  << init_ms << " ms search=" << search_ms << " ms wall=" << wall_ms << " ms\n";
        return 2;
      }
      // Found a feasible starter! Seed with it and continue full global optimization!
      Stats seed_st;
      int tot = solver.solve_fixed_starter(fg, pool, shared_tt, scratches, best_root, seed_st, false, &global_tt);
      best_tot = tot;
      best_g = fg;
      seed_g = fg;
      tried_seed[fg] = true;
      std::cout << "Found feasible starter " << solver.guesses[fg] << " exact total=" << best_tot << "\n" << std::flush;
    }

    // When proving Normal max-depth 5 globally, use the 100%-sound max-depth 6 relaxation
    // (total_6(g) <= total_5(g)) to refute 99.95% of all 14,855 starters without stalling on
    // infeasible depth-4 giant buckets, then verify every starter with total_6(g) < best_tot
    // at exact max-depth 5!
    const int target_max_depth = solver.max_depth;
    const bool use_d6_relax = (target_max_depth == 5 && best_tot < INF);
    if (use_d6_relax) {
      solver.max_depth = 6;
      global_tt.next_gen();
    }

    // Phase 1: Staged 1024-bucket Bit-Sliced NEON CSA refutation + Round-1 Giant Histogram LB + NEON n<=24 + Stage-2 small solves!
    struct P1Starter {
      int g;
      int running_lb;
      std::vector<std::vector<int>> buckets; // unsolved sz >= 5 sorted largest-first
      std::vector<int> blbs;
      int next_large = 0;
    };
    int ref_s0 = 0, ref_s1 = 0, ref_s2 = 0;
    std::vector<P1Starter> p1_active;

    // Stage 0: Zero-alloc O(1) K_atomic2 (1/2/3-letter supersets) + n=1..4 exact base cases + global_tt probes!
    {
      std::vector<std::vector<P1Starter>> local_act(pool.size());
      std::atomic<int> local_ref0{0};
      int chunk = (solver.G + pool.size() - 1) / pool.size();
      pool.run([&](int tid) {
        int r0 = tid * chunk;
        int r1 = std::min(solver.G, r0 + chunk);
        int my_ref = 0;
        std::array<std::vector<int>, PATTERNS> b_arr;
        int cnt[PATTERNS];
        uint8_t ap[PATTERNS];
        int blb_p[PATTERNS];
        for (int r = r0; r < r1; ++r) {
          int g = ranked[r].second;
          if (tried_seed[g]) continue;
          std::memset(cnt, 0, sizeof(cnt));
          int nb = 0;
          for (int a = 0; a < solver.A; ++a) {
            uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
            if (p == ALL_GREEN) continue;
            if (cnt[p] == 0) ap[nb++] = p;
            cnt[p]++;
          }
          if (nb == 1 && cnt[ap[0]] == solver.A) { my_ref++; continue; }

          const uint8_t* sg_c = solver.word_chars[g].c;
          int running = solver.A;
          bool killed = false;
          for (int i = 0; i < nb; ++i) {
            uint8_t pat = ap[i];
            int sz = cnt[pat];
            if (sz == 1) { running += 1; continue; }
            if (sz == 2) { running += 3; continue; }
            if (sz <= 4) { running += 2 * sz - 1; continue; }
            int t[5], tmp = pat;
            uint32_t has_gy = 0;
            int ngreen = 0;
            for (int k = 0; k < 5; ++k) { t[k] = tmp % 3; tmp /= 3; if (t[k] > 0) has_gy |= 1u << sg_c[k]; }
            int ku = root_k;
            int abs_list[5], nabs = 0;
            for (int k = 0; k < 5; ++k) {
              uint8_t ch = sg_c[k];
              if (t[k] == 2) { ku = std::min(ku, solver.K_green[k][ch]); ngreen++; }
              else if (t[k] == 1) ku = std::min(ku, solver.K_yellow[k][ch]);
              else if (!(has_gy & (1u << ch))) {
                ku = std::min(ku, solver.K_absent[ch]);
                bool dup = false;
                for (int q = 0; q < nabs; ++q) if (abs_list[q] == ch) dup = true;
                if (!dup) abs_list[nabs++] = ch;
              }
            }
            if (ngreen == 4) ku = std::min(ku, 6);
            else if (ngreen == 3) ku = std::min(ku, 36);
            for (int a = 0; a < nabs; ++a)
              for (int b = a + 1; b < nabs; ++b)
                ku = std::min(ku, solver.K_absent2[abs_list[a]][abs_list[b]]);
            if (nabs >= 3) {
              int abs_r[5], nar = 0;
              for (int a = 0; a < nabs; ++a) {
                int rk = solver.letter_rank[abs_list[a]];
                if (rk < 14) abs_r[nar++] = rk;
              }
              std::sort(abs_r, abs_r + nar);
              for (int a = 0; a < nar; ++a)
                for (int b = a + 1; b < nar; ++b)
                  for (int c = b + 1; c < nar; ++c)
                    ku = std::min(ku, solver.K_absent3[abs_r[a]][abs_r[b]][abs_r[c]]);
            }
            for (int k = 0; k < 5; ++k) {
              uint8_t ch = sg_c[k];
              if (t[k] == 2) {
                for (int a = 0; a < nabs; ++a) {
                  int rk = solver.letter_rank[abs_list[a]];
                  if (rk < 12) ku = std::min(ku, solver.K_gr_abs[k][ch][rk]);
                }
              } else if (t[k] == 1) {
                for (int a = 0; a < nabs; ++a) {
                  int rk = solver.letter_rank[abs_list[a]];
                  if (rk < 12) ku = std::min(ku, solver.K_yl_abs[k][ch][rk]);
                }
              }
            }
            int blb = solver.lb_hard_size(sz, solver.max_depth - 1, ku);
            if (blb >= INF) { killed = true; break; }
            blb_p[pat] = blb;
            running += blb;
          }
          if (killed || running >= best_tot) { my_ref++; continue; }

          // Survived fast K_atomic2 check: populate buckets once (reusing b_arr!), apply exact n=3,4 & global_tt!
          for (int i = 0; i < nb; ++i) {
            if (cnt[ap[i]] >= 3) b_arr[ap[i]].clear();
          }
          for (int a = 0; a < solver.A; ++a) {
            uint8_t p = solver.table_T[static_cast<size_t>(a) * solver.G_pad + g];
            if (p != ALL_GREEN && cnt[p] >= 3) b_arr[p].push_back(a);
          }
          std::vector<std::pair<int, int>> unsol;
          unsol.reserve(nb);
          for (int i = 0; i < nb; ++i) {
            uint8_t pat = ap[i];
            int sz = cnt[pat];
            if (sz <= 2) continue;
            const auto& B = b_arr[pat];
            if (sz == 3) {
              int dg = -1;
              int rr = solver.solve_n3_hard_fast(B.data(), solver.max_depth - 1, dg);
              int ex = (rr >= 0) ? rr : 6;
              running += (ex - 5);
            } else if (sz == 4) {
              int dg = -1;
              int rr = solver.solve_n4_hard_fast(B.data(), solver.max_depth - 1, dg);
              int ex = (rr >= 0) ? rr : 8;
              running += (ex - 7);
            } else {
              uint64_t h1 = 0, h2 = 0;
              for (int a : B) { h1 ^= solver.z1[a]; h2 ^= solver.z2[a]; }
              TTValue e;
              int blb = blb_p[pat];
              bool exact_hit = false;
              if (global_tt.probe(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(solver.max_depth - 1), e)) {
                if (e.bound == 1) {
                  running += (e.value - blb);
                  exact_hit = true;
                } else if (e.bound == 2 && e.value > blb) {
                  running += (e.value - blb);
                  blb = e.value;
                  blb_p[pat] = blb;
                }
              }
              if (!exact_hit) unsol.push_back({sz, pat});
            }
          }
          if (running >= best_tot) { my_ref++; continue; }
          std::sort(unsol.begin(), unsol.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
          P1Starter ps;
          ps.g = g;
          ps.running_lb = running;
          ps.buckets.reserve(unsol.size());
          ps.blbs.reserve(unsol.size());
          for (const auto& [sz, pat] : unsol) {
            ps.buckets.push_back(b_arr[pat]);
            ps.blbs.push_back(blb_p[pat]);
          }
          local_act[tid].push_back(std::move(ps));
        }
        local_ref0.fetch_add(my_ref, std::memory_order_relaxed);
      });
      ref_s0 = local_ref0.load();
      for (auto& v : local_act) for (auto& x : v) p1_active.push_back(std::move(x));
    }

    // Staged Bit-Sliced NEON Rounds on buckets of size >= 32 (smoother schedule {1,2,3,4,6,12} + sz>450 giant hist!)
    struct H128Key {
      uint64_t h1, h2;
      uint16_t sz;
      bool operator==(const H128Key& o) const { return h1 == o.h1 && h2 == o.h2 && sz == o.sz; }
    };
    struct H128Hash {
      size_t operator()(const H128Key& k) const { return static_cast<size_t>(k.h1 ^ (k.h2 * 0x9e3779b97f4a7c15ULL) ^ k.sz); }
    };
    std::unordered_map<H128Key, int, H128Hash> lb2_cache;
    lb2_cache.reserve(100000);

    const int round_takes[] = {1, 2, 3, 4, 6, 12, 24};
    for (int rnd = 0; rnd < 7 && !p1_active.empty(); ++rnd) {
      int take = round_takes[rnd];
      std::vector<std::vector<int>> uniq_b;
      std::vector<H128Key> uniq_k;
      std::unordered_map<H128Key, int, H128Hash> key_to_u;
      struct Ref { int si; int bi; int uidx; int cached_lb; };
      std::vector<Ref> refs;
      refs.reserve(p1_active.size() * take);

      for (int si = 0; si < static_cast<int>(p1_active.size()); ++si) {
        auto& ps = p1_active[si];
        int taken = 0;
        while (ps.next_large < static_cast<int>(ps.buckets.size()) && taken < take) {
          int bi = ps.next_large;
          const auto& B = ps.buckets[bi];
          if (B.size() < 18) break;
          ps.next_large++;
          taken++;
          uint64_t h1 = 0, h2 = 0;
          for (int a : B) { h1 ^= solver.z1[a]; h2 ^= solver.z2[a]; }
          H128Key hk{h1, h2, static_cast<uint16_t>(B.size())};
          auto it = lb2_cache.find(hk);
          if (it != lb2_cache.end()) {
            refs.push_back({si, bi, -1, it->second});
          } else {
            auto it2 = key_to_u.find(hk);
            int uidx;
            if (it2 != key_to_u.end()) {
              uidx = it2->second;
            } else {
              uidx = static_cast<int>(uniq_b.size());
              key_to_u[hk] = uidx;
              uniq_b.push_back(B);
              uniq_k.push_back(hk);
            }
            refs.push_back({si, bi, uidx, 0});
          }
        }
      }

      std::vector<int> uniq_lb(uniq_b.size(), 0);
      if (!uniq_b.empty()) {
        std::vector<uint8_t> out_k, out_ans;
        solver.compute_batch_local_k(uniq_b, pool, out_k, out_ans);
        for (size_t u = 0; u < uniq_b.size(); ++u) {
          int sz = static_cast<int>(uniq_b[u].size());
          int lk = std::min(static_cast<int>(out_k[u]), root_k);
          int ha = static_cast<int>(out_ans[u]);
          uniq_lb[u] = (sz <= lk) ? (2 * sz - ha) : (3 * sz - lk - ha);
        }
        // Only run Pass-2 Histogram LB on truly giant buckets (sz > 450 where sub-buckets exceed local_k)!
        if (rnd == 0) {
          std::vector<size_t> giants;
          for (size_t u = 0; u < uniq_b.size(); ++u) {
            if (static_cast<int>(uniq_b[u].size()) > 450) giants.push_back(u);
          }
          if (!giants.empty()) {
            std::atomic<size_t> next_gi{0};
            pool.run([&](int tid) {
              ThreadScratch& sc = scratches[tid];
              while (true) {
                size_t gi = next_gi.fetch_add(1, std::memory_order_relaxed);
                if (gi >= giants.size()) break;
                size_t u = giants[gi];
                int lk = std::min(static_cast<int>(out_k[u]), root_k);
                int hlb = solver.compute_giant_hist_lb2(uniq_b[u], solver.max_depth - 1, lk, out_ans[u], sc);
                if (hlb > uniq_lb[u]) uniq_lb[u] = hlb;
              }
            });
          }
        }
        for (size_t u = 0; u < uniq_b.size(); ++u) {
          lb2_cache[uniq_k[u]] = uniq_lb[u];
          global_tt.store(uniq_k[u].h1, uniq_k[u].h2, uniq_k[u].sz,
                          static_cast<uint8_t>(solver.max_depth - 1), 2, uniq_lb[u], -1);
        }
      }

      for (const auto& rf : refs) {
        auto& ps = p1_active[rf.si];
        int l2 = (rf.uidx >= 0) ? uniq_lb[rf.uidx] : rf.cached_lb;
        if (l2 > ps.blbs[rf.bi]) {
          ps.running_lb += (l2 - ps.blbs[rf.bi]);
          ps.blbs[rf.bi] = l2;
        }
      }

      std::vector<P1Starter> next_act;
      next_act.reserve(p1_active.size());
      for (auto& ps : p1_active) {
        if (ps.running_lb >= best_tot) ref_s1++;
        else next_act.push_back(std::move(ps));
      }
      p1_active.swap(next_act);
    }

    // Stage 1b + Stage 2 (parallel 1 starter/thread on ONLY the small leftover p1_active):
    //   1) Fast NEON n<=24 LB_2 on remaining sz=5..24 buckets (largest-first, aborts immediately!)
    //   2) Exact solve of tiny buckets sz<=30 (smallest-first, caching in global_tt!)
    std::atomic<int> ref_s1b{0}, ref_s2_atom{0};
    std::mutex surv_mu;
    std::vector<std::pair<int, int>> survivors; // (running_lb, g)
    {
      std::atomic<size_t> next_p{0};
      pool.run([&](int tid) {
        SharedTT local_tt(1u << 14);
        ThreadScratch& sc = scratches[tid];
        Stats st;
        while (true) {
          size_t idx = next_p.fetch_add(1, std::memory_order_relaxed);
          if (idx >= p1_active.size()) break;
          auto& ps = p1_active[idx];
          int running = ps.running_lb;
          bool killed = false;
          // Remaining buckets from next_large..end (sz <= 24) using fast 16-wide NEON!
          for (int bi = ps.next_large; bi < static_cast<int>(ps.buckets.size()); ++bi) {
            const auto& B = ps.buckets[bi];
            int sz = static_cast<int>(B.size());
            if (sz < 5) continue;
            uint64_t h1 = 0, h2 = 0;
            for (int a : B) { h1 ^= solver.z1[a]; h2 ^= solver.z2[a]; }
            TTValue e;
            if (global_tt.probe(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(solver.max_depth - 1), e)) {
              if (e.value > ps.blbs[bi]) {
                running += (e.value - ps.blbs[bi]);
                ps.blbs[bi] = e.value;
                if (running >= best_tot) { killed = true; break; }
              }
              if (e.bound == 1) continue;
            }
            int target_lb = ps.blbs[bi] + (best_tot - running);
            int l2 = solver.compute_bucket_lb2(B, solver.max_depth - 1, root_k, ps.blbs[bi], target_lb, sc);
            if (l2 > ps.blbs[bi]) {
              running += (l2 - ps.blbs[bi]);
              ps.blbs[bi] = l2;
              global_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(solver.max_depth - 1), 2, l2, -1);
              if (running >= best_tot) { killed = true; break; }
            }
          }
          if (killed) { ref_s1b.fetch_add(1, std::memory_order_relaxed); continue; }

          // Stage 2: Exact solve of small buckets (sz <= 30, smallest-first)
          for (int bi = static_cast<int>(ps.buckets.size()) - 1; bi >= 0; --bi) {
            const auto& B = ps.buckets[bi];
            int sz = static_cast<int>(B.size());
            if (sz > 30) break;
            if (sz < 5) continue;
            uint64_t h1 = 0, h2 = 0;
            for (int a : B) { h1 ^= solver.z1[a]; h2 ^= solver.z2[a]; }
            TTValue e;
            if (global_tt.probe(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(solver.max_depth - 1), e)) {
              if (e.bound == 1) {
                running += (e.value - ps.blbs[bi]);
                ps.blbs[bi] = e.value;
                if (running >= best_tot) { killed = true; break; }
                continue;
              } else if (e.bound == 2 && e.value > ps.blbs[bi]) {
                running += (e.value - ps.blbs[bi]);
                ps.blbs[bi] = e.value;
                if (running >= best_tot) { killed = true; break; }
              }
            }
            int old_lb = ps.blbs[bi];
            int rem_other = running - old_lb;
            int child_beta = (best_tot >= INF) ? INF : (best_tot - rem_other);
            if (child_beta <= old_lb) { killed = true; break; }
            CoreEngine sub = solver.build_fast_subproblem(B, sz >= 20);
            local_tt.next_gen();
            std::vector<int> all_s(sz);
            std::iota(all_s.begin(), all_s.end(), 0);
            int bg = -1;
            int c = sub.solve_exact(all_s.data(), sz, solver.max_depth - 1, child_beta,
                                    std::min(sub.K_max, root_k), local_tt, sc, 0, bg, st);
            if (c < child_beta && c < INF) {
              global_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(solver.max_depth - 1), 1, c,
                              (bg >= 0) ? sub.local_g_to_global_g[bg] : -1);
              ps.blbs[bi] = c;
              running = rem_other + c;
            } else {
              global_tt.store(h1, h2, static_cast<uint16_t>(sz), static_cast<uint8_t>(solver.max_depth - 1), 2, child_beta, -1);
              killed = true;
              break;
            }
            if (running >= best_tot) { killed = true; break; }
          }
          if (killed) { ref_s2_atom.fetch_add(1, std::memory_order_relaxed); continue; }
          std::lock_guard<std::mutex> lk(surv_mu);
          survivors.push_back({running, ps.g});
        }
      });
    }
    ref_s1 += ref_s1b.load();
    ref_s2 = ref_s2_atom.load();

    double t_p1 = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
    std::cout << "Phase 1 done in " << std::fixed << std::setprecision(2) << t_p1 << "s: "
              << "refuted_lb1=" << ref_s0
              << " refuted_lb2=" << ref_s1
              << " refuted_small=" << ref_s2
              << " | survivors=" << survivors.size() << "/" << (solver.G - 1) << "\n" << std::flush;

    // Phase 2a: Parallel 1-survivor/thread refutation solving all buckets sz <= 110 (refutes 90%+ in ~0.3s!)
    std::sort(survivors.begin(), survivors.end());
    std::atomic<int> best_tot_atomic{best_tot};
    std::atomic<size_t> next_si{0};
    std::mutex best_mu;
    std::vector<std::pair<int, int>> hard_survivors;
    pool.run([&](int tid) {
      SharedTT local_tt(1u << 16);
      ThreadScratch& sc = scratches[tid];
      Stats st;
      while (true) {
        size_t si = next_si.fetch_add(1, std::memory_order_relaxed);
        if (si >= survivors.size()) break;
        int run_lb = survivors[si].first;
        int g = survivors[si].second;
        if (run_lb >= best_tot_atomic.load(std::memory_order_relaxed)) continue;
        int out_lb = run_lb;
        int tot = solver.solve_survivor_fast(g, best_tot_atomic, root_k, 105, global_tt, local_tt, sc, out_lb, st);
        if (tot < 0) {
          std::lock_guard<std::mutex> lk(best_mu);
          hard_survivors.push_back({out_lb, g});
        } else if (tot < best_tot_atomic.load(std::memory_order_relaxed)) {
          std::lock_guard<std::mutex> lk(best_mu);
          if (use_d6_relax) {
            hard_survivors.push_back({tot, g});
          } else if (tot < best_tot_atomic.load(std::memory_order_relaxed)) {
            best_tot_atomic.store(tot, std::memory_order_relaxed);
            best_tot = tot;
            best_g = g;
            std::cout << "  NEW GLOBAL BEST " << solver.guesses[g] << " total=" << best_tot
                      << " avg=" << std::fixed << std::setprecision(5) << (static_cast<double>(best_tot) / solver.A) << "\n" << std::flush;
          }
        }
      }
    });

    double t_p2a = std::chrono::duration<double>(std::chrono::steady_clock::now() - tg0).count();
    std::cout << "Phase 2a done in " << std::fixed << std::setprecision(2) << t_p2a
              << "s: hard_survivors=" << hard_survivors.size() << "/" << survivors.size() << "\n" << std::flush;

    // Phase 2b: Collaborative all-thread solve ONLY for the few remaining giant-bucket survivors!
    std::sort(hard_survivors.begin(), hard_survivors.end());
    Stats p2b_st;
    std::vector<int> d5_verify_cands;
    for (size_t hi = 0; hi < hard_survivors.size(); ++hi) {
      int run_lb = hard_survivors[hi].first;
      int g = hard_survivors[hi].second;
      if (run_lb >= best_tot) continue;
      int tot = solver.solve_survivor_collaborative(g, best_tot, root_k, pool, global_tt, shared_tt, scratches, p2b_st);
      if (tot < best_tot) {
        if (use_d6_relax) {
          d5_verify_cands.push_back(g);
        } else {
          best_tot = tot;
          best_g = g;
          std::cout << "  NEW GLOBAL BEST " << solver.guesses[g] << " total=" << best_tot
                    << " avg=" << std::fixed << std::setprecision(5) << (static_cast<double>(best_tot) / solver.A) << "\n" << std::flush;
        }
      }
    }

    if (use_d6_relax) {
      solver.max_depth = target_max_depth;
      std::cout << "Phase 2b d=6 relaxation done: " << d5_verify_cands.size()
                << " starter(s) beat " << best_tot << " at d=6; verifying at exact max-depth="
                << target_max_depth << "...\n" << std::flush;
      for (int g : d5_verify_cands) {
        Stats v_st;
        std::unique_ptr<TreeNode> v_root;
        int tot5 = solver.solve_fixed_starter(g, pool, shared_tt, scratches, v_root, v_st, false);
        if (tot5 < best_tot && v_root) {
          best_tot = tot5;
          best_g = g;
          best_root = std::move(v_root);
          seed_g = g;
          std::cout << "  NEW GLOBAL BEST (max-depth=" << target_max_depth << ") " << solver.guesses[g]
                    << " total=" << best_tot << " avg=" << std::fixed << std::setprecision(5)
                    << (static_cast<double>(best_tot) / solver.A) << "\n" << std::flush;
        }
      }
    }

    // Check global infeasibility if no starter succeeded
    if (best_g < 0 || best_tot >= INF) {
      double search_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tg0).count();
      double wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_wall0).count();
      std::cout << "PROVEN GLOBALLY INFEASIBLE [" << dict_id << " normal max-depth=" << max_depth
                << "]: 0/" << solver.G << " starters feasible | init=" << std::fixed << std::setprecision(2)
                << init_ms << " ms search=" << search_ms << " ms wall=" << wall_ms << " ms\n";
      return 2;
    }

    // Reconstruct only if a better starter beat Seed #1!
    if (best_g != seed_g || !best_root) {
      Stats fin_st;
      best_tot = solver.solve_fixed_starter(best_g, pool, shared_tt, scratches, best_root, fin_st, false);
    }
    std::vector<int> counts;
    int vtot = 0, md = 0;
    solver.verify_and_stats(best_root.get(), counts, vtot, md, false);
    if (vtot != best_tot) { std::cerr << "GLOBAL VERIFY MISMATCH\n"; return 3; }
    double search_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tg0).count();
    double wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_wall0).count();
    double avg = static_cast<double>(best_tot) / solver.A;
    std::cout << "PROVEN GLOBAL OPTIMUM [" << dict_id << "]: " << solver.guesses[best_g]
              << " total=" << best_tot << " avg=" << std::fixed << std::setprecision(5) << avg
              << " max=" << md << " dist=[";
    for (size_t k = 0; k < counts.size(); ++k) { if (k) std::cout << ","; std::cout << counts[k]; }
    std::cout << "] | total_checked=" << solver.G
              << " | init=" << std::setprecision(2) << init_ms << " ms"
              << " search=" << search_ms << " ms wall=" << wall_ms << " ms\n";
    if (!out_path.empty()) {
      std::ofstream fout(out_path);
      fout << "{\"word\":\"" << solver.guesses[best_g] << "\","
           << "\"dict\":\"" << dict_id << "\","
           << "\"mode\":\"avg-exact\","
           << "\"hard\":false,"
           << "\"words\":" << solver.A << ","
           << "\"total\":" << best_tot << ","
           << "\"avg\":" << std::fixed << std::setprecision(5) << avg << ","
           << "\"maxDepth\":" << md << ","
           << "\"counts\":[";
      for (size_t k = 0; k < counts.size(); ++k) { if (k) fout << ","; fout << counts[k]; }
      fout << "],\"tree\":";
      solver.write_tree_json(fout, best_root.get());
      fout << "}\n";
    }
    return 0;
  }

  if (scan_top > 0) {
    auto ranked = solver.rank_all_starters(pool);
    int lim = std::min(scan_top, solver.G);
    int best_tot = INF;
    std::string best_word;
    std::unique_ptr<TreeNode> best_root;
    std::vector<int> best_counts;
    int best_md = 0;

    for (int r = 0; r < lim; ++r) {
      int g = ranked[r].second;
      auto ts0 = std::chrono::steady_clock::now();
      std::unique_ptr<TreeNode> root;
      Stats st;
      int tot = hard_mode
                    ? solver.solve_fixed_starter_hard(g, pool, shared_tt, root, st, false)
                    : solver.solve_fixed_starter(g, pool, shared_tt, scratches, root, st, false);
      double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts0).count();
      if (tot >= INF || !root) {
        std::cout << "#" << (r + 1) << " " << solver.guesses[g] << " INFEASIBLE (max=" << max_depth
                  << ", " << std::fixed << std::setprecision(2) << ms << " ms)\n" << std::flush;
        continue;
      }
      std::vector<int> counts;
      int vtot = 0, md = 0;
      solver.verify_and_stats(root.get(), counts, vtot, md, hard_mode);
      if (vtot != tot) { std::cerr << "VERIFY MISMATCH\n"; return 3; }
      double avg = static_cast<double>(tot) / solver.A;
      std::cout << "#" << (r + 1) << " " << solver.guesses[g]
                << " total=" << tot << " avg=" << std::fixed << std::setprecision(5) << avg
                << " max=" << md << " dist=[";
      for (size_t k = 0; k < counts.size(); ++k) { if (k) std::cout << ","; std::cout << counts[k]; }
      std::cout << "] (" << std::setprecision(2) << ms << " ms)\n" << std::flush;
      if (tot < best_tot) {
        best_tot = tot;
        best_word = solver.guesses[g];
        best_root = std::move(root);
        best_counts = counts;
        best_md = md;
      }
    }
    if (best_root && !out_path.empty()) {
      double avg = static_cast<double>(best_tot) / solver.A;
      std::ofstream fout(out_path);
      fout << "{\"word\":\"" << best_word << "\","
           << "\"dict\":\"" << dict_id << "\","
           << "\"mode\":\"avg-exact\","
           << "\"hard\":" << (hard_mode ? "true" : "false") << ","
           << "\"words\":" << solver.A << ","
           << "\"total\":" << best_tot << ","
           << "\"avg\":" << std::fixed << std::setprecision(5) << avg << ","
           << "\"maxDepth\":" << best_md << ","
           << "\"counts\":[";
      for (size_t k = 0; k < best_counts.size(); ++k) { if (k) fout << ","; fout << best_counts[k]; }
      fout << "],\"tree\":";
      solver.write_tree_json(fout, best_root.get());
      fout << "}\n";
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

  auto t_search0 = std::chrono::steady_clock::now();
  std::unique_ptr<TreeNode> root;
  Stats st;
  int total = hard_mode
                  ? solver.solve_fixed_starter_hard(start_idx, pool, shared_tt, root, st, profile)
                  : solver.solve_fixed_starter(start_idx, pool, shared_tt, scratches, root, st, profile);
  auto t_search1 = std::chrono::steady_clock::now();
  double search_ms = std::chrono::duration<double, std::milli>(t_search1 - t_search0).count();
  double wall_ms = std::chrono::duration<double, std::milli>(t_search1 - t_wall0).count();

  if (total >= INF || !root) {
    std::cerr << "INFEASIBLE for " << word << " at max-depth " << max_depth
              << " (search=" << search_ms << " ms)\n";
    return 2;
  }

  std::vector<int> counts;
  int verified_total = 0, max_d = 0;
  solver.verify_and_stats(root.get(), counts, verified_total, max_d, hard_mode);
  if (verified_total != total) {
    std::cerr << "MISMATCH: solver=" << total << " verified=" << verified_total << "\n";
    return 3;
  }

  double avg = static_cast<double>(total) / solver.A;
  std::cout << word << " [" << dict_id << (hard_mode ? " exact-minisum-hard" : " exact-minisum") << "]"
            << " total=" << total
            << " avg=" << std::fixed << std::setprecision(5) << avg
            << " max=" << max_d
            << " dist=[";
  for (size_t k = 0; k < counts.size(); ++k) {
    if (k) std::cout << ",";
    std::cout << counts[k];
  }
  std::cout << "]"
            << " | init=" << std::setprecision(2) << init_ms << " ms"
            << " search=" << search_ms << " ms"
            << " wall=" << wall_ms << " ms"
            << " (threads=" << threads
            << ", nodes=" << st.nodes
            << ", scans=" << st.full_scans
            << ", zcol=" << st.zero_col_exact
            << ", evals=" << st.cand_evals
            << ", dedup=" << st.cand_dedup
            << ", tt_ex=" << st.tt_exact_hits
            << ", tt_lb=" << st.tt_lb_hits << ")\n";

  if (!out_path.empty()) {
    std::ofstream fout(out_path);
    fout << "{\"word\":\"" << word << "\","
         << "\"dict\":\"" << dict_id << "\","
         << "\"mode\":\"avg-exact\","
         << "\"hard\":" << (hard_mode ? "true" : "false") << ","
         << "\"words\":" << solver.A << ","
         << "\"total\":" << total << ","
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
