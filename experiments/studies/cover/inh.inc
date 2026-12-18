// Can a clique partition computed at an ancestor be reused (restricted to the surviving slots) at a descendant?
// For every gate state at level k we compare: the count of a fresh greedy cover, with the count of the ancestors'
// partitions restricted to the state's free slots (1 and 2 levels up, partitions computed fresh at those ancestors).
struct Inh : Priced<true> {
    static constexpr int KL = 10, KH = 14, MW = 6;
    struct Part { bool valid = false; int mark = 0; int n = 0; u64 c[40][MW]; } part[32];
    struct Acc { double n = 0, fresh[16] = {}, r1[16] = {}, r2[16] = {}, r1_dead = 0, r2_dead = 0, fresh_dead = 0, ops_fresh = 0, ops_r1 = 0, z = 0, c = 0; } acc[32];
    unsigned tick = 0;
    static void shr(u64* out, const u64* in, int s) {  // shift array contents toward higher index by s bits
        int ws = s >> 6, bs = s & 63;
        for (int t = 0; t < MW; ++t) {
            u64 a = t - ws >= 0 ? in[t - ws] : 0, b = t - ws - 1 >= 0 ? in[t - ws - 1] : 0;
            out[t] = bs ? (a >> bs) | (b << (64 - bs)) : a;
        }
    }
    template<int W>
    bool gate(const CanonicalSpecTables& spec, int n, int dep, int m, int, int, int&, const u64* d, const u64* c, u64, u64, u64, u64, u64, u64, u64) {
        int k = n - 1 - dep, h = spec.target_len[n] - m;
        Part& me = part[dep];
        me.valid = false;
        if (k < KL - 2 || k > KH + 2 || h > 64 * W) return true;
        u64 pool[MW] = {};
        int z = 0;
        for (int i = 0; i < W; ++i) { pool[i] = ~c[i] & topmask(h - 64 * i); z += (int)__popcnt64(pool[i]); }
        if (z > 190) return true;
        // fresh full partition, recorded
        u64 p[W]; for (int i = 0; i < W; ++i) p[i] = pool[i];
        int cn = 0;
        for (;;) {
            u64 any = 0; for (int i = 0; i < W; ++i) any |= p[i];
            if (!any || cn >= 40) break;
            u64 before[W]; for (int i = 0; i < W; ++i) before[i] = p[i];
            cliques<W>(p, d, 1);
            for (int i = 0; i < MW; ++i) me.c[cn][i] = i < W ? (before[i] & ~p[i]) : 0;
            ++cn;
        }
        me.n = cn; me.mark = m; me.valid = true;
        if (k < KL || k > KH) return true;
        auto& a = acc[k];
        auto bin = [&](double* hist, int cc) { hist[std::max(-6, std::min(9, cc - k)) + 6] += 1; };
        a.n += 1; a.z += z; a.c += cn;
        bin(a.fresh, cn); a.fresh_dead += cn < k;
        for (int up = 1; up <= 2; ++up) {
            if (dep - up < 1) continue;
            Part& an = part[dep - up];
            if (!an.valid) continue;
            u64 pp[MW];
            shr(pp, pool, m - an.mark);
            int cnt = 0;
            for (int j = 0; j < an.n; ++j) { u64 x = 0; for (int i = 0; i < MW; ++i) x |= an.c[j][i] & pp[i]; cnt += x != 0; }
            if (up == 1) { bin(a.r1, cnt); a.r1_dead += cnt < k; a.ops_r1 += an.n; }
            else { bin(a.r2, cnt); a.r2_dead += cnt < k; }
        }
        return true;
    }
};

static void inh(int n, u64 seed, int pool, const std::string& tag, int count) {
    auto P = load_panel(n, seed, pool, tag, count);
    Inh x;
    for (auto& w : P.jobs) run(x, n, w.diffs);
    for (int k = Inh::KL; k <= Inh::KH; ++k) {
        auto& a = x.acc[k];
        if (!a.n) continue;
        printf("k=%d states=%.0f mean z=%.1f mean fresh count=%.1f | dead(count<k): fresh %.3f, restricted-from-parent %.3f, from-grandparent %.3f\n",
               k, a.n, a.z / a.n, a.c / a.n, a.fresh_dead / a.n, a.r1_dead / a.n, a.r2_dead / a.n);
        auto row = [&](const char* nm, double* h) {
            printf("  %-6s (count-k, -6..+9, permille):", nm);
            for (int i = 0; i < 16; ++i) printf(" %4.0f", 1000 * h[i] / a.n);
            puts("");
        };
        row("fresh", a.fresh); row("par", a.r1); row("gpar", a.r2);
    }
}
