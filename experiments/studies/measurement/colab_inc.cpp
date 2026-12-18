// Cover lab: dead-end rules stacked on `swap`, built on the interval lab (../intervals/lab.cpp).
// Reuses the lab's kernel hooks, walk generator, price banks, replay and witness machinery.
// New here: policies with per-level cover rules, per-level counters, fresh-seed panels, replay timing
// with v31/idle/swap arms, and witness/reference soundness checks for the new rules.
#define main lab_main
#include "../../intervals/lab.cpp"
#undef main
#include <chrono>
#include <map>
#include <random>
#include <set>
#include "rules.h"
#include "../../../../src/cpu/ogr_v32_champion.h"

// ---- v3.2 production core as an arm ("v32": direct call of execute_champion_v32_kernel, no hooks) ----
static ogr_v32_cpu::V32ChampionEngine engine32;
static void init32() {
    const char* f = getenv("OGR_TABLES");
    check(f != nullptr, "OGR_TABLES must name the cache file");
    std::string dir = std::filesystem::path(f).parent_path().string();
    std::string err;
    check(engine32.init_cached(16, &err, dir), "v32 init: " + err);
    fprintf(stderr, "v3.2 B16 0x%08X\n", engine32.protocol_crc32());
}
static void custom32(int n, int T) {
    if (n < 20) { std::string err; check(engine32.build_custom_order(n, T, &err), "v32 custom order: " + err); }
}
static V31StubResultRecord run32(int n, const std::vector<int>& gaps) {
    ogr_v32_cpu::V32StubWorkunit u;
    u.nMarks = n; u.allow_custom_order = n < 20; u.diffs = gaps;
    ogr_v32_cpu::V32StubResultRecord r;
    const auto& s = engine32.spec();
    r.status = validate_stub(s, n, gaps, n < 20);
    check(r.valid(), "bad stub (v32)");
    auto* hot = &engine32.mutable_hot_ctx_for_testing();
    if (s.target_len[n] > 640) ogr_v32_cpu::execute_champion_v32_kernel<6>(s, hot, u, r);
    else ogr_v32_cpu::execute_champion_v32_kernel<5>(s, hot, u, r);
    V31StubResultRecord o{};
    o.status = r.status; o.nodes = r.nodes; o.found = r.found; o.first_len = r.first_len; o.solution_digest = r.solution_digest;
    std::memcpy(o.first_marks, r.first_marks, sizeof(o.first_marks));
    return o;
}

// ---------------------------------------------------------------------------------------------
// arm specs
//   v31                  native champion kernel (direct call)
//   idle                 lab kernel, no hooks (harness bias)
//   swap                 late price replacement (the baseline to beat)
//   wt+RULES / swap+RULES  base plus rules; RULES = "mode@kmin-kmax;mode@k;...;z=N"
// modes: bot (bottom-seeded greedy cover, reject only = lab 'color'), top (top-seeded reject only),
//        lim (top-seeded cover: reject + next-gap limit), win (window cover: reject + limit),
//        see rules.h for the full list.
// ---------------------------------------------------------------------------------------------
static V31StubResultRecord runx(int xcode, int n, const std::vector<int>& g);   // round 3 (ph0.cpp)
static V31StubResultRecord runf(int mode, int n, const std::vector<int>& g);   // phase 4 (ph0.cpp)
struct Arm {
    std::string name;
    int kind = 0;              // 0 v31, 1 idle, 2 policy, 3 v32 (production v3.2 core)
    bool swap = false;
    bool plus = false;
    RuleCfg cfg;
};

static std::vector<std::string> split(const std::string& s, char c) {
    std::vector<std::string> out; std::string t; std::istringstream is(s);
    while (std::getline(is, t, c)) out.push_back(t);
    return out;
}

static Arm parse_arm(const std::string& spec) {
    Arm a; a.name = spec;
    if (spec == "v31") { a.kind = 0; return a; }
    if (spec == "idle") { a.kind = 1; return a; }
    if (spec == "v32") { a.kind = 3; return a; }
    if (spec == "plus") { a.kind = 4; return a; }
    if (spec == "joint") { a.kind = 5; return a; }
    a.kind = 2;
    auto plus = spec.find('+');
    std::string base = spec.substr(0, plus);
    check(base == "swap" || base == "wt", "arm base");
    a.swap = base == "swap";
    if (plus == std::string::npos) return a;
    for (auto& item : split(spec.substr(plus + 1), ';')) {
        if (item.rfind("z=", 0) == 0) { a.cfg.zmax = atoi(item.c_str() + 2); continue; }
        if (item.rfind("t=", 0) == 0) { a.cfg.trig = atoi(item.c_str() + 2); continue; }
        if (item.rfind("b=", 0) == 0) { a.cfg.budget = atol(item.c_str() + 2); continue; }
        if (item.rfind("f=", 0) == 0) { a.cfg.fmin = atoi(item.c_str() + 2); continue; }
        auto at = item.find('@');
        check(at != std::string::npos, "rule item " + item);
        int mode = rule_mode(item.substr(0, at));
        auto kr = item.substr(at + 1);
        int lo, hi;
        auto dash = kr.find('-');
        lo = atoi(kr.c_str());
        hi = dash == std::string::npos ? lo : atoi(kr.c_str() + dash + 1);
        check(lo >= 1 && hi <= 31 && lo <= hi, "k range");
        for (int k = lo; k <= hi; ++k) a.cfg.mode[k] = mode;
    }
    return a;
}

template<class P> struct Gen : P {
    RuleCfg cfg;
    RuleStats st;
    void placed(int k) { if constexpr (P::counting) ++st.nodes[k]; }
    void leaves(int n) { if constexpr (P::counting) st.nodes[1] += n; }
    template<int W>
    bool gate(const CanonicalSpecTables& spec, int n, int dep, int m, int, int, int& lim,
              const u64* d, const u64* c, u64, u64, u64, u64, u64, u64, u64) {
        const int k = n - 1 - dep;
        if (!cfg.mode[k]) return true;

        const int h = spec.target_len[n] - m;
        if (h > 64 * W) return true;
        return apply_rule<W, P::counting>(cfg, st, k, h, m, lim, d, c);
    }
};

template<bool Swap, bool Count> struct Base : std::conditional_t<Swap, Priced<true>, Idle> {
    static constexpr bool counting = Count;
};

static std::vector<Arm> arms;
static int g_off = getenv("PANEL_OFF") ? atoi(getenv("PANEL_OFF")) : 19;
template<bool Count>
static V31StubResultRecord solve_arm(int ai, int n, const std::vector<int>& g, RuleStats* out = nullptr) {
    const Arm& a = arms[ai];
    if (a.kind == 10) return runx((int)a.cfg.budget, n, g);
    if (a.kind == 11) return runf((int)a.cfg.budget, n, g);
    if constexpr (Count) {
        if (a.kind == 3) return run32(n, g);
        if (a.kind == 4) { Priced<false> pp; return run(pp, n, g); }
        if (a.kind == 5) { Joint pj; return run(pj, n, g); }
        if (a.kind < 2) { Gen<Base<false, true>> p; p.cfg = RuleCfg(); auto r = run(p, n, g); if (out) *out = p.st; return r; }
    }
    if (a.kind == 3) return run32(n, g);
    if (a.kind == 4) { Base<false, false> p0; (void)p0; Priced<false> pp; return run(pp, n, g); }
    if (a.kind == 5) { Joint pj; return run(pj, n, g); }
    if (a.kind == 0) { Native p; return run(p, n, g); }
    if (a.kind == 1) { Idle p; return run(p, n, g); }
    auto go = [&](auto& p) {
        p.cfg = a.cfg;
        auto r = run(p, n, g);
        if (out) *out = p.st;
        return r;
    };
    if (a.swap) { Gen<Base<true, Count>> p; return go(p); }
    Gen<Base<false, Count>> p; return go(p);
}

// ---------------------------------------------------------------------------------------------
// panels: fresh seeds. mkpanel builds the baseline subtree count for every alive walk of a fresh
// survey and importance-resamples by (baseline work / proposal probability), as panel.js does.
// ---------------------------------------------------------------------------------------------
struct PanelRow { int id, P, D; double q; u64 b; };
static std::string panel_path(int n, const std::string& tag) { return "panel" + std::to_string(n) + tag + ".ids"; }

static void mkpanel(int n, u64 seed, int pool, int count, const std::string& tag) {
    const int s = n - g_off;
    custom(n, DEFAULT_TARGET_LEN[n - 1]);
    auto ws = walks(n, s, pool, seed);
    std::vector<double> wt(pool, 0);
    std::vector<u64> bb(pool, 0);
    double total = 0; u64 raw = 0;
    auto t0 = Clock::now();
    int alive = 0;
    for (auto& w : ws) {
        if (!w.alive_at_split) continue;
        ++alive;
        Native p;
        auto r = run(p, n, w.diffs);
        bb[w.walk_id] = r.nodes; raw += r.nodes;
        wt[w.walk_id] = (double)r.nodes / w.q_mix;
        total += wt[w.walk_id];
        if (alive % 2000 == 0) fprintf(stderr, "  %d alive walks, raw %llu, %.1fs\n", alive, raw, std::chrono::duration<double>(Clock::now() - t0).count());
    }
    std::mt19937_64 rng(seed ^ 0x5eed);
    std::uniform_real_distribution<double> U(0, total);
    std::ofstream out(panel_path(n, tag));
    out << "# seed " << seed << " pool " << pool << " count " << count << " raw_all " << raw << "\n";
    out << std::setprecision(17);
    std::set<int> distinct; u64 praw = 0;
    for (int i = 0; i < count; ++i) {
        double t = U(rng);
        int id = -1;
        for (int j = 0; j < pool; ++j) if (wt[j] > 0 && (t -= wt[j]) < 0) { id = j; break; }
        if (id < 0) id = pool - 1;
        out << id << ' ' << ws[id].P << ' ' << ws[id].d32 << ' ' << ws[id].q_mix << ' ' << bb[id] << "\n";
        distinct.insert(id); praw += bb[id];
    }
    printf("panel n=%d seed=%llx pool=%d alive=%d raw_all=%llu draws=%d distinct=%zu raw_draws=%llu\n",
           n, seed, pool, alive, raw, count, distinct.size(), praw);
}

struct Panel { std::vector<WalkRecord> jobs; std::vector<u64> b; };
static Panel load_panel(int n, u64 seed, int pool, const std::string& tag, int limit) {
    custom(n, DEFAULT_TARGET_LEN[n - 1]); custom32(n, DEFAULT_TARGET_LEN[n - 1]);
    auto ws = walks(n, n - g_off, pool, seed);
    std::ifstream in(panel_path(n, tag));
    check(in.good(), "panel file " + panel_path(n, tag));
    std::string line; std::getline(in, line);
    Panel p;
    int id, P, D; double q; u64 b;
    while ((int)p.jobs.size() < limit && (in >> id >> P >> D >> q >> b)) {
        auto w = ws[id];
        check(w.P == P && w.d32 == D && std::abs(w.q_mix / q - 1) < 1e-10 && w.alive_at_split, "panel replay");
        w.walk_id = (int)p.jobs.size();
        p.jobs.push_back(w); p.b.push_back(b);
    }
    return p;
}

static u64 parse_seed(const char* s) { return _strtoui64(s, nullptr, 0); }

// ---------------------------------------------------------------------------------------------
// replay: node counts (counting pass), then rotated timed passes of the bare (non-counting) arms.
// ---------------------------------------------------------------------------------------------
static void replay(int n, u64 seed, int pool, const std::string& tag, int count, int reps) {
    auto P = load_panel(n, seed, pool, tag, count);
    const int J = (int)P.jobs.size(), A = (int)arms.size();
    printf("replay n=%d tag=%s draws=%d arms=%d reps=%d\n", n, tag.c_str(), J, A, reps);
    // counting pass: nodes per draw, per k, rule statistics; all arms checked against v31 digest
    std::vector<std::vector<u64>> nodes(A, std::vector<u64>(J));
    std::vector<std::array<double, 32>> bykw(A);
    std::vector<RuleStats> rs(A);
    std::vector<V31StubResultRecord> ref(J);
    for (int ai = 0; ai < A; ++ai) bykw[ai].fill(0);
    for (int ai = 0; ai < A; ++ai) for (int j = 0; j < J; ++j) {
        RuleStats st;
        auto r = solve_arm<true>(ai, n, P.jobs[j].diffs, &st);
        if (ai == 0) ref[j] = r;
        check(same(r, ref[j], n), "digest " + arms[ai].name);
        nodes[ai][j] = r.nodes;
        if (ai == 0) check(r.nodes == P.b[j], "archived count");
        double w = 1.0 / (double)P.b[j];
        for (int k = 0; k < 32; ++k) { bykw[ai][k] += w * (double)st.nodes[k] / J; rs[ai].add_weighted(st, k, w / J); }
    }
    {   int si = -1, vi = -1;
        for (int ai = 0; ai < A; ++ai) { if (arms[ai].name == "swap") si = ai; if (arms[ai].name == "v32") vi = ai; }
        if (si >= 0 && vi >= 0) {
            int diff = 0; for (int j = 0; j < J; ++j) if (nodes[si][j] != nodes[vi][j]) ++diff;
            printf("v32 vs lab swap: node counts equal on %d of %d draws\n", J - diff, J);
            check(diff == 0, "v32 nodes differ from the lab swap arm");
        }
    }
    // timing
    std::vector<std::vector<std::vector<double>>> tm(A, std::vector<std::vector<double>>(J, std::vector<double>(reps)));
    std::vector<std::vector<double>> pass_total(A, std::vector<double>(reps));
    for (int pass = 0; pass < reps; ++pass) for (int i = 0; i < A; ++i) {
        int ai = (i + pass) % A;
        double tot = 0;
        for (int j = 0; j < J; ++j) {
            auto t0 = Clock::now();
            auto r = solve_arm<false>(ai, n, P.jobs[j].diffs);
            double ns = std::chrono::duration<double, std::nano>(Clock::now() - t0).count();
            tm[ai][j][pass] = ns; tot += ns;
            check(r.nodes == nodes[ai][j], "timed nodes");
        }
        pass_total[ai][pass] = tot;
    }
    // aggregate like panel.js: per-draw ratios to the archived count b
    std::vector<double> ns_b(A), nd_b(A), ns_b_pass_min(A), ns_b_pass_max(A);
    std::vector<std::vector<double>> med(A, std::vector<double>(J));
    for (int ai = 0; ai < A; ++ai) for (int j = 0; j < J; ++j) {
        auto v = tm[ai][j]; std::sort(v.begin(), v.end());
        med[ai][j] = .5 * (v[(reps - 1) / 2] + v[reps / 2]);
    }
    for (int ai = 0; ai < A; ++ai) {
        double sn = 0, st = 0;
        for (int j = 0; j < J; ++j) { sn += (double)nodes[ai][j] / P.b[j]; st += med[ai][j] / P.b[j]; }
        nd_b[ai] = sn / J; ns_b[ai] = st / J;
        double lo = 1e300, hi = 0;
        for (int pass = 0; pass < reps; ++pass) {
            double s = 0;
            for (int j = 0; j < J; ++j) s += tm[ai][j][pass] / P.b[j];
            s /= J; lo = std::min(lo, s); hi = std::max(hi, s);
        }
        ns_b_pass_min[ai] = lo; ns_b_pass_max[ai] = hi;
    }
    auto mcse = [&](int ai, int bi) {
        double R = ns_b[ai] / ns_b[bi], s = 0, m = 0;
        std::vector<double> x(J);
        for (int j = 0; j < J; ++j) { x[j] = (med[ai][j] - R * med[bi][j]) / P.b[j]; m += x[j]; }
        m /= J;
        for (double v : x) s += (v - m) * (v - m);
        return std::sqrt(s / (J - 1)) / std::sqrt((double)J) / ns_b[bi];
    };
    int swap_i = -1;
    for (int ai = 0; ai < A; ++ai) if (arms[ai].name == "swap") swap_i = ai;
    printf("arm sub_fraction ns/base ns/visited time_vs_v31 [MCse] [pass_min,pass_max]/v31 time_vs_swap\n");
    for (int ai = 0; ai < A; ++ai) {
        printf("%-34s %.4f %.3f %.2f %.4f [%.4f] [%.4f,%.4f]", arms[ai].name.c_str(), nd_b[ai] / nd_b[0], ns_b[ai], ns_b[ai] / nd_b[ai],
               ns_b[ai] / ns_b[0], mcse(ai, 0), ns_b_pass_min[ai] / ns_b[0], ns_b_pass_max[ai] / ns_b[0]);
        if (swap_i >= 0) printf(" %.4f [%.4f]", ns_b[ai] / ns_b[swap_i], mcse(ai, swap_i));
        puts("");
    }
    printf("total nodes per arm over the draws (sum, and as fraction of v31 sum):\n");
    for (int ai = 0; ai < A; ++ai) {
        unsigned long long s = 0, s0 = 0;
        for (int j = 0; j < J; ++j) { s += nodes[ai][j]; s0 += nodes[0][j]; }
        printf("  %-34s %llu %.4f\n", arms[ai].name.c_str(), s, (double)s / (double)s0);
    }
    printf("placements by k, as fraction of v31 total (weighted like panel.js)\nk");
    for (int ai = 0; ai < A; ++ai) printf(" %s", arms[ai].name.c_str());
    puts("");
    double tot0 = 0; for (int k = 0; k < 32; ++k) tot0 += bykw[0][k];
    for (int k = 1; k < n; ++k) {
        double s = 0; for (int ai = 0; ai < A; ++ai) s += bykw[ai][k];
        if (s == 0) continue;
        printf("%d", k);
        for (int ai = 0; ai < A; ++ai) printf(" %.5f", bykw[ai][k] / tot0);
        puts("");
    }
    for (int ai = 0; ai < A; ++ai) if (arms[ai].kind == 2) {
        printf("rule stats for %s (weighted calls/rejects/narrowed per base placement; z_mean)\nk calls rejects narrowed z_mean\n", arms[ai].name.c_str());
        for (int k = 1; k < n; ++k) if (rs[ai].calls[k] > 0)
            printf("%d %.5f %.5f %.5f %.1f\n", k, rs[ai].calls[k], rs[ai].rej[k], rs[ai].narrow[k], rs[ai].zsum[k] / rs[ai].calls[k]);
    }
}

#include "tests.inc"
#include "../../../../tools/ogr_verify/ref_engines_v32.h"

// xcheck n seed pool tag count : on the panel draws, the production v3.2 core must equal (node for node, solutions, digest) the scalar v3.2
// reference solver and the lab's swap arm; the solution set must equal the frozen v3.1 core's.
static void xcheck(int n, u64 seed, int pool, const std::string& tag, int count) {
    auto P = load_panel(n, seed, pool, tag, count);
    const int J = (int)P.jobs.size();
    u64 sum31 = 0, sum32 = 0, bad = 0; int nonempty = 0;
    for (int j = 0; j < J; ++j) {
        const auto& g = P.jobs[j].diffs;
        Native p31; auto r31 = run(p31, n, g);
        auto r32 = run32(n, g);
        Gen<Base<true, false>> ps; ps.cfg = RuleCfg(); auto rs = run(ps, n, g);
        auto ref = solve_cpu_leafbatch_v32(engine32.spec(), n, g, false, n < 20);
        const bool ok = r32.nodes == ref.nodes && r32.nodes == rs.nodes && same(r32, ref, n) && same(r32, r31, n);
        if (!ok) { if (bad++ < 5) printf("MISMATCH draw %d: v32 %llu ref %llu swap %llu v31 %llu\n", j, r32.nodes, ref.nodes, rs.nodes, r31.nodes); }
        sum31 += r31.nodes; sum32 += r32.nodes; nonempty += r32.nodes > 0;
    }
    printf("xcheck n=%d tag=%s draws=%d: v32 == reference == lab swap node for node and solution for solution on %d of %d draws (v3.1 nodes %llu, v3.2 %llu = %.4f)\n",
           n, tag.c_str(), J, J - (int)bad, J, sum31, sum32, (double)sum32 / (double)sum31);
    if (bad) exit(1);
}
#include "diag.inc"
#include "prof.inc"
#include "inh.inc"

int colab_main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    bool normal = argc > 1 && std::string(argv[argc - 1]) == "--normal";
    if (normal) --argc;
    init(normal);
    init32();
    check(argc > 1, "mode");
    std::string mode = argv[1];
    if (mode == "mkpanel" && argc >= 6) {  // mkpanel n seed pool count tag
        mkpanel(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), atoi(argv[5]), argc > 6 ? argv[6] : "f");
    } else if (mode == "replay" && argc >= 8) {  // replay n seed pool tag count reps arm...
        for (int i = 8; i < argc; ++i) arms.push_back(parse_arm(argv[i]));
        check(arms[0].name == "v31", "first arm must be v31");
        replay(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]), atoi(argv[7]));
    } else if (mode == "xcheck" && argc >= 7) {
        xcheck(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]));
    } else if (mode == "verify") {
        for (int i = 2; i < argc; ++i) arms.push_back(parse_arm(argv[i]));
        verify_rules();
    } else if (mode == "diag" && argc >= 9) {  // diag n seed pool tag draws kmin kmax
        diag(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]), atoi(argv[7]), atoi(argv[8]));
    } else if (mode == "prof" && argc >= 7) {  // prof n seed pool tag draws
        prof(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]), argc > 7 ? atof(argv[7]) : 36.0);
    } else if (mode == "mkstubs" && argc >= 9) {  // mkstubs n seed pool tag draws mult outfile
        int n = atoi(argv[2]), mult = atoi(argv[7]);
        auto P = load_panel(n, parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]));
        std::ofstream out(argv[8]);
        int id = 0; u64 b = 0;
        for (int r = 0; r < mult; ++r) for (size_t j = 0; j < P.jobs.size(); ++j) {
            out << id++ << " " << n; for (int g : P.jobs[j].diffs) out << " " << g; out << '\n'; b += P.b[j];
        }
        printf("wrote %d stubs, archived v31 nodes %llu\n", id, b);
    } else if (mode == "inh" && argc >= 7) {  // inh n seed pool tag draws
        inh(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]));
    } else if (mode == "goldens") {
        write_goldens();
    } else if (mode == "bench") {
        run_rule_bench(argc, argv);
    } else check(false, "colab mkpanel n seed pool count tag | replay n seed pool tag count reps v31 idle swap ... | verify arm.. | bench");
}
