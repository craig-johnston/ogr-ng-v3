// Phase 0 driver (round 3): re-measure v3.1 / v3.2 on panels that cover the zero-v3.1-work and overhead-only stubs.
// Reuses the cover lab (../../v32/studies/colab.cpp -> intervals/lab.cpp: walk generator, native v31, idle, production v32 arms).
// Gap filled: colab's mkpanel/replay draw only stubs with v3.1 work, in proportion to v3.1 work.
//   mkmix n seed pool count ocount zcount tag
//        fresh pool of walks; counts under v3.1 and v3.2 for every alive stub; writes
//        mix<n><tag>.ids  draws proportional to (n31+n32)/q                       (stratum P uses those with n31>0)
//        zer<n><tag>.ids  draws proportional to n32/q among stubs with n31=0<n32   (stratum Z)
//        ovh<n><tag>.ids  draws proportional to 1/q among stubs with n31=n32=0     (stratum O, overhead only)
//   timemix n seed pool tag reps arm...   rotated timed passes (arms as in colab: v31 idle v32 ...), whole-tree estimates
//   gpuplan n seed pool tag prefix target_nodes max_stubs   per stratum/size-bin GPU manifests + plan csv
//   manifest n seed pool tag out [P|Z|O]  stubs of a panel for the GPU panel runner (id n gaps...)
// Env OGR_PIN = logical CPU to pin the worker to (default 0).
#include "colab_inc.cpp"
#include <algorithm>

static std::string pan_path(const char* kind, int n, const std::string& t) { return std::string(kind) + std::to_string(n) + t + ".ids"; }

struct MixRow { int id, P, D; double q; u64 n31, n32; };

static std::vector<MixRow> read_rows(const std::string& path, std::string* hdr) {
    std::ifstream in(path);
    check(in.good(), "cannot open " + path);
    std::string line; std::getline(in, line);
    *hdr = line;
    std::vector<MixRow> v; MixRow r;
    while (in >> r.id >> r.P >> r.D >> r.q >> r.n31 >> r.n32) v.push_back(r);
    return v;
}

static std::vector<int> pick(const std::vector<double>& wt, int count, std::mt19937_64& rng) {
    std::vector<double> cum(wt.size());
    double t = 0;
    for (size_t i = 0; i < wt.size(); ++i) cum[i] = (t += wt[i]);
    std::uniform_real_distribution<double> U(0, t);
    std::vector<int> out;
    for (int i = 0; i < count; ++i) {
        size_t k = std::upper_bound(cum.begin(), cum.end(), U(rng)) - cum.begin();
        k = std::min(k, wt.size() - 1);
        while (k > 0 && wt[k] == 0) --k;
        out.push_back((int)k);
    }
    return out;
}

static std::map<int, u64> read_counts(const char* path) {
    std::ifstream in(path);
    check(in.good(), std::string("cannot open ") + path);
    std::map<int, u64> m; unsigned long long id, nodes, f, d;
    while (in >> id >> nodes >> f >> d) m[(int)id] = nodes;
    return m;
}

static void walkdump(int n, u64 seed, int pool, const std::string& out) {
    custom(n, DEFAULT_TARGET_LEN[n - 1]); custom32(n, DEFAULT_TARGET_LEN[n - 1]);
    auto ws = walks(n, n - g_off, pool, seed);
    std::ofstream o(out); int c = 0;
    for (auto& w : ws) if (w.alive_at_split) { o << w.walk_id << " " << n; for (int g : w.diffs) o << " " << g; o << "\n"; ++c; }
    printf("walkdump: %d alive stubs of %d walks (split gaps %d)\n", c, pool, n - g_off);
}

static void mkmix(int n, u64 seed, int pool, int count, int ocount, int zcount, const std::string& tag) {
    custom(n, DEFAULT_TARGET_LEN[n - 1]); custom32(n, DEFAULT_TARGET_LEN[n - 1]);
    auto ws = walks(n, n - g_off, pool, seed);
    std::vector<u64> a(pool, 0), b(pool, 0);
    double S31 = 0, S32 = 0, Sz32 = 0, Qall = 0, Q0 = 0, M = 0, Qpos = 0, Qz = 0, Mz = 0;
    int alive = 0, pos31 = 0, z31 = 0, z0 = 0;
    std::vector<double> wm(pool, 0), wo(pool, 0), wz(pool, 0);
    std::map<int, u64> c31, c32;
    if (getenv("COUNTS31") && getenv("COUNTS32")) { c31 = read_counts(getenv("COUNTS31")); c32 = read_counts(getenv("COUNTS32")); }
    for (auto& w : ws) {
        if (!w.alive_at_split) continue;
        ++alive;
        V31StubResultRecord r1{}, r2{};
        if (!c31.empty()) { check(c31.count(w.walk_id) && c32.count(w.walk_id), "missing count"); r1.nodes = c31[w.walk_id]; r2.nodes = c32[w.walk_id]; }
        else {
            Native p; r1 = run(p, n, w.diffs);
            r2 = run32(n, w.diffs);
            check(same(r1, r2, n), "v31 and v32 disagree on solutions");
        }
        a[w.walk_id] = r1.nodes; b[w.walk_id] = r2.nodes;
        double iq = 1.0 / w.q_mix;
        Qall += iq; S31 += r1.nodes * iq; S32 += r2.nodes * iq;
        if (r1.nodes > 0) { ++pos31; Qpos += iq; }
        else if (r2.nodes > 0) { ++z31; Qz += iq; Sz32 += r2.nodes * iq; wz[w.walk_id] = r2.nodes * iq; Mz += r2.nodes * iq; }
        else { ++z0; Q0 += iq; wo[w.walk_id] = iq; }
        double m = (double)(r1.nodes + r2.nodes) * iq;
        wm[w.walk_id] = m; M += m;
    }
    std::mt19937_64 rng(seed ^ 0xA11CE5EEDULL);
    auto dm = pick(wm, count, rng);
    auto dO = Q0 > 0 ? pick(wo, ocount, rng) : std::vector<int>();
    auto dZ = Qz > 0 ? pick(wz, zcount, rng) : std::vector<int>();
    auto dump = [&](const std::string& path, const std::vector<int>& d) {
        std::ofstream out(path);
        out << "# seed " << seed << " pool " << pool << " alive " << alive << " count " << d.size() << " M " << std::setprecision(17) << M
            << " Qpos " << Qpos << " Qz " << Qz << " Q0 " << Q0 << " Qall " << Qall << " S31 " << S31 << " S32 " << S32 << " Mz " << Mz << "\n";
        for (int id : d) out << id << ' ' << ws[id].P << ' ' << ws[id].d32 << ' ' << ws[id].q_mix << ' ' << a[id] << ' ' << b[id] << "\n";
    };
    dump(pan_path("mix", n, tag), dm); dump(pan_path("ovh", n, tag), dO); dump(pan_path("zer", n, tag), dZ);
    std::set<int> dist(dm.begin(), dm.end());
    printf("mkmix n=%d seed=%llx pool=%d split_gaps=%d alive=%d\n", n, (unsigned long long)seed, pool, n - g_off, alive);
    printf("  stubs: v31>0 %d, v31=0 & v32>0 %d, both zero (overhead-only) %d\n", pos31, z31, z0);
    printf("  tree stub count estimate (sum 1/q / pool): all alive %.4g, v31>0 %.4g, v31=0&v32>0 %.4g, overhead-only %.4g (%.2f%% of alive)\n",
           Qall / pool, Qpos / pool, Qz / pool, Q0 / pool, 100 * Q0 / Qall);
    printf("  weighted work: v31 %.4g v32 %.4g placements below the split; v32/v31 = %.4f; share of v32 work in v31=0 stubs = %.3f%%\n",
           S31 / pool, S32 / pool, S32 / S31, 100 * Sz32 / S32);
    printf("  panels: mix %d draws (%zu distinct), zero-v31 %zu draws, overhead %zu draws\n", count, dist.size(), dZ.size(), dO.size());
}

struct Job { std::vector<int> g; u64 n31, n32; double w; };

static std::vector<Job> load_jobs(int n, u64 seed, int pool, const std::string& path, std::vector<double>& hdr) {
    custom(n, DEFAULT_TARGET_LEN[n - 1]); custom32(n, DEFAULT_TARGET_LEN[n - 1]);
    auto ws = walks(n, n - g_off, pool, seed);
    std::string h;
    auto rows = read_rows(path, &h);
    std::istringstream is(h); std::string tok; hdr.clear();
    while (is >> tok) { char* e; double v = strtod(tok.c_str(), &e); if (*e == 0 && tok != "#") hdr.push_back(v); }
    std::vector<Job> jobs;
    for (auto& r : rows) {
        auto& w = ws[r.id];
        check(w.alive_at_split && w.P == r.P && w.d32 == r.D && std::abs(w.q_mix / r.q - 1) < 1e-10, "panel replay " + path);
        jobs.push_back({w.diffs, r.n31, r.n32, 0.0});
    }
    return jobs;
}

static double med(std::vector<double> v) { std::sort(v.begin(), v.end()); size_t k = v.size(); return .5 * (v[(k - 1) / 2] + v[k / 2]); }

struct Stratum {
    std::vector<Job> jobs; std::vector<char> use; double scale = 0; int J = 0;
    std::vector<std::vector<u64>> nd; std::vector<std::vector<std::vector<double>>> tm; std::vector<std::vector<double>> tmed;
};

static void timemix(int n, u64 seed, int pool, const std::string& tag, int reps) {
    std::vector<double> hm, hz, ho;
    Stratum S[3];  // 0 = P (v31>0, from the mix panel), 1 = Z (v31=0<v32), 2 = O (overhead-only)
    S[0].jobs = load_jobs(n, seed, pool, pan_path("mix", n, tag), hm);
    S[1].jobs = load_jobs(n, seed, pool, pan_path("zer", n, tag), hz);
    S[2].jobs = load_jobs(n, seed, pool, pan_path("ovh", n, tag), ho);
    check(hm.size() >= 12, "mix header");
    // numeric header tokens: seed pool alive count M Qpos Qz Q0 Qall S31 S32 Mz
    const size_t H = hm.size();
    const double M = hm[H - 8], Qpos = hm[H - 7], Qz = hm[H - 6], Q0 = hm[H - 5], Mz = hm[H - 1], N = pool;
    const int A = (int)arms.size();
    for (auto& st : S) st.J = (int)st.jobs.size();
    S[0].scale = M / (N * S[0].J); S[1].scale = S[1].J ? Mz / (N * S[1].J) : 0; S[2].scale = S[2].J ? Q0 / (N * S[2].J) : 0;
    for (auto& j : S[0].jobs) j.w = 1.0 / (double)(j.n31 + j.n32);
    for (auto& j : S[1].jobs) j.w = 1.0 / (double)j.n32;
    for (auto& j : S[2].jobs) j.w = 1.0;
    for (auto& st : S) st.use.assign(st.jobs.size(), 1);
    int nP = 0;
    for (size_t j = 0; j < S[0].jobs.size(); ++j) { S[0].use[j] = S[0].jobs[j].n31 > 0; nP += S[0].use[j]; }
    printf("timemix n=%d tag=%s arms=%d reps=%d pin=%s; draws: mix %d (P used %d), zero-v31 %d, overhead %d\n", n, tag.c_str(), A, reps,
           getenv("OGR_PIN") ? getenv("OGR_PIN") : "0", S[0].J, nP, S[1].J, S[2].J);
    for (auto& st : S) {
        st.nd.assign(A, std::vector<u64>(st.J));
        st.tm.assign(A, std::vector<std::vector<double>>(st.J, std::vector<double>(reps)));
        for (int ai = 0; ai < A; ++ai) for (int j = 0; j < st.J; ++j) {
            auto r = solve_arm<true>(ai, n, st.jobs[j].g); st.nd[ai][j] = r.nodes;
            if (arms[ai].name == "v31") check(r.nodes == st.jobs[j].n31, "archived n31");
            if (arms[ai].name == "v32") check(r.nodes == st.jobs[j].n32, "archived n32");
        }
    }
    for (int pass = 0; pass < reps; ++pass) for (int i = 0; i < A; ++i) {
        int ai = (i + pass) % A;
        for (auto& st : S) for (int j = 0; j < st.J; ++j) {
            auto t0 = Clock::now(); auto r = solve_arm<false>(ai, n, st.jobs[j].g);
            st.tm[ai][j][pass] = std::chrono::duration<double, std::nano>(Clock::now() - t0).count();
            check(r.nodes == st.nd[ai][j], "timed nodes");
        }
    }
    for (auto& st : S) { st.tmed.assign(A, std::vector<double>(st.J)); for (int ai = 0; ai < A; ++ai) for (int j = 0; j < st.J; ++j) st.tmed[ai][j] = med(st.tm[ai][j]); }
    auto total = [&](int ai, int s, int pass) {  // seconds of one core for the stratum (pass < 0: medians)
        double T = 0; auto& st = S[s];
        for (int j = 0; j < st.J; ++j) if (st.use[j]) T += (pass < 0 ? st.tmed[ai][j] : st.tm[ai][j][pass]) * st.jobs[j].w;
        return T * st.scale * 1e-9;
    };
    auto nodes_tot = [&](int ai, int s) {
        double T = 0; auto& st = S[s];
        for (int j = 0; j < st.J; ++j) if (st.use[j]) T += (double)st.nd[ai][j] * st.jobs[j].w;
        return T * st.scale;
    };
    double T0[3], N0[3];
    for (int s = 0; s < 3; ++s) { T0[s] = total(0, s, -1); N0[s] = nodes_tot(0, s); }
    const double T0all = T0[0] + T0[1] + T0[2];
    printf("v31 whole tree below the split (importance estimate): P %.4g s, Z %.4g s, O %.4g s (one core); placements P %.4g Z %.4g\n", T0[0], T0[1], T0[2], N0[0], N0[1]);
    printf("v31 time shares: P %.3f%% Z %.3f%% O %.3f%%\n", 100 * T0[0] / T0all, 100 * T0[1] / T0all, 100 * T0[2] / T0all);
    printf("%-8s %9s %9s | %9s %8s %11s | %9s %8s %8s | %9s %9s %9s\n", "arm", "nodes/v31", "nodesP/31", "time/v31", "se", "pass-range", "P-only", "Z-share", "O-share", "ns/node P", "ns/node Z", "ns/stub O");
    for (int ai = 0; ai < A; ++ai) {
        double T[3], Nn[3];
        for (int s = 0; s < 3; ++s) { T[s] = total(ai, s, -1); Nn[s] = nodes_tot(ai, s); }
        const double Tall = T[0] + T[1] + T[2], R = Tall / T0all;
        double lo = 1e300, hi = 0;
        for (int p = 0; p < reps; ++p) {
            double x = 0, y = 0; for (int s = 0; s < 3; ++s) { x += total(ai, s, p); y += total(0, s, p); }
            lo = std::min(lo, x / y); hi = std::max(hi, x / y);
        }
        double var = 0;
        for (int s = 0; s < 3; ++s) {
            auto& st = S[s]; if (st.J < 2) continue;
            std::vector<double> x(st.J, 0); double m = 0;
            for (int j = 0; j < st.J; ++j) { if (st.use[j]) x[j] = (st.tmed[ai][j] - R * st.tmed[0][j]) * st.jobs[j].w * st.scale * 1e-9; m += x[j]; }
            m /= st.J; double q = 0; for (double v : x) q += (v - m) * (v - m);
            var += q * st.J / (st.J - 1);
        }
        const double se = std::sqrt(var) / T0all;
        const double nall = (Nn[0] + Nn[1]) / (N0[0] + N0[1]);
        printf("%-8s %9.4f %9.4f | %9.4f %8.4f %5.3f-%5.3f | %9.4f %7.3f%% %7.3f%% | %9.3f %9.3f %9.1f\n", arms[ai].name.c_str(), nall, Nn[0] / N0[0], R, se, lo, hi,
               T[0] / T0[0], 100 * T[1] / Tall, 100 * T[2] / Tall, Nn[0] > 0 ? T[0] / Nn[0] * 1e9 : 0, Nn[1] > 0 ? T[1] / Nn[1] * 1e9 : 0,
               S[2].J ? T[2] / S[2].scale * 1e9 / S[2].J : 0.0);
    }
    for (const char* refname : {"v32", "x0"}) {
    int r32 = -1;
    for (int ai = 0; ai < A; ++ai) if (arms[ai].name == refname) r32 = ai;
    if (r32 >= 0) {
        double Tr[3], Nr[3];
        for (int s = 0; s < 3; ++s) { Tr[s] = total(r32, s, -1); Nr[s] = nodes_tot(r32, s); }
        const double Trall = Tr[0] + Tr[1] + Tr[2], Nrall = Nr[0] + Nr[1];
        printf("three parts against %s (pruning = nodes fraction; rate = per-node speed ratio incl. overhead strata; time = whole-tree wall fraction):\n", refname);
        printf("%-8s %9s %9s %9s %8s %11s | %9s %9s\n", "arm", "pruning", "rate", "time", "se", "pass-range", "P-only t", "needed rate for -1%");
        for (int ai = 0; ai < A; ++ai) {
            double T[3], Nn[3];
            for (int s = 0; s < 3; ++s) { T[s] = total(ai, s, -1); Nn[s] = nodes_tot(ai, s); }
            const double Tall = T[0] + T[1] + T[2], R = Tall / Trall, pr = (Nn[0] + Nn[1]) / Nrall;
            double lo = 1e300, hi = 0;
            for (int p = 0; p < reps; ++p) { double x = 0, y = 0; for (int s = 0; s < 3; ++s) { x += total(ai, s, p); y += total(r32, s, p); } lo = std::min(lo, x / y); hi = std::max(hi, x / y); }
            double var = 0;
            for (int s = 0; s < 3; ++s) {
                auto& st = S[s]; if (st.J < 2) continue;
                std::vector<double> x(st.J, 0); double m = 0;
                for (int j = 0; j < st.J; ++j) { if (st.use[j]) x[j] = (st.tmed[ai][j] - R * st.tmed[r32][j]) * st.jobs[j].w * st.scale * 1e-9; m += x[j]; }
                m /= st.J; double q = 0; for (double v : x) q += (v - m) * (v - m);
                var += q * st.J / (st.J - 1);
            }
            printf("%-8s %9.4f %9.4f %9.4f %8.4f %5.3f-%5.3f | %9.4f %9.4f\n", arms[ai].name.c_str(), pr, pr / R, R, std::sqrt(var) / Trall, lo, hi, T[0] / Tr[0], pr / 0.99);
        }
    }
    }
    printf("stubs in the tree (estimate): v31>0 %.4g, v31=0&v32>0 %.4g, overhead-only %.4g\n", Qpos / N, Qz / N, Q0 / N);
    std::ofstream cs("timemix_" + std::to_string(n) + "_" + tag + ".csv");
    cs << "stratum,draw,n31,n32"; for (auto& a : arms) cs << ",t_" << a.name; cs << "\n";
    for (int s = 0; s < 3; ++s) for (int j = 0; j < S[s].J; ++j) { cs << s << ',' << j << ',' << S[s].jobs[j].n31 << ',' << S[s].jobs[j].n32; for (int ai = 0; ai < A; ++ai) cs << ',' << S[s].tmed[ai][j]; cs << "\n"; }
}


// gpuplan n seed pool tag prefix target_nodes max_stubs : per stratum and half-decade size bin, one manifest (the bin's draws repeated r times so that
// the batch has about target_nodes placements, at most max_stubs stubs) + prefix_plan.csv for the estimator (see gpu_est.js).
static void gpuplan(int n, u64 seed, int pool, const std::string& tag, const std::string& prefix, double target, double maxstubs) {
    std::vector<double> hm, hz, ho;
    auto P = load_jobs(n, seed, pool, pan_path("mix", n, tag), hm);
    auto Z = load_jobs(n, seed, pool, pan_path("zer", n, tag), hz);
    auto O = load_jobs(n, seed, pool, pan_path("ovh", n, tag), ho);
    const size_t H = hm.size();
    const double M = hm[H - 8], Q0 = hm[H - 5], Mz = hm[H - 1], N = pool;
    std::ofstream plan(prefix + "_plan.csv");
    plan << "manifest,stratum,bin,c,r,summ,nw31,nw32,n31,n32,scale\n" << std::setprecision(17);
    auto emit = [&](const char* sname, std::vector<Job>& jobs, int which, double scale) {
        std::map<int, std::vector<int>> bins;
        for (size_t j = 0; j < jobs.size(); ++j) {
            auto& x = jobs[j];
            if (which == 0 && x.n31 == 0) continue;
            double m = which == 0 ? (double)(x.n31 + x.n32) : which == 1 ? (double)x.n32 : 1.0;
            bins[which == 2 ? 0 : (int)std::floor(2 * std::log10(m))].push_back((int)j);
        }
        for (auto& [b, v] : bins) {
            double summ = 0, nw31 = 0, nw32 = 0, n31 = 0, n32 = 0;
            for (int j : v) {
                auto& x = jobs[j];
                double m = which == 0 ? (double)(x.n31 + x.n32) : which == 1 ? (double)x.n32 : 1.0;
                summ += m; nw31 += (double)x.n31 / m; nw32 += (double)x.n32 / m; n31 += x.n31; n32 += x.n32;
            }
            double per_copy = std::max(1.0, std::max(n31, n32));
            int r = (int)std::max(1.0, std::min(std::ceil(target / per_copy), std::floor(maxstubs / v.size())));
            std::string name = prefix + "_" + sname + std::to_string(b) + ".txt";
            std::ofstream out(name);
            int id = 0;
            for (int rep = 0; rep < r; ++rep) for (int j : v) { out << id++ << ' ' << n; for (int g : jobs[j].g) out << ' ' << g; out << '\n'; }
            plan << name << ',' << sname << ',' << b << ',' << v.size() << ',' << r << ',' << summ << ',' << nw31 << ',' << nw32 << ',' << n31 << ',' << n32 << ',' << scale << '\n';
        }
    };
    emit("P", P, 0, M / (N * P.size()));
    emit("Z", Z, 1, Z.empty() ? 0 : Mz / (N * Z.size()));
    emit("O", O, 2, O.empty() ? 0 : Q0 / (N * O.size()));
    printf("wrote %s_plan.csv\n", prefix.c_str());
}

#include "xref_part.inc"

#include "xarms_part.inc"

#include "xtests_part.inc"

static void manifest(int n, u64 seed, int pool, const std::string& tag, const std::string& outp, const std::string& which) {
    std::vector<double> h;
    auto J = load_jobs(n, seed, pool, pan_path(which == "Z" ? "zer" : which == "O" ? "ovh" : "mix", n, tag), h);
    std::ofstream out(outp);
    int id = 0;
    for (auto& j : J) { if (which == "P" && j.n31 == 0) continue; out << id++ << ' ' << n; for (int g : j.g) out << ' ' << g; out << '\n'; }
    printf("wrote %d stubs\n", id);
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    bool normal = argc > 1 && std::string(argv[argc - 1]) == "--normal";
    if (normal) --argc;
    init(normal);
    init32();
    if (const char* p = getenv("OGR_PIN")) check(SetThreadAffinityMask(GetCurrentThread(), 1ULL << atoi(p)) != 0, "pin");
    check(argc > 1, "mode");
    std::string mode = argv[1];
    if (mode == "mkmix" && argc >= 9) mkmix(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), atoi(argv[5]), atoi(argv[6]), atoi(argv[7]), argv[8]);
    else if (mode == "timemix" && argc >= 8) {
        for (int i = 7; i < argc; ++i) { Arm xa; if (parse_xarm(argv[i], xa)) arms.push_back(xa); else arms.push_back(parse_arm(argv[i])); }
        check(arms[0].name == "v31", "first arm must be v31");
        timemix(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]));
    } else if (mode == "manifest" && argc >= 7) manifest(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], argv[6], argc > 7 ? argv[7] : "P");
    else if (mode == "xref" && argc >= 8) { std::vector<int> g; for (int i = 7; i < argc; ++i) g.push_back(atoi(argv[i])); xref(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]), g); }
    else if (mode == "xeq" && argc >= 7) { for (int i = 6; i < argc; ++i) { Arm xa; check(parse_xarm(argv[i], xa), "x arm"); arms.push_back(xa); } xeq(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5]); }
    else if (mode == "xsmall" && argc >= 6) { for (int i = 5; i < argc; ++i) { Arm xa; check(parse_xarm(argv[i], xa), "x arm"); arms.push_back(xa); } xsmall(atoi(argv[2]), atoi(argv[3]), atoi(argv[4])); }
    else if (mode == "xwit" && argc >= 4) { for (int i = 3; i < argc; ++i) { Arm xa; check(parse_xarm(argv[i], xa), "x arm"); arms.push_back(xa); } xwit(atoi(argv[2])); }
    else if (mode == "xrefm" && argc >= 6) xrefm(atoi(argv[2]), argv[3], atoi(argv[4]), argv[5]);
    else if (mode == "xinv" && argc >= 8) { for (int i = 7; i < argc; ++i) { Arm xa; check(parse_xarm(argv[i], xa), "x arm"); arms.push_back(xa); } xinv(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6])); }
    else if (mode == "xresume" && argc >= 9) { for (int i = 8; i < argc; ++i) { Arm xa; check(parse_xarm(argv[i], xa), "x arm"); arms.push_back(xa); } xresume(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]), atoi(argv[7])); }
    else if (mode == "x3count" && argc >= 6) x3count(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5]);
    else if (mode == "xneg" && argc >= 4) xneg(atoi(argv[2]), atoi(argv[3]));
    else if (mode == "xneg2" && argc >= 5) xneg2(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]));
    else if (mode == "xneg5" && argc >= 5) xneg5(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]));
    else if (mode == "xholes" && argc >= 3) xholes(atoi(argv[2]));
    else if (mode == "xgate" && argc >= 3) xgate(atoll(argv[2]));
    else if (mode == "walkdump" && argc >= 6) walkdump(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5]);
    else if (mode == "gpuplan" && argc >= 9) gpuplan(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], argv[6], atof(argv[7]), atof(argv[8]));
    else check(false, "ph0 gpuplan n seed pool tag prefix target maxstubs | mkmix n seed pool count ocount zcount tag | timemix n seed pool tag reps arm... | manifest n seed pool tag out [P|Z|O]");
}
