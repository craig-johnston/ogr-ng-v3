// Table extension experiment (ranks 15..19): statistics, verification of every raised cell against known rulers, node effect on manifests.
//   ext_experiment stats  [mlo mhi]
//   ext_experiment verify rulers.txt [corpus_dir] [mlo mhi]
//   ext_experiment nodes  MANIFEST [mlo mhi] [--threads N]     (lines: id n d1 d2 ...)
#include "../../../../src/cpu/ogr_v32_champion.h"
#include "../tables_ext/ogr32_tables.h"
#include <fstream>
#include <sstream>
#include <thread>

using namespace ogr_v32_cpu;
static std::string g_cache = "<repo>/_internal/work/v32/cache_v31";

static void extend(V32ChampionEngine& e, int mlo, int mhi, ogr32_spec::tables::ExtStats* st) {
    auto& s = e.mutable_spec_for_testing();
    ogr32_spec::tables::upgrade_wt_ranks_ext(s.choose16.data(), s.dts_sum, s.lb_segs, s.wt_minlen, s.wt_cut, mlo, mhi, 8, st);
    e.rebuild_hot_context_from_spec();
}

// step (1b) with an arbitrary cap: exact minimum window energy over all rulers of span <= cap (ogr29_spec::detail::short_enum_v31), applied to rank m
static void apply_enum(V32ChampionEngine& e, int m, int cap, double* secs) {
    auto& s = e.mutable_spec_for_testing();
    int min_e[4][201];
    auto t0 = std::chrono::steady_clock::now();
    ogr29_spec::detail::short_enum_v31(s.choose16.data(), m, cap, min_e);
    if (secs) *secs += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    for (int w = 0; w < 4; ++w) {
        auto& row = s.wt_minlen[w][m];
        int re = 0;
        for (int C = ogr29_spec::WT_MAXC[w]; C >= 0; --C) {
            while (re <= cap && min_e[w][re] > C) ++re;
            if (re > (int)row[C]) row[C] = (u16)re;
        }
        for (int c = ogr29_spec::WT_MAXC[w]; c > 0; --c) if (row[c - 1] < row[c]) row[c - 1] = row[c];
        u32 cut = 0;
        for (int c = 0; c <= ogr29_spec::WT_MAXC[w]; ++c) if ((int)row[c] > s.lb_segs[m]) cut = (u32)(c + 1);
        s.wt_cut[w][m] = cut;
    }
    e.rebuild_hot_context_from_spec();
}

static int wt_lookup(const ogr29_spec::CanonicalSpecTables& s, int w, int m, long long C) {
    const u32 cut = s.wt_cut[w][m];
    return (C < (long long)cut) ? (int)s.wt_minlen[w][m][C] : s.lb_segs[m];
}

static std::vector<std::vector<int>> load_rulers(const std::string& path) {
    std::vector<std::vector<int>> out; std::ifstream in(path); std::string line;
    while (std::getline(in, line)) { if (line.empty() || line[0] == '#') continue; std::istringstream is(line); std::vector<int> x; for (int a; is >> a;) x.push_back(a); if (x.size() >= 2) out.push_back(x); }
    return out;
}

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    std::string mode = argv[1];
    int mlo = 15, mhi = 19;
    std::string err;
    V32ChampionEngine base, ext;
    if (!base.init_cached(16, &err, g_cache) || !ext.init_cached(16, &err, g_cache)) { std::fprintf(stderr, "init: %s\n", err.c_str()); return 2; }
    auto num = [&](int i, int def) { return i < argc && argv[i][0] != '-' && isdigit((unsigned char)argv[i][0]) ? atoi(argv[i]) : def; };
    if (mode == "stats") { mlo = num(2, 15); mhi = num(3, 19); }
    if (mode == "verify") { mlo = num(5, 15); mhi = num(6, 19); }
    if (mode == "nodes") { mlo = num(3, 15); mhi = num(4, 19); }
    ogr32_spec::tables::ExtStats st;
    auto t0 = std::chrono::steady_clock::now();
    if (mode != "nodes") extend(ext, mlo, mhi, &st);   // nodes: custom orders are registered first (their registration re-verifies the frozen CRCs)
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const auto& sb = base.spec(); const auto& se = ext.spec();
    if (mode == "stats") {
        std::printf("extension of ranks %d..%d took %.1f s\n", mlo, mhi, secs);
        long long flat_b = 0, flat_e = 0, tot_raised = 0;
        for (int w = 0; w < 4; ++w) for (int m = 2; m <= 28; ++m) { flat_b += sb.wt_cut[w][m]; flat_e += se.wt_cut[w][m]; }
        std::printf("   m  W    raised  (by flow)  cut before -> after  | first/last raised cell, max raise\n");
        for (int m = mlo; m <= mhi; ++m) for (int w = 0; w < 4; ++w) {
            int first = -1, last = -1, mx = 0;
            for (int c = 0; c <= ogr29_spec::WT_MAXC[w]; ++c) if (se.wt_minlen[w][m][c] != sb.wt_minlen[w][m][c]) { if (first < 0) first = c; last = c; mx = std::max(mx, (int)se.wt_minlen[w][m][c] - (int)sb.wt_minlen[w][m][c]); }
            std::printf("  %2d %3d %8lld %8lld  %6u -> %6u   | %d..%d  +%d\n", m, ogr29_spec::WT_WINDOWS[w], st.raised[w][m], st.raised_by_flow[w][m], st.cut_before[w][m], st.cut_after[w][m], first, last, mx);
            tot_raised += st.raised[w][m];
        }
        std::printf("raised cells %lld; flat table elements %lld -> %lld (%.1f KiB -> %.1f KiB, %+.2f%%)\n", tot_raised, flat_b, flat_e, flat_b * 2 / 1024.0, flat_e * 2 / 1024.0, 100.0 * (flat_e - flat_b) / flat_b);
        // monotone and consistent
        long long bad = 0;
        for (int w = 0; w < 4; ++w) for (int m = 2; m <= 28; ++m) {
            for (size_t c = 0; c < se.wt_minlen[w][m].size(); ++c) {
                if (se.wt_minlen[w][m][c] < sb.wt_minlen[w][m][c]) ++bad;
                if (c && se.wt_minlen[w][m][c] > se.wt_minlen[w][m][c - 1]) ++bad;
            }
        }
        std::printf("monotonicity/domination violations: %lld\n", bad);
        return bad != 0;
    }
    if (mode == "verify") {
        auto rulers = load_rulers(argv[2]);
        std::string corpus = (argc > 3 && !isdigit((unsigned char)argv[3][0])) ? argv[3] : "";
        if (!corpus.empty()) { for (int n = 8; n <= 16; ++n) { auto r = load_rulers(corpus + "/rulers_" + std::to_string(n) + "_15.txt"); rulers.insert(rulers.end(), r.begin(), r.end()); } }
        long long checked = 0, bad_ext = 0, bad_base = 0, tight = 0, differ = 0;
        std::vector<int> energy_hist(1, 0);
        for (auto x : rulers) {
            for (int orient = 0; orient < 2; ++orient) {
                if (orient) { const int L = x.back(); std::reverse(x.begin(), x.end()); for (int& a : x) a = L - a; }
                const int n = (int)x.size();
                for (int m = std::max(2, mlo); m <= std::min(mhi, n - 1); ++m) {
                    for (int a = 0; a + m < n; ++a) {          // every window of m + 1 consecutive marks
                        const int span = x[a + m] - x[a];
                        for (int w = 0; w < 4; ++w) {
                            const int W = ogr29_spec::WT_WINDOWS[w];
                            long long E = 0;
                            for (int i = a; i <= a + m; ++i) for (int j = i + 1; j <= a + m; ++j) { const int d = x[j] - x[i]; if (d < W) E += W - d; }
                            const int vb = wt_lookup(sb, w, m, E), ve = wt_lookup(se, w, m, E);
                            ++checked;
                            if (vb > span) ++bad_base;
                            if (ve > span) { if (bad_ext++ < 5) std::printf("VIOLATION m=%d W=%d E=%lld span=%d base %d ext %d\n", m, W, E, span, vb, ve); }
                            if (ve != vb) { ++differ; if (ve == span) ++tight; }
                        }
                    }
                }
            }
        }
        std::printf("verify ranks %d..%d: %lld (window, W) checks over %zu rulers x 2 orientations: base violations %lld, extended violations %lld; lookups that changed %lld (of which equal to the real span %lld)\n",
                    mlo, mhi, checked, rulers.size(), bad_base, bad_ext, differ, tight);
        return bad_ext != 0 || bad_base != 0;
    }
    if (mode == "nodes") {
        struct Item { unsigned long long id; int n; std::vector<int> d; unsigned long long nb = 0, ne = 0, fb = 0, fe = 0, db = 0, de = 0; };
        std::vector<Item> items; std::ifstream in(argv[2]); std::string line;
        while (std::getline(in, line)) { if (line.empty() || line[0] == '#') continue; std::istringstream is(line); Item it; is >> it.id >> it.n; for (int d; is >> d;) it.d.push_back(d); items.push_back(it); }
        int threads = 4; for (int i = 3; i < argc; ++i) if (std::string(argv[i]) == "--threads" && i + 1 < argc) threads = atoi(argv[i + 1]);
        for (auto& it : items) if (it.n < 20) { static bool d[32] = {}; if (!d[it.n]) { d[it.n] = true; base.build_custom_order(it.n, ogr29_spec::PROVEN_OGR_LB[it.n - 1], &err); ext.build_custom_order(it.n, ogr29_spec::PROVEN_OGR_LB[it.n - 1], &err); } }
        if (!getenv("EXT_NOFLOW")) extend(ext, mlo, mhi, &st);
        if (const char* en = getenv("EXT_ENUM")) {   // "m:cap,m:cap,..." absolute caps
            double secs = 0; std::string spec = en; size_t p = 0;
            while (p < spec.size()) { size_t q = spec.find(',', p); if (q == std::string::npos) q = spec.size(); int m = 0, cap = 0; std::sscanf(spec.substr(p, q - p).c_str(), "%d:%d", &m, &cap); apply_enum(ext, m, cap, &secs); p = q + 1; }
            std::fprintf(stderr, "enumeration %.1f s\n", secs);
        }
        std::atomic<size_t> next{0}; std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t) pool.emplace_back([&] { for (size_t i; (i = next++) < items.size();) {
            auto& it = items[i]; V32StubWorkunit w{}; w.nMarks = it.n; w.diffs = it.d; w.allow_custom_order = it.n < 20;
            auto rb = base.run_stub(w); auto re = ext.run_stub(w);
            it.nb = rb.nodes; it.ne = re.nodes; it.fb = rb.found; it.fe = re.found; it.db = rb.solution_digest; it.de = re.solution_digest; } });
        for (auto& t : pool) t.join();
        unsigned long long sb2 = 0, se2 = 0, diffsol = 0; double fr = 0; int more = 0, nz = 0;
        for (auto& it : items) { sb2 += it.nb; se2 += it.ne; if (it.fb != it.fe || it.db != it.de) ++diffsol; if (it.ne > it.nb) ++more; if (it.nb) { fr += (double)it.ne / (double)it.nb; ++nz; } }
        std::printf("nodes base %llu ext %llu (%.5f); mean per-stub ratio %.5f over %d non-empty stubs; stubs with more nodes %d; solution-set differences %llu\n", sb2, se2, (double)se2 / (double)sb2, nz ? fr / nz : 0.0, nz, more, diffsol);
        return diffsol != 0;
    }
    return 1;
}
