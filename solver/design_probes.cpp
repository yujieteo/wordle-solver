#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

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

std::string pat_str(uint8_t p) {
  std::string s(5, '0');
  int v = p;
  for (int i = 0; i < 5; ++i) { s[i] = char('0' + (v % 3)); v /= 3; }
  return s;
}

std::vector<std::string> load_words(const std::string& path) {
  std::ifstream in(path);
  std::vector<std::string> w;
  std::string s;
  while (std::getline(in, s)) {
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back();
    if (s.size() == 5) w.push_back(s);
  }
  return w;
}

// Compute probability vector over 243 patterns (excluding ALL_GREEN) for power-law exponent alpha
// alpha < 0 means Greedy (uniform over tied max-size buckets)
// alpha = -2 means Top-3 random (uniform over 3 largest buckets)
std::array<double, PATTERNS> make_dist(const int cnt[PATTERNS], double alpha) {
  std::array<double, PATTERNS> pr{};
  if (alpha == -1.0) { // Greedy max-bucket
    int mb = 0;
    for (int p = 0; p < PATTERNS; ++p) if (p != ALL_GREEN && cnt[p] > mb) mb = cnt[p];
    int ties = 0;
    for (int p = 0; p < PATTERNS; ++p) if (p != ALL_GREEN && cnt[p] == mb) ties++;
    for (int p = 0; p < PATTERNS; ++p) if (p != ALL_GREEN && cnt[p] == mb) pr[p] = 1.0 / ties;
    return pr;
  }
  if (alpha == -2.0) { // Top-3 largest
    std::vector<std::pair<int, int>> v;
    for (int p = 0; p < PATTERNS; ++p) if (p != ALL_GREEN && cnt[p] > 0) v.push_back({cnt[p], p});
    std::sort(v.begin(), v.end(), [](auto a, auto b){ return a.first > b.first; });
    int k = std::min<int>(3, v.size());
    for (int i = 0; i < k; ++i) pr[v[i].second] = 1.0 / k;
    return pr;
  }
  double z = 0.0;
  for (int p = 0; p < PATTERNS; ++p) {
    if (p == ALL_GREEN || cnt[p] == 0) continue;
    double w = (alpha == 0.0) ? 1.0 : std::pow(static_cast<double>(cnt[p]), alpha);
    pr[p] = w;
    z += w;
  }
  if (z > 0.0) for (double& x : pr) x /= z;
  return pr;
}

double mutual_info(const std::vector<std::array<double, PATTERNS>>& dists) {
  int M = dists.size();
  double mi = 0.0;
  for (int p = 0; p < PATTERNS; ++p) {
    double pbar = 0.0;
    for (int m = 0; m < M; ++m) pbar += dists[m][p] / M;
    if (pbar <= 1e-15) continue;
    for (int m = 0; m < M; ++m) {
      double pm = dists[m][p];
      if (pm > 1e-15) mi += (pm / M) * std::log2(pm / pbar);
    }
  }
  return mi;
}

double js_div(const std::array<double, PATTERNS>& a, const std::array<double, PATTERNS>& b) {
  double d = 0.0;
  for (int p = 0; p < PATTERNS; ++p) {
    double m = 0.5 * (a[p] + b[p]);
    if (m <= 1e-15) continue;
    if (a[p] > 1e-15) d += 0.5 * a[p] * std::log2(a[p] / m);
    if (b[p] > 1e-15) d += 0.5 * b[p] * std::log2(b[p] / m);
  }
  return d;
}

int main() {
  auto guesses = load_words("/Users/yj/src/wordle-solver/data/words-all-14855.txt");
  int G = guesses.size();

  struct Dict {
    std::string id;
    std::vector<std::string> answers;
    std::vector<uint8_t> table;
  };
  std::vector<Dict> dicts = {
    {"orig-2315", load_words("/Users/yj/src/wordle-solver/data/words-orig-2315.txt"), {}},
    {"nyt-2983",  load_words("/Users/yj/src/wordle-solver/data/words-nyt-2983.txt"), {}},
    {"nyt-3209",  load_words("/Users/yj/src/wordle-solver/data/words-nyt-3209.txt"), {}},
    {"all-14855", load_words("/Users/yj/src/wordle-solver/data/words-all-14855.txt"), {}},
  };
  for (auto& d : dicts) {
    int A = d.answers.size();
    d.table.resize(size_t(G) * A);
    for (int g = 0; g < G; ++g) {
      uint8_t* row = &d.table[size_t(g) * A];
      for (int a = 0; a < A; ++a) row[a] = compute_score(d.answers[a], guesses[g]);
    }
  }

  // Models: alpha=0 (uniform pat), alpha=1 (linear |B|), alpha=2 (|B|^2), top3 (-2), greedy (-1)
  const std::vector<double> alphas = {0.0, 1.0, 2.0, -2.0, -1.0};

  // 1. Find probes that maximise BOTH overall MI across the 5 adversary laws AND worst-case pairwise JS(0,1), JS(1,2), JS(2,greedy)
  // Compute on nyt-3209 (and check stability across orig-2315 & all-14855!)
  struct Probe {
    double mi;
    double min_adj_js; // min(JS(0,1), JS(1,2), JS(2,greedy))
    double js_12;      // specifically separating linear |B| vs |B|^2!
    double js_01;      // separating uniform vs linear |B|
    double js_2g;      // separating |B|^2 vs greedy
    double p0_max, p1_max, p2_max, pt3_max;
    double p0_s1, p1_s1, p2_s1;
    int max_b, nw;
    uint8_t max_pat;
    int g;
  };

  const auto& d3209 = dicts[2];
  int A3 = d3209.answers.size();
  std::vector<Probe> probes;
  probes.reserve(G);
  int cnt[PATTERNS];

  for (int g = 0; g < G; ++g) {
    const uint8_t* row = &d3209.table[size_t(g) * A3];
    std::fill(std::begin(cnt), std::end(cnt), 0);
    int mb = 0, nw = 0;
    uint8_t mp = 0;
    for (int a = 0; a < A3; ++a) {
      uint8_t p = row[a];
      if (p == ALL_GREEN) continue;
      int c = ++cnt[p];
      if (c == 1) nw++;
      if (c > mb) { mb = c; mp = p; }
    }
    if (nw < 5) continue;

    std::vector<std::array<double, PATTERNS>> dists;
    for (double al : alphas) dists.push_back(make_dist(cnt, al));

    double mi = mutual_info(dists);
    double js01 = js_div(dists[0], dists[1]);
    double js12 = js_div(dists[1], dists[2]);
    double js2g = js_div(dists[2], dists[4]);
    double min_adj = std::min({js01, js12, js2g});

    double s1_0 = 0, s1_1 = 0, s1_2 = 0;
    for (int p = 0; p < PATTERNS; ++p) {
      if (cnt[p] == 1) { s1_0 += dists[0][p]; s1_1 += dists[1][p]; s1_2 += dists[2][p]; }
    }

    probes.push_back({
      mi, min_adj, js12, js01, js2g,
      dists[0][mp], dists[1][mp], dists[2][mp], dists[3][mp],
      s1_0, s1_1, s1_2, mb, nw, mp, g
    });
  }

  std::cout << std::fixed << std::setprecision(4);

  // Top 12 by overall Mutual Information I(model; p_1 | g)
  std::sort(probes.begin(), probes.end(), [](auto& x, auto& y){ return x.mi > y.mi; });
  std::cout << "=== Top 12 probes by total Mutual Information I(model; pat) across {a=0, a=1, a=2, top3, greedy} ===\n";
  for (int i = 0; i < 12; ++i) {
    auto& r = probes[i];
    std::cout << "  " << guesses[r.g] << ": MI=" << r.mi << " bits | JS(0,1)=" << r.js_01
              << " JS(1,2)=" << r.js_12 << " JS(2,G)=" << r.js_2g
              << " | P(max=" << pat_str(r.max_pat) << ":" << r.max_b << "): a0=" << r.p0_max
              << " a1=" << r.p1_max << " a2=" << r.p2_max << " t3=" << r.pt3_max
              << " | P(size=1): a0=" << r.p0_s1 << " a1=" << r.p1_s1 << " a2=" << r.p2_s1 << "\n";
  }

  // Top 12 by worst-case adjacent separation min(JS(0,1), JS(1,2), JS(2,greedy)) — maximin separator!
  std::sort(probes.begin(), probes.end(), [](auto& x, auto& y){ return x.min_adj_js > y.min_adj_js; });
  std::cout << "\n=== Top 12 MAXIMIN probes (maximising min(JS(0,1), JS(1,2), JS(2,greedy))) ===\n";
  for (int i = 0; i < 12; ++i) {
    auto& r = probes[i];
    std::cout << "  " << guesses[r.g] << ": minJS=" << r.min_adj_js << " MI=" << r.mi
              << " | JS(0,1)=" << r.js_01 << " JS(1,2)=" << r.js_12 << " JS(2,G)=" << r.js_2g
              << " | P(max=" << pat_str(r.max_pat) << ":" << r.max_b << "): a0=" << r.p0_max
              << " a1=" << r.p1_max << " a2=" << r.p2_max
              << " | P(size=1): a0=" << r.p0_s1 << " a1=" << r.p1_s1 << "\n";
  }

  // Top 10 specifically separating linear |B| (a=1) vs squared |B|^2 (a=2)
  std::sort(probes.begin(), probes.end(), [](auto& x, auto& y){ return x.js_12 > y.js_12; });
  std::cout << "\n=== Top 10 probes separating linear |B| (a=1) vs squared |B|^2 (a=2) ===\n";
  for (int i = 0; i < 10; ++i) {
    auto& r = probes[i];
    std::cout << "  " << guesses[r.g] << ": JS(1,2)=" << r.js_12 << " MI=" << r.mi
              << " | P(max=" << pat_str(r.max_pat) << ":" << r.max_b << "): a0=" << r.p0_max
              << " a1=" << r.p1_max << " a2=" << r.p2_max << " t3=" << r.pt3_max
              << " | nw=" << r.nw << "\n";
  }

  // 2. Dictionary separator probes (separating orig-2315 vs nyt-2983 vs nyt-3209 vs all-14855 under a=1 and a=0)
  std::cout << "\n=== Top 10 DICTIONARY separator probes (MI across 2315 / 2983 / 3209 / 14855 under a=1) ===\n";
  struct DProbe { double mi1; double mi0; double p2315_g, p2983_g, p3209_g, p14855_g; uint8_t key_p; int g; };
  std::vector<DProbe> dprobes;
  for (int g = 0; g < G; ++g) {
    std::vector<std::array<double, PATTERNS>> d1, d0;
    for (int k = 0; k < 4; ++k) {
      int Ak = dicts[k].answers.size();
      const uint8_t* row = &dicts[k].table[size_t(g) * Ak];
      std::fill(std::begin(cnt), std::end(cnt), 0);
      for (int a = 0; a < Ak; ++a) if (row[a] != ALL_GREEN) cnt[row[a]]++;
      d1.push_back(make_dist(cnt, 1.0));
      d0.push_back(make_dist(cnt, 0.0));
    }
    double mi1 = mutual_info(d1);
    double mi0 = mutual_info(d0);
    // Find pattern with largest spread across dicts under a=1
    uint8_t kp = 0; double best_sp = 0;
    for (int p = 0; p < PATTERNS; ++p) {
      double lo = std::min({d1[0][p], d1[1][p], d1[2][p], d1[3][p]});
      double hi = std::max({d1[0][p], d1[1][p], d1[2][p], d1[3][p]});
      if (hi - lo > best_sp) { best_sp = hi - lo; kp = p; }
    }
    dprobes.push_back({mi1, mi0, d1[0][kp], d1[1][kp], d1[2][kp], d1[3][kp], kp, g});
  }
  std::sort(dprobes.begin(), dprobes.end(), [](auto& x, auto& y){ return x.mi1 > y.mi1; });
  for (int i = 0; i < 10; ++i) {
    auto& r = dprobes[i];
    std::cout << "  " << guesses[r.g] << ": MI(a=1)=" << r.mi1 << " MI(a=0)=" << r.mi0
              << " | key pat=" << pat_str(r.key_p)
              << " P(2315/2983/3209/14855)=" << r.p2315_g << "/" << r.p2983_g << "/" << r.p3209_g << "/" << r.p14855_g << "\n";
  }

  return 0;
}
