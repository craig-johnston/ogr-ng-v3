// ogr_ranges - cut the stub space of an OGR order into N roughly even, prefix-keyed ranges; fit the weight proxy from finished work.
// Shares dist_common.h / dist_core.h with ogr_dist (same prefixes, same weight proxy, same file formats). See README.md.
#include "dist_core.h"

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

// Built-in gamma per order. Measured by `fit` on complete real runs: 14, 17, 18, 20. The rest is interpolated/extrapolated (21: fitted on its first 324 stubs only).
static double default_gamma(int N, bool& known) {
    known = N == 14 || N == 17 || N == 18 || N == 20;
    switch (N) { case 14: return 0.29; case 15: return 0.27; case 16: return 0.24; case 17: return 0.22; case 18: return 0.22; case 19: return 0.205; case 20: return 0.19; case 21: return 0.12; default: return N < 14 ? 0.3 : 0.12; }
}
// max/mean of REAL node counts for equal-predicted-weight ranges, measured on order 20 (68,218 stubs) with fitted gamma (DESIGN sec.5).
static double expected_imbalance(int parts) {
    static const double P[][2] = {{1, 1.0}, {2, 1.006}, {4, 1.046}, {8, 1.056}, {16, 1.157}, {64, 1.411}, {256, 1.646}};
    if (parts <= 1) return 1.0; if (parts >= 256) return P[6][1];
    for (int i = 0; i < 6; ++i) if (parts <= P[i + 1][0]) { double t = (std::log2((double)parts) - std::log2(P[i][0])) / (std::log2(P[i + 1][0]) - std::log2(P[i][0])); return P[i][1] + t * (P[i + 1][1] - P[i][1]); }
    return P[6][1];
}
static void print_expected(int parts, int gstate, double wimb) {
    double e = expected_imbalance(parts), eff = std::max(e, wimb);
    printf("expected real imbalance (max/mean node count over the %d parts): about %.2f%s\n", parts, eff, parts > 256 ? " or worse (>256 parts is beyond what was measured; order 20 gave 1.65 at 256)" : "");
    printf("  = max(measured proxy error %.2f, weight granularity %.2f). Measured on order 18/20 real results with a fitted gamma: 2 parts 1.006, 4: 1.046, 8: 1.056, 16: 1.157, 64: 1.411, 256: 1.646\n", e, wimb);
    if (wimb > 1.05 && wimb > e) printf("  single stubs are heavy relative to a part: the parts are limited by stub granularity, not by the proxy. Use a larger --depth for finer cuts.\n");
    if (gstate == 1) printf("  gamma is the built-in value measured on a complete real run of this order; `ogr_ranges fit` on your own results re-checks it.\n");
    if (gstate == 0) printf("  gamma is a GUESS for this order (not measured): expect a worse balance than the figures above. Run `ogr_ranges fit` once some stubs are done.\n");
    if (parts > 8) printf("  more than 8 parts: balance is no longer within ~5%%; use the parts as work units, not as a timing promise (status/gaps/replan fix the tail).\n");
}

// weight histogram: number of legal depth-P descendants (or the prefix itself if len==P) by remaining room maxd
static void hist_rec(Walk& w, int delta, std::vector<double>& h) {
    if (delta <= 0) { h[std::max(0, w.maxd())] += 1; return; }
    int m = w.maxd(); for (int d = 1; d <= m; ++d) if (w.push(d)) { hist_rec(w, delta - 1, h); w.pop(); }
}
static double spearman(const std::vector<double>& x, const std::vector<double>& y) {
    size_t n = x.size(); auto rk = [&](const std::vector<double>& v) { std::vector<size_t> ix(n); for (size_t i = 0; i < n; ++i) ix[i] = i; std::sort(ix.begin(), ix.end(), [&](size_t a, size_t b) { return v[a] < v[b]; }); std::vector<double> r(n); for (size_t i = 0; i < n;) { size_t j = i; while (j < n && v[ix[j]] == v[ix[i]]) ++j; for (size_t k = i; k < j; ++k) r[ix[k]] = (i + j - 1) / 2.0; i = j; } return r; };
    auto rx = rk(x), ry = rk(y); double mx = 0, my = 0; for (size_t i = 0; i < n; ++i) { mx += rx[i]; my += ry[i]; } mx /= n; my /= n; double sxy = 0, sxx = 0, syy = 0;
    for (size_t i = 0; i < n; ++i) { sxy += (rx[i] - mx) * (ry[i] - my); sxx += (rx[i] - mx) * (rx[i] - mx); syy += (ry[i] - my) * (ry[i] - my); } return sxx > 0 && syy > 0 ? sxy / std::sqrt(sxx * syy) : 0;
}

struct Fit { double gamma = 0, rho = 0, npw = 0; size_t n = 0, total = 0; bool ok = false; };
// per-stub real nodes from a finished/partial run: --results WORKDIR (ogr_dist work folder) or --src CKPT --manifest M
static bool load_real(const Args& a, int N, std::vector<Pfx>& px, std::vector<double>& nodes) {
    if (a.count("results")) {
        Config cfg; cfg.dir = A(a, "results"); cfg.N = N; Merge M; merge_load(cfg, M);
        for (auto& f : M.f) if (f.lvl == "FATAL" || f.lvl == "ERROR") printf("  [%s] %s\n", f.lvl.c_str(), f.msg.c_str());
        for (size_t i = 0; i < M.D.size(); ++i) if (M.prim[i].has && M.srcs[M.psrc[i]].family() == "new") { px.push_back(M.D[i]); nodes.push_back(M.prim[i].nodes.f64()); }
        return !px.empty();
    }
    if (a.count("src") && a.count("manifest")) {
        Str data, err; if (!read_all(A(a, "src"), data)) die("cannot read " + A(a, "src")); CkInfo k; if (!ck_read(data, k)) die("checkpoint: " + k.err);
        Manifest m; if (!read_manifest(A(a, "manifest"), m, err)) die(err); if (m.N != N) die("manifest order differs"); if (k.kind > 1) die("old-core checkpoints have no per-stub node counts");
        for (auto& r : k.recs) { size_t i = k.kind == 0 ? r.idx : r.idx - 1; if (i >= m.st.size() || r.status != 0) continue; px.push_back(m.st[i]); nodes.push_back(r.r.nodes.f64()); }
        return !px.empty();
    }
    return false;
}
static Fit do_fit(const Args& a, int N, int K, int P, bool verbose, size_t total_leaves) {
    Fit f; std::vector<Pfx> px; std::vector<double> nd; if (!load_real(a, N, px, nd)) die("fit needs per-stub results: --results WORKDIR or --src CKPT --manifest M (new-engine results with per-stub node counts)");
    std::vector<size_t> ix; for (size_t i = 0; i < px.size(); ++i) if ((int)px[i].size() <= P) ix.push_back(i);
    std::sort(ix.begin(), ix.end(), [&](size_t p, size_t q) { return px[p] < px[q]; });
    if (ix.size() < 20) die("need at least 20 finished stubs to fit (have " + std::to_string(ix.size()) + ")");
    int threads = std::min(18, atoi(A(a, "threads", "4").c_str()));
    std::vector<std::vector<double>> H(ix.size());
    parallel_for(ix.size(), threads, [&](size_t t) { Walk w; w.init(N); w.push_all(px[ix[t]]); H[t].assign(1200, 0.0); hist_rec(w, P - (int)px[ix[t]].size(), H[t]); });
    double g0 = 0, g1 = 0.5, gs = 0.01; { auto v = split(A(a, "gammas", "0:0.5:0.01"), ':'); if (v.size() == 3) { g0 = atof(v[0].c_str()); g1 = atof(v[1].c_str()); gs = atof(v[2].c_str()); } if (!(gs > 1e-6)) gs = 0.01; if (!(g1 >= g0) || g0 < 0 || g1 > 0.5) die("bad --gammas lo:hi:step (0 <= lo <= hi <= 0.5)"); }
    std::vector<double> y(ix.size()); double sn = 0; for (size_t t = 0; t < ix.size(); ++t) { y[t] = nd[ix[t]]; sn += y[t]; }
    // objective: how evenly real nodes split when the stubs (DFS order) are cut into R ranges of equal predicted weight (R = 2,4,8,16); Spearman is only reported
    auto score = [&](const std::vector<double>& ww) { double s = 0; for (int R : {2, 4, 8, 16}) { if ((size_t)R * 10 > ww.size()) break; auto sl = split_equal(ww, std::vector<double>(R, 1.0)); double mx = 0; for (auto& q : sl) { double rn = 0; for (size_t t = q.i; t < q.j; ++t) rn += y[t]; mx = std::max(mx, rn); } s += mx / (sn / R) - 1; } return s; };
    double best = 1e300, bg = 0, rho0 = 0, rhob = 0; std::vector<double> w(ix.size());
    for (double g = g0; g <= g1 + 1e-9; g += gs) {
        for (size_t t = 0; t < ix.size(); ++t) { double s = 0; for (int m = 0; m < 1200; ++m) if (H[t][m] != 0) s += H[t][m] * std::exp(g * m); w[t] = s; }
        double sc = score(w), r = spearman(w, y); if (g == g0) rho0 = r; if (verbose) printf("  gamma %.3f  imbalance score %.4f  Spearman %.4f\n", g, sc, r); if (sc < best) { best = sc; bg = g; rhob = r; }
    }
    for (size_t t = 0; t < ix.size(); ++t) { double s = 0; for (int m = 0; m < 1200; ++m) if (H[t][m] != 0) s += H[t][m] * std::exp(bg * m); w[t] = s; }
    double sw = 0; for (double x : w) sw += x;
    f.gamma = bg; f.rho = rhob; f.npw = sn / sw; f.n = ix.size(); f.total = total_leaves; f.ok = true;
    printf("fit: %zu finished stubs (of %zu in the space) used, depth<=%d, weight proxy P=%d\n  best gamma = %.3f (Spearman %.4f; gamma=%.2f gives %.4f)\n  nodes_per_weight = %.6g\n", ix.size(), total_leaves, P, P, bg, rhob, g0, rho0, f.npw);
    // balance test on the stubs given (cut in DFS order by equal predicted weight, look at real nodes)
    std::vector<size_t> ord(ix.size()); for (size_t i = 0; i < ord.size(); ++i) ord[i] = i; std::sort(ord.begin(), ord.end(), [&](size_t p, size_t q) { return px[ix[p]] < px[ix[q]]; });
    std::vector<double> ws, ys; for (size_t i : ord) { ws.push_back(w[i]); ys.push_back(y[i]); }
    for (int R : {2, 4, 8, 16, 64, 256}) { if ((size_t)R * 10 > ws.size()) break; auto sl = split_equal(ws, std::vector<double>(R, 1.0)); double mx = 0, mn = 1e300; for (auto& s : sl) { double rn = 0; for (size_t t = s.i; t < s.j; ++t) rn += ys[t]; mx = std::max(mx, rn); mn = std::min(mn, rn); }
        printf("  %3d ranges of equal predicted weight over these stubs: real nodes max/mean %.3f, min/mean %.3f\n", R, mx / (sn / R), mn / (sn / R)); }
    if (ix.size() < total_leaves * 0.9) printf("  NOTE: only %.1f%% of the stubs are finished; the balance figures describe that subset and gamma drifts across the space (heavy stubs come first). Re-fit as more results arrive.\n", 100.0 * ix.size() / total_leaves);
    return f;
}

static int cmd_split(const Args& a) {
    int N = atoi(A(a, "order").c_str()), K = atoi(A(a, "depth", "3").c_str()); if (N < 4 || N > OGR_MAX_ORDER || K < 1 || K > N - 3) die("need --order (4.." + std::to_string(OGR_MAX_ORDER) + ") and --depth (1..order-3)");
    int P = a.count("p") ? atoi(A(a, "p").c_str()) : K + 2; int threads = std::min(18, atoi(A(a, "threads", "4").c_str()));
    auto w0 = std::chrono::steady_clock::now();
    std::vector<Pfx> leaf = enumerate_all(N, K); if (leaf.empty()) die("empty space");
    bool kn = true, fitted = false; double gamma = default_gamma(N, kn), npw = atof(A(a, "npw", "0").c_str());
    if (a.count("gamma")) { gamma = atof(A(a, "gamma").c_str()); fitted = true; if (!(std::fabs(gamma) <= 0.5)) die("--gamma must be within [-0.5, 0.5]"); }
    else if (a.count("results") || a.count("src")) { Fit f = do_fit(a, N, K, P, false, leaf.size()); gamma = f.gamma; fitted = true; if (npw <= 0) npw = f.npw; }
    else if (!kn) printf("WARN: no built-in gamma for order %d (using %.2f); pass --gamma or fit from finished results (--results DIR | --src CKPT --manifest M)\n", N, gamma);
    WeightCache wc; wc.N = N; wc.P = P; wc.delta = 2; wc.alpha = 0; wc.gamma = gamma; wc.mode = 0; wc.init_pw(); wc.path = A(a, "weights-cache"); wc.load();
    wc.batch(leaf, threads);
    std::vector<double> w(leaf.size()); double tot = 0, mxl = 0; for (size_t i = 0; i < leaf.size(); ++i) { w[i] = wc.get(leaf[i]); tot += w[i]; mxl = std::max(mxl, w[i]); }
    int parts = atoi(A(a, "parts", "0").c_str()); double rate = atof(A(a, "rate", "0").c_str()), ss = atof(A(a, "stub-sec", "0").c_str());
    if (parts <= 0) {
        if (ss <= 0 || rate <= 0) die("give --parts N, or --stub-sec S with --rate MNODES_PER_SEC (and --npw or --results to know nodes per weight)");
        if (npw <= 0) die("--stub-sec needs nodes per weight: pass --npw X or fit it from finished results (--results DIR | --src CKPT --manifest M)");
        parts = (int)std::ceil(tot * npw / (rate * 1e6 * ss)); printf("estimated total %.4g nodes; %.0f s of work at %.0f Mn/s per part => %d parts\n", tot * npw, ss, rate, parts);
    }
    if (parts < 1) parts = 1; if ((size_t)parts > leaf.size()) { printf("WARN: only %zu stubs at depth %d; reducing parts from %d (use a larger --depth)\n", leaf.size(), K, parts); parts = (int)leaf.size(); }
    auto sl = split_equal(w, std::vector<double>(parts, 1.0)); std::vector<Slice> v; for (auto& s : sl) if (s.j > s.i) v.push_back(s);
    if ((int)v.size() < parts) printf("WARN: %d part(s) would be empty (single stubs heavier than the mean part weight %.4g; heaviest stub %.4g); producing %zu parts. Use a larger --depth.\n", parts - (int)v.size(), tot / parts, mxl, v.size());
    double mn = 1e300, mx = 0; size_t smn = (size_t)-1, smx = 0; for (auto& s : v) { mn = std::min(mn, s.w); mx = std::max(mx, s.w); smn = std::min(smn, s.j - s.i); smx = std::max(smx, s.j - s.i); } double mean = tot / v.size();
    int wd = (int)std::to_string(v.size()).size(); wd = std::max(wd, 4);
    Str out = fmt("# ogr_ranges: order %d, depth %d (%zu stubs), %zu parts, weight proxy P=%d gamma=%g%s, generated %s\n# ranges are [start, end) in DFS order; end=- means open. Consumed by ogr_dist (--ranges FILE / ranges_file) and the search tool.\n", N, K, leaf.size(), v.size(), P, gamma, fitted ? " (fitted/given)" : " (built-in default)", utc_now().c_str());
    out += fmt("# weight per part: min %.6g max %.6g mean %.6g (max/mean %.4f); stubs per part: min %zu max %zu\norder %d\nspace_depth %d\nweight_gamma %g\n", mn, mx, mean, mx / mean, smn, smx, N, K, gamma);
    if (g_profile == 32) out += "profile v3.2\n";   // the stub space itself is the same in both profiles; the tag keeps v3.2 work folders from being mixed with v3.1 ones
    if (P != K + 2) out += fmt("weight_p %d\n", P); if (npw > 0) out += fmt("nodes_per_weight %.6g\n", npw);
    for (size_t k = 0; k < v.size(); ++k) {
        Str nm = fmt("R%0*zu", wd, k + 1); out += fmt("range %s start=%s end=%s stubs=%zu weight=%.6g", nm.c_str(), pfx_str(N, leaf[v[k].i]).c_str(), v[k].j < leaf.size() ? pfx_str(N, leaf[v[k].j]).c_str() : "-", v[k].j - v[k].i, v[k].w);
        if (npw > 0) out += fmt(" est_nodes=%.6g", v[k].w * npw); out += "\n";
    }
    Str of = A(a, "out", fmt("ranges_o%d_d%d_n%zu.txt", N, K, v.size())); if (!write_atomic(of, out)) die("cannot write " + of);
    printf("order %d depth %d: %zu stubs, total weight %.6g (proxy P=%d gamma=%g)\n", N, K, leaf.size(), tot, P, gamma);
    printf("%zu parts: stubs per part min %zu max %zu mean %.1f; weight per part min %.6g max %.6g mean %.6g; weight imbalance max/mean %.4f (min/mean %.4f)\n", v.size(), smn, smx, (double)leaf.size() / v.size(), mn, mx, mean, mx / mean, mn / mean);
    if (npw > 0) printf("est total %.4g nodes (nodes_per_weight %.6g); est per part min %.4g max %.4g\n", tot * npw, npw, mn * npw, mx * npw);
    print_expected((int)v.size(), fitted ? 2 : kn ? 1 : 0, mx / mean);
    printf("wrote %s (%.1f s wall)\n", of.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count());
    wc.save_new(); return 0;
}

static int cmd_fit(const Args& a) {
    int N = atoi(A(a, "order").c_str()), K = atoi(A(a, "depth", "3").c_str()); if (N < 4 || N > OGR_MAX_ORDER) die("need --order (4.." + std::to_string(OGR_MAX_ORDER) + ")");
    int P = a.count("p") ? atoi(A(a, "p").c_str()) : K + 2;
    size_t total = enumerate_all(N, K).size(); Fit f = do_fit(a, N, K, P, a.count("v") > 0, total);
    printf("use with split:  --gamma %.3f --npw %.6g\n", f.gamma, f.npw); return 0;
}

static int real_main(int argc, char** argv);
int main(int argc, char** argv) {
    try { return real_main(argc, argv); }
    catch (const std::exception& e) { fprintf(stderr, "ERROR: internal error: %s\n", e.what()); return 70; }
}
static int real_main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0); low_priority();
    if (argc < 2) {
        printf("usage:\n  ogr_ranges split --order N [--depth K=3] (--parts P | --stub-sec S --rate MNPS) [--gamma G | --results WORKDIR | --src CKPT --manifest M] [--npw X]\n"
               "                   [--p P] [--threads T=4] [--weights-cache FILE] [--out ranges.txt]\n  ogr_ranges fit   --order N [--depth K=3] (--results WORKDIR | --src CKPT --manifest M) [--gammas lo:hi:step] [--v]\n(see README.md)\n"); return 1;
    }
    Str cmd = argv[1]; Args a = parse_args(argc, argv, 2);
    if (a.count("profile")) { const Str pv = A(a, "profile"); if (pv == "v3.2") g_profile = 32; else if (pv != "v3.1") die("--profile must be v3.1 or v3.2"); }
    if (cmd == "split") return cmd_split(a); if (cmd == "fit") return cmd_fit(a);
    fprintf(stderr, "unknown command %s\n", cmd.c_str()); return 1;
}
