// Host-side prefix-key screen (certified assignment key of lengths/REPORT.md, `Dual::minimum`) applied at the split of survey draws; placements saved are
// measured with the v3.2 node counts of the rejected stubs. Copy of the `Dual` reader/keys from _internal/work/lengths/lengths.cpp (read-only input).
//   screen32 N MANIFEST PANEL.ids CPU32.csv [U ...]       N = order; MANIFEST lines "id n d1 d2 ..."; PANEL rows "id P D q b" (one per draw, after a header line);
//   CPU32.csv lines "id nodes found digest" (cpu_manifest32 output). Ceilings U default to the project values and a few lower ones.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using Gaps = std::vector<int>;
static void check(bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "check failed: %s\n", what); std::exit(2); } }

struct Dual {
    int K = 0, w[30][30]{};
    Gaps open;
    int depth;
    Dual(int n, int split, const char* path) : depth(split) {
        check(n >= 29 && n <= 30 && split >= 0 && split < n, "dual shape");
        std::ifstream in(path);
        check((bool)in, "dual.cert");
        for (int order = 29; order <= n; ++order) {
            int m = 0;
            check(bool(in >> m >> K) && m == order && K > 0 && K <= 20000, "dual header");
            for (int i = 0; i < m; ++i) for (int j = i + 1; j < m; ++j) check(bool(in >> w[i][j]) && w[i][j] >= 0 && w[i][j] <= K, "price");
        }
        int loads[30]{};
        for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) {
            if (j > split && w[i][j]) open.push_back(w[i][j]);
            for (int t = i; t < j; ++t) loads[t] += w[i][j];
        }
        std::sort(open.rbegin(), open.rend());
        for (int i = 0; i < n - 1; ++i) check(loads[i] == K, "gap load");
    }
    int minimum(const Gaps& g) const {
        check((int)g.size() == depth, "prefix depth");
        int x[30]{};
        bool used[769]{};
        int64_t total = 0;
        for (int j = 1; j <= (int)g.size(); ++j) {
            x[j] = x[j - 1] + g[j - 1];
            for (int i = 0; i < j; ++i) { int r = x[j] - x[i]; used[r] = true; total += int64_t(w[i][j]) * r; }
        }
        int f = 0;
        for (int v : open) { do ++f; while (used[f]); total += int64_t(v) * f; }
        return int((total + K - 1) / K);
    }
};

int main(int argc, char** argv) {
    if (argc < 5) { std::fprintf(stderr, "usage\n"); return 1; }
    const int n = atoi(argv[1]);
    std::vector<Gaps> stubs;
    { std::ifstream in(argv[2]); std::string line; while (std::getline(in, line)) { if (line.empty() || line[0] == '#') continue; std::istringstream is(line); unsigned long long id; int nn; is >> id >> nn; Gaps g; for (int d; is >> d;) g.push_back(d); stubs.push_back(g); } }
    std::vector<double> b31, n32;
    { std::ifstream in(argv[3]); std::string line; std::getline(in, line); while (std::getline(in, line)) { std::istringstream is(line); int id, P, D; double q; unsigned long long b; if (is >> id >> P >> D >> q >> b) b31.push_back((double)b); } }
    { std::ifstream in(argv[4]); unsigned long long id, nodes, f, d; while (in >> id >> nodes >> f >> d) n32.push_back((double)nodes); }
    check(stubs.size() == b31.size() && stubs.size() == n32.size(), "sizes agree");
    std::vector<int> ceil;
    for (int i = 5; i < argc; ++i) ceil.push_back(atoi(argv[i]));
    const int U = n == 29 ? 623 : 680;
    if (ceil.empty()) for (int d : {0, 1, 10, 20, 30, 40}) ceil.push_back(U - d);
    const int split = (int)stubs[0].size();
    Dual dual(n, split, "<repo>/_internal/work/intervals/dual.cert");
    std::vector<int> key(stubs.size());
    for (size_t j = 0; j < stubs.size(); ++j) key[j] = dual.minimum(stubs[j]);
    double tot31 = 0, tot32 = 0;
    for (size_t j = 0; j < stubs.size(); ++j) { tot31 += 1.0; tot32 += n32[j] / b31[j]; }
    std::printf("order %d split %d draws %zu (equal v3.1 work per draw); mean v3.2/v3.1 work ratio of the draws %.4f\n", n, split, stubs.size(), tot32 / tot31);
    std::printf("key range %d..%d\n", *std::min_element(key.begin(), key.end()), *std::max_element(key.begin(), key.end()));
    std::printf("  ceiling   stubs rejected   v3.1 placements saved   v3.2 placements saved\n");
    for (int T : ceil) {
        double s31 = 0, s32 = 0; int rej = 0;
        for (size_t j = 0; j < stubs.size(); ++j) if (key[j] > T) { ++rej; s31 += 1.0; s32 += n32[j] / b31[j]; }
        std::printf("  %5d   %6d / %zu      %8.3f%%               %8.3f%%\n", T, rej, stubs.size(), 100.0 * s31 / tot31, 100.0 * s32 / tot32);
    }
    return 0;
}
