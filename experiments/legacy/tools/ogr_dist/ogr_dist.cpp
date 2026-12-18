// ogr_dist - coordination tool for splittable / resumable / distributable OGR v3.1 stub-space work (no server, no engine code linked).
// Subcommands: space ingest plan refine run status gaps merge canon calib proxy relate compare.   See README.md.
#include "dist_core.h"
#include "../common/screen_keys.h"
#include <cstdarg>
#ifndef _WIN32
#include <sys/wait.h>
#include <sys/prctl.h>
#include <signal.h>
#endif

typedef std::map<Str, Str> Args;
static Args parse_args(int argc, char** argv, int from) {
    Args a; for (int i = from; i < argc; ++i) { Str k = argv[i]; if (k.rfind("--", 0) != 0) continue; k = k.substr(2); if (i + 1 < argc && Str(argv[i + 1]).rfind("--", 0) != 0) a[k] = argv[++i]; else a[k] = "1"; } return a;
}
static Str A(const Args& a, const Str& k, const Str& d = "") { auto i = a.find(k); return i == a.end() ? d : i->second; }
static void die(const Str& m, int code = 1) { fprintf(stderr, "ERROR: %s\n", m.c_str()); exit(code); }
static void low_priority() {
#ifdef _WIN32
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
#else
    (void)!nice(10);
#endif
}

struct Ctx {
    Config cfg; Args a; Str dir; int threads = 4;
    WeightCache wc;
    void init(const Args& args, bool need_cfg = true) {
        a = args; dir = A(a, "dir", "."); fs::create_directories(dir);
        Str cf = A(a, "config", (fs::path(dir) / "config.txt").string()); Str err;
        if (fs::exists(cf)) { if (!cfg_load(dir, cf, cfg, err)) die(err); } else { cfg.dir = dir; if (need_cfg && !a.count("order") && !a.count("ranges")) die("no config.txt in " + dir + " (use --config or --order/--depth/--ranges)"); }
        cfg.dir = dir;
        if (g_profile == 32 && cfg.profile == 31 && fs::exists(cf)) { Str t; if (read_all(cf, t) && t.find("profile") == Str::npos) die("--profile v3.2 on the command line, but config.txt has no `profile v3.2` line: add it so the work folder is tagged (v3.1 and v3.2 results never merge)"); }
        if (cfg.profile == 32 && g_profile != 32) die("config.txt says `profile v3.2`: run ogr_dist with --profile v3.2");
        if (a.count("ranges")) {   // --ranges FILE: ranges file written by ogr_ranges (replaces the config's range lines)
            Config t; if (!cfg_load(dir, A(a, "ranges"), t, err)) die(err);
            if (t.N && cfg.N && t.N != cfg.N) die("--ranges file is for a different order");
            if (!cfg.N) cfg.N = t.N; if (t.Kset) { cfg.K = t.K; cfg.Kset = true; } if (t.gamma != 0 && cfg.gamma == 0) cfg.gamma = t.gamma; if (t.P && !cfg.P) cfg.P = t.P; if (t.npw > 0 && cfg.npw <= 0) cfg.npw = t.npw;
            cfg.ranges = t.ranges;
        }
        if (a.count("order")) cfg.N = atoi(A(a, "order").c_str()); if (a.count("depth")) cfg.K = atoi(A(a, "depth").c_str());
        if (a.count("p")) cfg.P = atoi(A(a, "p").c_str()); if (a.count("delta")) cfg.delta = atoi(A(a, "delta").c_str()); if (a.count("alpha")) cfg.alpha = atof(A(a, "alpha").c_str()); if (a.count("mode")) cfg.mode = atoi(A(a, "mode").c_str()); if (a.count("gamma")) cfg.gamma = atof(A(a, "gamma").c_str());
        if (!cfg.N) die("order not set");
        if (cfg.N < 4 || cfg.N > OGR_MAX_ORDER) die("order must be 4.." + std::to_string(OGR_MAX_ORDER));
        if (!cfg.Kset && !a.count("depth") && cfg.K > cfg.N - 3) cfg.K = cfg.N - 3;
        if (cfg.K < 1 || cfg.K > cfg.N - 3) die("depth (space_depth) must be 1.." + std::to_string(cfg.N - 3) + " for order " + std::to_string(cfg.N));
        if (!(std::fabs(cfg.gamma) <= 0.5) || !(std::fabs(cfg.alpha) <= 50)) die("weight gamma must be within [-0.5, 0.5] and alpha within [-50, 50] (exp(gamma * remaining length) must not overflow)");
        if (cfg.P < 0 || cfg.P > cfg.N || cfg.delta < 0 || cfg.delta > 12 || cfg.mode < 0 || cfg.mode > 2) die("weight_p / weight_delta / weight_mode out of range");
        if (!resolve_ranges(cfg, err)) die(err);
        threads = std::max(1, std::min(18, atoi(A(a, "threads", "4").c_str())));
        wc.N = cfg.N; wc.P = cfg.Pp(); wc.delta = cfg.delta; wc.alpha = cfg.alpha; wc.gamma = cfg.gamma; wc.mode = cfg.mode; wc.init_pw(); wc.path = (fs::path(dir) / fmt("weights_o%d_p%d_d%d_a%g_g%g_m%d.txt", cfg.N, cfg.Pp(), cfg.delta, cfg.alpha, cfg.gamma, cfg.mode)).string(); wc.load();
    }
};

// ---- Space: depth-K leaves with weights ----
struct Space {
    int N = 0, K = 0; std::vector<Pfx> leaf; std::vector<double> w, cum;
    void build(Ctx& c) {
        N = c.cfg.N; K = c.cfg.K; leaf = enumerate_all(N, K); c.wc.batch(leaf, c.threads);
        w.resize(leaf.size()); cum.assign(leaf.size() + 1, 0);
        for (size_t i = 0; i < leaf.size(); ++i) { w[i] = c.wc.get(leaf[i]); cum[i + 1] = cum[i] + w[i]; }
    }
    std::pair<size_t, size_t> range_of(const Pfx& p) const {
        size_t n = p.size();
        auto lo = std::partition_point(leaf.begin(), leaf.end(), [&](const Pfx& l) { return std::lexicographical_compare(l.begin(), l.begin() + std::min(n, l.size()), p.begin(), p.end()); });
        auto hi = std::partition_point(lo, leaf.end(), [&](const Pfx& l) { return std::equal(p.begin(), p.end(), l.begin()); });
        return {(size_t)(lo - leaf.begin()), (size_t)(hi - leaf.begin())};
    }
    double total() const { return cum.back(); }
};

struct GapInfo { std::vector<Pfx> gaps; std::vector<double> gw; double uncovered_leaves = 0, gap_w = 0; int rootstat = 0; struct R { Pfx s, e; bool hasE; size_t n; double w; }; std::vector<R> ranges; };
static GapInfo compute_gaps(Ctx& c, const Merge& M, Space& S) {
    GapInfo g; Cov cv(c.cfg.N, c.cfg.K, M.D); g.rootstat = cv.run(); std::sort(cv.gaps.begin(), cv.gaps.end());
    Pfx lastAnc; bool haveAnc = false;
    for (auto& p : cv.gaps) {
        double w = 0, leaves = 0;
        if ((int)p.size() <= c.cfg.K) { auto r = S.range_of(p); leaves = (double)(r.second - r.first); w = S.cum[r.second] - S.cum[r.first]; if (leaves == 0) continue; }
        else { w = c.wc.get(p); Pfx anc(p.begin(), p.begin() + c.cfg.K); if (!haveAnc || anc != lastAnc) { leaves = 1; lastAnc = anc; haveAnc = true; } }
        g.gaps.push_back(p); g.gw.push_back(w); g.uncovered_leaves += leaves; g.gap_w += w;
    }
    c.wc.save_new();
    for (size_t i = 0; i < g.gaps.size();) {   // consolidate: gaps with no completed row between them
        size_t di = std::lower_bound(M.D.begin(), M.D.end(), g.gaps[i]) - M.D.begin(); size_t j = i; double w = 0;
        while (j < g.gaps.size() && (size_t)(std::lower_bound(M.D.begin(), M.D.end(), g.gaps[j]) - M.D.begin()) == di) w += g.gw[j++];
        g.ranges.push_back({g.gaps[i], di < M.D.size() ? M.D[di] : Pfx(), di < M.D.size(), j - i, w}); i = j;
    }
    return g;
}
static Str bound_str(int N, const Pfx& p, bool has) { return has ? pfx_str(N, p) : "-"; }

static double calibrate_npw(Ctx& c, const Merge& M, double* spread = nullptr) {
    double sn = 0, sw = 0; std::vector<Pfx> v; std::vector<size_t> ix;
    for (size_t i = 0; i < M.D.size(); ++i) if (M.prim[i].has && M.srcs[M.psrc[i]].family() == "new") { v.push_back(M.D[i]); ix.push_back(i); }
    c.wc.batch(v, c.threads);
    for (size_t k = 0; k < v.size(); ++k) { sn += M.prim[ix[k]].nodes.f64(); sw += c.wc.get(v[k]); }
    (void)spread; return sw > 0 ? sn / sw : 0;
}

static void print_findings(const Merge& M) { for (auto& f : M.f) printf("  [%s] %s\n", f.lvl.c_str(), f.msg.c_str()); }
static Merge load_merge(Ctx& c) {
    Merge M; merge_load(c.cfg, M);
    static std::map<std::pair<int, int>, size_t> dead;   // dead-end prefixes of the depth-K space (cut-dependent canonical total, DESIGN.md section 4)
    auto key = std::make_pair(c.cfg.N, c.cfg.K); auto it = dead.find(key); if (it == dead.end()) it = dead.emplace(key, count_dead_ends(c.cfg.N, c.cfg.K)).first;
    M.dead_ends = it->second; if (M.dead_ends) { M.canon_ok = false; M.add("INFO", fmt("the depth-%d space has %zu legal prefixes shorter than %d without a legal extension; the canonical node total is not available for this cut", c.cfg.K, M.dead_ends, c.cfg.K)); }
    return M;
}


// ---- screen (profile v3.2 only): reject stubs whose certified length bound exceeds the ceiling, before any worker sees them -----------------------------
// ogr_dist screen --dir D [--manifest M] [--ceiling C] [--cert-dir DIR] [--kinds prefix,rank]
// Writes <dir>/screen/receipts_<sha8>_c<C>.txt (one line per rejected stub: prefix, prefix key, all-anchor key, ceiling), <dir>/screen/kept_<sha8>_c<C>.txt (the stubs
// still to be searched: set it as plan_manifest and plan from it) and <dir>/results/screen_<sha8>_c<C>.res, a per-stub result file for the rejected stubs (0 nodes,
// header profile / screened / screen_kind / screen_ceiling) so that merge's coverage proof still sees the whole space. Such a file carries no ancestor information:
// the canonical node total is then n/a (merge says so); the raw sums of the searched stubs are exact.
static int cmd_screen(const Args& a) {
    if (g_profile != 32) die("screen is part of the v3.2 profile: run ogr_dist with --profile v3.2");
    Ctx c; c.init(a);
    Str mpath = A(a, "manifest"); if (mpath.empty()) mpath = c.cfg.plan_manifest.empty() ? Str() : c.cfg.abs(c.cfg.plan_manifest);
    if (mpath.empty()) die("need --manifest FILE (or plan_manifest in config.txt)");
    Manifest m; Str err; if (!read_manifest(mpath, m, err)) die(err);
    if (m.N != 29 && m.N != 30 && !(m.N >= 8 && m.N <= 12)) die("the certificates of the screens exist for orders 29 and 30 (orders 8..12 only for --kinds rank, as a test bed)");
    const int ceiling = atoi(A(a, "ceiling", std::to_string(OGR_TARGET[m.N - 1])).c_str());
    if (ceiling < 1 || ceiling > OGR_TARGET[m.N - 1]) die("--ceiling must be 1.." + std::to_string(OGR_TARGET[m.N - 1]) + " (the profile ceiling is the maximum)");
    Str kinds = A(a, "kinds", m.N >= 29 ? "prefix,rank" : "rank"); if (m.N < 29 && kinds.find("prefix") != Str::npos) die("the prefix key exists for orders 29 and 30 only"); const bool use_prefix = kinds.find("prefix") != Str::npos, use_rank = kinds.find("rank") != Str::npos;
    if (!use_prefix && !use_rank) die("--kinds must name prefix and/or rank");
    Str certdir = A(a, "cert-dir", (fs::path(c.dir) / "cert").string()); if (!fs::exists(fs::path(certdir) / "prefix_key.cert")) certdir = "data/v32";
    ogr_screen::RankScreen rs; if (use_rank && !rs.load((fs::path(certdir) / "rank_screen.cert").string(), err)) die(err);
    std::map<int, std::unique_ptr<ogr_screen::PrefixKey>> pks;
    struct Rej { Pfx p; int k1, k2; };
    std::vector<Rej> rej; std::vector<Pfx> kept; size_t unscreened = 0, by_prefix = 0, by_rank = 0;
    for (auto& p : m.st) {
        const int d = (int)p.size(); int k1 = 0, k2 = 0;
        if (use_prefix && d >= 1 && d < m.N - 1) {
            auto& pk = pks[d]; if (!pk) { pk.reset(new ogr_screen::PrefixKey()); if (!pk->load((fs::path(certdir) / "prefix_key.cert").string(), m.N, d, err)) die(err); }
            k1 = pk->key(p);
        }
        if (use_rank && rs.supports(m.N, d)) k2 = rs.key(m.N, p); else if (use_rank) ++unscreened;
        if (k1 > ceiling || k2 > ceiling) { rej.push_back({p, k1, k2}); by_prefix += k1 > ceiling; by_rank += k2 > ceiling; } else kept.push_back(p);
    }
    Str tag = fmt("%s_c%d", m.sha.substr(0, 8).c_str(), ceiling);
    fs::create_directories(fs::path(c.dir) / "screen"); fs::create_directories(fs::path(c.dir) / "results");
    Str rc; for (auto& r : rej) rc += pfx_str(m.N, r.p) + fmt(" prefix_key=%d rank_key=%d ceiling=%d\n", r.k1, r.k2, ceiling);
    Str rpath = (fs::path(c.dir) / "screen" / ("receipts_" + tag + ".txt")).string(), kpath = (fs::path(c.dir) / "screen" / ("kept_" + tag + ".txt")).string();
    if (!write_atomic(rpath, "# rejected stubs: prefix, certified length bounds (0 = not computed), ceiling; plan manifest sha256 " + m.sha + "\n" + rc)) die("cannot write " + rpath);
    if (!write_atomic(kpath, manifest_text(m.N, kept))) die("cannot write " + kpath);
    Manifest km; if (!read_manifest(kpath, km, err)) die(err);
    registry_add(c.dir, m.sha, mpath, "full space"); registry_add(c.dir, km.sha, kpath, "screened plan");
    Res r; r.h["profile"] = "v3.2"; r.h["kind"] = "screen"; r.h["order"] = std::to_string(m.N); r.h["plan_manifest_sha256"] = m.sha; r.h["engine"] = "screen";
    r.h["screened"] = "1"; r.h["screen_kind"] = kinds; r.h["screen_ceiling"] = std::to_string(ceiling); r.h["engine_detail"] = "ogr_dist screen";
    for (auto& x : rej) { Row w; w.p = x.p; w.has = true; w.rc = -1; r.rows.push_back(w); }
    r.agg = false; r.canon = false;
    Str res = (fs::path(c.dir) / "results" / ("screen_" + tag + ".res")).string();
    if (fs::exists(res)) { Res old; if (res_load(res, old) && old.rows.size() == r.rows.size()) { printf("screen: %s already written\n", res.c_str()); } }
    if (!write_atomic(res, res_serialize(r))) die("cannot write " + res);
    printf("screen order %d ceiling %d: %zu stubs, %zu rejected (%zu by the prefix key, %zu by the all-anchor key), %zu kept%s\n", m.N, ceiling, m.st.size(), rej.size(), by_prefix, by_rank, kept.size(),
           unscreened ? fmt("; %zu stubs at depths without a rank screen (prefix key only)", unscreened).c_str() : "");
    printf("  receipts %s\n  kept manifest %s (sha256 %s): set plan_manifest to it and run plan\n  results/%s: the rejected stubs as 0-node rows (merge reports canonical nodes n/a when screens are used)\n", rpath.c_str(), kpath.c_str(), km.sha.c_str(), fs::path(res).filename().string().c_str());
    return 0;
}

// =============== commands ===============
static int cmd_space(const Args& a) {
    int N = atoi(A(a, "order").c_str()), K = atoi(A(a, "depth").c_str()); if (N < 4 || N > OGR_MAX_ORDER || K < 1 || K > N - 3) die("need --order (4..30) --depth (1..order-3)");
    size_t dead = 0; auto v = enumerate_all(N, K, &dead); printf("order %d depth %d: %zu legal canonical prefixes\n", N, K, v.size());
    if (dead) printf("note: %zu legal prefixes shorter than %d have no legal extension (dead ends: they hold no stub; the canonical node total is n/a for this cut)\n", dead, K);
    if (a.count("out")) { write_atomic(A(a, "out"), manifest_text(N, v)); printf("wrote %s\n", A(a, "out").c_str()); }
    if (a.count("check")) {
        Manifest m; Str e; if (!read_manifest(A(a, "check"), m, e)) die(e);
        bool same = m.N == N && m.st == v; printf("check vs %s: %zu stubs, %s (manifest sha256 %s)\n", A(a, "check").c_str(), m.st.size(), same ? "IDENTICAL prefix list and order" : "DIFFERENT", m.sha.c_str());
        return same ? 0 : 2;
    }
    return 0;
}

static Str canon_line(const Merge& M, bool complete) {
    if (M.tn.ovf || M.tc.ovf) return "canonical nodes: n/a (node total exceeds 128 bits)\n";
    if (M.dead_ends) return fmt("canonical nodes: n/a (the depth-K space has %zu legal prefixes shorter than K without a legal extension: their placements are in no stub or ancestor list, see DESIGN.md section 4; use a smaller space depth)\n", M.dead_ends);
    if (!M.canon_ok) return fmt("canonical nodes: n/a (%llu stub(s) come from results without ancestor info; results of old engines: see `canon` and legacy/README.md)\n", (unsigned long long)M.canon_missing);
    return "canonical nodes: " + M.tc.dec() + " (" + M.tc.sci() + ")  (exact, independent of the cut: " + M.tn.dec() + " raw + " + std::to_string((unsigned long long)M.canon_anc) + " distinct counted ancestors" + (complete ? "" : "; completed stubs only, coverage is not complete") + ")\n";
}
static int cmd_merge(const Args& a, bool quiet = false) {
    Ctx c; c.init(a); Merge M = load_merge(c); Space S; S.build(c); GapInfo g = compute_gaps(c, M, S);
    bool full = (g.gaps.empty() && g.rootstat == C_FULL);
    printf("=== MERGE order %d, space depth %d (%zu canonical prefixes, weight proxy P=%d) ===\n", c.cfg.N, c.cfg.K, S.leaf.size(), c.cfg.Pp());
    size_t okc = M.srcs.size(); printf("sources: %zu valid result files, %zu unique completed stub prefixes\n", okc, M.D.size());
    if (!M.f.empty()) { printf("findings:\n"); print_findings(M); }
    double covl = (double)S.leaf.size() - g.uncovered_leaves, covw = S.total() - g.gap_w;
    printf("coverage: %.0f / %zu depth-%d prefixes fully covered (%.4f%%), weight covered %.4f%%, gaps: %zu subtree(s) in %zu range(s)\n", covl, S.leaf.size(), c.cfg.K, 100 * covl / S.leaf.size(), 100 * covw / S.total(), g.gaps.size(), g.ranges.size());
    bool bad = M.fatal || M.error;
    printf("VERDICT: %s\n", bad ? (M.fatal ? "FATAL - merge refused (see findings)" : "NOT COMPLETE - errors present (see findings)") : (full ? "COMPLETE (coverage 100%)" : "INCOMPLETE (coverage < 100%)"));
    if (bad && full) printf("  (coverage is 100%% but the order is NOT declared complete while errors exist)\n");
    printf("%s", canon_line(M, full).c_str());
    printf("totals%s: nodes(raw sum)=%s found=%llu first_len=%d xor_digest=0x%016llX\n", M.totals_complete ? "" : " (PARTIAL: some stubs have no per-stub result)", M.tn.both().c_str(), (unsigned long long)M.tf, M.tfl, (unsigned long long)M.td);
    printf("  raw sum = sum of per-stub nodes: it depends on how the space was cut (stubs do not count their roots); canonical nodes do not. found/first_len/digest never depend on the cut.\n");
    // per engine
    struct EngAcc { u64 stubs = 0; U128 per, agg; }; std::map<Str, EngAcc> eng; for (size_t i = 0; i < M.D.size(); ++i) { auto& e = eng[M.srcs[M.psrc[i]].g("engine")]; e.stubs++; if (M.prim[i].has) e.per += M.prim[i].nodes; }
    for (auto& s : M.srcs) if (s.agg && M.src_counted.at(s.path)) eng[s.g("engine")].agg += s.tn;
    printf("per engine:\n"); for (auto& e : eng) printf("  %-8s stubs=%llu raw nodes(per-stub)=%s raw nodes(aggregate sources)=%s\n", e.first.c_str(), (unsigned long long)e.second.stubs, e.second.per.dec().c_str(), e.second.agg.dec().c_str());
    if (!c.cfg.ranges.empty()) {
        printf("per range (config ranges; raw nodes: ranges share ancestors, so per-range canonical numbers must not be added):\n"); struct RngAcc { u64 stubs = 0, found = 0, aggonly = 0; U128 nodes; }; std::vector<RngAcc> acc(c.cfg.ranges.size() + 1);
        for (size_t i = 0; i < M.D.size(); ++i) { size_t k = c.cfg.ranges.size(); for (size_t r = 0; r < c.cfg.ranges.size(); ++r) if (in_range(c.cfg.ranges[r], M.D[i])) { k = r; break; } acc[k].stubs++; if (M.prim[i].has) { acc[k].nodes += M.prim[i].nodes; acc[k].found += M.prim[i].found; } else acc[k].aggonly++; }
        for (size_t r = 0; r <= c.cfg.ranges.size(); ++r) printf("  %-10s machine=%-10s stubs=%llu raw nodes=%s found=%llu aggregate-only-stubs=%llu\n", r < c.cfg.ranges.size() ? c.cfg.ranges[r].name.c_str() : "(outside)", r < c.cfg.ranges.size() ? c.cfg.ranges[r].machine.c_str() : "", (unsigned long long)acc[r].stubs, acc[r].nodes.dec().c_str(), (unsigned long long)acc[r].found, (unsigned long long)acc[r].aggonly);
    }
    (void)quiet; return M.fatal ? 3 : (M.error ? 2 : (full ? 0 : 1));
}

static int cmd_gaps(const Args& a) {
    Ctx c; c.init(a); Merge M = load_merge(c); Space S; S.build(c); GapInfo g = compute_gaps(c, M, S);
    print_findings(M);
    Str out = fmt("# gaps for order %d (generated %s). Format: range start=<prefix> end=<prefix or -> subtrees=<n> weight=<w>  (end exclusive)\norder %d\nspace_depth %d\n", c.cfg.N, utc_now().c_str(), c.cfg.N, c.cfg.K);
    for (auto& r : g.ranges) out += fmt("range GAP%zu start=%s end=%s subtrees=%zu weight=%.0f\n", (size_t)(&r - &g.ranges[0]) + 1, pfx_str(c.cfg.N, r.s).c_str(), bound_str(c.cfg.N, r.e, r.hasE).c_str(), r.n, r.w);
    printf("%zu gap range(s), %zu maximal uncovered subtree(s), uncovered depth-%d prefixes: %.0f of %zu, uncovered weight %.4f%%\n", g.ranges.size(), g.gaps.size(), c.cfg.K, g.uncovered_leaves, S.leaf.size(), 100 * g.gap_w / S.total());
    size_t shown = 0; for (auto& r : g.ranges) { if (shown++ >= 15) { printf("  ... (%zu more, see file)\n", g.ranges.size() - 15); break; } printf("  [%s, %s)  subtrees=%zu weight=%.0f\n", pfx_str(c.cfg.N, r.s).c_str(), bound_str(c.cfg.N, r.e, r.hasE).c_str(), r.n, r.w); }
    Str of = A(a, "out", (fs::path(c.dir) / "gaps.txt").string()); write_atomic(of, out); printf("wrote %s\n", of.c_str());
    return 0;
}

// ---- ingest ----
static bool copy_retry(const Str& src, Str& data, int tries = 8) {
    for (int t = 0; t < tries; ++t) { if (read_all(src, data) && !data.empty()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(300)); } return false;
}
static int cmd_ingest(const Args& a) {
    Ctx c; c.init(a); Str src = A(a, "src"), mpath = A(a, "manifest"); if (src.empty() || mpath.empty()) die("need --src CKPT --manifest MANIFEST");
    Str data; if (!copy_retry(src, data)) die("cannot read " + src);   // read-only access to the source; a private copy is kept in <dir>/ingest_src
    Str sha = sha256_str(data); fs::create_directories(fs::path(c.dir) / "ingest_src"); Str keep = (fs::path(c.dir) / "ingest_src" / (fs::path(src).filename().string() + "." + sha.substr(0, 12))).string();
    if (!fs::exists(keep)) write_atomic(keep, data);
    CkInfo k; if (!ck_read(data, k)) die("checkpoint " + src + ": " + k.err + " (retry later or use .snapA/.snapB)");
    Manifest m; Str err; if (!read_manifest(mpath, m, err)) die(err); if (m.N != c.cfg.N) die("manifest order differs");
    Str mtext; read_all(mpath, mtext);
    Res r; if (g_profile == 32) r.h["profile"] = "v3.2"; r.h["kind"] = "ingest"; r.h["order"] = std::to_string(m.N); r.h["plan_manifest_sha256"] = m.sha; r.h["source"] = fs::path(src).filename().string(); r.h["source_sha256"] = sha;
    r.h["machine"] = A(a, "machine", "unknown"); r.h["start_utc"] = r.h["end_utc"] = utc_now(); r.h["host_info"] = "ingested " + utc_now();
    Str eng = A(a, "engine", k.kind == 0 ? "newgpu" : k.kind == 1 ? "newcpu" : "oldcore"); r.h["engine"] = eng; r.h["engine_detail"] = A(a, "label", "ingested checkpoint format " + std::to_string(k.kind)); r.h["binary_sha256"] = A(a, "binary_sha256", "unknown");
    if (k.kind == 0) {
        if (k.qdig != m.qdigest || k.total != m.st.size()) die(fmt("MANIFEST MISMATCH: checkpoint queue_digest %016llX / %zu stubs, manifest gives %016llX / %zu stubs", (unsigned long long)k.qdig, k.total, (unsigned long long)m.qdigest, m.st.size()), 2);
        std::sort(k.recs.begin(), k.recs.end(), [](const CkRec& x, const CkRec& y) { return x.idx < y.idx; });
        std::set<size_t> seen; for (auto& rc : k.recs) { if (rc.idx >= m.st.size() || rc.status != 0 || !seen.insert(rc.idx).second) die("bad record in checkpoint (index out of range, duplicate, or not completed)"); Row x = rc.r; x.p = m.st[rc.idx]; r.rows.push_back(x); }
    } else if (k.kind == 1) {
        std::set<size_t> seen; for (auto& rc : k.recs) { if (rc.idx < 1 || rc.idx > m.st.size() || rc.status != 0 || !seen.insert(rc.idx).second) die("bad REC in checkpoint (index out of range, duplicate, or not completed)"); Row x = rc.r; x.p = m.st[rc.idx - 1]; r.rows.push_back(x); }
        std::sort(r.rows.begin(), r.rows.end(), [](const Row& x, const Row& y) { return x.p < y.p; });
        Str ce; if (!canon_attach(r, k, m.N, ce)) die("checkpoint " + src + ": " + ce, 2);
    } else {
        if (k.mfnv != manifest_file_fnv(mtext) || k.total != m.st.size()) die(fmt("MANIFEST MISMATCH: old-core checkpoint manifest_fnv 0x%016llX vs this manifest 0x%016llX", (unsigned long long)k.mfnv, (unsigned long long)manifest_file_fnv(mtext)), 2);
        r.agg = true; for (size_t i = 0; i < k.total; ++i) if (k.bitmap[i]) { Row x; x.p = m.st[i]; r.rows.push_back(x); }
        r.tn = k.tn; r.tf = k.tf; r.td = k.td; r.tfl = k.tfl;
        if (A(a, "nodes-note") == "") r.h["engine_detail"] += " (aggregate only: old-core checkpoints store a done-bitmap + totals, no per-stub results)";
    }
    r.h["id"] = "ingest_" + sha.substr(0, 12);
    registry_add(c.dir, m.sha, mpath, "ingest-manifest");
    fs::create_directories(fs::path(c.dir) / "results"); Str out = (fs::path(c.dir) / "results" / (r.h["id"] + ".res")).string();
    Str txt = res_serialize(r); if (fs::exists(out)) { printf("already ingested: %s\n", out.c_str()); return 0; }
    if (!write_atomic(out, txt, false)) die("cannot write " + out);
    printf("ingested %s (%s, sha256 %s): %zu stubs of %zu%s; totals nodes=%s found=%llu first_len=%d digest=0x%016llX\n  -> %s\n", src.c_str(), eng.c_str(), sha.substr(0, 16).c_str(), r.rows.size(), m.st.size(), r.agg ? " [aggregate]" : "",
           r.tn.dec().c_str(), (unsigned long long)r.tf, r.tfl, (unsigned long long)r.td, out.c_str());
    return 0;
}

// ---- refine ----
struct RefCtx {
    Ctx* c; const std::vector<Pfx>* D; Walk w; Pfx cur; std::vector<Pfx> out; double Wmax, ws = 0; int minDepth, maxDepth; Space* S; std::map<int, size_t> bydepth; double heavy = 0; Pfx heavyP;
};
static void emit(RefCtx& r, double w) { r.out.push_back(r.cur); r.bydepth[(int)r.cur.size()]++; r.ws += w; if (w > r.heavy) { r.heavy = w; r.heavyP = r.cur; } }
static void refine_rec(RefCtx& r, size_t lo, size_t hi) {
    const auto& D = *r.D; int K = r.c->cfg.K, L = (int)r.cur.size();
    if (lo < hi && D[lo].size() == r.cur.size()) return;
    int m = r.w.maxd(); bool anyChild = false; for (int d = 1; d <= m && !anyChild; ++d) anyChild = r.w.legal(d);
    if (lo == hi) {
        if (L < K && !anyChild) return;
        double w = 0; bool known = true;
        if (L >= K) w = r.c->wc.get(r.cur); else if (L >= r.minDepth) { auto rg = r.S->range_of(r.cur); w = r.S->cum[rg.second] - r.S->cum[rg.first]; } else known = false;
        if (known && L >= r.minDepth && (w <= r.Wmax || L >= r.maxDepth || !anyChild)) { if (L < K && w == 0) return; emit(r, w); return; }
    }
    size_t pos = lo;
    for (int d = 1; d <= m; ++d) {
        if (!r.w.push(d)) continue; r.cur.push_back(d); size_t a = pos; while (pos < hi && D[pos][r.cur.size() - 1] == d) ++pos;
        refine_rec(r, a, pos); r.cur.pop_back(); r.w.pop();
    }
}
static int cmd_refine(const Args& a) {
    Ctx c; c.init(a); Merge M = load_merge(c); print_findings(M); if (M.fatal || M.error) die("refine refuses to run while merge has FATAL/ERROR findings", 3);
    Space S; S.build(c); double rate = atof(A(a, "rate", fmt("%g", c.cfg.default_rate)).c_str()) * 1e6; double secs = atof(A(a, "stub-sec", "300").c_str());
    double npw = atof(A(a, "npw", fmt("%g", c.cfg.npw)).c_str()); if (npw <= 0) npw = calibrate_npw(c, M); if (npw <= 0) die("no nodes_per_weight (give --npw or ingest per-stub results)");
    if (rate <= 0) die("need --rate (Mnodes/s) or default_rate_mnps in config");
    RefCtx r; r.c = &c; r.D = &M.D; r.w.init(c.cfg.N); r.Wmax = secs * rate / npw; r.minDepth = atoi(A(a, "min-depth", std::to_string(c.cfg.K)).c_str()); r.maxDepth = atoi(A(a, "max-depth", std::to_string(std::min(c.cfg.K + 4, c.cfg.N - 3))).c_str()); r.S = &S;
    printf("refine order %d: nodes/weight=%.4g, rate=%.0f Mn/s, stub target %.0f s => max stub weight %.0f (est %.3g nodes); depth %d..%d\n", c.cfg.N, npw, rate / 1e6, secs, r.Wmax, r.Wmax * npw, r.minDepth, r.maxDepth);
    refine_rec(r, 0, M.D.size()); c.wc.save_new();
    // verification: refined + done must cover exactly once
    std::vector<Pfx> all = M.D; all.insert(all.end(), r.out.begin(), r.out.end()); std::sort(all.begin(), all.end()); bool disj = true; for (size_t i = 0; i + 1 < all.size(); ++i) if (is_prefix_of(all[i], all[i + 1])) { disj = false; break; }
    Cov cv(c.cfg.N, c.cfg.K, all); int st = cv.run(); std::sort(r.out.begin(), r.out.end());
    printf("verify: done(%zu) + refined(%zu) pairwise disjoint=%s, coverage of full space=%s\n", M.D.size(), r.out.size(), disj ? "yes" : "NO", st == C_FULL ? "100%" : "NOT FULL");
    if (!disj || st != C_FULL) die("internal verification failed", 4);
    Str out = A(a, "out", (fs::path(c.dir) / "refined_manifest.txt").string());
    std::vector<Pfx> st2 = r.out; Str hdr = fmt("# refined manifest order %d, generated %s; pending space only (%zu already-completed prefixes excluded); depth-%d base space\n", c.cfg.N, utc_now().c_str(), M.D.size(), c.cfg.K);
    write_atomic(out, manifest_text(c.cfg.N, st2, hdr)); Str sha = sha256_file(out); registry_add(c.dir, sha, out, "refined");
    std::vector<double> ws(st2.size()); std::vector<Pfx>& v = st2; c.wc.batch(v, c.threads); double tot = 0, mx = 0; for (size_t i = 0; i < v.size(); ++i) { ws[i] = c.wc.get(v[i]); tot += ws[i]; mx = std::max(mx, ws[i]); }
    printf("refined manifest: %s\n  sha256 %s\n  stubs %zu, total est weight %.4g (est %.4g nodes = %.1f h at %.0f Mn/s), heaviest stub %s weight %.4g (est %.4g nodes = %.2f min at %.0f Mn/s)\n", out.c_str(), sha.c_str(), st2.size(), tot, tot * npw, tot * npw / rate / 3600, rate / 1e6, pfx_str(c.cfg.N, r.heavyP).c_str(), mx, mx * npw, mx * npw / rate / 60, rate / 1e6);
    printf("  stubs by depth:"); for (auto& d : r.bydepth) printf(" d%d=%zu", d.first, d.second); printf("\n");
    for (auto& n : split(A(a, "preview", ""), ',')) {
        int k = atoi(n.c_str()); if (k < 1 || k > 100000) continue; auto sl = split_equal(ws, std::vector<double>(k, 1.0));
        printf("  planned ranges for %d machine(s) (equal estimated work):\n", k);
        for (size_t q = 0; q < sl.size(); ++q) printf("    M%zu = stubs [%zu, %zu) n=%zu first=%s est %.4g nodes = %.1f h\n", q + 1, sl[q].i, sl[q].j, sl[q].j - sl[q].i, sl[q].i < v.size() ? pfx_str(c.cfg.N, v[sl[q].i]).c_str() : "-", sl[q].w * npw, sl[q].w * npw / rate / 3600);
    }
    return 0;
}

// ---- plan ----
struct ChunkRec { Str id, range, machine; size_t i, j; double w, est_nodes, est_sec; Str lh; };
static std::vector<Str> kvsplit(const Str& l) { return split(l); }
static bool plan_load(const Str& dir, Str& mfpath, Str& msha, int& N, std::vector<ChunkRec>& ch, Str* perr = nullptr) {
    Str t; if (!read_all((fs::path(dir) / "plan.txt").string(), t)) return false; std::istringstream is(t); Str l; u64 nstubs = ~0ULL; N = 0; ch.clear();
    auto bad = [&](const Str& m) { if (perr) *perr = m; ch.clear(); return false; };
    while (std::getline(is, l)) {
        auto tk = kvsplit(l); if (tk.empty()) continue; std::map<Str, Str> kv; for (size_t i = 1; i < tk.size(); ++i) { size_t e = tk[i].find('='); if (e != Str::npos) kv[tk[i].substr(0, e)] = tk[i].substr(e + 1); }
        if (tk[0] == "order") { if (tk.size() < 2 || !parse_int_range(tk[1], 3, OGR_MAX_ORDER, N)) return bad("plan.txt: bad order line"); }
        else if (tk[0] == "plan_manifest") { mfpath = kv["file"]; msha = kv["sha256"]; if (kv.count("stubs") && !parse_u64(kv["stubs"], nstubs)) return bad("plan.txt: bad stub count"); }
        else if (tk[0] == "chunk") {
            if (tk.size() < 2 || !safe_name(tk[1])) return bad("plan.txt: bad chunk id (letters, digits, _ - . only): " + (tk.size() > 1 ? tk[1].substr(0, 40) : Str()));
            ChunkRec c; c.id = tk[1]; c.range = kv["range"]; c.machine = kv["machine"]; u64 i = 0, j = 0;
            if (!parse_u64(kv["i"], i) || !parse_u64(kv["j"], j) || i >= j || j > nstubs) return bad("plan.txt: chunk " + c.id + " has a bad stub range [i, j)");
            c.i = (size_t)i; c.j = (size_t)j; c.w = atof(kv["w"].c_str()); c.est_nodes = atof(kv["est_nodes"].c_str()); c.est_sec = atof(kv["est_sec"].c_str()); c.lh = kv["lh"]; ch.push_back(c);
        }
    }
    return true;
}
static int cmd_plan(const Args& a) {
    Ctx c; c.init(a); Str err; Str mp = A(a, "manifest", c.cfg.plan_manifest);
    if (mp.empty()) { mp = fmt("space_o%d_d%d.txt", c.cfg.N, c.cfg.K); if (!fs::exists(c.cfg.abs(mp))) { write_atomic(c.cfg.abs(mp), manifest_text(c.cfg.N, enumerate_all(c.cfg.N, c.cfg.K))); printf("no plan_manifest: wrote the depth-%d space to %s\n", c.cfg.K, mp.c_str()); } }
    Manifest m; if (!read_manifest(c.cfg.abs(mp), m, err)) die(err); if (m.N != c.cfg.N) die("plan manifest order mismatch");
    registry_add(c.dir, m.sha, c.cfg.abs(mp), "plan");
    std::vector<double> w(m.st.size()); c.wc.batch(m.st, c.threads); for (size_t i = 0; i < w.size(); ++i) w[i] = c.wc.get(m.st[i]);
    double npw = c.cfg.npw; if (a.count("npw")) npw = atof(A(a, "npw").c_str());
    if (npw <= 0) { Merge M = load_merge(c); npw = calibrate_npw(c, M); } if (npw <= 0) { npw = 1; printf("WARN: no nodes_per_weight (give --npw, or ingest per-stub results): node/time estimates are in weight units only\n"); }
    double target = atof(A(a, "target-sec", fmt("%g", c.cfg.target_sec)).c_str());
    std::vector<RangeCfg> ranges = c.cfg.ranges; std::vector<std::pair<size_t, size_t>> ij;
    if (a.count("auto")) {
        ranges.clear(); auto names = split(A(a, "auto"), ','); std::vector<double> share; for (auto& n : names) { const Machine* mc = c.cfg.machine(n); share.push_back(mc && mc->rate() > 0 ? mc->rate() : 1.0); }
        auto sl = split_equal(w, share); Str sug = "# suggested ranges (paste into config.txt); equal estimated work per machine rate\n";
        for (size_t k = 0; k < sl.size(); ++k) {
            RangeCfg r; r.name = Str(1, (char)('A' + k)); r.machine = names[k]; ij.push_back({sl[k].i, sl[k].j}); ranges.push_back(r);
            sug += fmt("range %s start=%s end=%s machine=%s   # stubs [%zu,%zu) est %.4g nodes\n", r.name.c_str(), sl[k].i < m.st.size() ? pfx_str(c.cfg.N, m.st[sl[k].i]).c_str() : "-", sl[k].j < m.st.size() ? pfx_str(c.cfg.N, m.st[sl[k].j]).c_str() : "-", r.machine.c_str(), sl[k].i, sl[k].j, sl[k].w * npw);
        }
        write_atomic((fs::path(c.dir) / "ranges_suggested.txt").string(), sug); printf("%s", sug.c_str());
    } else for (auto& r : ranges) {
        size_t i = r.hasLo ? std::lower_bound(m.st.begin(), m.st.end(), r.lo) - m.st.begin() : 0, j = r.hasHi ? std::lower_bound(m.st.begin(), m.st.end(), r.hi) - m.st.begin() : m.st.size(); ij.push_back({i, j});
    }
    {   // ranges without a machine (e.g. from ogr_ranges): assign greedily to the least loaded machine (load / rate); --machines a,b limits the pool
        std::vector<Str> pool = split(A(a, "machines"), ','); if (pool.empty()) for (auto& mm : c.cfg.machines) pool.push_back(mm.name);
        std::map<Str, double> load; for (auto& n : pool) load[n] = 0;
        for (size_t k = 0; k < ranges.size(); ++k) {
            if (!ranges[k].machine.empty()) continue; if (pool.empty()) die("range " + ranges[k].name + " has no machine; give --machines a,b or define machines in config.txt");
            double rw = 0; for (size_t s = ij[k].first; s < ij[k].second; ++s) rw += w[s];
            Str best; double bl = 1e300; for (auto& n : pool) { const Machine* mc = c.cfg.machine(n); double rt = mc && mc->rate() > 0 ? mc->rate() : 1.0; if (load[n] / rt < bl) { bl = load[n] / rt; best = n; } }
            ranges[k].machine = best; const Machine* mc = c.cfg.machine(best); load[best] += rw / (mc && mc->rate() > 0 ? mc->rate() : 1.0);
        }
    }
    if (a.count("chunks")) {   // --chunks N: size chunks so that the whole plan has about N of them (by estimated time)
        double ts = 0; for (size_t k = 0; k < ranges.size(); ++k) { const Machine* mc = c.cfg.machine(ranges[k].machine); double rt = (mc && mc->rate() > 0 ? mc->rate() : c.cfg.default_rate > 0 ? c.cfg.default_rate : 100.0) * 1e6; if (a.count("rate")) rt = atof(A(a, "rate").c_str()) * 1e6; double rw = 0; for (size_t s = ij[k].first; s < ij[k].second; ++s) rw += w[s]; ts += rw * npw / rt; }
        target = ts / std::max(1, atoi(A(a, "chunks").c_str())); printf("chunk target %.4g s (total est %.4g s / %s chunks)\n", target, ts, A(a, "chunks").c_str());
    }
    bool bad = false; std::vector<int> owner(m.st.size(), -1);
    for (size_t k = 0; k < ij.size(); ++k) for (size_t s = ij[k].first; s < ij[k].second; ++s) { if (owner[s] >= 0) { if (!bad) fprintf(stderr, "ERROR: ranges %s and %s overlap (stub %zu = %s)\n", ranges[owner[s]].name.c_str(), ranges[k].name.c_str(), s, pfx_str(c.cfg.N, m.st[s]).c_str()); bad = true; break; } owner[s] = (int)k; }
    if (bad) return 2;
    size_t unassigned = std::count(owner.begin(), owner.end(), -1); if (unassigned) printf("WARN: %zu of %zu stubs are not in any range\n", unassigned, m.st.size());
    Str out = fmt("OGRDIST_PLAN_1\norder %d\nplan_manifest file=%s sha256=%s stubs=%zu\nnodes_per_weight %.6g\nchunk_target_sec %g\ngenerated %s\n", c.cfg.N, mp.c_str(), m.sha.c_str(), m.st.size(), npw, target, utc_now().c_str());
    size_t nch = 0; double tot = 0;
    for (size_t k = 0; k < ranges.size(); ++k) {
        const Machine* mc = c.cfg.machine(ranges[k].machine); double rate = (mc && mc->rate() > 0 ? mc->rate() : c.cfg.default_rate) * 1e6; if (a.count("rate")) rate = atof(A(a, "rate").c_str()) * 1e6; if (rate <= 0) { rate = 100e6; static bool w1 = false; if (!w1) { w1 = true; printf("WARN: no rate_mnps for machine %s (or default_rate_mnps / --rate); assuming 100 Mnodes/s\n", ranges[k].machine.c_str()); } }
        double rw = 0; for (size_t s = ij[k].first; s < ij[k].second; ++s) rw += w[s];
        out += fmt("range %s machine=%s i=%zu j=%zu w=%.6g est_nodes=%.6g est_sec=%.1f\n", ranges[k].name.c_str(), ranges[k].machine.c_str(), ij[k].first, ij[k].second, rw, rw * npw, rw * npw / rate);
        size_t s = ij[k].first;
        while (s < ij[k].second) {
            size_t e = s; double cw = 0; while (e < ij[k].second && (e == s || (cw + w[e]) * npw / rate <= target)) cw += w[e++];
            Str lh = fmt("%016llx", (unsigned long long)list_hash(c.cfg.N, m.st, s, e)); Str pf = pfx_dash(m.st[s]);
            Str id = fmt("o%d_%s_n%zu_%s", c.cfg.N, pf.c_str(), e - s, lh.substr(0, 6).c_str());
            out += fmt("chunk %s range=%s machine=%s i=%zu j=%zu n=%zu w=%.6g est_nodes=%.6g est_sec=%.1f lh=%s\n", id.c_str(), ranges[k].name.c_str(), ranges[k].machine.c_str(), s, e, e - s, cw, cw * npw, cw * npw / rate, lh.c_str());
            ++nch; tot += cw * npw / rate; s = e;
        }
    }
    Str pf = (fs::path(c.dir) / "plan.txt").string(); if (fs::exists(pf)) { std::error_code ec; fs::copy_file(pf, pf + "." + std::to_string((long long)time(nullptr)) + ".bak", ec); }
    write_atomic(pf, out); printf("plan: %zu range(s), %zu chunk(s), est total %.1f h of machine time -> %s\n", ranges.size(), nch, tot / 3600, pf.c_str());
    std::vector<ChunkRec> ch; Str a1, a2; int nn = 0; plan_load(c.dir, a1, a2, nn, ch);
    std::map<Str, std::pair<size_t, double>> bm; double mxs = 0; for (auto& k : ch) { bm[k.range].first++; bm[k.range].second += k.est_sec; mxs = std::max(mxs, k.est_sec); }
    for (auto& k : bm) printf("  range %s: %zu chunks, est %.2f h\n", k.first.c_str(), k.second.first, k.second.second / 3600); printf("  longest chunk est %.1f min (target %.1f min)\n", mxs / 60, target / 60);
    return 0;
}

// ---- status ----
static bool chunk_done(const Str& dir, const Str& id, Str* why = nullptr) {
    Str p = (fs::path(dir) / "results" / (id + ".res")).string(); if (!fs::exists(p)) { if (why) *why = "absent"; return false; }
    Res r; if (!res_load(p, r)) { if (why) *why = "corrupt: " + r.err; return false; } return true;
}
static int cmd_status(const Args& a) {
    Ctx c; c.init(a); Str mfp, msha; int N = 0; std::vector<ChunkRec> ch; Str pe; if (!plan_load(c.dir, mfp, msha, N, ch, &pe)) die(pe.empty() ? "no plan.txt in " + c.dir : pe);
    std::set<Str> logged; if (fs::exists(fs::path(c.dir) / "logs")) for (auto& e : fs::directory_iterator(fs::path(c.dir) / "logs")) if (e.path().filename().string().rfind("worker_", 0) == 0) { Str t; read_all(e.path().string(), t); std::istringstream is(t); Str l; while (std::getline(is, l)) { auto tk = split(l); if (tk.size() > 3 && tk[2] == "chunk_done") logged.insert(tk[3]); } }
    Merge M = load_merge(c); print_findings(M); std::map<Str, Str> idmap; (void)idmap;
    std::map<Str, U128> nodes_by_id; for (auto& s : M.srcs) if (s.g("kind") == "chunk") nodes_by_id[s.g("id")] = s.tn;
    struct Agg { size_t done = 0, run = 0, pend = 0, bad = 0, n = 0; double dn = 0, rem = 0, remsec = 0; std::set<Str> mach; };
    std::map<Str, Agg> byr; bool verbose = a.count("v");
    for (auto& k : ch) {
        Agg& g = byr[k.range]; ++g.n; g.mach.insert(k.machine); Str why; Str st; Str rm = (fs::path(c.dir) / "running" / (k.id + ".run")).string();
        if (chunk_done(c.dir, k.id, &why)) { st = "done"; ++g.done; g.dn += nodes_by_id[k.id].f64(); }
        else if (why.rfind("corrupt", 0) == 0) { st = "CORRUPT(" + why + ")"; ++g.bad; g.rem += k.est_nodes; g.remsec += k.est_sec; }
        else if (logged.count(k.id)) { st = "MISSING (logged done, result file absent)"; ++g.bad; g.rem += k.est_nodes; g.remsec += k.est_sec; }
        else if (fs::exists(rm)) { Str t; read_all(rm, t); st = "running " + t.substr(0, t.find('\n')); ++g.run; g.rem += k.est_nodes; g.remsec += k.est_sec; }
        else { st = "pending"; ++g.pend; g.rem += k.est_nodes; g.remsec += k.est_sec; }
        if (verbose || st.rfind("done", 0) != 0) if (verbose || st.rfind("pending", 0) != 0) printf("  chunk %-40s %-8s n=%zu est %.0f min  %s\n", k.id.c_str(), k.machine.c_str(), k.j - k.i, k.est_sec / 60, st.c_str());
    }
    printf("plan order %d manifest %s\n", N, msha.substr(0, 16).c_str());
    for (auto& r : byr) { auto& g = r.second; Str mm; for (auto& x : g.mach) mm += x + " "; printf("range %-4s machine %-12s chunks %zu: done %zu running %zu pending %zu problem %zu | raw nodes done %.4g | est remaining %.4g nodes (%.1f h)\n", r.first.c_str(), mm.c_str(), g.n, g.done, g.run, g.pend, g.bad, g.dn, g.rem, g.remsec / 3600); }
    printf("done so far, all ranges and machines: %zu stubs, raw nodes %s, found %llu\n", M.D.size(), M.tn.both().c_str(), (unsigned long long)M.tf);
    { size_t nd = 0; for (auto& r : byr) nd += r.second.n - r.second.done; printf("%s", canon_line(M, nd == 0).c_str()); }
    return 0;
}

// ---- worker ----
static void wlog(const Str& dir, const Str& machine, const Str& ev, const Str& rest) {
    fs::create_directories(fs::path(dir) / "logs");
    append_line((fs::path(dir) / "logs" / ("worker_" + machine + ".log")).string(), utc_now() + " " + machine + " " + ev + " " + rest);
}
static Str qt(const Str& s) { return s.empty() || s.find_first_of(" \t") != Str::npos ? "\"" + s + "\"" : s; }   // substituted values never contain '"' or control characters (subst_ph), so this quoting cannot be broken out of
static int launch(const std::vector<Str>& argv, const Str& logfile, const std::map<Str, Str>& env, bool normal, bool idle = false) {
    for (auto& e : env)
#ifdef _WIN32
        SetEnvironmentVariableA(e.first.c_str(), e.second.c_str());
    static HANDLE job = nullptr;
    if (!job) { job = CreateJobObjectA(nullptr, nullptr); JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{}; li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li); }
    Str cmd; for (auto& s : argv) cmd += qt(s) + " ";
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE}; HANDLE hl = CreateFileA(logfile.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOA si{}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = hl; si.hStdError = hl; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{}; std::vector<char> cb(cmd.begin(), cmd.end()); cb.push_back(0);
    if (!CreateProcessA(nullptr, cb.data(), nullptr, nullptr, TRUE, (idle ? IDLE_PRIORITY_CLASS : normal ? NORMAL_PRIORITY_CLASS : BELOW_NORMAL_PRIORITY_CLASS) | CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { CloseHandle(hl); return -1; }
    AssignProcessToJobObject(job, pi.hProcess);
    std::atomic<bool> fin{false}; std::thread keep; if (idle) keep = std::thread([&]() { while (!fin) { SetPriorityClass(pi.hProcess, IDLE_PRIORITY_CLASS); Sleep(2000); } });   // engines set BELOW_NORMAL themselves at start; keep it IDLE
    WaitForSingleObject(pi.hProcess, INFINITE); fin = true; if (keep.joinable()) keep.join(); DWORD ec = 0; GetExitCodeProcess(pi.hProcess, &ec); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); CloseHandle(hl); return (int)ec;
#else
        setenv(e.first.c_str(), e.second.c_str(), 1);
    pid_t pid = fork(); if (pid < 0) return -1;
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL); FILE* f = fopen(logfile.c_str(), "ab"); if (f) { dup2(fileno(f), 1); dup2(fileno(f), 2); } if (idle) (void)!nice(19); else if (!normal) (void)!nice(10);
        std::vector<char*> av; for (auto& s : argv) av.push_back((char*)s.c_str()); av.push_back(nullptr); execvp(av[0], av.data()); _exit(127);
    }
    int st = 0; waitpid(pid, &st, 0); return WIFEXITED(st) ? WEXITSTATUS(st) : -2;
#endif
}
static long cur_pid() {
#ifdef _WIN32
    return (long)GetCurrentProcessId();
#else
    return (long)getpid();
#endif
}
// ---- engine command templates: `template NAME <argv with {placeholders}>` in config.txt, selected by machine key template=NAME ----
static std::vector<Str> tokenize_cmd(const Str& t) {
    std::vector<Str> v; Str cur; bool q = false, have = false;
    for (char ch : t) { if (ch == '"') { q = !q; have = true; } else if ((ch == ' ' || ch == '\t' || ch == '\r') && !q) { if (have) v.push_back(cur); cur.clear(); have = false; } else { cur += ch; have = true; } }
    if (have) v.push_back(cur); return v;
}
static Str subst_ph(const Str& tok, const std::map<Str, Str>& vars) {
    Str o; for (size_t i = 0; i < tok.size();) {
        if (tok[i] == '{') { size_t e = tok.find('}', i); if (e != Str::npos) { Str k = tok.substr(i + 1, e - i - 1); auto it = vars.find(k); if (it == vars.end()) die("template placeholder {" + k + "} is not defined for this machine (add " + k + "=... to its machine line)");
            for (char ch : it->second) if (ch == '"' || (unsigned char)ch < 0x20 || ch == 0x7f) die("value of {" + k + "} contains a double quote or a control character; refusing to build the command line (config.txt is trusted input, but it must not be able to break the quoting)");
            o += it->second; i = e + 1; continue; } }
        o += tok[i++];
    } return o;
}
static int cmd_run(const Args& a) {
    Ctx c; c.init(a); Str machine = A(a, "machine"); if (machine.empty()) die("need --machine"); const Machine* mc = c.cfg.machine(machine); if (!mc) die("machine " + machine + " not in config.txt");
    bool normal = a.count("normal") > 0, idle = a.count("idle") > 0; if (!normal) low_priority();
    Str mfp, msha; int N = 0; std::vector<ChunkRec> ch; Str pe; if (!plan_load(c.dir, mfp, msha, N, ch, &pe)) die(pe.empty() ? Str("no plan.txt (run `plan` first)") : pe);
    Manifest m; Str err; if (!read_manifest(c.cfg.abs(mfp), m, err)) die(err); if (m.sha != msha) die("plan manifest hash mismatch: plan says " + msha + " file is " + m.sha, 2);
    if (m.N != N || N != c.cfg.N) die("plan order, manifest order and config order differ", 2); for (auto& k : ch) if (k.j > m.st.size()) die("plan chunk " + k.id + " lies outside the plan manifest", 2);
    Str tname = mc->g("template", mc->g("engine")), engine = mc->g("engine", tname), bin = mc->g("bin"); if (bin.empty()) die("machine needs bin=<engine exe>");
    auto ti = c.cfg.templates.find(tname); if (ti == c.cfg.templates.end()) die("machine " + machine + ": no `template " + tname + " ...` line in config.txt (set template=NAME on the machine line)"); Str tmpl = ti->second;
    if (g_profile == 32 && tmpl.find("{profile}") == Str::npos && tmpl.find("--profile") == Str::npos) die("v3.2 work folder: the engine template `" + tname + "` must pass {profile} (or --profile v3.2) to the engine");
    Str binsha = sha256_file(c.cfg.abs(bin)); if (binsha.empty()) die("cannot read engine binary " + bin);
    int maxc = atoi(A(a, "max-chunks", "1000000").c_str()); Str stopf = A(a, "stop-file", (fs::path(c.dir) / ("STOP_" + machine)).string()); size_t dn = 0, tried = 0;
    Str wd = (fs::path(c.dir) / "work" / machine).string(); fs::create_directories(wd); fs::create_directories(fs::path(c.dir) / "results"); fs::create_directories(fs::path(c.dir) / "running"); fs::create_directories(fs::path(c.dir) / "logs" / "chunks");
    wlog(c.dir, machine, "worker_start", fmt("pid=%ld engine=%s bin=%s binary_sha256=%s threads=%s gpu=%s priority=%s plan_manifest=%s dir=%s", cur_pid(), engine.c_str(), bin.c_str(), binsha.c_str(), mc->g("threads", "0").c_str(), mc->g("gpu", "-").c_str(), idle ? "IDLE" : normal ? "NORMAL" : "BELOW_NORMAL", msha.substr(0, 16).c_str(), c.dir.c_str()));
    int fails = 0;
    for (auto& k : ch) {
        if (k.machine != machine) continue; if (tried >= (size_t)maxc) break; if (fs::exists(stopf)) { wlog(c.dir, machine, "stop_file", stopf); break; }
        Str why; if (chunk_done(c.dir, k.id, &why)) { ++dn; continue; }
        Str resp = (fs::path(c.dir) / "results" / (k.id + ".res")).string();
        if (fs::exists(resp)) { Str q = resp + ".corrupt_" + std::to_string((long long)time(nullptr)); fs::rename(resp, q); wlog(c.dir, machine, "corrupt_result_quarantined", k.id + " -> " + q + " (" + why + ")"); }
        std::vector<Pfx> st(m.st.begin() + k.i, m.st.begin() + k.j); if (Str(fmt("%016llx", (unsigned long long)list_hash(N, m.st, k.i, k.j))) != k.lh) die("plan chunk list hash mismatch for " + k.id, 2);
        Str mf = (fs::path(wd) / (k.id + ".manifest.txt")).string(), ck = (fs::path(wd) / (k.id + ".ckpt")).string(), utc = utc_now(); Str tag = utc; for (auto& ch2 : tag) if (ch2 == ':') ch2 = '-';
        Str lg = (fs::path(c.dir) / "logs" / "chunks" / (k.id + "." + machine + "." + tag + ".log")).string();
        for (const char* ext : {"", ".prev", ".tmp"}) if (fs::exists(ck + ext)) fs::rename(ck + ext, ck + ext + ".partial_" + tag);   // stale engine state is kept, never reused (chunk = unit of progress); {ckpt}.work* is the engine's own resumable state
        for (const char* ext : {".work.stop", ".stop"}) { std::error_code e2; fs::remove(ck + ext, e2); }   // a stale stop file (left by an earlier stop request) would end the engine at once and fail the chunk
        write_atomic(mf, manifest_text(N, st)); Str mtext; read_all(mf, mtext);
        write_atomic((fs::path(c.dir) / "running" / (k.id + ".run")).string(), fmt("%s pid=%ld since=%s\n", machine.c_str(), cur_pid(), utc.c_str()));
        std::map<Str, Str> vars = mc->kv; vars["bin"] = c.cfg.abs(bin); vars["manifest"] = mf; vars["ckpt"] = ck; vars["state"] = ck; if (!vars.count("threads")) vars["threads"] = "4"; if (!vars.count("ckpt_sec")) vars["ckpt_sec"] = "20";
        if (vars.count("cache")) vars["cache"] = c.cfg.abs(vars["cache"]); vars["normal"] = normal ? mc->g("normal_arg") : ""; vars["profile"] = g_profile == 32 ? "--profile=v3.2" : "";
        std::vector<Str> av; std::map<Str, Str> env;
        for (auto& tk : tokenize_cmd(tmpl)) { Str s = subst_ph(tk, vars); if (!s.empty()) av.push_back(s); }
        for (auto& kv : mc->kv) if (kv.first.rfind("env.", 0) == 0) { Str v = subst_ph(kv.second, vars); if (!v.empty()) env[kv.first.substr(4)] = v; }
        if (av.empty()) die("empty engine command for machine " + machine);
        Str cmdline; for (auto& s : av) cmdline += qt(s) + " ";
        wlog(c.dir, machine, "chunk_start", k.id + fmt(" stubs=%zu est_min=%.1f range=%s cmd=%s log=%s", k.j - k.i, k.est_sec / 60, k.range.c_str(), cmdline.c_str(), lg.c_str()));
        append_line(lg, "# ogr_dist chunk " + k.id + " machine=" + machine + " start=" + utc + " binary_sha256=" + binsha + "\n# " + cmdline);
        auto t0 = std::chrono::steady_clock::now(); int rc = launch(av, lg, env, normal, idle); double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        Str ckdata, ferr; CkInfo ki; bool ok = rc == 0 && read_all(ck, ckdata) && ck_read(ckdata, ki); if (rc != 0) ferr = fmt("engine exit code %d", rc); else if (!ok) ferr = "cannot read engine checkpoint: " + ki.err;
        Res r; if (g_profile == 32) r.h["profile"] = "v3.2"; r.h["kind"] = "chunk"; r.h["order"] = std::to_string(N); r.h["id"] = k.id; r.h["plan_manifest_sha256"] = msha; r.h["engine"] = engine; r.h["engine_detail"] = cmdline; r.h["binary_sha256"] = binsha; r.h["machine"] = machine;
        r.h["host_info"] = fmt("threads=%s gpu=%s priority=%s", mc->g("threads", "0").c_str(), mc->g("gpu", "-").c_str(), idle ? "IDLE" : normal ? "NORMAL" : "BELOW_NORMAL");
        r.h["start_utc"] = utc; r.h["end_utc"] = utc_now(); r.h["wall_sec"] = fmt("%.2f", wall); r.h["list_hash"] = k.lh;
        if (ok) {
            if (ki.kind == 0) {
                if (ki.qdig != queue_digest(N, st) || ki.total != st.size() || ki.recs.size() != st.size()) { ok = false; ferr = "engine checkpoint incomplete or for another manifest"; }
                else { r.rows.assign(st.size(), Row()); std::vector<char> seen(st.size(), 0); for (auto& rc2 : ki.recs) { if (rc2.idx >= st.size() || seen[rc2.idx] || rc2.status != 0) { ok = false; ferr = "bad engine record"; break; } seen[rc2.idx] = 1; r.rows[rc2.idx] = rc2.r; } for (size_t q = 0; q < st.size(); ++q) r.rows[q].p = st[q]; }
            } else if (ki.kind == 1) {
                if (ki.recs.size() != st.size()) { ok = false; ferr = "engine checkpoint incomplete"; }
                else { r.rows.assign(st.size(), Row()); std::vector<char> seen(st.size(), 0); for (auto& rc2 : ki.recs) { if (rc2.idx < 1 || rc2.idx > st.size() || seen[rc2.idx - 1] || rc2.status != 0) { ok = false; ferr = "bad engine record"; break; } seen[rc2.idx - 1] = 1; r.rows[rc2.idx - 1] = rc2.r; } for (size_t q = 0; q < st.size(); ++q) r.rows[q].p = st[q]; }
            } else {
                if (ki.mfnv != manifest_file_fnv(mtext) || ki.completed != st.size() || ki.total != st.size()) { ok = false; ferr = "old-core state incomplete or for another manifest"; }
                else { r.agg = true; for (auto& p2 : st) { Row x; x.p = p2; r.rows.push_back(x); } r.tn = ki.tn; r.tf = ki.tf; r.td = ki.td; r.tfl = ki.tfl; }
            }
            if (ok && ki.kind == 1 && !canon_attach(r, ki, N, ferr)) ok = false;
        }
        if (!ok) {
            wlog(c.dir, machine, "chunk_failed", k.id + " " + ferr + " wall=" + fmt("%.1f", wall) + " log=" + lg); std::error_code ec; fs::remove(fs::path(c.dir) / "running" / (k.id + ".run"), ec);
            if (fs::exists(ck)) fs::rename(ck, ck + ".failed_" + tag); if (++fails >= 2) { wlog(c.dir, machine, "worker_abort", "2 consecutive failures"); return 5; } continue;
        }
        fails = 0; Str txt = res_serialize(r);
        if (!write_atomic(resp, txt, false)) { wlog(c.dir, machine, "chunk_failed", k.id + " cannot write result"); return 5; }
        std::error_code ec; fs::remove(fs::path(c.dir) / "running" / (k.id + ".run"), ec); for (const char* ext : {"", ".prev", ".tmp", ".work", ".work.prev", ".work.tmp", ".work.stop"}) fs::remove(ck + ext, ec); fs::remove(mf, ec);
        wlog(c.dir, machine, "chunk_done", k.id + fmt(" nodes=%s found=%llu first_len=%d digest=0x%016llX wall=%.1f est_min=%.1f result=%s", r.tn.dec().c_str(), (unsigned long long)r.tf, r.tfl, (unsigned long long)r.td, wall, k.est_sec / 60, resp.c_str()));
        printf("chunk %s done: %zu stubs nodes=%s found=%llu wall %.1fs\n", k.id.c_str(), st.size(), r.tn.dec().c_str(), (unsigned long long)r.tf, wall); ++dn; ++tried;
    }
    wlog(c.dir, machine, "worker_end", fmt("chunks_complete_for_machine=%zu", dn)); return 0;
}

// ---- proxy validation ----
static double spearman(const std::vector<double>& x, const std::vector<double>& y) {
    size_t n = x.size(); auto rk = [&](const std::vector<double>& v) { std::vector<size_t> ix(n); for (size_t i = 0; i < n; ++i) ix[i] = i; std::sort(ix.begin(), ix.end(), [&](size_t a, size_t b) { return v[a] < v[b]; }); std::vector<double> r(n); for (size_t i = 0; i < n;) { size_t j = i; while (j < n && v[ix[j]] == v[ix[i]]) ++j; for (size_t k = i; k < j; ++k) r[ix[k]] = (i + j - 1) / 2.0; i = j; } return r; };
    auto rx = rk(x), ry = rk(y); double mx = 0, my = 0; for (size_t i = 0; i < n; ++i) { mx += rx[i]; my += ry[i]; } mx /= n; my /= n; double sxy = 0, sxx = 0, syy = 0; for (size_t i = 0; i < n; ++i) { sxy += (rx[i] - mx) * (ry[i] - my); sxx += (rx[i] - mx) * (rx[i] - mx); syy += (ry[i] - my) * (ry[i] - my); } return sxy / std::sqrt(sxx * syy);
}
static int cmd_proxy(const Args& a) {
    Ctx c; c.init(a); Manifest m; Str err; if (!read_manifest(A(a, "manifest"), m, err)) die(err); Str data; if (!copy_retry(A(a, "src"), data)) die("cannot read src"); CkInfo k; if (!ck_read(data, k) || k.kind != 0) die("need OGR_V31_CKPT_01 src: " + k.err);
    if (k.qdig != m.qdigest) die("manifest does not match checkpoint", 2); std::vector<double> nd(m.st.size(), -1); for (auto& r : k.recs) { if (r.idx >= nd.size()) die("checkpoint record index out of range of the manifest", 2); nd[r.idx] = r.r.nodes.f64(); }
    std::vector<size_t> ix; for (size_t i = 0; i < nd.size(); ++i) if (nd[i] >= 0) ix.push_back(i); printf("proxy validation: %zu of %zu stubs with real node counts (order %d)\n", ix.size(), m.st.size(), m.N);
    double sn = 0, mxn = 0; for (size_t i : ix) { sn += nd[i]; mxn = std::max(mxn, nd[i]); } printf("real nodes: total %.4g, mean/stub %.4g, max/mean = %.2f (uniform partition)\n", sn, sn / ix.size(), mxn / (sn / ix.size()));
    for (auto& ps : split(A(a, "ps", "3,4,5"), ',')) {
        Ctx c2; c2.a = c.a; c2.cfg = c.cfg; c2.threads = c.threads; c2.cfg.P = atoi(ps.c_str()); c2.wc.N = m.N; c2.wc.P = c2.cfg.P; c2.wc.delta = c.cfg.delta; c2.wc.alpha = c.cfg.alpha; c2.wc.gamma = c.cfg.gamma; c2.wc.mode = c.cfg.mode; c2.wc.init_pw(); c2.wc.path = (fs::path(c.dir) / fmt("weights_o%d_p%d_d%d_a%g_g%g_m%d.txt", m.N, c2.cfg.P, c.cfg.delta, c.cfg.alpha, c.cfg.gamma, c.cfg.mode)).string(); c2.wc.load();
        std::vector<Pfx> v; for (size_t i : ix) v.push_back(m.st[i]); c2.wc.batch(v, c.threads); std::vector<double> w, y; for (size_t t = 0; t < ix.size(); ++t) { w.push_back(c2.wc.get(v[t])); y.push_back(nd[ix[t]]); }
        if (a.count("dump")) { Str ds; for (size_t t = 0; t < ix.size(); ++t) { Walk ww; ww.init(m.N); ww.push_all(m.st[ix[t]]); ds += fmt("%zu %d %d %.17g %.17g\n", ix[t], ww.marks[ww.depth], ww.maxd(), w[t], y[t]); } write_atomic(A(a, "dump") + ".p" + ps, ds); }
        double sw = 0, mxw = 0; for (double x : w) { sw += x; mxw = std::max(mxw, x); }
        printf("\n-- weight proxy P=%d (count of legal depth-%d prefixes below each stub) --\n  Spearman rank correlation with real nodes: %.4f\n  max/mean of weight: %.2f   (real: %.2f)\n", c2.cfg.P, c2.cfg.P, spearman(w, y), mxw / (sw / w.size()), mxn / (sn / ix.size()));
        double lr = 0; std::vector<double> ratio; for (size_t t = 0; t < w.size(); ++t) if (w[t] > 0) ratio.push_back(y[t] / w[t] / (sn / sw)); std::sort(ratio.begin(), ratio.end()); (void)lr;
        if (!ratio.empty()) printf("  per-stub (real/predicted, normalised to 1.0 overall): p5=%.2f p25=%.2f median=%.2f p75=%.2f p95=%.2f max=%.2f\n", ratio[ratio.size() * 5 / 100], ratio[ratio.size() / 4], ratio[ratio.size() / 2], ratio[ratio.size() * 3 / 4], ratio[ratio.size() * 95 / 100], ratio.back());
        // balance test: cut stub sequence into R ranges by equal PREDICTED weight, look at the REAL node share
        for (int R : {2, 4, 8, 16, 64, 256}) {
            auto sl = split_equal(w, std::vector<double>(R, 1.0)); double mx = 0, mn = 1e300; for (auto& s : sl) { double rn = 0; for (size_t t = s.i; t < s.j; ++t) rn += y[t]; mx = std::max(mx, rn); mn = std::min(mn, rn); }
            printf("  %3d ranges of equal predicted weight: real nodes max/mean = %.3f, min/mean = %.3f\n", R, mx / (sn / R), mn / (sn / R));
        }
        // chunk test: chunks of ~equal predicted weight; spread of real size (as would be seen by a worker)
        for (int R : {1000, 4000}) { if ((size_t)R > w.size() / 4) continue; auto sl = split_equal(w, std::vector<double>(R, 1.0)); std::vector<double> rr; for (auto& s : sl) { double rn = 0; for (size_t t = s.i; t < s.j; ++t) rn += y[t]; rr.push_back(rn / (sn / R)); } std::sort(rr.begin(), rr.end()); printf("  %4d chunks of equal predicted weight: real size / mean: p5=%.2f median=%.2f p95=%.2f max=%.2f\n", R, rr[R * 5 / 100], rr[R / 2], rr[R * 95 / 100], rr.back()); }
        // calibration drift over position (deciles)
        printf("  real nodes per weight unit by position decile (x overall):"); for (int d = 0; d < 10; ++d) { size_t lo = ix.size() * d / 10, hi = ix.size() * (d + 1) / 10; double a1 = 0, b1 = 0; for (size_t t = lo; t < hi; ++t) { a1 += y[t]; b1 += w[t]; } printf(" %.2f", (a1 / b1) / (sn / sw)); } printf("\n");
    }
    return 0;
}

static long long sdiff(const U128& a, const U128& b) { const long long cap = 1LL << 62; if (b <= a) { U128 d = a.minus(b); return d.hi || d.lo > (u64)cap ? cap : (long long)d.lo; } U128 d = b.minus(a); return d.hi || d.lo > (u64)cap ? -cap : -(long long)d.lo; }
// ---- relate: node reconciliation (parent partition vs finer partition of the same subtrees) ----
static int cmd_relate(const Args& a) {
    Ctx ca, cb; Args aa = a; aa["dir"] = A(a, "a"); ca.init(aa); Args bb = a; bb["dir"] = A(a, "b"); cb.init(bb); Merge Ma = load_merge(ca), Mb = load_merge(cb); print_findings(Ma); print_findings(Mb);
    std::map<long long, size_t> hist, dnz; size_t np = 0, bad = 0; long long mn = 1LL << 62, mx = -(1LL << 62); double sd = 0; std::map<int, std::map<long long, size_t>> byc; size_t shown = 0; U128 sa, sb;
    for (size_t i = 0; i < Ma.D.size(); ++i) {
        if (!Ma.prim[i].has) continue; auto lo = std::lower_bound(Mb.D.begin(), Mb.D.end(), Ma.D[i]); size_t j = lo - Mb.D.begin(), e = j; U128 cn; u64 cf = 0, cd = 0; int cfl = 0; size_t cnt = 0, nz = 0;
        while (e < Mb.D.size() && is_prefix_of(Ma.D[i], Mb.D[e])) { cn += Mb.prim[e].nodes; nz += !Mb.prim[e].nodes.zero(); cf += Mb.prim[e].found; cd ^= Mb.prim[e].dig; if (Mb.prim[e].fl && (!cfl || Mb.prim[e].fl < cfl)) cfl = Mb.prim[e].fl; ++e; ++cnt; }
        Walk w; w.init(ca.cfg.N); w.push_all(Ma.D[i]); size_t legal = 0; if ((int)Ma.D[i].size() == ca.cfg.K) { /* children counted at depth of B */ }
        if (cnt == 0) continue; ++np; if (cf != Ma.prim[i].found || cd != Ma.prim[i].dig || cfl != Ma.prim[i].fl) ++bad;
        long long d = sdiff(Ma.prim[i].nodes, cn); hist[d]++; dnz[d - (long long)nz]++; mn = std::min(mn, d); mx = std::max(mx, d); sd += d; byc[(int)cnt][d]++; sa += Ma.prim[i].nodes; sb += cn; (void)legal;
        if (shown++ < 8) printf("  parent %-24s nodes=%s  children=%zu sum=%s  diff=%lld\n", pfx_str(ca.cfg.N, Ma.D[i]).c_str(), Ma.prim[i].nodes.dec().c_str(), cnt, cn.dec().c_str(), d);
    }
    printf("parents compared: %zu; found/first_len/digest mismatches between parent and union of children: %zu\n", np, bad);
    if (!np) return 1; printf("diff = nodes(parent) - sum nodes(children): min %lld max %lld mean %.3f; total parent %s vs children %s (diff %lld)\n", mn, mx, sd / np, sa.dec().c_str(), sb.dec().c_str(), sdiff(sa, sb));
    printf("(diff - #children with nodes>0) histogram:"); { size_t q = 0; for (auto& h : dnz) { if (q++ >= 10) break; printf(" {%lld:%zu}", h.first, h.second); } printf("\n"); }
    printf("distinct diff values: %zu\n", hist.size()); size_t k = 0; for (auto& h : hist) { if (k++ >= 12) break; printf("  diff=%lld : %zu parents\n", h.first, h.second); }
    printf("by number of children: (children -> {diff:count})\n"); k = 0; for (auto& b : byc) { if (k++ >= 14) break; printf("  %d ->", b.first); size_t q = 0; for (auto& h : b.second) { if (q++ >= 4) { printf(" ..."); break; } printf(" {%lld:%zu}", h.first, h.second); } printf("\n"); }
    return bad ? 3 : 0;
}

// ---- compare two result sources on their overlap ----
static int cmd_compare(const Args& a) {
    Res x, y; if (!res_load(A(a, "a"), x)) die("a: " + x.err); if (!res_load(A(a, "b"), y)) die("b: " + y.err);
    std::map<Pfx, const Row*> mb; for (auto& r : y.rows) mb[r.p] = &r; size_t ov = 0, inA = x.rows.size(); U128 an, bn; u64 bf = 0, bd = 0; int bfl = 0; size_t bad = 0; std::vector<double> ratios;
    for (auto& r : x.rows) { auto it = mb.find(r.p); if (it == mb.end()) continue; ++ov; const Row& q = *it->second; bn += q.nodes; bf += q.found; bd ^= q.dig; if (q.fl && (!bfl || q.fl < bfl)) bfl = q.fl; if (r.has) { an += r.nodes; if (r.found != q.found || r.fl != q.fl || r.dig != q.dig) ++bad; if (!q.nodes.zero()) ratios.push_back(r.nodes.f64() / q.nodes.f64()); } }
    printf("A=%s (%s, %s, %zu stubs)\nB=%s (%s, %s, %zu stubs)\noverlap: %zu stubs (%.1f%% of A, %.1f%% of B)\n", fs::path(A(a, "a")).filename().string().c_str(), x.g("engine").c_str(), x.agg ? "aggregate" : "per-stub", inA, fs::path(A(a, "b")).filename().string().c_str(), y.g("engine").c_str(), y.agg ? "aggregate" : "per-stub", y.rows.size(), ov, 100.0 * ov / std::max<size_t>(1, inA), 100.0 * ov / std::max<size_t>(1, y.rows.size()));
    if (ov != inA && x.agg) { printf("A is not fully inside B; cannot compare aggregate\n"); return 1; }
    if (x.agg && !y.agg) {
        printf("aggregate comparison on A's stub set (B restricted to those stubs):\n  A: nodes=%s found=%llu first_len=%d digest=0x%016llX\n  B: nodes=%s found=%llu first_len=%d digest=0x%016llX\n  found %s, first_len %s, XOR digest %s, node ratio A/B = %.4f\n", x.tn.dec().c_str(), (unsigned long long)x.tf, x.tfl, (unsigned long long)x.td, bn.dec().c_str(), (unsigned long long)bf, bfl, (unsigned long long)bd,
               x.tf == bf ? "EQUAL" : "DIFFERENT", x.tfl == bfl ? "EQUAL" : "DIFFERENT", x.td == bd ? "EQUAL" : "DIFFERENT", x.tn.f64() / bn.f64());
        return (x.tf == bf && x.tfl == bfl && x.td == bd) ? 0 : 3;
    }
    printf("per-stub: found/first_len/digest mismatches: %zu of %zu; node ratio A/B over overlap = %.4f\n", bad, ov, an.f64() / std::max(1.0, bn.f64()));
    if (!ratios.empty()) { std::sort(ratios.begin(), ratios.end()); printf("  per-stub node ratio: min %.3f p50 %.3f max %.3f\n", ratios.front(), ratios[ratios.size() / 2], ratios.back()); }
    return bad ? 3 : 0;
}

// ---- test helper: derive broken variants of a result file ----
// footer handling for the fuzz op: returns the length of the body (everything before the footer) or npos when the format has none
static size_t body_len(const Str& d) {
    if (d.rfind("OGRDIST_RES", 0) == 0) { size_t p = d.rfind("CRC32 "); return p; }
    if (d.rfind("OGR_V31_CHECKPOINT", 0) == 0 || d.rfind("OLDCKPT", 0) == 0) return d.rfind("FOOTER_CRC32 ");
    if (d.size() >= 20 && d.compare(0, 15, "OGR_V31_CKPT_01") == 0) return d.size() - 4;
    return Str::npos;
}
static Str reseal(const Str& body, const Str& like) {
    if (like.rfind("OGRDIST_RES", 0) == 0) return body + fmt("CRC32 0x%08X\n", crc32s(body));
    if (like.rfind("OGR_V31_CHECKPOINT", 0) == 0 || like.rfind("OLDCKPT", 0) == 0) return body + fmt("FOOTER_CRC32 0x%08X\n", crc32s(body));
    u32 c = crc32s(body); return body + Str((const char*)&c, 4);
}
// test helper: mutate a file (bit flips, truncation, line delete/duplicate/swap, huge numbers). --reseal 1 repairs the CRC footer so the damage reaches the parsers behind the CRC check.
static Str fuzz_mutate(const Str& src, u64 seed, bool seal) {
    u64 s = seed * 0x9E3779B97F4A7C15ULL + 0x1234567ULL; auto rnd = [&]() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; };
    size_t bl = seal ? body_len(src) : Str::npos; if (bl == Str::npos) { seal = false; bl = src.size(); }
    Str b = src.substr(0, bl); int nm = 1 + (int)(rnd() % 3);
    for (int m = 0; m < nm && !b.empty(); ++m) {
        switch (rnd() % 8) {
        case 0: for (int k = 0, n = 1 + (int)(rnd() % 8); k < n; ++k) b[rnd() % b.size()] ^= (char)(1u << (rnd() % 8)); break;
        case 1: b.resize(rnd() % (b.size() + 1)); break;
        case 2: case 3: case 4: {
            std::vector<Str> ls; Str t; for (char ch : b) { t += ch; if (ch == '\n') { ls.push_back(t); t.clear(); } } if (!t.empty()) ls.push_back(t); if (ls.empty()) break;
            size_t i = rnd() % ls.size(); size_t op = rnd() % 3;
            if (op == 0) ls.erase(ls.begin() + i); else if (op == 1) ls.insert(ls.begin() + i, ls[i]); else std::swap(ls[i], ls[rnd() % ls.size()]);
            b.clear(); for (auto& x : ls) b += x; break; }
        case 5: { std::vector<size_t> digs; for (size_t i = 0; i < b.size(); ++i) if (b[i] >= '0' && b[i] <= '9' && (!i || b[i - 1] < '0' || b[i - 1] > '9')) digs.push_back(i);
            if (digs.empty()) break; size_t i = digs[rnd() % digs.size()], e = i; while (e < b.size() && b[e] >= '0' && b[e] <= '9') ++e;
            static const char* rep[] = {"99999999999999999999999999999999999999999", "340282366920938463463374607431768211456", "18446744073709551616", "-1", "0", "4294967296", "2147483648"};
            b.replace(i, e - i, rep[rnd() % 7]); break; }
        case 6: b.insert(b.begin() + (rnd() % (b.size() + 1)), (char)(rnd() & 0xFF)); break;
        default: { size_t i = rnd() % b.size(), n = 1 + rnd() % 16; b.erase(i, n); }
        }
    }
    return seal ? reseal(b, src) : b;
}
// test helper: synthetic engine checkpoints from a manifest: op mkckpt0 = OGR_V31_CKPT_01 binary, mkold = OLDCKPT_V1 (first --count stubs completed, nodes = index+1)
static int mk_ckpt(const Args& a, const Str& op) {
    Manifest m; Str err; if (!read_manifest(A(a, "manifest"), m, err)) die(err); size_t cnt = std::min(m.st.size(), (size_t)atoll(A(a, "count", "3").c_str())); Str out = A(a, "out");
    if (op == "mkckpt0") {
        V31Hdr h; memset(&h, 0, sizeof h); memcpy(h.magic, "OGR_V31_CKPT_01", 15); h.spec = 31; h.bits = 16; h.qdig = m.qdigest; h.total = (u32)m.st.size(); h.completed = (u32)cnt;
        Str body((const char*)&h, sizeof h); U128 tn; u64 tf = 0;
        for (size_t i = 0; i < cnt; ++i) { V31Ent e; memset(&e, 0, sizeof e); e.idx = (u32)i; e.nodes = i + 1; e.found = i % 2; e.fl = i % 2 ? 100 + (int)i : 0; e.dig = 0x1111ULL * (i + 1); tn += U128(e.nodes); tf += e.found; body.append((const char*)&e, sizeof e); }
        V31Hdr* hp = (V31Hdr*)&body[0]; hp->nlo = tn.lo; hp->nhi = tn.hi; hp->found = tf;
        return write_atomic(out, reseal(body, "OGR_V31_CKPT_01")) ? 0 : 1;
    }
    Str text; read_all(A(a, "manifest"), text); Str bm((m.st.size() + 3) / 4, '0'); U128 tn;
    for (size_t i = 0; i < cnt; ++i) { size_t q = i / 4; int v = (bm[q] >= 'A' ? bm[q] - 'A' + 10 : bm[q] - '0') | (1 << (i % 4)); bm[q] = "0123456789ABCDEF"[v]; tn += U128(i + 1); }
    Str body = "OLDCKPT_V1\n" + fmt("HEADER manifest_fnv=0x%llx total=%zu completed=%zu nodes_dec=", (unsigned long long)manifest_file_fnv(text), m.st.size(), cnt) + tn.dec() + " found=0 first_len=0 xor_digest=0x0\nBITMAP " + bm + "\n";
    return write_atomic(out, reseal(body, "OLDCKPT_V1")) ? 0 : 1;
}
// test helper: a synthetic result file for every chunk of <dir>/plan.txt (except chunk --skip INDEX): every stub has nodes = --value, found 0, no ancestor info. Lets the tests run any order up to 30 without an engine.
static int synth_results(const Args& a) {
    Str dir = A(a, "dir", "."), mfp, msha, pe; int N = 0; std::vector<ChunkRec> ch; if (!plan_load(dir, mfp, msha, N, ch, &pe)) die(pe.empty() ? "no plan.txt" : pe);
    Manifest m; Str err; fs::path mp(mfp); if (!read_manifest(mp.is_absolute() ? mfp : (fs::path(dir) / mp).string(), m, err)) die(err);
    U128 v; if (!U128::parse(A(a, "value", "1"), v)) die("bad --value"); long long skip = atoll(A(a, "skip", "-1").c_str()); fs::create_directories(fs::path(dir) / "results");
    for (size_t q = 0; q < ch.size(); ++q) {
        if ((long long)q == skip) continue; Res r; r.h["kind"] = "chunk"; r.h["order"] = std::to_string(N); r.h["id"] = ch[q].id; r.h["plan_manifest_sha256"] = msha; r.h["engine"] = "synthetic"; r.h["machine"] = ch[q].machine;
        for (size_t i = ch[q].i; i < ch[q].j; ++i) { Row x; x.p = m.st[i]; x.has = true; x.nodes = v; r.rows.push_back(x); }
        if (!write_atomic((fs::path(dir) / "results" / (ch[q].id + ".res")).string(), res_serialize(r))) die("cannot write result");
    }
    printf("synthesized %zu result files\n", ch.size() - (skip >= 0 && (size_t)skip < ch.size() ? 1 : 0)); return 0;
}
static int cmd_tamper(const Args& a) {
    Str op = A(a, "op"), out = A(a, "out");
    if (op == "mkckpt0" || op == "mkold") return mk_ckpt(a, op);
    if (op == "synth") return synth_results(a);
    Str data; if (!read_all(A(a, "src"), data)) die("cannot read src");
    if (op == "fuzz") return write_atomic(out, fuzz_mutate(data, (u64)atoll(A(a, "seed", "1").c_str()), A(a, "reseal") == "1")) ? 0 : 1;
    if (op == "flip") { if (data.empty()) die("empty src"); data[data.size() / 2] ^= 0x20; return write_atomic(out, data) ? 0 : 1; }
    Res r; if (!res_parse(data, r)) die("src not valid: " + r.err); if (r.rows.empty()) die("src has no rows");
    if (op == "setnodes") {   // first row gets --value (decimal, up to 128 bits), every other row 0: lets a test inject huge node counts into a valid file (totals and CRC are rewritten)
        U128 v; if (!U128::parse(A(a, "value"), v)) die("bad --value"); for (auto& x : r.rows) x.nodes = U128(); r.rows[0].nodes = v;
    }
    else if (op == "mutrow") { r.rows[0].found += 1; r.rows[0].dig ^= 1; }
    else if (op == "sethash") r.h["plan_manifest_sha256"] = "deadbeef" + r.h["plan_manifest_sha256"].substr(8);
    else if (op == "id") r.h["id"] = A(a, "value");
    else if (op == "ancestor") { r.rows[0].p.pop_back(); }
    else if (op == "badprefix") { r.rows[0].p.back() += 97; }
    else if (op == "badanc") { if (!r.canon) die("src has no ancestor info"); Pfx q = r.rows[0].p; q.resize(2); q[1] += 50; r.anc.push_back(q); }
    else if (op == "dropanc") { if (!r.canon || r.anc.empty()) die("src has no ancestor info"); r.anc.pop_back(); }
    else if (op == "legacy") {   // what an older ogr_dist wrote: OGRDIST_RES_1, no root flags, no ancestors
        r.canon = false; r.anc.clear(); for (auto& x : r.rows) x.rc = -1; Str t = res_serialize(r); t = t.substr(0, t.rfind("CRC32 "));
        t.replace(0, 14, "OGRDIST_RES_1\n"); size_t p = t.find("canonical 0\n"); if (p != Str::npos) t.erase(p, 12);
        Str o; std::istringstream is(t); Str l; while (std::getline(is, l)) { if (l.rfind("S ", 0) == 0) l = l.substr(0, l.rfind(' ')); o += l + "\n"; }
        o += fmt("CRC32 0x%08X\n", crc32s(o)); return write_atomic(out, o) ? 0 : 1;
    }
    else die("unknown op");
    return write_atomic(out, res_serialize(r)) ? 0 : 1;
}

#ifdef OGR_DIST_SPEC_CHECK
int spec_check();
unsigned crc32_local_probe(const void* d, size_t n) { return crc32_bytes_local(d, n); }
const int* dist_lb_table() { return OGR_LB; }
const int* dist_target_table() { return OGR_TARGET; }
int dist_max_order() { return OGR_MAX_ORDER; }
#endif
// ---- canon: LEGACY path. Exact cut-independent total for results that carry no ancestor info (old engines); needs the probe (legacy/probe). Results made by ogr_search need no probe: `merge` reports the exact total. ----
// canonical = sum nodes(stubs) + number of distinct "path nodes" (prefix lengths 2..k of every stub) that the engine's search counts, i.e. whose parent
// counted them. This equals the total the engine reports when the same work is run as depth-1 stubs. Per-stub exact, so valid for partial sets too.
static int cmd_canon(const Args& a) {
    Ctx c; c.init(a); Merge M = load_merge(c); print_findings(M);
    if (M.canon_ok && !a.count("force")) { printf("%scanon: all results carry ancestor info (ogr_search --out); no probe needed (`merge` prints the same total). --force probes anyway.\n", canon_line(M, true).c_str()); return 0; }
    Str probe = A(a, "probe"), cache = A(a, "cache"); if (probe.empty() || cache.empty()) die("need --probe <probe_children executable> --cache <OV32 table cache file> [--choose16 SEED] (legacy path, see legacy/README.md)");
    std::vector<size_t> rows; for (size_t i = 0; i < M.D.size(); ++i) if (M.prim[i].has && M.srcs[M.psrc[i]].family() == "new" && M.src_counted.at(M.srcs[M.psrc[i]].path)) rows.push_back(i);
    std::set<Pfx> anc; for (size_t i : rows) for (size_t j = 1; j + 1 <= M.D[i].size(); ++j) anc.insert(Pfx(M.D[i].begin(), M.D[i].begin() + j));
    fs::create_directories(fs::path(c.dir) / "canon"); Str mf = (fs::path(c.dir) / "canon" / "ancestors.txt").string(), out = (fs::path(c.dir) / "canon" / "hits.txt").string();
    std::vector<Pfx> av(anc.begin(), anc.end()); write_atomic(mf, manifest_text(c.cfg.N, av));
    if (!av.empty()) { Str plog = (fs::path(c.dir) / "canon" / "probe.log").string(); std::vector<Str> pv = {probe, mf, out, cache}; if (a.count("choose16")) pv.push_back(A(a, "choose16")); if (launch(pv, plog, {}, false) != 0) die("probe failed (see " + plog + ")"); }
    std::map<Str, std::set<int>> hits; { Str t; if (!av.empty() && read_all(out, t)) { std::istringstream is(t); Str l; while (std::getline(is, l)) { auto f = split(l); if (f.size() < 4) continue; if (f[3] != "-") for (auto& m : split(f[3], ',')) hits[f[0]].insert(atoi(m.c_str())); } } }
    std::set<Pfx> seen; u64 path = 0, notvis = 0; U128 sum;
    for (size_t i : rows) {
        const Pfx& p = M.D[i]; sum += M.prim[i].nodes; int pm = 0;
        for (size_t j = 1; j <= p.size(); ++j) {
            if (j >= 2) { Pfx par(p.begin(), p.begin() + (j - 1)); Pfx q(p.begin(), p.begin() + j); bool vis = hits[pfx_str(c.cfg.N, par)].count(pm + p[j - 1]) > 0; if (vis) { if (seen.insert(q).second) ++path; } else ++notvis; }
            pm += p[j - 1];
        }
    }
    printf("canon: %zu per-stub rows, %zu distinct ancestor prefixes probed\n  sum of stub nodes      = %s\n  visited path nodes     = %llu (prefix lengths 2..k counted by the engine's search above/at the stub roots)\n  CANONICAL nodes        = %s  (EXACT; equals the engine total for the same work cut into depth-1 stubs)\n", rows.size(), av.size(), sum.dec().c_str(), (unsigned long long)path, (sum + U128(path)).dec().c_str());
    (void)notvis; return 0;
}

static int cmd_calib(const Args& a) {
    Ctx c; c.init(a); Merge M = load_merge(c); double npw = calibrate_npw(c, M); printf("nodes_per_weight %.6g  (from %zu completed stubs with per-stub results; weight P=%d gamma=%g)\n", npw, M.D.size(), c.cfg.Pp(), c.cfg.gamma); return npw > 0 ? 0 : 1;
}

static int real_main(int argc, char** argv);
#ifdef _WIN32
static LONG WINAPI crash_filter(EXCEPTION_POINTERS*) { fprintf(stderr, "ERROR: internal error (unhandled exception)\n"); fflush(stderr); ExitProcess(71); return EXCEPTION_EXECUTE_HANDLER; }
#endif
// Exit codes: 0 ok, 1 incomplete/usage, 2 errors (bad input, refused), 3 fatal findings, 4 internal verification failed, 5 worker abort; 70/71 = internal error (exception / crash) - a bug, the fuzz test fails on it.
int main(int argc, char** argv) {
#ifdef _WIN32
    SetUnhandledExceptionFilter(crash_filter);
#endif
    try { return real_main(argc, argv); }
    catch (const std::exception& e) { fprintf(stderr, "ERROR: internal error: %s\n", e.what()); return 70; }
}
static int real_main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2) { printf("usage: ogr_dist <space|ingest|plan|refine|run|status|gaps|merge|canon|calib|proxy|relate|compare> [--dir D] ...  (see README.md)\n"); return 1; }
    Str cmd = argv[1]; Args a = parse_args(argc, argv, 2);
    if (a.count("profile")) { const Str pv = A(a, "profile"); if (pv == "v3.2") g_profile = 32; else if (pv != "v3.1") die("--profile must be v3.1 or v3.2"); }
    if (cmd != "run" && cmd != "_tamper") low_priority();
    if (cmd == "space") return cmd_space(a); if (cmd == "merge") return cmd_merge(a); if (cmd == "gaps") return cmd_gaps(a); if (cmd == "ingest") return cmd_ingest(a);
    if (cmd == "refine") return cmd_refine(a); if (cmd == "plan") return cmd_plan(a); if (cmd == "status") return cmd_status(a); if (cmd == "run") return cmd_run(a);
    if (cmd == "calib") return cmd_calib(a);
    if (cmd == "screen") return cmd_screen(a);
    if (cmd == "canon") return cmd_canon(a);
#ifdef OGR_DIST_SPEC_CHECK
    if (cmd == "selfcheck") return spec_check();
#endif
    if (cmd == "proxy") return cmd_proxy(a); if (cmd == "relate") return cmd_relate(a); if (cmd == "compare") return cmd_compare(a); if (cmd == "_tamper") return cmd_tamper(a);
    fprintf(stderr, "unknown command %s\n", cmd.c_str()); return 1;
}
