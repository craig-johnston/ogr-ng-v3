const fs=require('fs');
let s=fs.readFileSync('screen32b.cpp','utf8');
const a='    std::vector<Gaps> stubs;\n    { std::ifstream in(argv[2]);';
if(!s.includes(a)) throw new Error('x');
s=s.replace(a,`    if (std::string(argv[2]) == "witness") {   // keys of the known 29/30-mark witnesses (canonical orientation, split depths 8..12): must not exceed their length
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
            for (int d : {n - 19}) {
                Gaps g; for (int i = 1; i <= d; ++i) g.push_back(r[i] - r[i - 1]);
                Dual dual(n, d, "<repo>/_internal/work/intervals/dual.cert");
                const int a1 = dual.minimum(g), a2 = all_anchor_key(n, g, ctx);
                std::printf("witness n=%d length %d split %d: prefix key %d, all-anchor key %d  %s\n", n, r[M], d, a1, a2, (a1 <= r[M] && a2 <= r[M]) ? "ok" : "VIOLATION");
                bad += !(a1 <= r[M] && a2 <= r[M]); ++tested;
            }
        }
        return bad != 0 || tested == 0;
    }
    std::vector<Gaps> stubs;
    { std::ifstream in(argv[2]);`);
fs.writeFileSync('screen32b.cpp',s);
