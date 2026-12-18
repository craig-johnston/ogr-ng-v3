// Table experiment: more enumeration slack for ranks 11..14 (step 1b of the v3.1 generator with a larger cap). Prints raised cells and times the enumeration.
//   slack_exp m extra     (cap = PROVEN_OGR_LB[m] + v3.1 slack[m] + extra)
#include "../../../../src/spec/ogr29_canonical_spec.h"
#include "../../../../src/spec/table_cache.h"
#include <chrono>
using namespace ogr29_spec;
int main(int argc, char** argv) {
    const int m = atoi(argv[1]), extra = atoi(argv[2]);
    static const int slack[8] = {16, 14, 12, 8, 5, 3, 1, 0};
    CanonicalSpecTables s; ogr_cache::Cache c; std::string err;
    if (!ogr_cache::load("<repo>/_internal/work/v32/cache_v31/ogr_v31_b16.tables", 16, c, &err, 2, 1)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    ogr_cache::fill_spec(c, s);
    const int cap = PROVEN_OGR_LB[m] + slack[m - 7] + extra;
    int min_e[4][201];
    auto t0 = std::chrono::steady_clock::now();
    detail::short_enum_v31(s.choose16.data(), m, cap, min_e);
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    long long raised = 0; int maxr = 0; long long newcut = 0;
    for (int w = 0; w < 4; ++w) {
        const auto& row = s.wt_minlen[w][m];
        int re = 0; long long rw = 0; int mx = 0; u32 cut = s.wt_cut[w][m]; u32 ncut = cut;
        for (int C = WT_MAXC[w]; C >= 0; --C) {
            while (re <= cap && min_e[w][re] > C) ++re;
            if (re > (int)row[C]) { ++rw; mx = std::max(mx, re - (int)row[C]); if (re > PROVEN_OGR_LB[m]) ncut = std::max(ncut, (u32)(C + 1)); }
        }
        std::printf("m=%d cap=%d W=%d: cells above the table value %lld (max +%d), cut %u -> %u\n", m, cap, WT_WINDOWS[w], rw, mx, cut, ncut);
        raised += rw; maxr = std::max(maxr, mx);
    }
    std::printf("enumeration %.1f s\n", sec);
}
