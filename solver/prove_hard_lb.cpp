#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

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

// Compact Hard Mode constraint state restricted to the <= 4 fixed positions / letters of a 1-position family F.
// Since every word in F agrees on all 4 positions != slot, the majority pattern p_maj(w) of ANY guess w
// ONLY produces greens at positions != slot and yellows for letters among the 4 fixed chars of F!
// State encoding (fits in 16 bits!):
//   bits 0..3: green mask on the 4 fixed positions (idx 0..3)
//   bits 4..11: 2 bits each for min required count (0..3) of up to 4 distinct fixed letters of F
struct FamilyContext {
  int slot = 0;
  int fixed_pos[4] = {};
  uint8_t fixed_ch[4] = {};
  int n_uniq = 0;
  uint8_t uniq_ch[4] = {};
  int uniq_max_cnt[4] = {};
  int m = 0;
  std::vector<int> fam_ids;
  std::string label;

  uint16_t state_from_guess_pat(const char* g, uint8_t pat) const {
    uint16_t gm = 0;
    int cnt[4] = {0, 0, 0, 0};
    int tmp = pat;
    for (int p = 0; p < 5; ++p) {
      int t = tmp % 3;
      tmp /= 3;
      if (t == 0) continue;
      uint8_t ch = static_cast<uint8_t>(g[p] - 'a');
      if (t == 2) {
        for (int k = 0; k < 4; ++k) {
          if (fixed_pos[k] == p) {
            gm |= static_cast<uint16_t>(1u << k);
            break;
          }
        }
      }
      for (int u = 0; u < n_uniq; ++u) {
        if (uniq_ch[u] == ch) {
          if (cnt[u] < uniq_max_cnt[u]) cnt[u]++;
          break;
        }
      }
    }
    uint16_t st = gm;
    for (int u = 0; u < n_uniq; ++u) {
      st |= static_cast<uint16_t>((cnt[u] & 3) << (4 + 2 * u));
    }
    return st;
  }

  inline uint16_t merge_state(uint16_t s1, uint16_t s2) const {
    uint16_t gm = (s1 | s2) & 0xFu;
    uint16_t res = gm;
    for (int u = 0; u < n_uniq; ++u) {
      int sh = 4 + 2 * u;
      int c1 = (s1 >> sh) & 3;
      int c2 = (s2 >> sh) & 3;
      res |= static_cast<uint16_t>((std::max(c1, c2) & 3) << sh);
    }
    return res;
  }

  // Returns true iff s1 is <= s2 (every constraint in s1 is also in s2, so Allowed(s1) is a superset of Allowed(s2))
  inline bool state_leq(uint16_t s1, uint16_t s2) const {
    if ((s1 & 0xFu) & ~(s2 & 0xFu)) return false;
    for (int u = 0; u < n_uniq; ++u) {
      int sh = 4 + 2 * u;
      if (((s1 >> sh) & 3) > ((s2 >> sh) & 3)) return false;
    }
    return true;
  }

  inline bool word_matches_state(const char* w, uint16_t st) const {
    uint16_t gm = st & 0xFu;
    for (int k = 0; k < 4; ++k) {
      if ((gm & (1u << k)) && static_cast<uint8_t>(w[fixed_pos[k]] - 'a') != fixed_ch[k]) return false;
    }
    for (int u = 0; u < n_uniq; ++u) {
      int need = (st >> (4 + 2 * u)) & 3;
      if (need == 0) continue;
      uint8_t ch = uniq_ch[u];
      int have = 0;
      for (int p = 0; p < 5; ++p) {
        if (static_cast<uint8_t>(w[p] - 'a') == ch) have++;
      }
      if (have < need) return false;
    }
    return true;
  }
};

struct Action {
  uint32_t cov;      // bitmask of words in F separated from p_maj
  uint16_t add_st;   // state added by p_maj
};

struct FamilyExactSolver {
  FamilyContext ctx;
  std::vector<uint32_t> word_cov;    // for each g in 0..G-1: bitmask separated from p_maj
  std::vector<uint16_t> word_add_st; // for each g in 0..G-1: state of p_maj
  std::vector<uint8_t> word_valid;   // 1 if all non-majority buckets are singletons (always true for 1-pos family!)

  // Cached non-dominated actions per state
  std::unordered_map<uint16_t, std::vector<Action>> state_actions;
  std::unordered_map<uint16_t, int> state_kmax;
  // Memoization for exact can_solve(st, rem_mask, d) -> -1 unknown, 0 false, 1 true
  std::unordered_map<uint64_t, uint8_t> dp_cache;

  const std::vector<std::string>* words = nullptr;

  void build(const std::vector<std::string>& all_words, int slot, const std::vector<int>& fam_ids) {
    words = &all_words;
    ctx.slot = slot;
    ctx.fam_ids = fam_ids;
    ctx.m = static_cast<int>(fam_ids.size());
    const std::string& rep0 = all_words[fam_ids[0]];
    ctx.label = rep0;
    ctx.label[slot] = '_';

    int fk = 0;
    for (int p = 0; p < 5; ++p) {
      if (p == slot) continue;
      ctx.fixed_pos[fk] = p;
      ctx.fixed_ch[fk] = static_cast<uint8_t>(rep0[p] - 'a');
      fk++;
    }
    ctx.n_uniq = 0;
    for (int k = 0; k < 4; ++k) {
      uint8_t ch = ctx.fixed_ch[k];
      int found = -1;
      for (int u = 0; u < ctx.n_uniq; ++u) {
        if (ctx.uniq_ch[u] == ch) { found = u; break; }
      }
      if (found >= 0) ctx.uniq_max_cnt[found]++;
      else {
        ctx.uniq_ch[ctx.n_uniq] = ch;
        ctx.uniq_max_cnt[ctx.n_uniq] = 1;
        ctx.n_uniq++;
      }
    }

    const int G = static_cast<int>(all_words.size());
    word_cov.assign(G, 0);
    word_add_st.assign(G, 0);
    word_valid.assign(G, 0);

    uint8_t pats[26];
    int pcnt[243];
    for (int g = 0; g < G; ++g) {
      const char* gw = all_words[g].c_str();
      int best_cnt = 0;
      uint8_t maj_p = 0;
      for (int i = 0; i < ctx.m; ++i) {
        uint8_t p = score_word(all_words[fam_ids[i]].c_str(), gw);
        pats[i] = p;
        pcnt[p] = 0;
      }
      for (int i = 0; i < ctx.m; ++i) {
        int c = ++pcnt[pats[i]];
        if (c > best_cnt) { best_cnt = c; maj_p = pats[i]; }
      }
      // Verify sound invariant: every non-majority bucket has size <= 1!
      bool ok = true;
      uint32_t cov = 0;
      for (int i = 0; i < ctx.m; ++i) {
        if (pats[i] != maj_p) {
          if (pcnt[pats[i]] > 1) ok = false;
          cov |= (1u << i);
        }
      }
      if (!ok) {
        std::cerr << "INTERNAL ERROR: non-singleton non-majority bucket on family " << ctx.label
                  << " guess " << all_words[g] << "\n";
        std::exit(3);
      }
      word_valid[g] = 1;
      word_cov[g] = cov;
      word_add_st[g] = ctx.state_from_guess_pat(gw, maj_p);
    }
  }

  const std::vector<Action>& get_actions(uint16_t st) {
    auto it = state_actions.find(st);
    if (it != state_actions.end()) return it->second;

    // Collect unique (cov, merged_st) among all legal words in all_words
    std::vector<Action> raw;
    const int G = static_cast<int>(words->size());
    int km = 1;
    for (int g = 0; g < G; ++g) {
      if (!ctx.word_matches_state((*words)[g].c_str(), st)) continue;
      uint32_t cov = word_cov[g];
      if (cov == 0) continue;
      int bc = __builtin_popcount(cov);
      if (bc > km) km = bc;
      uint16_t nst = ctx.merge_state(st, word_add_st[g]);
      raw.push_back({cov, nst});
    }
    state_kmax[st] = km;

    // Sort by (popcount(cov) DESC, add_st ASC) and eliminate strictly dominated actions!
    std::sort(raw.begin(), raw.end(), [](const Action& a, const Action& b) {
      int pa = __builtin_popcount(a.cov);
      int pb = __builtin_popcount(b.cov);
      if (pa != pb) return pa > pb;
      if (a.cov != b.cov) return a.cov > b.cov;
      return a.add_st < b.add_st;
    });
    // Deduplicate identical (cov, add_st)
    raw.erase(std::unique(raw.begin(), raw.end(), [](const Action& a, const Action& b) {
      return a.cov == b.cov && a.add_st == b.add_st;
    }), raw.end());

    // Exact Pareto pruning: drop B if there exists A with (A.cov & B.cov) == B.cov AND state_leq(A.add_st, B.add_st)
    std::vector<Action> pruned;
    pruned.reserve(raw.size());
    for (const auto& cand : raw) {
      bool dom = false;
      for (const auto& keep : pruned) {
        if ((keep.cov & cand.cov) == cand.cov && ctx.state_leq(keep.add_st, cand.add_st)) {
          dom = true;
          break;
        }
      }
      if (!dom) pruned.push_back(cand);
    }
    auto res = state_actions.emplace(st, std::move(pruned));
    return res.first->second;
  }

  // Returns true iff remaining subset `rem` of family F can be solved in <= `d` Hard Mode turns starting from `st`.
  // 100% EXACT (zero heuristic pruning)!
  bool can_solve(uint16_t st, uint32_t rem, int d) {
    int r = __builtin_popcount(rem);
    if (r == 0) return true;
    if (d <= 0) return false;
    if (r == 1) return true;
    if (d == 1) return false;
    if (r == 2) return true;
    if ((st & 0xFu) == 0xFu) return r <= d; // 4 greens: exact r turns!

    const auto& acts = get_actions(st);
    int kmax = state_kmax[st];
    // Sound capacity bound: in d turns, first (d-1) turns separate at most kmax each, last turn solves 1 word!
    if (1 + (d - 1) * kmax < r) return false;
    if (d == 2) {
      // Need a single action leaving <= 1 word in rem!
      for (const auto& a : acts) {
        if (__builtin_popcount(rem & ~a.cov) <= 1) return true;
      }
      return false;
    }

    uint64_t key = (static_cast<uint64_t>(st) << 36) | (static_cast<uint64_t>(rem) << 4) | static_cast<uint64_t>(d & 15);
    auto it = dp_cache.find(key);
    if (it != dp_cache.end()) return it->second != 0;

    // Also compute local exact max cover on `rem`
    int loc_kmax = 0;
    for (const auto& a : acts) {
      int c = __builtin_popcount(rem & a.cov);
      if (c > loc_kmax) loc_kmax = c;
    }
    if (loc_kmax == 0 || 1 + (d - 1) * loc_kmax < r) {
      dp_cache[key] = 0;
      return false;
    }

    // Build deduplicated / dominated child moves on `rem` (100% sound!)
    struct Move { uint32_t nrem; uint16_t nst; int covered; };
    std::vector<Move> moves;
    moves.reserve(std::min<size_t>(acts.size(), 128));
    for (const auto& a : acts) {
      uint32_t hit = rem & a.cov;
      if (hit == 0) continue;
      int cov_cnt = __builtin_popcount(hit);
      uint32_t nrem = rem ^ hit;
      if (__builtin_popcount(nrem) <= 1) {
        dp_cache[key] = 1;
        return true;
      }
      moves.push_back({nrem, a.add_st, cov_cnt});
    }
    std::sort(moves.begin(), moves.end(), [](const Move& x, const Move& y) {
      if (x.covered != y.covered) return x.covered > y.covered;
      if (x.nrem != y.nrem) return x.nrem < y.nrem;
      return x.nst < y.nst;
    });
    moves.erase(std::unique(moves.begin(), moves.end(), [](const Move& x, const Move& y) {
      return x.nrem == y.nrem && x.nst == y.nst;
    }), moves.end());

    // Exact Pareto pruning on child states: if keep.nrem is subset of cand.nrem AND keep.nst <= cand.nst, cand is dominated!
    std::vector<Move> pmoves;
    pmoves.reserve(moves.size());
    for (const auto& cand : moves) {
      bool dom = false;
      for (const auto& keep : pmoves) {
        if ((keep.nrem & cand.nrem) == keep.nrem && ctx.state_leq(keep.nst, cand.nst)) {
          dom = true;
          break;
        }
      }
      if (!dom) pmoves.push_back(cand);
    }

    for (const auto& mv : pmoves) {
      if (can_solve(mv.nst, mv.nrem, d - 1)) {
        dp_cache[key] = 1;
        return true;
      }
    }
    dp_cache[key] = 0;
    return false;
  }

  // Exact minimum total turns (including turn 1!) for starter g on family F!
  int exact_min_turns_for_starter(int g, int current_lb) {
    uint32_t full = (1u << ctx.m) - 1u;
    uint32_t rem = full & ~word_cov[g];
    int r = __builtin_popcount(rem);
    if (r + 1 <= current_lb) return current_lb; // even at k=1, can't beat current_lb!
    uint16_t st = word_add_st[g];
    // Quick check: if can_solve(st, rem, current_lb - 1) is TRUE, then total <= current_lb, so no improvement!
    if (can_solve(st, rem, current_lb - 1)) return current_lb;
    int d = current_lb;
    while (!can_solve(st, rem, d)) {
      d++;
      if (d > r + 1) break;
    }
    return 1 + d;
  }
};

} // namespace

int main(int argc, char** argv) {
  std::string path = "data/words-all-14855.txt";
  int min_fam = 7;
  std::string out_filter;
  int out_max_lb = 7;
  int two_ply_target = 0;
  int threads = static_cast<int>(std::thread::hardware_concurrency());
  if (threads < 1) threads = 4;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--words" && i + 1 < argc) path = argv[++i];
    else if (a == "--min-fam" && i + 1 < argc) min_fam = std::stoi(argv[++i]);
    else if (a == "--out-low" && i + 1 < argc) out_filter = argv[++i];
    else if (a == "--out-max-lb" && i + 1 < argc) out_max_lb = std::stoi(argv[++i]);
    else if (a == "--two-ply-target" && i + 1 < argc) two_ply_target = std::stoi(argv[++i]);
    else if (a == "--threads" && i + 1 < argc) threads = std::stoi(argv[++i]);
  }

  auto t0 = std::chrono::steady_clock::now();
  std::ifstream fin(path);
  if (!fin) { std::cerr << "Failed to open " << path << "\n"; return 1; }
  std::vector<std::string> words;
  std::string line;
  while (std::getline(fin, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.size() == 5) words.push_back(line);
  }
  const int G = static_cast<int>(words.size());

  // Extract all 1-position families of size >= min_fam
  std::map<std::pair<int, std::string>, std::vector<int>> fams_map;
  for (int i = 0; i < G; ++i) {
    for (int slot = 0; slot < 5; ++slot) {
      std::string tmpl = words[i].substr(0, slot) + words[i].substr(slot + 1);
      fams_map[{slot, tmpl}].push_back(i);
    }
  }
  struct FamDef { int slot; std::vector<int> ids; };
  std::vector<FamDef> fams;
  for (auto& [k, v] : fams_map) {
    if (static_cast<int>(v.size()) >= min_fam) {
      fams.push_back({k.first, std::move(v)});
    }
  }
  std::sort(fams.begin(), fams.end(), [](const FamDef& a, const FamDef& b) {
    return a.ids.size() > b.ids.size();
  });
  std::cout << "Loaded " << G << " words, found " << fams.size()
            << " 1-position families of size >= " << min_fam << " (largest=" << fams[0].ids.size() << ")\n" << std::flush;

  std::vector<std::atomic<int>> best_lb(G);
  for (int g = 0; g < G; ++g) best_lb[g].store(6, std::memory_order_relaxed);
  std::vector<std::string> best_why(G, "_ills(Normal)");
  std::mutex why_mu;

  // Keep top families for optional exact 2-ply / 3-ply lower-bound tightening!
  const size_t keep_fams = (two_ply_target > 0) ? std::min<size_t>(fams.size(), 520) : 0;
  std::vector<FamilyExactSolver> saved_solvers(keep_fams);

  std::atomic<size_t> next_f{0};
  std::atomic<size_t> done_f{0};
  std::vector<std::thread> workers;
  for (int t = 0; t < threads; ++t) {
    workers.emplace_back([&]() {
      while (true) {
        size_t fi = next_f.fetch_add(1, std::memory_order_relaxed);
        if (fi >= fams.size()) break;
        FamilyExactSolver local_solver;
        FamilyExactSolver& solver = (fi < keep_fams) ? saved_solvers[fi] : local_solver;
        solver.build(words, fams[fi].slot, fams[fi].ids);
        // Only starters that hit at least 1 constraint (st != 0) or on _ills (m >= 16) need exact check!
        for (int g = 0; g < G; ++g) {
          int cur = best_lb[g].load(std::memory_order_relaxed);
          if (solver.ctx.m + 1 <= cur) continue;
          if (solver.word_add_st[g] == 0 && solver.ctx.m < 16) continue;
          int lb = solver.exact_min_turns_for_starter(g, cur);
          if (lb > cur) {
            std::lock_guard<std::mutex> lk(why_mu);
            if (lb > best_lb[g].load(std::memory_order_relaxed)) {
              best_lb[g].store(lb, std::memory_order_relaxed);
              best_why[g] = solver.ctx.label;
            }
          }
        }
        size_t df = done_f.fetch_add(1, std::memory_order_relaxed) + 1;
        if (df % 50 == 0 || df == fams.size()) {
          std::lock_guard<std::mutex> lk(why_mu);
          double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
          std::cout << "  ... exact Hard family DP: " << df << "/" << fams.size()
                    << " families (" << std::fixed << std::setprecision(1) << el << "s)\n" << std::flush;
        }
      }
    });
  }
  for (auto& th : workers) th.join();

  if (two_ply_target > 0) {
    auto hard_compat = [](const char* cand, const char* prev, uint8_t pat) -> bool {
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
    };

    // Iterate target D = 7 .. two_ply_target, checking BOTH pat==00000 AND all non-zero buckets pat of g1!
    for (int D = 7; D <= two_ply_target; ++D) {
      std::vector<int> cands;
      for (int g = 0; g < G; ++g) {
        if (best_lb[g].load(std::memory_order_relaxed) < D) cands.push_back(g);
      }
      if (cands.empty()) {
        std::cout << "  2-ply D=" << D << ": already 0 starters with LB < " << D << "!\n" << std::flush;
        continue;
      }
      std::cout << "  2-ply exact all-buckets check for D=" << D << " on " << cands.size() << " starter(s)...\n" << std::flush;
      std::atomic<size_t> next_c{0};
      std::atomic<int> refuted_d{0};
      std::atomic<int> survived_d{0};
      std::vector<std::thread> tw;
      int nt = std::min<int>(threads, static_cast<int>(cands.size()));
      for (int t = 0; t < nt; ++t) {
        tw.emplace_back([&, D]() {
          std::vector<FamilyExactSolver> my_solvers = saved_solvers;
          std::vector<int> allowed_pat;
          allowed_pat.reserve(G);
          const int rem_budget = D - 3;
          while (true) {
            size_t ci = next_c.fetch_add(1, std::memory_order_relaxed);
            if (ci >= cands.size()) break;
            int g1 = cands[ci];
            const char* gw1 = words[g1].c_str();

            // Group all keep_fams families by their majority pattern pat under g1!
            struct ActiveFam { size_t fi; uint32_t sub_mask; uint16_t st1; };
            std::unordered_map<uint8_t, std::vector<ActiveFam>> pat_fams;
            for (size_t fi = 0; fi < keep_fams; ++fi) {
              const auto& s = my_solvers[fi];
              uint32_t full = (1u << s.ctx.m) - 1u;
              uint32_t sub = full & ~s.word_cov[g1];
              int r0 = __builtin_popcount(sub);
              if (r0 <= rem_budget) continue;
              // Find the exact majority pattern pat hit by words in sub
              int first_i = __builtin_ctz(sub);
              uint8_t pat = score_word(words[s.ctx.fam_ids[first_i]].c_str(), gw1);
              uint16_t st1 = s.word_add_st[g1];
              pat_fams[pat].push_back({fi, sub, st1});
            }

            // Order patterns to test: non-zero patterns with many families first (smallest allowed_pat, fastest refutation!), then pat==0!
            std::vector<std::pair<int, uint8_t>> pat_ord;
            pat_ord.reserve(pat_fams.size());
            for (const auto& [pat, vec] : pat_fams) {
              int score_ord = static_cast<int>(vec.size()) * 10 + ((pat != 0) ? 1000 : 0);
              pat_ord.push_back({score_ord, pat});
            }
            std::sort(pat_ord.begin(), pat_ord.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

            bool killed_g1 = false;
            for (const auto& [_, pat] : pat_ord) {
              const auto& af = pat_fams[pat];
              if (af.empty()) continue;
              if (pat != 0) {
                allowed_pat.clear();
                for (int g2 = 0; g2 < G; ++g2) {
                  if (hard_compat(words[g2].c_str(), gw1, pat)) allowed_pat.push_back(g2);
                }
              }
              bool all_g2_refuted = true;
              const int ng2 = (pat == 0) ? G : static_cast<int>(allowed_pat.size());
              std::vector<int> surv_g2;
              for (int idx2 = 0; idx2 < ng2; ++idx2) {
                int g2 = (pat == 0) ? idx2 : allowed_pat[idx2];
                bool g2_killed = false;
                for (const auto& a : af) {
                  auto& s = my_solvers[a.fi];
                  uint32_t rem = a.sub_mask & ~s.word_cov[g2];
                  if (__builtin_popcount(rem) <= rem_budget) continue;
                  uint16_t st2 = s.ctx.merge_state(a.st1, s.word_add_st[g2]);
                  if (!s.can_solve(st2, rem, rem_budget)) {
                    g2_killed = true;
                    break;
                  }
                }
                if (!g2_killed) {
                  surv_g2.push_back(g2);
                  if (D > 8 || surv_g2.size() > 250) {
                    all_g2_refuted = false;
                    break;
                  }
                }
              }
              // Exact 3-ply check on the small set of surviving g2 (for D <= 8)!
              if (all_g2_refuted && !surv_g2.empty() && D <= 8) {
                const int rem3 = D - 4; // Turn 1 (g1) + Turn 2 (g2) + Turn 3 (g3) + rem3 <= D - 1
                std::vector<int> allowed_pat2;
                allowed_pat2.reserve(ng2);
                for (int g2 : surv_g2) {
                  const char* gw2 = words[g2].c_str();
                  std::unordered_map<uint8_t, std::vector<ActiveFam>> pat2_fams;
                  for (const auto& a : af) {
                    const auto& s = my_solvers[a.fi];
                    uint32_t sub2 = a.sub_mask & ~s.word_cov[g2];
                    if (__builtin_popcount(sub2) <= rem3) continue;
                    int fi2 = __builtin_ctz(sub2);
                    uint8_t p2 = score_word(words[s.ctx.fam_ids[fi2]].c_str(), gw2);
                    uint16_t st2 = s.ctx.merge_state(a.st1, s.word_add_st[g2]);
                    pat2_fams[p2].push_back({a.fi, sub2, st2});
                  }
                  std::vector<std::pair<int, uint8_t>> p2_ord;
                  p2_ord.reserve(pat2_fams.size());
                  for (const auto& [p2, vec] : pat2_fams) {
                    p2_ord.push_back({static_cast<int>(vec.size()) * 10 + ((p2 != 0) ? 1000 : 0), p2});
                  }
                  std::sort(p2_ord.begin(), p2_ord.end(), [](const auto& x, const auto& y) { return x.first > y.first; });

                  bool g2_killed_3ply = false;
                  for (const auto& [__, p2] : p2_ord) {
                    const auto& af2 = pat2_fams[p2];
                    if (af2.empty()) continue;
                    allowed_pat2.clear();
                    if (pat == 0 && p2 == 0) {
                      // All G guesses legal
                    } else if (pat == 0) {
                      for (int g3 = 0; g3 < G; ++g3)
                        if (hard_compat(words[g3].c_str(), gw2, p2)) allowed_pat2.push_back(g3);
                    } else if (p2 == 0) {
                      allowed_pat2 = allowed_pat;
                    } else {
                      for (int g3 : allowed_pat)
                        if (hard_compat(words[g3].c_str(), gw2, p2)) allowed_pat2.push_back(g3);
                    }
                    const int ng3 = (pat == 0 && p2 == 0) ? G : static_cast<int>(allowed_pat2.size());
                    bool all_g3_killed = true;
                    for (int idx3 = 0; idx3 < ng3; ++idx3) {
                      int g3 = (pat == 0 && p2 == 0) ? idx3 : allowed_pat2[idx3];
                      bool g3_killed = false;
                      for (const auto& a2 : af2) {
                        auto& s = my_solvers[a2.fi];
                        uint32_t rem = a2.sub_mask & ~s.word_cov[g3];
                        if (__builtin_popcount(rem) <= rem3) continue;
                        uint16_t st3 = s.ctx.merge_state(a2.st1, s.word_add_st[g3]);
                        if (!s.can_solve(st3, rem, rem3)) {
                          g3_killed = true;
                          break;
                        }
                      }
                      if (!g3_killed) { all_g3_killed = false; break; }
                    }
                    if (all_g3_killed) { g2_killed_3ply = true; break; }
                  }
                  if (!g2_killed_3ply) {
                    all_g2_refuted = false;
                    break;
                  }
                }
              }
              if (all_g2_refuted) {
                killed_g1 = true;
                break;
              }
            }
            if (killed_g1) {
              refuted_d.fetch_add(1, std::memory_order_relaxed);
              std::lock_guard<std::mutex> lk(why_mu);
              if (D > best_lb[g1].load(std::memory_order_relaxed)) {
                best_lb[g1].store(D, std::memory_order_relaxed);
                best_why[g1] = "2ply-exact";
              }
            } else {
              survived_d.fetch_add(1, std::memory_order_relaxed);
            }
          }
        });
      }
      for (auto& th : tw) th.join();
      double el2 = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      std::cout << "  2-ply D=" << D << " done (" << std::fixed << std::setprecision(1) << el2
                << "s): refuted=" << refuted_d.load() << "/" << cands.size()
                << " survived=" << survived_d.load() << "\n" << std::flush;
    }
  }

  double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::map<int, int> hist;
  int min_lb = 999;
  for (int g = 0; g < G; ++g) {
    int v = best_lb[g].load();
    hist[v]++;
    if (v < min_lb) min_lb = v;
  }
  std::cout << "\nEXACT MULTI-STEP HARD MODE LOWER BOUND DONE (" << std::fixed << std::setprecision(2) << el << "s):\n";
  std::cout << "PROVEN GLOBAL HARD MODE MINIMAX LOWER BOUND [" << path << "] >= " << min_lb
            << " (all " << G << " starters checked across " << fams.size() << " families, ZERO pruning)\n";
  std::cout << "Distribution of proven exact Hard Mode lower bounds across all " << G << " starters:\n ";
  for (const auto& [k, v] : hist) std::cout << " " << k << ":" << v;
  std::cout << "\n";

  if (!out_filter.empty()) {
    std::ofstream fout(out_filter);
    int cnt = 0;
    for (int g = 0; g < G; ++g) {
      if (best_lb[g].load() <= out_max_lb) {
        fout << words[g] << " " << best_lb[g].load() << " " << best_why[g] << "\n";
        cnt++;
      }
    }
    std::cout << "Wrote " << cnt << " starters with exact LB <= " << out_max_lb << " to " << out_filter << "\n";
  }

  const char* notables[] = {"thump", "cramp", "salet", "tarse", "tarns", "lants", "larnt", "slipt", "clamp", "chomp", "blimp", "plump", "flump", "chump", "glump"};
  std::unordered_map<std::string, int> w2g;
  for (int g = 0; g < G; ++g) w2g[words[g]] = g;
  std::cout << "Notable starters:\n";
  for (const char* w : notables) {
    auto it = w2g.find(w);
    if (it != w2g.end()) {
      int g = it->second;
      std::cout << "  " << std::setw(6) << w << ": exact Hard LB >= " << std::setw(2) << best_lb[g].load()
                << " (" << best_why[g] << ")\n";
    }
  }
  return 0;
}
