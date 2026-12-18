// Host-side screens at the split, measured with v3.2 node counts:
//   (1) certified prefix key (lengths/REPORT.md, Dual::minimum)            -- exact assignment of the remaining weights
//   (2) all-anchor projection key (bridges/REPORT.md section 4, rank.inc)   -- eight packed-capacity rows per rank, taken from ranks.cert
//   (3) max of both
// The AVX2 evaluation of (2) is copied from _internal/work/bridges/rank.inc (read-only input); only the key at the split is used (no worker hook).
//   screen32b N MANIFEST PANEL.ids CPU32.csv [ceilings...]
#include "../../../../src/cpu/ogr_v32_champion.h"
#include <immintrin.h>
#include <fstream>
#include <sstream>
#include <algorithm>

using ogr29_spec::u64;
using Gaps = std::vector<int>;
static void check(bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "check failed: %s\n", what); std::exit(2); } }
using namespace ogr_v32_cpu;

struct alignas(32) Region {
    __m256i cell[16], past[10], goal, steps, constant, cap, inv;
    int length[8];
    bool active;
};
static Region screen[31][19]{};
static void load_screen(const char* path) {
    std::ifstream in(path);
    check((bool)in, "ranks.cert");
    auto get = [&](int l, int h) { int x = 0; check(bool(in >> x) && x >= l && x <= h, "projection certificate"); return x; };
    for (int order : {29, 30, 8, 9, 10, 11, 12}) for (int k = order >= 29 ? 18 : order - 3; k >= (order >= 29 ? 11 : order - 4); --k) {
        auto& out = screen[order][k];
        int d = order - 1 - k, p = (order - 2) / 2, q = order - 1 - p;
        std::vector<std::pair<int, int>> edges;
        for (int j = 1; j <= k; ++j) for (int i = -d; i < j; ++i) edges.emplace_back(i, j);
        alignas(32) int data[31][8]{};
        for (int z = 0; z < 8; ++z) {
            get(order, order); get(d, d);
            int u = get(0, 4096), count = get(0, 64), freq[16]{}, back[20]{}, coef[18]{}, rhs = 0, total = 0;
            for (int i = 0; i < k; ++i) coef[i] = u * (1 - (d + i < p) - (d + i < q));
            for (int i = 0; i < count; ++i) {
                int a = get(1, 2048), W = get(17, 257), s = get(1, (int)edges.size());
                check((W - 1) % 16 == 0 && (total += a) <= 2048, "capacity");
                rhs += a * W * s;
                freq[(W - 17) / 16] += a;
                bool seen[435]{};
                for (int j = 0; j < s; ++j) {
                    int id = get(0, (int)edges.size() - 1);
                    check(!seen[id], "duplicate projected edge"); seen[id] = true;
                    auto [l, r] = edges[id];
                    if (l < 0) back[-l - 1] += a;
                    for (int h = std::max(l, 0); h < r; ++h) coef[h] += a;
                }
            }
            const int V = *std::max_element(coef, coef + k), b = V - coef[0];
            check(V >= 1 && V <= 5000 && b <= 8192 && rhs <= 20000000, "projection range");
            int sum = 0;
            for (int h = 1; h < k; ++h) sum += V - coef[h];
            auto pack = [](int a, int b2) { check(std::abs(a) < 32768 && std::abs(b2) < 32768, "coefficient"); return int((unsigned(a) & 65535u) | (unsigned(b2) << 16)); };
            for (int i = 0; i < 16; ++i) {
                int weight = 0, pop = 0;
                for (int j = i; j < 16; ++j) { weight += freq[j]; pop += 16 * (j - i) * freq[j]; }
                data[i][z] = pack(weight, pop);
            }
            for (int i = 0; i < 10; ++i) data[16 + i][z] = pack(back[2 * i], back[2 * i + 1]);
            data[26][z] = pack(V, -u);
            data[27][z] = pack(-b, -sum);
            data[28][z] = -rhs;
            data[29][z] = b ? 769 * b : 1;
            data[30][z] = b ? ((1 << 20) + b - 1) / b : 769 << 20;
            check(int64_t(data[29][z]) * data[30][z] < INT_MAX, "reciprocal");
            out.length[z] = V;
        }
        std::memcpy(&out, data, sizeof(data));
        out.active = true;
    }
    std::string rest;
    check(!(in >> rest), "trailing hints");
}
static __forceinline __m256i rank_slack(const Region& r, const V32HotContext* ctx, int d, int m, int T, int B, int fb, const int* x, const u64* dist) {
    auto dot = [](__m256i a, int l, int h) { return _mm256_madd_epi16(a, _mm256_set1_epi32(int((unsigned(l) & 65535u) | (unsigned(h) << 16)))); };
    auto cell = [&](int i, u64 w) { return _mm256_madd_epi16(r.cell[i], _mm256_set1_epi32(ctx->et_pack16[w & 65535])); };
    auto word = [&](int i, u64 w) { return _mm256_add_epi32(_mm256_add_epi32(cell(i, w >> 48), cell(i + 1, w >> 32)), _mm256_add_epi32(cell(i + 2, w >> 16), cell(i + 3, w))); };
    auto a = _mm256_add_epi32(word(0, dist[0]), word(4, dist[1]));
    auto b = _mm256_add_epi32(word(8, dist[2]), word(12, dist[3]));
    auto c = _mm256_add_epi32(r.constant, dot(r.goal, T - m, B));
    auto e = dot(r.steps, fb, 1 + (int)_lzcnt_u64(~dist[0]));
    for (int j = 0; j < d; j += 2) {
        auto h = dot(r.past[j / 2], m - x[d - j - 1], d - j >= 2 ? m - x[d - j - 2] : 0);
        if (j & 2) e = _mm256_add_epi32(e, h); else c = _mm256_add_epi32(c, h);
    }
    return _mm256_add_epi32(_mm256_add_epi32(a, b), _mm256_add_epi32(c, e));
}
// all-anchor key of rank.inc Projection::key
static int all_anchor_key(int n, const Gaps& g, const V32HotContext* ctx) {
    int x[32]; x[0] = 0;
    for (size_t i = 0; i < g.size(); ++i) x[i + 1] = x[i] + g[i];
    int d = (int)g.size(), k = n - 1 - d, p = (n - 2) / 2;
    const auto& r = screen[n][k];
    check(r.active, "rank screen not active at this split");
    int m = x[d], B = x[std::min(p, d)] + x[std::min(n - 1 - p, d)] + 1 - m;
    u64 D[4]{};
    for (int i = 1; i <= d; ++i) for (int j = 0; j < i; ++j) { int z = x[i] - x[j] - 1; if (z < 256) D[z / 64] |= 1ULL << (63 - z % 64); }
    int fb = 1;
    for (; fb <= 256; ++fb) {
        bool clear = true;
        for (int j = d; j >= 0; --j) {
            int z = m + fb - x[j] - 1;
            if (z >= 256) break;
            if ((D[z / 64] >> (63 - z % 64)) & 1) { clear = false; break; }
        }
        if (clear) break;
    }
    auto slack = rank_slack(r, ctx, d, m, 0, B, fb, x, D);
    alignas(32) int s[8];
    _mm256_store_si256((__m256i*)s, slack);
    int bound = 0;
    for (int i = 0; i < 8; ++i) if (s[i] < 0) bound = std::max(bound, (-s[i] + r.length[i] - 1) / r.length[i]);
    return bound;
}

struct Dual {
    int K = 0, w[30][30]{};
    Gaps open;
    int depth;
    Dual(int n, int split, const char* path) : depth(split) {
        std::ifstream in(path);
        check((bool)in, "dual.cert");
        for (int order = 29; order <= n; ++order) {
            int m = 0;
            check(bool(in >> m >> K) && m == order && K > 0 && K <= 20000, "dual header");
            for (int i = 0; i < m; ++i) for (int j = i + 1; j < m; ++j) check(bool(in >> w[i][j]) && w[i][j] >= 0 && w[i][j] <= K, "price");
        }
        for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) if (j > split && w[i][j]) open.push_back(w[i][j]);
        std::sort(open.rbegin(), open.rend());
    }
    int minimum(const Gaps& g) const {
        int x[30]{}; bool used[769]{}; int64_t total = 0;
        for (int j = 1; j <= (int)g.size(); ++j) { x[j] = x[j - 1] + g[j - 1]; for (int i = 0; i < j; ++i) { int r = x[j] - x[i]; used[r] = true; total += int64_t(w[i][j]) * r; } }
        int f = 0;
        for (int v : open) { do ++f; while (used[f]); total += int64_t(v) * f; }
        return int((total + K - 1) / K);
    }
};

int main(int argc, char** argv) {
    if (argc < 3) return 1;
    const int n = atoi(argv[1]);
    if (std::string(argv[2]) == "dump" && argc >= 4) {   // per-stub keys of the research (AVX2) implementation: "id prefix_key all_anchor_key"
        std::string err;
        V32ChampionEngine eng; check(eng.init_cached(16, &err, "<repo>/_internal/work/v32/cache_v31"), "engine");
        const V32HotContext* ctx = &eng.mutable_hot_ctx_for_testing();
        load_screen("<repo>/_internal/work/bridges/ranks.cert");
        std::ifstream in(argv[3]); std::string line;
        std::unique_ptr<Dual> dual;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream is(line); unsigned long long id; int nn; is >> id >> nn; Gaps g; for (int d; is >> d;) g.push_back(d);
            if (!dual) dual.reset(new Dual(n, (int)g.size(), "<repo>/_internal/work/intervals/dual.cert"));
            std::printf("%llu %d %d\n", id, dual->minimum(g), all_anchor_key(n, g, ctx));
        }
        return 0;
    }
    if (std::string(argv[2]) == "witness") {   // keys of the known 29/30-mark witnesses (canonical orientation, split depth n - 19): must not exceed their length
        std::string err;
        V32ChampionEngine eng; check(eng.init_cached(16, &err, "<repo>/_internal/work/v32/cache_v31"), "engine");
        const V32HotContext* ctx = &eng.mutable_hot_ctx_for_testing();
        load_screen("<repo>/_internal/work/bridges/ranks.cert");
        std::ifstream in("<repo>/data/v32/optimal_rulers.txt"); std::string line; int bad = 0, tested = 0;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream is(line); std::vector<int> r; for (int v; is >> v;) r.push_back(v);
            const int nn = (int)r.size(); if (nn != n) continue;
            const int M = nn - 1, mid = 2 - (M & 1), p = (M - mid) / 2, q = p + mid;
            if (r[p] + r[q] > r[M] - 1) { const int L = r[M]; std::reverse(r.begin(), r.end()); for (int& v : r) v = L - v; }
            const int d = n - 19;
            Gaps g; for (int i = 1; i <= d; ++i) g.push_back(r[i] - r[i - 1]);
            Dual dual(n, d, "<repo>/_internal/work/intervals/dual.cert");
            const int a1 = dual.minimum(g), a2 = all_anchor_key(n, g, ctx);
            std::printf("witness n=%d length %d split %d: prefix key %d, all-anchor key %d  %s\n", n, r[M], d, a1, a2, (a1 <= r[M] && a2 <= r[M]) ? "ok" : "VIOLATION");
            bad += !(a1 <= r[M] && a2 <= r[M]); ++tested;
        }
        return bad != 0 || tested == 0;
    }
    std::vector<Gaps> stubs;
    { std::ifstream in(argv[2]); std::string line; while (std::getline(in, line)) { if (line.empty() || line[0] == '#') continue; std::istringstream is(line); unsigned long long id; int nn; is >> id >> nn; Gaps g; for (int d; is >> d;) g.push_back(d); stubs.push_back(g); } }
    std::vector<double> b31, n32;
    { std::ifstream in(argv[3]); std::string line; std::getline(in, line); while (std::getline(in, line)) { std::istringstream is(line); int id, P, D; double q; unsigned long long b; if (is >> id >> P >> D >> q >> b) b31.push_back((double)b); } }
    { std::ifstream in(argv[4]); unsigned long long id, nodes, f, d; while (in >> id >> nodes >> f >> d) n32.push_back((double)nodes); }
    check(stubs.size() == b31.size() && stubs.size() == n32.size(), "sizes agree");
    std::vector<int> ceil;
    for (int i = 5; i < argc; ++i) ceil.push_back(atoi(argv[i]));
    const int U = n == 29 ? 623 : 680;
    if (ceil.empty()) for (int d : {0, 1, 10, 20, 30}) ceil.push_back(U - d);
    const int split = (int)stubs[0].size();
    std::string err;
    V32ChampionEngine eng;
    check(eng.init_cached(16, &err, "<repo>/_internal/work/v32/cache_v31"), "engine");
    const V32HotContext* ctx = &eng.mutable_hot_ctx_for_testing();
    load_screen("<repo>/_internal/work/bridges/ranks.cert");
    Dual dual(n, split, "<repo>/_internal/work/intervals/dual.cert");
    std::vector<int> k1(stubs.size()), k2(stubs.size());
    for (size_t j = 0; j < stubs.size(); ++j) { k1[j] = dual.minimum(stubs[j]); k2[j] = all_anchor_key(n, stubs[j], ctx); }
    double tot32 = 0, tot31 = (double)stubs.size();
    for (size_t j = 0; j < stubs.size(); ++j) tot32 += n32[j] / b31[j];
    std::printf("order %d split %d, %zu equal-work draws; mean v3.2/v3.1 work ratio %.4f\n", n, split, stubs.size(), tot32 / tot31);
    std::printf("  ceiling | prefix key: v3.1 / v3.2 saved | all-anchor: v3.1 / v3.2 | max of both: v3.1 / v3.2   (%% of placements below the split)\n");
    for (int T : ceil) {
        double a31 = 0, a32 = 0, b31s = 0, b32 = 0, c31 = 0, c32 = 0;
        for (size_t j = 0; j < stubs.size(); ++j) {
            const double w = n32[j] / b31[j];
            if (k1[j] > T) { a31 += 1; a32 += w; }
            if (k2[j] > T) { b31s += 1; b32 += w; }
            if (std::max(k1[j], k2[j]) > T) { c31 += 1; c32 += w; }
        }
        std::printf("  %5d   |   %6.3f / %6.3f            | %6.3f / %6.3f         | %6.3f / %6.3f\n", T, 100 * a31 / tot31, 100 * a32 / tot32, 100 * b31s / tot31, 100 * b32 / tot32, 100 * c31 / tot31, 100 * c32 / tot32);
    }
    return 0;
}
