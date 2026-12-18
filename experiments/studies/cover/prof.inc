// Profile of what a dead-end test would save, by level k and by the number of first choices (slots below the limit).
// Runs the unchanged swap tree; for each state reaching the gate it evaluates the top-seeded cover (reject only) and
// accounts the placements below the state (all states, and cover-rejected states) with the lab's tick/entry method.
struct Prof2 : Priced<true> {
    static constexpr int KL = 8, KH = 17, NB = 8;
    double weight = 1;
    u64 tick = 0, entry[32]{}, entry_all[32]{};
    unsigned open = 0, open_all = 0;
    bool rejected_flag[32]{};
    struct Cell { double calls = 0, rej = 0, sub_all = 0, sub_rej = 0, z = 0; } cell[32][NB];
    int bucket_of[32]{};
    void close(int k) {
        while (open & ((2u << k) - 1u)) {
            unsigned j = _tzcnt_u32(open);
            cell[j][bucket_of[j]].sub_rej += weight * (double)(tick - entry[j]);
            open &= open - 1;
        }
        while (open_all & ((2u << k) - 1u)) {
            unsigned j = _tzcnt_u32(open_all);
            cell[j][bucket_of[j]].sub_all += weight * (double)(tick - entry_all[j]);
            open_all &= open_all - 1;
        }
    }
    void placed(int k) { close(k); ++tick; }
    void leaves(int n) { tick += n; }
    void finish(u64 nodes) { close(30); check(tick == nodes, "prof tick"); tick = 0; }
    template<int W>
    bool gate(const CanonicalSpecTables& spec, int n, int dep, int m, int, int, int& lim, const u64* d, const u64* c,
              u64, u64, u64, u64, u64, u64, u64) {
        int k = n - 1 - dep, h = spec.target_len[n] - m;
        if (k < KL || k > KH || h > 64 * W) return true;
        u64 pool[W];
        int z = 0, first = 0;
        for (int i = 0; i < W; ++i) {
            pool[i] = ~c[i] & topmask(h - 64 * i);
            z += (int)__popcnt64(pool[i]);
            first += (int)__popcnt64(pool[i] & topmask(lim - m - 64 * i));
        }
        int b = std::min(first, NB - 1);
        auto& x = cell[k][b];
        x.calls += weight; x.z += weight * z;
        bucket_of[k] = b;
        entry_all[k] = tick; open_all |= 1u << k;
        int mm;
        if (!top_cover<W>(pool, d, k, mm)) { x.rej += weight; entry[k] = tick; open |= 1u << k; }
        return true;
    }
};

static void prof(int n, u64 seed, int pool, const std::string& tag, int count, double ns_per_placement) {
    auto P = load_panel(n, seed, pool, tag, count);
    Prof2 p;
    double total = 0;
    for (int j = 0; j < (int)P.jobs.size(); ++j) {
        p.weight = 1.0 / (double)P.b[j] / P.jobs.size();
        Native nat;
        auto base = run(nat, n, P.jobs[j].diffs);
        total += (double)base.nodes / P.b[j] / P.jobs.size();
        run(p, n, P.jobs[j].diffs);
    }
    printf("prof n=%d tag=%s draws=%d; all weights are per v31 placement (so sums are fractions of the v31 tree). ns/placement=%.1f\n",
           n, tag.c_str(), count, ns_per_placement);
    printf("k first calls rej_rate sub_all(mean placements below a call) sub_rej(mean below a rejected call) z_mean | break-even cost for cover (ns) = rej_rate*sub_rej*ns\n");
    for (int k = Prof2::KL; k <= Prof2::KH; ++k) {
        double tc = 0, tr = 0, ts = 0;
        for (int b = 0; b < Prof2::NB; ++b) {
            auto& x = p.cell[k][b];
            if (x.calls <= 0) continue;
            double sa = x.sub_all / x.calls, sr = x.rej > 0 ? x.sub_rej / x.rej : 0;
            printf("%2d %d%s %.5f %.3f %7.2f %7.2f %5.1f | %6.1f\n", k, b, b == Prof2::NB - 1 ? "+" : " ", x.calls, x.rej / x.calls, sa, sr, x.z / x.calls, x.rej / x.calls * sr * ns_per_placement);
            tc += x.calls; tr += x.rej; ts += x.sub_rej;
        }
        if (tc > 0) printf("%2d all %.5f %.3f   saved_if_rejected=%.5f of tree; break-even per call %.1f ns\n", k, tc, tr / tc, ts, ts * ns_per_placement / tc);
    }
}
