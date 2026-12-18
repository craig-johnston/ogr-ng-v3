// Diagnostics: for states that reach the gate in the swap tree, how far from the k-clique boundary are they?
struct Diag : Priced<true> {
    int kmin = 10, kmax = 14, every = 3, zcap = 64;
    unsigned tick = 0;
    struct Acc {
        double n = 0, z = 0, w = 0, h = 0, exact_dead = 0, exact_n = 0, miss = 0, wdead = 0, tdead = 0, bdead = 0;
        double hb[17] = {}, ht[17] = {}, hw[17] = {}, ha[17] = {};
    } acc[32];
    template<int W>
    bool gate(const CanonicalSpecTables& spec, int n, int dep, int m, int, int, int&, const u64* d, const u64* c,
              u64, u64, u64, u64, u64, u64, u64) {
        int k = n - 1 - dep, q = n - 1 - (n - 2) / 2, h = spec.target_len[n] - m;
        if (k < kmin || k > kmax || dep < q || h > 64 * W || (++tick % every)) return true;
        u64 pool[W]; int z = 0;
        for (int i = 0; i < W; ++i) { pool[i] = ~c[i] & topmask(h - 64 * i); z += (int)__popcnt64(pool[i]); }
        auto& a = acc[k];
        a.n += 1; a.z += z; a.h += h;
        u64 pb[W], pt[W];
        for (int i = 0; i < W; ++i) pb[i] = pool[i];
        int cb = full_cover_count<W>(pb, d);
        for (int i = 0; i < W; ++i) pt[i] = rev64(pool[W - 1 - i]);
        int ct = full_cover_count<W>(pt, d);
        int Mk, w;
        int cw = window_cover<W>(pool, d, h, k, 1000, Mk, w);
        a.w += w;
        auto bin = [&](double* hist, int cc) { hist[std::max(-8, std::min(8, cc - k)) + 8] += 1; };
        bin(a.hb, cb); bin(a.ht, ct); bin(a.hw, cw);
        a.bdead += cb < k; a.tdead += ct < k; a.wdead += cw < k;
        if (z <= zcap) {
            bool D[800]{};
            for (int t = 1; t <= 64 * W; ++t) D[t] = (d[(t - 1) >> 6] >> (63 - ((t - 1) & 63))) & 1;
            std::vector<int> v;
            for (int o = 1; o <= h; ++o) if (!((c[(o - 1) >> 6] >> (63 - ((o - 1) & 63))) & 1)) v.push_back(o);
            int al = 0;
            while (al < k + 8 && has_indep(v, al + 1, D)) ++al;
            a.exact_n += 1; a.exact_dead += al < k; bin(a.ha, al);
            a.miss += (al < k) && std::min(cb, ct) >= k;
        }
        return true;
    }
};

static void diag(int n, u64 seed, int pool, const std::string& tag, int count, int kmin, int kmax) {
    auto P = load_panel(n, seed, pool, tag, count);
    Diag dg; dg.kmin = kmin; dg.kmax = kmax;
    for (auto& w : P.jobs) run(dg, n, w.diffs);
    for (int k = kmin; k <= kmax; ++k) {
        auto& a = dg.acc[k];
        if (!a.n) continue;
        printf("k=%d states=%.0f mean z=%.1f mean h=%.0f mean w=%.1f | dead by: bottom-cover %.3f top-cover %.3f window %.3f | exact(z<=64): n=%.0f dead %.3f, cover-misses-dead %.3f\n",
               k, a.n, a.z / a.n, a.h / a.n, a.w / a.n, a.bdead / a.n, a.tdead / a.n, a.wdead / a.n, a.exact_n, a.exact_n ? a.exact_dead / a.exact_n : 0, a.exact_n ? a.miss / a.exact_n : 0);
        auto row = [&](const char* nm, double* h, double den) {
            printf("  %-6s (count-k, -8..+8):", nm);
            for (int i = 0; i < 17; ++i) printf(" %4.0f", 1000 * h[i] / den);
            puts("  permille");
        };
        row("bottom", a.hb, a.n); row("top", a.ht, a.n); row("window", a.hw, a.n);
        if (a.exact_n) row("alpha", a.ha, a.exact_n);
    }
}
