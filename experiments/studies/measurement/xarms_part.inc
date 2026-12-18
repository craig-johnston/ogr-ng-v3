// ---- round 3: production-engine arms x<GRP>[k] (derived kernel src/cpu/ogr_v32x_champion.h). Included by ph0.cpp. ----
#include "../../../../src/cpu/ogr_v32x_champion.h"
static V31StubResultRecord runx(int xcode, int n, const std::vector<int>& gaps) {
    xglob(xcode, n);
    static const bool init_floors = (ogr_v32_cpu::x_init_floors(), true); (void)init_floors;
    ogr_v32_cpu::V32StubWorkunit u;
    u.nMarks = n; u.allow_custom_order = n < 20; u.diffs = gaps;
    ogr_v32_cpu::V32StubResultRecord r;
    const auto& s = engine32.spec();
    r.status = validate_stub(s, n, gaps, n < 20);
    check(r.valid(), "bad stub (x)");
    auto* hot = &engine32.mutable_hot_ctx_for_testing();
    const bool wide = s.target_len[n] > 640;
#define RXD(G, K, F, C, D) case (G) * 4 + (K) * 2 + (F) + 1000 * (C) + 10000 * (D): if (wide) ogr_v32_cpu::execute_champion_v32x_kernel<6, 16, 0, G, K, F, C, D>(s, hot, u, r); else ogr_v32_cpu::execute_champion_v32x_kernel<5, 16, 0, G, K, F, C, D>(s, hot, u, r); break;
#define RX(G, K, F, C) RXD(G, K, F, C, 0)
    switch (xcode % 100000) {
        RX(0, 0, 0, 0) RX(1, 0, 0, 0) RX(2, 0, 0, 0) RX(5, 0, 0, 0) RX(6, 0, 0, 0) RX(8, 0, 0, 0) RX(9, 0, 0, 0) RX(10, 0, 0, 0)
        RX(0, 1, 0, 0) RX(10, 1, 0, 0) RX(17, 0, 0, 0) RX(18, 0, 0, 0) RX(24, 0, 0, 0) RX(26, 0, 0, 0)
        RX(0, 0, 1, 0) RX(1, 0, 1, 0) RX(5, 0, 1, 0) RX(10, 0, 1, 0) RX(6, 0, 1, 0)
        RX(0, 0, 0, 1) RX(0, 0, 0, 2) RX(0, 0, 0, 3) RX(2, 0, 0, 1) RX(2, 0, 0, 3) RX(6, 0, 0, 3)
        RXD(0, 0, 0, 0, 1) RXD(0, 0, 0, 0, 2) RXD(0, 0, 0, 0, 3) RXD(0, 0, 0, 3, 1) RXD(0, 0, 0, 3, 2) RXD(0, 0, 0, 3, 3) RXD(2, 0, 0, 0, 1) RXD(2, 0, 0, 0, 2) RXD(2, 0, 0, 0, 3) RXD(2, 0, 0, 3, 1) RXD(2, 0, 0, 3, 2) RXD(2, 0, 0, 3, 3) RXD(0, 0, 0, 1, 1) RXD(0, 0, 0, 1, 2) RXD(0, 0, 0, 1, 3) RXD(0, 0, 0, 2, 1) RXD(0, 0, 0, 2, 2) RXD(0, 0, 0, 2, 3) 
        RX(0, 0, 0, 4) RX(0, 0, 0, 6) RX(0, 0, 0, 7) RX(2, 0, 0, 4) RX(2, 0, 0, 7)
        default: check(false, "x arm not instantiated: " + std::to_string(xcode));
    }
#undef RX
    V31StubResultRecord o{};
    o.status = r.status; o.nodes = r.nodes; o.found = r.found; o.first_len = r.first_len; o.solution_digest = r.solution_digest;
    std::memcpy(o.first_marks, r.first_marks, sizeof(o.first_marks));
    return o;
}
// ---- phase 4: the v3.3 core kernel (src/cpu/ogr_v33_champion.h): arm "f" = the final core of the order (G1, C2 at order 29), arm "fg" = G1 only (C2 off) ----
#include "../../../../src/cpu/ogr_v33_champion.h"
static V31StubResultRecord runf(int mode, int n, const std::vector<int>& gaps) {
    ogr_v32_cpu::V32StubWorkunit u;
    u.nMarks = n; u.allow_custom_order = n < 20; u.diffs = gaps;
    ogr_v32_cpu::V32StubResultRecord r;
    const auto& s = engine32.spec();
    r.status = validate_stub(s, n, gaps, n < 20);
    check(r.valid(), "bad stub (f)");
    auto* hot = &engine32.mutable_hot_ctx_for_testing();
    const bool wide = s.target_len[n] > 640;
    const bool c2 = mode == 0 && ogr33_spec::core_config(n).c2;
    if (wide) { if (c2) ogr_v32_cpu::execute_champion_v33_kernel<6, 16, 0, 1>(s, hot, u, r); else ogr_v32_cpu::execute_champion_v33_kernel<6, 16, 0, 0>(s, hot, u, r); }
    else      { if (c2) ogr_v32_cpu::execute_champion_v33_kernel<5, 16, 0, 1>(s, hot, u, r); else ogr_v32_cpu::execute_champion_v33_kernel<5, 16, 0, 0>(s, hot, u, r); }
    V31StubResultRecord o{};
    o.status = r.status; o.nodes = r.nodes; o.found = r.found; o.first_len = r.first_len; o.solution_digest = r.solution_digest;
    std::memcpy(o.first_marks, r.first_marks, sizeof(o.first_marks));
    return o;
}
static bool parse_xarm(const std::string& spec, Arm& a) {
    if (spec == "f" || spec == "fg") { a.name = spec; a.kind = 11; a.cfg.budget = spec == "fg" ? 1 : 0; return true; }
    if (spec.size() < 2 || spec[0] != 'x' || !isdigit((unsigned char)spec[1])) return false;
    char* e; long g = strtol(spec.c_str() + 1, &e, 10);
    int kk = 0, ff = 0, cc = 0, dd = 0, nn = 0; for (; *e; ++e) { if (*e == 'k') kk = 1; else if (*e == 'f') ff = 1; else if (*e == 'c') cc |= 1; else if (*e == 'v') cc |= 2; else if (*e == 'b') cc |= 4; else if (*e == 'n') nn = 1; else if (*e == '_' && e[1] == 'd' && isdigit((unsigned char)e[2])) { dd = e[2] - '0'; e += 2; } else return false; }
    a.name = spec; a.kind = 10; a.cfg.budget = g * 4 + kk * 2 + ff + 1000 * cc + 10000 * dd + 100000 * nn;
    return true;
}
// xeq n seed pool tag arm...: every x-arm engine result (nodes, found, first length, digest) == the scalar reference with the same variant, on the panel draws
static void xeq(int n, u64 seed, int pool, const std::string& tag) {
    std::vector<double> hm, hz;
    auto J = load_jobs(n, seed, pool, pan_path("mix", n, tag), hm);
    auto Z = load_jobs(n, seed, pool, pan_path("zer", n, tag), hz);
    std::set<std::vector<int>> seen; std::vector<const std::vector<int>*> u;
    for (auto* v : {&J, &Z}) for (auto& j : *v) if (seen.insert(j.g).second) u.push_back(&j.g);
    for (size_t ai = 0; ai < arms.size(); ++ai) {
        const int code = (int)arms[ai].cfg.budget, base = code % 1000, grp = base / 4, xf = base & 1;
        int bad = 0; unsigned long long nodes = 0;
        for (auto* g : u) {
            auto e = runx(code, n, *g);
            xglob(code, n); auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, *g, false, n < 20, grp, xf);
            if (!(e.nodes == r.nodes && e.found == r.found && e.solution_digest == r.solution_digest && e.first_len == r.first_len)) { if (bad++ < 3) printf("MISMATCH %s engine %llu ref %llu\n", arms[ai].name.c_str(), (unsigned long long)e.nodes, (unsigned long long)r.nodes); }
            nodes += e.nodes;
        }
        printf("xeq n=%d arm %-6s: engine == scalar reference (nodes, found, first length, digest) on %zu of %zu distinct stubs (%llu nodes)\n", n, arms[ai].name.c_str(), u.size() - bad, u.size(), nodes);
        if (bad) exit(1);
    }
}
