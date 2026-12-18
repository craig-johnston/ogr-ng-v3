// ---- round 3: soundness tests of the candidate variants (included by ph0.cpp after xarms_part.inc) ----
static std::vector<std::vector<int>> read_rulers() {
    std::ifstream in("../../../../data/v32/optimal_rulers.txt");
    check(in.good(), "optimal_rulers.txt");
    std::vector<std::vector<int>> v; std::string line;
    while (std::getline(in, line)) { if (line.empty() || line[0] == '#') continue; std::istringstream is(line); std::vector<int> m; int x; while (is >> x) m.push_back(x); if (m.size() > 2) v.push_back(m); }
    return v;
}
static std::vector<int> gaps_of(const std::vector<int>& m, int s, bool rev) {
    std::vector<int> g; const int n = (int)m.size();
    for (int i = 1; i < n; ++i) g.push_back(rev ? m[n - i] - m[n - 1 - i] : m[i] - m[i - 1]);
    g.resize(s); return g;
}
// compare one stub: v3.2 reference, variant reference, variant engine
struct XCmp { long long stubs = 0, bad = 0, found0 = 0, foundx = 0; unsigned long long n0 = 0, nx = 0; };
static void xcmp_stub(XCmp& c, int n, const std::vector<int>& g, int code) {
    const int base = code % 1000, grp = base / 4, xf = base & 1;
    if (validate_stub(engine32.spec(), n, g, n < 20) != StubStatus::Ok) return;
    xglob(0, n); auto r0 = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, 0, 0);
    xglob(code, n); auto rx = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, grp, xf);
    auto e = runx(code, n, g);
    ++c.stubs;
    const bool sol = r0.found == rx.found && r0.solution_digest == rx.solution_digest && r0.first_len == rx.first_len;
    const bool eng = e.nodes == rx.nodes && e.found == rx.found && e.solution_digest == rx.solution_digest && e.first_len == rx.first_len;
    if (!sol || !eng) { if (c.bad++ < 3) printf("FAIL n=%d grp=%d sol_equal=%d engine_equal=%d found %llu/%llu\n", n, grp, sol, eng, (unsigned long long)r0.found, (unsigned long long)rx.found); }
    c.found0 += r0.found; c.foundx += rx.found; c.n0 += r0.nodes; c.nx += rx.nodes;
}
// xsmall nmin nmax extraT arm... : complete canonical searches of the custom orders (one-gap stubs, every first gap), ceilings L and L + extraT
static void xsmall(int nmin, int nmax, int extraT) {
    auto rulers = read_rulers();
    for (int n = nmin; n <= nmax; ++n) {
        int L = 0; for (auto& r : rulers) if ((int)r.size() == n) L = std::max(L, r.back());
        check(L > 0, "ruler");
        for (int T : {L, L + extraT}) {
            std::string err; check(engine32.build_custom_order(n, T, &err), "custom order " + err);
            for (auto& a : arms) {
                XCmp c; const int code = (int)a.cfg.budget;
                for (int g1 = 1; g1 <= T; ++g1) xcmp_stub(c, n, {g1}, code);
                printf("xsmall n=%d T=%d %-5s stubs %lld, solutions v3.2/variant %lld/%lld equal, engine==reference on all: %s, nodes %llu -> %llu (%.4f)\n", n, T, a.name.c_str(), c.stubs, c.found0, c.foundx, c.bad ? "NO" : "yes", c.n0, c.nx, c.n0 ? (double)c.nx / c.n0 : 1.0);
                if (c.bad) exit(1);
            }
        }
    }
}
// xwit s_back arm... : every known optimal ruler (both orientations), the stub of its first (d* - s_back) gaps at its own length, orders >= 20 use the profile ceilings
static void xwit(int sback) {
    auto rulers = read_rulers();
    for (auto& r : rulers) {
        const int n = (int)r.size();
        if (n < 12) continue;
        if (n < 20) { std::string err; check(engine32.build_custom_order(n, r.back(), &err), "custom"); }
        else if (engine32.spec().target_len[n] != r.back() && !(n == 29 || n == 30)) { /* ceilings of 20..28 are the optima */ }
        const int ds = ogr32x::dstar(n - 1);
        for (int rev = 0; rev < 2; ++rev) for (auto& a : arms) {
            XCmp c; const int code = (int)a.cfg.budget;
            if (((code / 1000) % 10) != 0 && n < 29) continue;   // table-derived arms apply to orders 29 and 30 only
            xcmp_stub(c, n, gaps_of(r, ds - sback, rev), code);
            if (c.stubs) printf("xwit n=%2d L=%3d orient=%d stub=%d gaps %-6s solutions %llu/%llu engine==ref %s nodes %llu -> %llu\n", n, r.back(), rev, ds - sback, a.name.c_str(), (unsigned long long)c.found0, (unsigned long long)c.foundx, c.bad ? "NO" : "yes", c.n0, c.nx);
            if (c.bad) exit(1);
        }
    }
}
// xgate N: AVX2 late gate (with and without the gap floors) against the scalar gate on N random states per level k = 7..14
static void xgate(long long N) {
    std::mt19937_64 rng(0xFEEDFACEULL);
    const auto& bank = ogr32_spec::late_bank_0();
    auto& ctx = engine32.mutable_hot_ctx_for_testing();
    ogr_v32_cpu::x_init_floors();
    long long bad[2] = {0, 0}, rej[2] = {0, 0}, narrow[2] = {0, 0}, floorstronger = 0, total = 0;
    for (int k = ogr32_spec::LATE_KMIN; k <= ogr32_spec::LATE_KMAX; ++k) for (long long it = 0; it < N; ++it) {
        const double p = 0.25 + 0.6 * (rng() % 1000) / 1000.0;
        u64 d0 = 0, d1 = 0;
        for (int b = 0; b < 64; ++b) { if ((rng() % 1000) < p * 1000) d0 |= 1ULL << b; if ((rng() % 1000) < p * 800) d1 |= 1ULL << b; }
        const int g = 1 + (int)(rng() % 129);
        u64 l0 = 0, l1 = 0;
        if (g <= 64) l0 = 1ULL << (64 - g); else if (g <= 128) l1 = 1ULL << (128 - g);
        const int h = 10 + (int)(rng() % 190), mark = 100 + (int)(rng() % 300), fb = 1 + (int)(rng() % 40), lim0 = mark + 1 + (int)(rng() % 400);
        for (int xf = 0; xf < 2; ++xf) {
            int ls = lim0, la = lim0;
            bool a, b2;
            if (xf) { a = ogr32x::late_gate_floor(bank, k, h, mark, fb, ls, d0, d1, g);
                      b2 = ogr_v32_cpu::late_gate_avx2x<1>(&ctx, ctx.late[0][k], ogr_v32_cpu::g_late_fx[k], h, mark, fb, la, d0, d1, l0, l1); }
            else    { a = ogr32_spec::late_gate(bank, k, h, mark, fb, ls, d0, d1, g);
                      b2 = ogr_v32_cpu::late_gate_avx2x<0>(&ctx, ctx.late[0][k], ogr_v32_cpu::g_late_fx[k], h, mark, fb, la, d0, d1, l0, l1); }
            if (a != b2 || ls != la) { if (bad[xf]++ < 3) printf("GATE MISMATCH k=%d xf=%d scalar %d/%d avx %d/%d h=%d g=%d\n", k, xf, a, ls, b2, la, h, g); }
            rej[xf] += !a; narrow[xf] += (ls < lim0);
        }
        int l1s = lim0, l2s = lim0;
        const bool a0 = ogr32_spec::late_gate(bank, k, h, mark, fb, l1s, d0, d1, g), a1 = ogr32x::late_gate_floor(bank, k, h, mark, fb, l2s, d0, d1, g);
        if (a1 && !a0) { ++bad[0]; printf("FLOORS WEAKER (accepts what the bank rejects)\n"); }
        if (l2s > l1s) { ++bad[0]; printf("FLOORS WEAKER (limit)\n"); }
        floorstronger += (!a1 && a0) || (l2s < l1s);
        ++total;
    }
    printf("xgate: %lld states: mismatches plain %lld floors %lld; rejects plain %lld floors %lld; floors stronger on %lld states\n", total, bad[0], bad[1], rej[0], rej[1], floorstronger);
    if (bad[0] || bad[1]) exit(1);
}
// xrefm n manifest code : scalar-reference variant results for a GPU manifest, in the GPU csv format (id nodes found digest)
static void xrefm(int n, const char* manifest, int code, const char* outp) {
    std::ifstream in(manifest); check(in.good(), "manifest");
    std::ofstream out(outp);
    std::string line; int cnt = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line); unsigned long long id; int nn; is >> id >> nn;
        std::vector<int> g; for (int x; is >> x;) g.push_back(x);
        xglob(code, nn); auto r = solve_cpu_leafbatch_v32x(engine32.spec(), nn, g, false, nn < 20, (code % 1000) / 4, code & 1);
        check(r.valid(), "xrefm stub");
        out << id << ' ' << r.nodes << ' ' << r.found << ' ' << (unsigned long long)r.solution_digest << '\n'; ++cnt;
    }
    printf("xrefm: %d stubs\n", cnt);
}
// ---- counting invariance (probe mode) and suspend/resume of the x kernels ----
template <int MODE>
static ogr_v32_cpu::V32StubResultRecord runx_mode(int code, int n, ogr_v32_cpu::V32StubWorkunit& u, const ogr_v32_cpu::V32KernelState* rs, unsigned char* probe) {
    ogr_v32_cpu::V32StubResultRecord r;
    const auto& s = engine32.spec();
    xglob(code, n);
    r.status = validate_stub(s, n, u.diffs, n < 20);
    if (!r.valid()) return r;
    auto* hot = &engine32.mutable_hot_ctx_for_testing();
    const bool wide = s.target_len[n] > 640;
#define RM(G, K, F, C) case (G) * 4 + (K) * 2 + (F) + 1000 * (C): if (wide) ogr_v32_cpu::execute_champion_v32x_kernel<6, 16, MODE, G, K, F, C>(s, hot, u, r, rs, probe); else ogr_v32_cpu::execute_champion_v32x_kernel<5, 16, MODE, G, K, F, C>(s, hot, u, r, rs, probe); break;
    switch (code % 100000) { RM(0, 0, 0, 0) RM(1, 0, 0, 0) RM(2, 0, 0, 0) RM(5, 0, 0, 0) RM(6, 0, 0, 0) RM(0, 1, 0, 0) RM(0, 0, 1, 0) RM(6, 0, 1, 0) RM(0, 0, 0, 1) RM(0, 0, 0, 2) RM(0, 0, 0, 3) RM(0, 0, 0, 4) RM(0, 0, 0, 7) RM(2, 0, 0, 3) RM(2, 0, 0, 4) default: check(false, "x mode arm not instantiated"); }
#undef RM
    return r;
}
// xinv n seed pool tag count arm... : nodes(S) == (placements counted at depth |S|+1) + sum over those placements of nodes(S + gap), on panel stubs
static void xinv(int n, u64 seed, int pool, const std::string& tag, int count) {
    std::vector<double> hm;
    auto J = load_jobs(n, seed, pool, pan_path("mix", n, tag), hm);
    std::set<std::vector<int>> seen; std::vector<const std::vector<int>*> u;
    for (auto& j : J) if (seen.insert(j.g).second && j.n32 > 0 && (int)u.size() < count) u.push_back(&j.g);
    for (auto& a : arms) {
        const int code = (int)a.cfg.budget; long long bad = 0, checked = 0; unsigned long long tot = 0;
        for (auto* g : u) {
            ogr_v32_cpu::V32StubWorkunit w; w.nMarks = n; w.allow_custom_order = n < 20; w.diffs = *g;
            const u64 whole = runx_mode<0>(code, n, w, nullptr, nullptr).nodes;
            unsigned char probe[800]; std::memset(probe, 0, sizeof(probe));
            auto rp = runx_mode<2>(code, n, w, nullptr, probe);
            u64 sum = 0; int last = 0; for (int x : *g) last += x;
            int placed = 0;
            for (int m = last + 1; m <= engine32.spec().target_len[n]; ++m) if (probe[m]) {
                ++placed;
                ogr_v32_cpu::V32StubWorkunit c; c.nMarks = n; c.allow_custom_order = n < 20; c.diffs = *g; c.diffs.push_back(m - last);
                sum += runx_mode<0>(code, n, c, nullptr, nullptr).nodes;
            }
            ++checked; tot += whole;
            if (whole != (u64)placed + sum) { if (bad++ < 3) printf("INVARIANCE FAIL %s: whole %llu children %llu + %d placements\n", a.name.c_str(), (unsigned long long)whole, (unsigned long long)sum, placed); }
            (void)rp;
        }
        printf("xinv n=%d arm %-6s: nodes(S) == placements + sum nodes(S+gap) on %lld of %lld stubs (%llu nodes)\n", n, a.name.c_str(), checked - bad, checked, tot);
        if (bad) exit(1);
    }
}
// xresume n seed pool tag count pollevery arm... : suspend at every poll and resume until the end, results equal the uninterrupted run
static void xresume(int n, u64 seed, int pool, const std::string& tag, int count, int poll) {
    std::vector<double> hm;
    auto J = load_jobs(n, seed, pool, pan_path("mix", n, tag), hm);
    std::set<std::vector<int>> seen; std::vector<const std::vector<int>*> u;
    for (auto& j : J) if (seen.insert(j.g).second && j.n32 > 0 && j.n32 < 400000 && (int)u.size() < count) u.push_back(&j.g);
    for (auto& a : arms) {
        const int code = (int)a.cfg.budget; long long bad = 0, cycles = 0;
        for (auto* g : u) {
            ogr_v32_cpu::V32StubWorkunit w; w.nMarks = n; w.allow_custom_order = n < 20; w.diffs = *g;
            auto base = runx_mode<0>(code, n, w, nullptr, nullptr);
            ogr_v32_cpu::V32StubControl ctl; ctl.poll_every = poll; ctl.stop = true;
            ogr_v32_cpu::V32StubSnapshot susp, snap; bool have = false;
            ogr_v32_cpu::V32StubWorkunit r1 = w; r1.ctl = &ctl; r1.suspend_out = &susp;
            ogr_v32_cpu::V32StubResultRecord rr;
            for (int guard = 0; guard < 1000000; ++guard) {
                ogr_v32_cpu::V32KernelState st; const ogr_v32_cpu::V32KernelState* rs = nullptr;
                if (have) { check(ogr_v32_cpu::v32_snapshot_decode(snap, st), "snapshot decode"); rs = &st; }
                rr = runx_mode<1>(code, n, r1, rs, nullptr);
                if (!rr.suspended) break;
                snap = susp; have = true; ++cycles;
            }
            if (!(rr.nodes == base.nodes && rr.found == base.found && rr.solution_digest == base.solution_digest && rr.first_len == base.first_len)) { if (bad++ < 3) printf("RESUME FAIL %s: nodes %llu vs %llu\n", a.name.c_str(), (unsigned long long)rr.nodes, (unsigned long long)base.nodes); }
        }
        printf("xresume n=%d arm %-6s: %zu stubs, %lld suspend/resume cycles (poll every %d backtracks), results equal on %lld stubs\n", n, a.name.c_str(), u.size(), cycles, poll, (long long)u.size() - bad);
        if (bad) exit(1);
    }
}
// ---- group 3 (addendum A1): count-only measurement of C1 (gap caps), C2 (strengthened table entries), C3 (long gaps) ----
#include "../../../../src/spec/ogr32x_count.h"
static std::vector<int> x3_caps;   // storage for g_x3.cap: index 1..M
static bool x3_load_caps(int n, std::string& report) {
    const int T = n == 29 ? 623 : 680;
    std::ifstream in(std::string("../../v32r2/order29/signed6/shape-") + std::to_string(n) + ".csv");
    check(in.good(), "shape csv");
    std::string line; std::getline(in, line);
    std::vector<std::string> h; { std::istringstream is(line); std::string t; while (std::getline(is, t, ',')) h.push_back(t); }
    auto col = [&](const std::string& nm) { for (size_t i = 0; i < h.size(); ++i) if (h[i] == nm) return (int)i; check(false, "column " + nm); return -1; };
    const int ct = col("t"), cu = col("unproved_positions"), cs = col("strict"), cg1 = col("g1");
    std::vector<std::vector<int>> rows; std::vector<int> ts, unp, strict;
    while (std::getline(in, line)) { std::istringstream is(line); std::string t; std::vector<int> v; while (std::getline(is, t, ',')) v.push_back(atoi(t.c_str())); rows.push_back(v); ts.push_back(v[ct]); unp.push_back(v[cu]); strict.push_back(v[cs]); }
    int nonmono = 0, asym = 0, rowT = -1;
    for (size_t r = 0; r < rows.size(); ++r) {
        if (ts[r] == T) rowT = (int)r;
        for (int i = 0; i < n - 1; ++i) {
            if (rows[r][cg1 + i] != rows[r][cg1 + n - 2 - i]) ++asym;
            if (r && rows[r][cg1 + i] < rows[r - 1][cg1 + i]) ++nonmono;
        }
    }
    check(rowT >= 0, "row for the ceiling");
    x3_caps.assign(n + 1, 0);
    for (int d = 1; d <= n - 1; ++d) x3_caps[d] = rows[rowT][cg1 + d - 1];
    // witnesses of this order (the supplied ruler, both orientations) must satisfy the caps at their own length
    int wit_bad = 0, wit = 0;
    for (auto& r : read_rulers()) if ((int)r.size() == n && r.back() == T) for (int rev = 0; rev < 2; ++rev) {
        ++wit; auto g = gaps_of(r, n - 1, rev);
        for (int d = 1; d <= n - 1; ++d) if (g[d - 1] > x3_caps[d]) ++wit_bad;
    }
    char b[512]; // report is extended by the C4 block below
    snprintf(b, sizeof(b), "n=%d T=%d: %zu rows (t %d..%d), non-monotone cells %d, asymmetric cells %d; row T: strict=%d unproved_positions=%d (counts caps above the four-mean norm, not invalid caps); witnesses (both orientations) %d, cap violations %d",
             n, T, rows.size(), ts.front(), ts.back(), nonmono, asym, strict[rowT], unp[rowT], wit, wit_bad);
    report = b;
    check(nonmono == 0 && asym == 0 && wit_bad == 0 && wit > 0, "cap table validity (stop and report)");
    { // C4 budgets
        static const char* hn[9] = {"holes16", "holes27", "holes32", "holes37", "holes64", "holes96", "holes128", "holes160", "holes192"};
        for (int w = 0; w < 9; ++w) { const int c = col(hn[w]); int mx = 0; for (auto& r : rows) mx = std::max(mx, r[c]); g_x3.hb[w] = mx; }
        g_x3.hb[8] = std::min(g_x3.hb[8], n == 29 ? 192 - 157 : 192 - 155);
        int bad = 0; for (auto& r : read_rulers()) if ((int)r.size() == n && r.back() == T) for (int w = 0; w < 9; ++w) { std::vector<char> pr(200, 0); for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) if (r[j] - r[i] <= 192) pr[r[j] - r[i]] = 1; int miss = 0; for (int dd = 1; dd <= X3_HW[w]; ++dd) miss += !pr[dd]; if (miss > g_x3.hb[w]) ++bad; }
        check(bad == 0, "C4 budgets: witness exceeds a budget (stop and report)");
        g_x3.holes = true;
        char b2[200]; snprintf(b2, sizeof(b2), " C4 budgets (16,27,32,37,64,96,128,160,192): %d %d %d %d %d %d %d %d %d, witness inside", g_x3.hb[0], g_x3.hb[1], g_x3.hb[2], g_x3.hb[3], g_x3.hb[4], g_x3.hb[5], g_x3.hb[6], g_x3.hb[7], g_x3.hb[8]); printf("%s\n", b2);
    }
    g_x3.cap = x3_caps.data(); g_x3.T = T; g_x3.nm1 = n - 1;
    return true;
}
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
        g_x3s = X3Stats(); x3_reset();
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
    { printf("  C4 hole budget, share of v3.2 nodes removed (self included | strict descendants only):");
      for (int w = 0; w < 9; ++w) printf(" W%d %.4f", X3_HW[w], frac(1u << (22 + w)));
      printf(" | any window %.4f | strict descendants %.4f\n", frac(0x7FC00000u), frac(1u << 31)); }
    printf("  by class (hi / lo alone, %%) and greedy cumulative union (hi+lo bits added in order of alone-share)\n");
    std::vector<std::pair<double, unsigned>> order;
    for (int c = 0; c < 9; ++c) { printf("    %-12s hi %.4f  lo %.4f\n", cn[c], frac(1u << c), frac(1u << (10 + c))); order.push_back({frac(1u << c), 1u << c}); order.push_back({frac(1u << (10 + c)), 1u << (10 + c)}); }
    std::sort(order.begin(), order.end(), [](auto& a, auto& b) { return a.first > b.first; });
    unsigned acc = 0; printf("    greedy:");
    for (auto& o : order) { acc |= o.second; const double f = frac(acc); printf(" +%s%d -> %.4f", (o.second >= 1024 ? "lo" : "hi"), (int)_tzcnt_u32(o.second >= 1024 ? o.second >> 10 : o.second), f); if (f > 0.99 * frac(HIALL | LOALL)) break; }
    printf("\n  per depth d: share of v3.2 nodes whose OWN placement violates hi / lo (any class), first-violation subtree lo / hi / any (%%)\n");
    for (int d = 1; d <= Mx; ++d) {
        double h = 0, l = 0; for (int c = 0; c < 9; ++c) { h += shi[d][c]; l += slo[d][c]; }
        if (h + l + flo[d] + fhi[d] == 0) continue;
        printf("  d=%2d self hi %.4f lo %.4f   first lo %.4f hi %.4f any %.4f\n", d, 100 * h / tot, 100 * l / tot, 100 * flo[d] / tot, 100 * fhi[d] / tot, 100 * fany[d] / tot);
    }
}
// xneg n: negative tests of the caps (C1): random valid prefixes of 12 gaps with the gap of rank d set to cap + 1 must give no nodes under C1 while v3.2 still searches
// them (so the test is not vacuous); with the gap set to the cap itself the solutions must stay equal (witness and canonical suffix checks are in xwit).
static void xneg(int n, int tries) {
    std::mt19937_64 rng(0xCAFEF00DULL + n);
    const int Mx = n - 1; xglob(0, n);
    const int* cap = ogr32x::caps_for(n);
    long long vac = 0, bad = 0, atcap = 0, atcap_bad = 0, cases = 0;
    for (int d = 3; d <= 12; ++d) {
        long long nonvac = 0, ok = 0;
        for (int it = 0; it < tries; ++it) {
            std::vector<int> g(12);
            for (int i = 0; i < 12; ++i) g[i] = 1 + (int)(rng() % 60);
            g[d - 1] = cap[d] + 1;
            if (validate_stub(engine32.spec(), n, g, false) != StubStatus::Ok) continue;
            xglob(0, n);
            auto r0 = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, false, 0, 0);
            if (r0.nodes == 0) { ++vac; continue; }
            ++nonvac; ++cases;
            xglob(1000, n);
            auto r1 = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, false, 0, 0);
            if (r1.nodes == 0 && r1.found == 0) ++ok; else ++bad;
            g[d - 1] = cap[d];
            if (validate_stub(engine32.spec(), n, g, false) == StubStatus::Ok) {
                xglob(0, n); auto a = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, false, 0, 0);
                xglob(1000, n); auto b = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, false, 0, 0);
                ++atcap; if (a.found != b.found || a.solution_digest != b.solution_digest) ++atcap_bad;
            }
        }
        printf("xneg n=%d rank %2d cap %d: %lld prefixes with gap cap+1 that v3.2 searches, C1 gives zero nodes on %lld\n", n, d, cap[d], nonvac, ok);
        if (ok != nonvac) { printf("FAIL\n"); }
    }
    xglob(0, n);
    printf("xneg n=%d: cases %lld, failures %lld, vacuous (v3.2 also zero) %lld; gap == cap: %lld prefixes, solution differences %lld\n", n, cases, bad, vac, atcap, atcap_bad);
    if (bad || atcap_bad) exit(1);
}
// xneg2 n seed pool: every alive pool stub whose prefix has a gap just over its cap (any amount over) and that v3.2 still searches must give zero nodes under C1
static void xneg2(int n, u64 seed, int pool) {
    custom(n, DEFAULT_TARGET_LEN[n - 1]); custom32(n, DEFAULT_TARGET_LEN[n - 1]);
    auto ws = walks(n, n - g_off, pool, seed);
    const int* cap = ogr32x::caps_for(n);
    long long viol = 0, searched = 0, zero = 0, bad = 0, justover = 0;
    for (auto& w : ws) {
        if (!w.alive_at_split) continue;
        int over = 0, worst = 0;
        for (size_t i = 0; i < w.diffs.size(); ++i) { const int ex = w.diffs[i] - cap[i + 1]; if (ex > 0) { ++over; worst = std::max(worst, ex); } }
        if (!over) continue;
        ++viol;
        xglob(0, n); auto r0 = solve_cpu_leafbatch_v32x(engine32.spec(), n, w.diffs, false, false, 0, 0);
        if (!r0.valid() || r0.nodes == 0) continue;
        ++searched; if (worst <= 5) ++justover;
        xglob(1000, n); auto r1 = solve_cpu_leafbatch_v32x(engine32.spec(), n, w.diffs, false, false, 0, 0);
        if (r1.nodes == 0 && r1.found == 0) ++zero; else ++bad;
    }
    xglob(0, n);
    printf("xneg2 n=%d: %lld pool stubs have a prefix gap over its cap, %lld of them are searched by v3.2 (%lld with the excess at most 5), C1 gives zero nodes on %lld, failures %lld\n", n, viol, searched, justover, zero, bad);
    check(bad == 0, "xneg2");
}
// xneg5 n seed pool: every alive pool stub whose prefix leaves a built C5 box class (hi gap / span 2 / prefix, lo span 6..9) and that v3.2 still searches must give zero nodes under C5
static void xneg5(int n, u64 seed, int pool) {
    custom(n, DEFAULT_TARGET_LEN[n - 1]); custom32(n, DEFAULT_TARGET_LEN[n - 1]);
    std::string rep; x5_load_box(n, rep);
    auto ws = walks(n, n - g_off, pool, seed);
    long long viol = 0, searched = 0, zero = 0, bad = 0, justout = 0, inside = 0, inside_bad = 0;
    for (auto& w : ws) {
        if (!w.alive_at_split) continue;
        std::vector<int> pm{0}; for (int s : w.diffs) pm.push_back(pm.back() + s);
        int excess = 0; bool out = false;
        for (int k = 1; k < (int)pm.size() && k <= 17; ++k) for (int i = 0; i < k; ++i) {
            const int c = x3_class(i, k), wd = pm[k] - pm[i];
            const bool built_hi = (c == 0 || c == 1 || c == 2), built_lo = (c == 5);
            if (built_hi && wd > g_x3.hi[i][k]) { out = true; excess = std::max(excess, wd - g_x3.hi[i][k]); }
            if (built_lo && i >= 1 && wd < g_x3.lo[i][k]) { out = true; excess = std::max(excess, g_x3.lo[i][k] - wd); }
        }
        if (!out && inside >= 150) continue;   // inside the boxes: a sample is enough
        xglob(0, n); auto r0 = solve_cpu_leafbatch_v32x(engine32.spec(), n, w.diffs, false, false, 0, 0);
        if (!r0.valid() || r0.nodes == 0) continue;
        xglob(4000, n); auto r1 = solve_cpu_leafbatch_v32x(engine32.spec(), n, w.diffs, false, false, 0, 0);
        if (out) { ++viol; ++searched; if (excess <= 5) ++justout; if (r1.nodes == 0 && r1.found == 0) ++zero; else { ++bad; static int dbg = 0; if (dbg++ < 4) { printf("XNEG5DBG nodes %llu found %llu stub:", (unsigned long long)r1.nodes, (unsigned long long)r1.found); for (int s : w.diffs) printf(" %d", s); printf(" | violations:"); for (int k = 1; k < (int)pm.size() && k <= 17; ++k) for (int i = 0; i < k; ++i) { const int c = x3_class(i, k), wd = pm[k] - pm[i]; if ((c == 0 || c == 1 || c == 2) && wd > g_x3.hi[i][k]) printf(" hi(%d,%d) %d>%d", i, k, wd, g_x3.hi[i][k]); if (c == 5 && i >= 1 && wd < g_x3.lo[i][k]) printf(" lo(%d,%d) %d<%d", i, k, wd, g_x3.lo[i][k]); } printf("\n"); } } }
        else { ++inside; if (r1.found != r0.found || r1.solution_digest != r0.solution_digest) ++inside_bad; }
    }
    xglob(0, n);
    printf("xneg5 n=%d: %lld pool stubs outside a built box class and searched by v3.2 (%lld with the excess at most 5): C5 gives zero nodes on %lld, failures %lld; %lld stubs inside the boxes: solution sets equal except %lld\n", n, searched, justout, zero, bad, inside, inside_bad);
    check(bad == 0 && inside_bad == 0, "xneg5");
}

// xholes n: the C4 test along the prefixes of the witness (both orientations) must never fire (soundness); with the budgets lowered by 3 it must fire (the instrument is alive)
static void xholes(int n) {
    std::string rep; x3_load_caps(n, rep);
    g_x3.cap = nullptr;
    const int T = g_x3.T; int fired0 = 0, prefixes = 0, margin = 1000;
    for (auto& r : read_rulers()) if ((int)r.size() == n && r.back() == T) for (int rev = 0; rev < 2; ++rev) {
        std::vector<int> pm(n);
        for (int i = 0; i < n; ++i) pm[i] = rev ? T - r[n - 1 - i] : r[i];
        int save[9]; for (int w = 0; w < 9; ++w) save[w] = g_x3.hb[w];
        for (int delta = 0; delta <= 400; ++delta) {   // smallest uniform lowering of all budgets that makes the test fire somewhere on the witness path
            for (int w = 0; w < 9; ++w) g_x3.hb[w] = save[w] - delta;
            g_x3s = X3Stats(); x3_reset();
            for (int k = 1; k <= n - 2; ++k) x3_visit(pm.data(), k);
            int fired = 0; for (auto& kv : g_x3s.hist) if (kv.first & 0xFFC00000u) fired += (int)kv.second;
            if (delta == 0) { fired0 += fired; prefixes += n - 2; }
            if (fired) { margin = std::min(margin, delta); break; }
        }
        for (int w = 0; w < 9; ++w) g_x3.hb[w] = save[w];
    }
    printf("xholes n=%d: witness prefixes %d, C4 fires %d times with the budgets (must be 0); smallest uniform lowering of all nine budgets that fires on the witness path: %d (sound by this margin; the budgets are not tight for the allowance model)\n", n, prefixes, fired0, margin);
    check(fired0 == 0, "C4 fires on the witness (stop and report)");
}
