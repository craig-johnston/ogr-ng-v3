// ---- round 3: reference variants over the phase-0 panels (pruning part). Included by ph0.cpp. ----
#include "../../../../tools/ogr_verify/ref_engines_v32x.h"
static void xglob(int code, int n) { const bool xnull = ((code / 100000) & 1) != 0; ogr32x::g_xcap = (((code / 1000) % 10) & 1) ? (xnull ? ogr32x::NULLCAP : ogr32x::caps_for(n)) : nullptr; ogr32x::g_xc2 = (((code / 1000) % 10) >> 1) & 1; ogr32x::g_c2span = xnull ? ogr32x::NULLSPAN : ogr32x::C2_SPAN; ogr32x::g_xbox = ((((code / 1000) % 10) >> 2) & 1) ? 3 : 0; if (ogr32x::g_xbox) ogr32x::box_init(n, xnull); }
struct XRes { u64 nodes = 0, found = 0, digest = 0; int first_len = 0; };
static XRes xrun(int n, const std::vector<int>& g, int code) {
    xglob(code, n); auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, (code % 1000) / 4, code & 1);
    check(r.valid(), "xref stub");
    return {r.nodes, r.found, r.solution_digest, r.first_len};
}
// xref n seed pool tag oracle grp...   whole-tree node fractions of reference variants against the v3.2 reference on the stratified panels.
static void xref(int n, u64 seed, int pool, const std::string& tag, int oracle, const std::vector<int>& grps) {
    std::vector<double> hm, hz, ho;
    Stratum S[2];
    S[0].jobs = load_jobs(n, seed, pool, pan_path("mix", n, tag), hm);
    S[1].jobs = load_jobs(n, seed, pool, pan_path("zer", n, tag), hz);
    const size_t H = hm.size();
    const double M = hm[H - 8], Mz = hm[H - 1], N = pool;
    for (auto& st : S) st.J = (int)st.jobs.size();
    S[0].scale = M / (N * S[0].J); S[1].scale = S[1].J ? Mz / (N * S[1].J) : 0;
    for (auto& j : S[0].jobs) j.w = 1.0 / (double)(j.n31 + j.n32);
    for (auto& j : S[1].jobs) j.w = 1.0 / (double)j.n32;
    for (auto& st : S) st.use.assign(st.jobs.size(), 1);
    for (size_t j = 0; j < S[0].jobs.size(); ++j) S[0].use[j] = S[0].jobs[j].n31 > 0;
    std::map<std::vector<int>, int> idx; std::vector<const std::vector<int>*> uniq;
    for (auto& st : S) for (auto& j : st.jobs) if (!idx.count(j.g)) { idx[j.g] = (int)uniq.size(); uniq.push_back(&j.g); }
    g_x32_oracle = oracle;
    std::vector<XRes> base(uniq.size());
    for (size_t i = 0; i < uniq.size(); ++i) base[i] = xrun(n, *uniq[i], 0);
    auto total = [&](const std::vector<XRes>& r) { double t = 0; for (auto& st : S) for (int j = 0; j < st.J; ++j) if (st.use[j]) t += (double)r[idx[st.jobs[j].g]].nodes * st.jobs[j].w * st.scale; return t; };
    const double T0 = total(base);
    {   // the unmodified v3.2 reference must equal the production v3.2 core on the panel draws
        int bad = 0; for (auto& st : S) for (auto& j : st.jobs) if (base[idx[j.g]].nodes != j.n32) ++bad;
        printf("xref n=%d tag=%s: %zu distinct stubs; v3.2 reference == production counts on all draws: %s\n", n, tag.c_str(), uniq.size(), bad ? "NO" : "yes");
        check(!bad, "reference differs from production v3.2");
    }
    printf("%-6s %-26s %9s %9s %10s %10s %10s %8s\n", "grp", "variant", "nodes/v32", "P-only", "d* nodes", "d* reject", "mate rej", "oracle");
    for (int grp : grps) {
        g_x32_stats = X32Stats();
        std::vector<XRes> rr(uniq.size());
        for (size_t i = 0; i < uniq.size(); ++i) {
            rr[i] = xrun(n, *uniq[i], grp);
            check(rr[i].found == base[i].found && rr[i].digest == base[i].digest && rr[i].first_len == base[i].first_len, "solutions differ from v3.2");
        }
        double tp = 0, tp0 = 0;
        for (int j = 0; j < S[0].J; ++j) if (S[0].use[j]) { tp += (double)rr[idx[S[0].jobs[j].g]].nodes * S[0].jobs[j].w; tp0 += (double)base[idx[S[0].jobs[j].g]].nodes * S[0].jobs[j].w; }
        std::string nm = std::string(ogr32x::g1_mode((grp % 1000) / 4) == 1 ? "pos" : ogr32x::g1_mode((grp % 1000) / 4) == 2 ? "pair" : "") + (ogr32x::g1_mode((grp % 1000) / 4) ? (ogr32x::g1_post((grp % 1000) / 4) ? "-post" : "-pre") : "") + (ogr32x::g1_mate((grp % 1000) / 4) ? "+mate" : "") + ((grp & 1) ? "+floors" : "");
        if (grp == 0) nm = "v3.2";
        printf("%-6d %-26s %9.4f %9.4f %10llu %10llu %10llu %8llu\n", grp, nm.c_str(), total(rr) / T0, tp / tp0, g_x32_stats.n_d1, g_x32_stats.rej_d1, g_x32_stats.rej_mate,
               g_x32_stats.oracle_violations);
        if (oracle) printf("       oracle: checks %llu violations %llu kept-and-feasible %llu kept-and-infeasible %llu (of sampled kept nodes)\n", g_x32_stats.oracle_checks, g_x32_stats.oracle_violations, g_x32_stats.oracle_feasible_pass, g_x32_stats.oracle_infeasible_pass);
    }
}
