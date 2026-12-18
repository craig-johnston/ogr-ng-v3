#include "../../../../src/spec/ogr32x_box.h"
static bool x5_load_box(int n, std::string& rep) {
    for (int i = 0; i < 32; ++i) for (int j = 0; j < 32; ++j) { g_x3.lo[i][j] = 0; g_x3.hi[i][j] = 100000; }
    for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) {
        g_x3.lo[i][j] = n == 29 ? ogr32x::BOX29_LO[i][j] : ogr32x::BOX30_LO[i][j];
        g_x3.hi[i][j] = n == 29 ? ogr32x::BOX29_HI[i][j] : ogr32x::BOX30_HI[i][j];
    }
    g_x3.box = true;
    int asym = 0; for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) if (g_x3.lo[i][j] != g_x3.lo[n - 1 - j][n - 1 - i] || g_x3.hi[i][j] != g_x3.hi[n - 1 - j][n - 1 - i]) ++asym;
    char b[200]; snprintf(b, sizeof(b), "box tables n=%d: %d pairs, reflection asymmetries %d", n, n * (n - 1) / 2, asym); rep = b;
    return asym == 0;
}
static void x3count(int n, u64 seed, int pool, const std::string& tag) {
    std::string rep; x3_load_caps(n, rep); printf("%s\n", rep.c_str());
    check(x5_load_box(n, rep), "box reflection"); printf("%s\n", rep.c_str());
    std::vector<double> hm, hz;
    Stratum S[2];
    S[0].jobs = load_jobs(n, seed, pool, pan_path("mix", n, tag), hm);
    S[1].jobs = load_jobs(n, seed, pool, pan_path("zer", n, tag), hz);
    const size_t H = hm.size();
    const double M = hm[H - 8], Mz = hm[H - 1], N = pool;
    for (auto& st : S) st.J = (int)st.jobs.size();
    S[0].scale = M / (N * S[0].J); S[1].scale = S[1].J ? Mz / (N * S[1].J) : 0;
    for (auto& j : S[0].jobs) j.w = 1.0 / (double)(j.n31 + j.n32);
    for (auto& j : S[1].jobs) j.w = 1.0 / (double)j.n32;
    static const int G2[5] = {426, 481, 493, 554, 586};
    const int Tn = g_x3.T, Mx = n - 1;
    std::map<std::vector<int>, X3Stats> cache; std::map<std::vector<int>, double> c2w;
    auto run = [&](const std::vector<int>& g) -> const X3Stats& {
        auto it = cache.find(g); if (it != cache.end()) return it->second;
        g_x3s = X3Stats();
        auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, 0, 0);
        check(r.valid(), "x3 stub");
        int x = 0, v2 = 0; std::vector<int> pm{0};
        for (int s : g) { x += s; pm.push_back(x); }
        for (int d = 1; d < (int)pm.size(); ++d) { const int km = Mx - d + 1; if (km >= 24 && km <= 28 && Tn - pm[d] < G2[km - 24]) v2 = 1; }
        c2w[g] = v2 ? (double)r.nodes : 0.0;
        return cache.emplace(g, g_x3s).first->second;
    };
    double tot = 0, c2 = 0;
    std::map<unsigned, double> hist;
    static double shi[40][10], slo[40][10], flo[40], fhi[40], fany[40];
    std::memset(shi, 0, sizeof(shi)); std::memset(slo, 0, sizeof(slo)); std::memset(flo, 0, sizeof(flo)); std::memset(fhi, 0, sizeof(fhi)); std::memset(fany, 0, sizeof(fany));
    for (auto& st : S) for (auto& j : st.jobs) {
        const X3Stats& s = run(j.g); const double wt = st.scale * j.w;
        tot += wt * s.nodes; c2 += wt * c2w[j.g];
        for (auto& kv : s.hist) hist[kv.first] += wt * kv.second;
        for (int d = 0; d < 40; ++d) { for (int c = 0; c < 10; ++c) { shi[d][c] += wt * s.self_hi[d][c]; slo[d][c] += wt * s.self_lo[d][c]; } flo[d] += wt * s.first_lo[d]; fhi[d] += wt * s.first_hi[d]; fany[d] += wt * s.first_any[d]; }
    }
    auto frac = [&](unsigned mask) { double t = 0; for (auto& kv : hist) if (kv.first & mask) t += kv.second; return 100 * t / tot; };
    const unsigned HIALL = 0x3FF, LOALL = 0xFFC00, C1 = 1u << 20, C3 = 1u << 21;
    printf("x3count n=%d tag=%s: %zu distinct stubs, whole-tree v3.2 nodes below the stub split (estimate) %.4g\n", n, tag.c_str(), cache.size(), tot);
    printf("  share of v3.2 nodes removed (a placement on their path violates the class; descendants included), %%\n");
    printf("    C1 %.4f  C3 %.4f  C2(stub screen) %.4f | box hi all %.4f  lo all %.4f  hi+lo %.4f | union C1+C3+box %.4f\n", frac(C1), frac(C3), 100 * c2 / tot, frac(HIALL), frac(LOALL), frac(HIALL | LOALL), frac(C1 | C3 | HIALL | LOALL));
    static const char* cn[9] = {"gap", "prefix(0,j)", "span 2", "span 3", "span 4-5", "span 6-9", "span 10-14", "span 15-19", "span >= 20"};
    printf("  by class (hi / lo alone, %%) and greedy cumulative union (hi+lo bits added in order of alone-share)\n");
    std::vector<std::pair<double, unsigned>> order;
    for (int c = 0; c < 9; ++c) { printf("    %-12s hi %.4f  lo %.4f\n", cn[c], frac(1u << c), frac(1u << (10 + c))); order.push_back({frac(1u << c), 1u << c}); order.push_back({frac(1u << (10 + c)), 1u << (10 + c)}); }
    std::sort(order.begin(), order.end(), [](auto& a, auto& b) { return a.first > b.first; });
    unsigned acc = 0; printf("    greedy:");
    for (auto& o : order) { acc |= o.second; const double f = frac(acc); printf(" +%s%d -> %.4f", (o.second >= 1024 ? "lo" : "hi"), __builtin_ctz(o.second >= 1024 ? o.second >> 10 : o.second), f); if (f > 0.99 * frac(HIALL | LOALL)) break; }
    printf("\n  per depth d: share of v3.2 nodes whose OWN placement violates hi / lo (any class), first-violation subtree lo / hi / any (%%)\n");
    for (int d = 1; d <= Mx; ++d) {
        double h = 0, l = 0; for (int c = 0; c < 9; ++c) { h += shi[d][c]; l += slo[d][c]; }
        if (h + l + flo[d] + fhi[d] == 0) continue;
        printf("  d=%2d self hi %.4f lo %.4f   first lo %.4f hi %.4f any %.4f\n", d, 100 * h / tot, 100 * l / tot, 100 * flo[d] / tot, 100 * fhi[d] / tot, 100 * fany[d] / tot);
    }
}
