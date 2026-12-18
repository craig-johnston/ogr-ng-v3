const fs=require('fs');
let s=fs.readFileSync('ext_experiment.cpp','utf8');
const rep=(a,b)=>{ if(!s.includes(a)) throw new Error('missing '+a.slice(0,50)); s=s.replace(a,()=>b); };
rep('static int wt_lookup(', `// step (1b) with an arbitrary cap: exact minimum window energy over all rulers of span <= cap (ogr29_spec::detail::short_enum_v31), applied to rank m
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

static int wt_lookup(`);
rep('        extend(ext, mlo, mhi, &st);\n        std::atomic<size_t> next{0};', `        if (!getenv("EXT_NOFLOW")) extend(ext, mlo, mhi, &st);
        if (const char* en = getenv("EXT_ENUM")) {   // "m:cap,m:cap,..." absolute caps
            double secs = 0; std::string spec = en; size_t p = 0;
            while (p < spec.size()) { size_t q = spec.find(',', p); if (q == std::string::npos) q = spec.size(); int m = 0, cap = 0; std::sscanf(spec.substr(p, q - p).c_str(), "%d:%d", &m, &cap); apply_enum(ext, m, cap, &secs); p = q + 1; }
            std::fprintf(stderr, "enumeration %.1f s\n", secs);
        }
        std::atomic<size_t> next{0};`);
fs.writeFileSync('ext_experiment.cpp',s);
