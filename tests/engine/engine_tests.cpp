// CPU engine tests: golden/selftest node counts, stub-invariant node counting, suspend/resume exactness.
//   engine_tests golden [cache]                          frozen golden-20 / OGR-30 node counts
//   engine_tests manifest <file> <expect_nodes> [cache]  raw node total of a stub manifest (e.g. the 32 selftests)
//   engine_tests counts <order> [threads] [cache] [--empty] [--light] [--only3 [--expect N]]   node totals must not depend on the cut: proof over several cuts
//       --empty: also run the uninterrupted root search; --light: fewer full passes; --only3: K=3 + one mixed cut only
//   engine_tests resume <order> <K> [threads] [cache]    random suspend/resume chains vs. uninterrupted runs
//   engine_tests gen <order> <K> <out>                   write the depth-K stub manifest
//   engine_tests probex <order> [seed] [nstubs] [threads] [--whole [--expect N]]   per-stub nodes and carried prefix nodes (engine and host replay) vs an independent
//       brute-force walk on random mixed-depth cuts (orders 12-14; --whole also compares the whole-tree total)
//   engine_tests probefail <order>                       a prefix that fails validation must be reported (prefix_nodes returns false), not ignored
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
static inline void ogr_test_lower_thread_priority() { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); }
static inline void ogr_test_lower_process_priority() { SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS); }
#else
#include <sys/resource.h>
#include <unistd.h>
static inline void ogr_test_lower_thread_priority() {}
static inline void ogr_test_lower_process_priority() { setpriority(PRIO_PROCESS, 0, 10); }
#endif
#include "../../src/cpu/engine.h"
#include "../../src/gpu/host_count.h"
#include "../../tools/ogr_verify/ref_engine.h"
#include "golden.h"
#include <fstream>
#include <sstream>
#include <thread>
#include <mutex>
#include <random>
#include <map>
#include <set>
#include <unordered_set>
#include <functional>

using namespace ogr_cpu_engine;
using Prefix = std::vector<int>;

static std::string g_cache;         // table cache directory (empty: $OGR_CACHE_DIR or ./cache next to the executable)
static std::string g_choose16;      // optional seed file, used only when the cache has to be built
static int g_threads = 4;
static int g_fail = 0;

static void check(bool ok, const char* what) {
    if (!ok) { ++g_fail; printf("  FAIL: %s\n", what); }
}

static bool init_engine(ChampionEngine& eng, int order) {
    std::string err;
    if (!eng.init_cached(16, &err, g_cache, g_choose16)) { fprintf(stderr, "engine init failed: %s\n", err.c_str()); return false; }
    if (order > 0) eng.set_order(order);
    if (order > 0 && order < ogr_spec::MIN_CANON_MARKS) {
        if (!eng.build_custom_order(order, ogr_spec::PROVEN_OGR_LB[order - 1], &err)) {
            fprintf(stderr, "custom order %d failed: %s\n", order, err.c_str());
            return false;
        }
    }
    return true;
}

struct Totals {
    u64 nodes = 0, found = 0, digest = 0;
    int first_len = 0;
    void add(const StubResultRecord& r) {
        nodes += r.nodes; found += r.found; digest ^= r.solution_digest;
        if (r.found && (first_len == 0 || r.first_len < first_len)) first_len = r.first_len;
    }
    bool same_result(const Totals& o) const { return found == o.found && digest == o.digest && first_len == o.first_len; }
};

static std::vector<StubResultRecord> run_all(const ChampionEngine& eng, int order, const std::vector<Prefix>& ps,
                                                bool stop_first = false, bool count_prefix = false) {
    std::vector<StubResultRecord> out(ps.size());
    std::atomic<size_t> next{0};
    auto work = [&]() {
        ogr_test_lower_thread_priority();
        for (;;) {
            size_t i = next.fetch_add(1);
            if (i >= ps.size()) break;
            StubWorkunit wu{};
            wu.stub_id = i; wu.nMarks = order; wu.diffs = ps[i]; wu.allow_custom_order = true; wu.stop_on_first = stop_first; wu.count_prefix = count_prefix;
            out[i] = eng.run_stub(wu);
        }
    };
    std::vector<std::thread> pool;
    for (int t = 0; t < g_threads; ++t) pool.emplace_back(work);
    for (auto& t : pool) t.join();
    return out;
}

struct Space {
    int N, L;
    const ChampionEngine& eng;
    void children(const Prefix& p, std::vector<Prefix>& out) const {
        std::vector<int> marks{0};
        for (int d : p) marks.push_back(marks.back() + d);
        std::vector<char> used(2048, 0);
        for (size_t i = 0; i < marks.size(); ++i)
            for (size_t j = 0; j < i; ++j) used[marks[i] - marks[j]] = 1;
        const int depth = (int)p.size();
        const int rem = N - 1 - (depth + 1);
        const int maxd = L - ogr_spec::PROVEN_OGR_LB[rem] - marks.back();
        for (int d = 1; d <= maxd; ++d) {
            const int nm = marks.back() + d;
            bool ok = true;
            for (int m : marks) if (used[nm - m]) { ok = false; break; }
            if (!ok) continue;
            Prefix c = p; c.push_back(d);
            out.push_back(std::move(c));
        }
    }
    std::vector<Prefix> uniform(int K, const Prefix& root = {}) const {
        std::vector<Prefix> cur{root};
        while ((int)cur[0].size() < K && !cur.empty()) {
            std::vector<Prefix> nxt;
            for (auto& p : cur) children(p, nxt);
            cur.swap(nxt);
            if (cur.empty()) break;
        }
        return cur;
    }
    // Random mixed-depth cut of the subtree under `root`: each node stops with probability stop_pct(depth).
    std::vector<Prefix> mixed(unsigned seed, int kmin, int kmax, const Prefix& root = {}) const {
        std::mt19937 rng(seed);
        std::vector<Prefix> out;
        std::function<void(const Prefix&)> rec = [&](const Prefix& p) {
            const int j = (int)p.size();
            if (j >= kmax || (j >= kmin && (rng() % 100) < 45)) { out.push_back(p); return; }
            std::vector<Prefix> ch;
            children(p, ch);
            for (auto& c : ch) rec(c);
        };
        rec(root);
        return out;
    }
    std::vector<Prefix> expand(const std::vector<Prefix>& base, int K) const {
        std::vector<Prefix> out;
        for (auto& b : base) { auto u = uniform(K, b); out.insert(out.end(), u.begin(), u.end()); }
        return out;
    }
    std::vector<Prefix> expand_mixed(const std::vector<Prefix>& base, unsigned seed, int kmin, int kmax) const {
        std::vector<Prefix> out;
        for (auto& b : base) { auto u = mixed(seed++, std::max(kmin, (int)b.size()), kmax, b); out.insert(out.end(), u.begin(), u.end()); }
        return out;
    }
};

static std::string fmt_prefix(int N, const Prefix& p) {
    std::string s = std::to_string(N) + "/";
    for (size_t i = 0; i < p.size(); ++i) { if (i) s += "-"; s += std::to_string(p[i]); }
    return s;
}

struct PartResult { u64 raw, extra, canon; Totals t; size_t stubs; };

// Independent oracle for the carried prefix nodes of a set of disjoint stubs: the number of distinct counted prefixes (lengths 2..k) at and above the stubs
// (the placements that no stub searches), computed from the parent probes. For a cut without dead ends this equals the sum of the prefix nodes the stubs carry.
static u64 distinct_counted_prefixes(const ChampionEngine& eng, int N, const std::vector<Prefix>& ps) {
    std::set<Prefix> seen;
    u64 n = 0;
    for (const auto& p : ps) {
        for (size_t len = p.size(); len >= 2; --len) {
            Prefix pre(p.begin(), p.begin() + (long)len);
            if (!seen.insert(pre).second) break;
            Prefix par(p.begin(), p.begin() + (long)len - 1);
            std::vector<u8> c;
            eng.counted_children(N, par, c, true);
            long long m = 0;
            for (int x : pre) m += x;
            if (m >= 0 && m < 1024 && c[(size_t)m]) ++n;
        }
    }
    return n;
}

static PartResult eval_partition(const ChampionEngine& eng, int N, const char* name, const std::vector<Prefix>& ps) {
    auto recs = run_all(eng, N, ps, false, true);
    PartResult r{};
    r.stubs = ps.size();
    u64 psum = 0;
    for (auto& x : recs) { check(x.status == StubStatus::Ok, "stub status"); r.t.add(x); psum += x.prefix_nodes; }
    r.canon = r.t.nodes;                  // the nodes of the stubs include the carried prefix nodes: this is the total
    r.extra = psum;
    r.raw = r.canon - psum;
    const u64 oracle = distinct_counted_prefixes(eng, N, ps);
    check(psum == oracle, "carried prefix nodes != distinct counted prefixes at and above the stubs");
    size_t host_bad = 0;
    for (size_t i = 0; i < ps.size(); ++i) {
        u64 hn = 0;
        if (!host_count::prefix_nodes(eng.spec(), N, ps[i], true, hn) || hn != recs[i].prefix_nodes) ++host_bad;
    }
    check(host_bad == 0, "host-side (CUDA path) prefix nodes differ from the CPU engine");
    printf("  %-14s stubs=%-8zu below-stub=%-16llu carried=%-9llu total=%-16llu found=%llu first_len=%d digest=0x%016llX\n",
           name, r.stubs, (unsigned long long)r.raw, (unsigned long long)r.extra, (unsigned long long)r.canon,
           (unsigned long long)r.t.found, r.t.first_len, (unsigned long long)r.t.digest);
    return r;
}

static bool g_light = false, g_only3 = false, g_whole = false;
static u64 g_expect = 0;

static int cmd_counts(int N, bool with_empty) {
    ChampionEngine eng;
    if (!init_engine(eng, N)) return 2;
    Space sp{N, eng.spec().target_len[N], eng};
    printf("order %d (L=%d), threads=%d\n", N, sp.L, g_threads);
    std::vector<std::pair<std::string, std::vector<Prefix>>> parts;
    if (g_only3) {   // the biggest orders: two full passes (K=3 and a mixed cut)
        parts.push_back({"K=3", sp.uniform(3)});
        parts.push_back({"mixed(1..3)c", sp.mixed(42, 1, 3)});
    } else if (g_light) {   // few full passes for the big orders
        for (int K : {1, 3}) parts.push_back({"K=" + std::to_string(K), sp.uniform(K)});
        parts.push_back({"mixed(1..3)c", sp.mixed(42, 1, 3)});
    } else {
        for (int K = 1; K <= 4; ++K) parts.push_back({"K=" + std::to_string(K), sp.uniform(K)});
        parts.push_back({"mixed(1..4)a", sp.mixed(1, 1, 4)});
        parts.push_back({"mixed(2..5)b", sp.mixed(7, 2, 5)});
        parts.push_back({"mixed(1..3)c", sp.mixed(42, 1, 3)});
    }
    std::vector<PartResult> res;
    for (auto& p : parts) res.push_back(eval_partition(eng, N, p.first.c_str(), p.second));
    for (size_t i = 1; i < res.size(); ++i) {
        check(res[i].canon == res[0].canon, "node total differs between cuts");
        check(res[i].t.same_result(res[0].t), "found/first_len/digest differ between cuts");
    }
    if (g_expect) check(res[0].canon == g_expect, "node total != expected reference value");
    bool below_differs = false;
    for (size_t i = 1; i < res.size(); ++i) below_differs |= res[i].raw != res[0].raw;
    printf("  nodes below the stubs %s across cuts; node totals %s\n", below_differs ? "differ" : "equal",
           g_fail ? "MISMATCH" : "identical");

    if (with_empty) {
        std::vector<Prefix> root{Prefix{}};
        auto rr = run_all(eng, N, root);
        std::vector<u8> c0;
        eng.counted_children(N, {}, c0);
        u64 lvl1 = 0;
        for (auto b : c0) lvl1 += b;
        printf("  uninterrupted search from the root: nodes=%llu, depth-1 placements counted=%llu, total(K=1)+depth1=%llu\n",
               (unsigned long long)rr[0].nodes, (unsigned long long)lvl1, (unsigned long long)(res[0].canon + lvl1));
        check(rr[0].nodes == res[0].canon + lvl1, "uninterrupted root search != total + depth-1 placements");
        check(rr[0].found == res[0].t.found && rr[0].solution_digest == res[0].t.digest, "root search result differs");
    }

    if (g_only3) { printf("%s order %d\n", g_fail ? "FAILED" : "PASS counts", N); return g_fail ? 1 : 0; }
    // Partial sets: a subset of the K=2 stubs, re-expressed at finer cuts of the same union.
    auto k2 = sp.uniform(2);
    std::vector<Prefix> sub;
    for (size_t i = 0; i < k2.size(); ++i) if (i % 3 == 1) sub.push_back(k2[i]);
    printf("  partial set: %zu of %zu K=2 stubs\n", sub.size(), k2.size());
    auto pa = eval_partition(eng, N, "subset K=2", sub);
    auto pb = eval_partition(eng, N, "subset ->K=3", sp.expand(sub, 3));
    check(pa.canon == pb.canon, "partial-set node totals differ");
    check(pa.t.same_result(pb.t), "partial-set results differ");
    if (!g_light) {
        auto pc = eval_partition(eng, N, "subset ->K=4", sp.expand(sub, 4));
        auto pd = eval_partition(eng, N, "subset ->mixed", sp.expand_mixed(sub, 5, 3, 5));
        check(pa.canon == pc.canon && pa.canon == pd.canon, "partial-set node totals differ");
        check(pa.t.same_result(pc.t) && pa.t.same_result(pd.t), "partial-set results differ");
    }
    printf("%s order %d\n", g_fail ? "FAILED" : "PASS counts", N);
    return g_fail ? 1 : 0;
}

static bool parse_spec(const std::string& s, int& N, Prefix& d) {
    size_t sl = s.find('/');
    if (sl == std::string::npos) return false;
    N = atoi(s.substr(0, sl).c_str());
    d.clear();
    std::string rest = s.substr(sl + 1);
    size_t p = 0;
    while (p < rest.size()) {
        size_t q = rest.find('-', p);
        std::string t = q == std::string::npos ? rest.substr(p) : rest.substr(p, q - p);
        if (!t.empty()) d.push_back(atoi(t.c_str()));
        if (q == std::string::npos) break;
        p = q + 1;
    }
    return true;
}

static int cmd_golden(bool emit) {
    ChampionEngine eng;
    if (!init_engine(eng, 0)) return 2;
    u64 sum20 = 0, sum30 = 0, sum20_ref = 0, sum30_ref = 0;
    auto run = [&](const ogr_spec::GoldenConsensusVector& g, u64& sum, u64& sum31) {
        StubWorkunit wu{};
        wu.nMarks = g.marks; wu.diffs.assign(g.diffs, g.diffs + g.length);
        auto r = eng.run_stub(wu);
        std::vector<int> d(g.diffs, g.diffs + g.length);
        auto ref = solve_cpu_leafbatch(eng.spec(), g.marks, d);
        auto refw = solve_cpu_leafbatch_window(eng.spec(), g.marks, d);
        sum += r.nodes; sum31 += refw.nodes;
        bool ok = r.valid() && ref.valid() && r.nodes == ref.nodes && r.found == ref.found && r.first_len == ref.first_len && r.solution_digest == ref.solution_digest;
        ok = ok && r.found == refw.found && r.first_len == refw.first_len && r.solution_digest == refw.solution_digest && r.found == g.expected_found;
        if (!emit) ok = ok && r.nodes == golden::NODES[g.id - 1];
        if (emit) printf("    %llu,  // %d %s (reference: %llu)\n", (unsigned long long)r.nodes, g.id, g.name, (unsigned long long)refw.nodes);
        if (!ok) { printf("  FAIL vector %d: engine %llu reference %llu frozen %llu (found %llu/%llu)\n", g.id, (unsigned long long)r.nodes, (unsigned long long)ref.nodes, (unsigned long long)golden::NODES[g.id - 1], (unsigned long long)r.found, (unsigned long long)ref.found); ++g_fail; }
    };
    for (auto& g : ogr_spec::GOLDEN_VECTORS_20) run(g, sum20, sum20_ref);
    for (auto& g : ogr_spec::GOLDEN_VECTORS_OGR30) run(g, sum30, sum30_ref);
    printf("golden OGR-NG v3: golden-20 nodes=%llu (reference %llu)  ogr30 nodes=%llu (reference %llu)\n", (unsigned long long)sum20, (unsigned long long)sum20_ref, (unsigned long long)sum30, (unsigned long long)sum30_ref);
    if (!emit) {
        check(sum20 == golden::SUM_20, "golden-20 total (frozen OGR-NG v3)");
        check(sum30 == golden::SUM_OGR30, "OGR-30 total (frozen OGR-NG v3)");
        check(sum20_ref == 43038540ULL && sum30_ref == 3527551ULL, "reference totals unchanged");
    }
    printf("%s golden\n", g_fail ? "FAILED" : "PASS");
    return g_fail ? 1 : 0;
}

static int cmd_manifest(const char* path, u64 expect) {
    ChampionEngine eng;
    if (!init_engine(eng, 0)) return 2;
    std::ifstream f(path);
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return 2; }
    std::string line;
    u64 nodes = 0;
    size_t n = 0;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line);
        u64 id; std::string sp; int stop1 = 0;
        if (!(is >> id >> sp)) continue;
        is >> stop1;
        StubWorkunit wu{};
        wu.stub_id = id; wu.stop_on_first = stop1 != 0;
        if (!parse_spec(sp, wu.nMarks, wu.diffs)) continue;
        nodes += eng.run_stub(wu).nodes;
        ++n;
    }
    printf("manifest %s: %zu stubs, nodes=%llu (expect %llu)\n", path, n, (unsigned long long)nodes, (unsigned long long)expect);
    check(nodes == expect, "manifest node total");
    printf("%s manifest\n", g_fail ? "FAILED" : "PASS");
    return g_fail ? 1 : 0;
}

struct Slot { std::mutex mu; StubSnapshot last; int publishes = 0; };
static void publish_cb(void* user, const StubSnapshot& s) {
    Slot* sl = (Slot*)user;
    std::lock_guard<std::mutex> lk(sl->mu);
    sl->last = s; ++sl->publishes;
}

// Runs every stub of the cut while a controller thread suspends it at random times; each suspension is
// resumed (from the serialized bytes) until completion. Results must equal the uninterrupted run.
static int cmd_resume(int N, int K) {
    ChampionEngine eng;
    if (!init_engine(eng, N)) return 2;
    Space sp{N, eng.spec().target_len[N], eng};
    auto ps = sp.uniform(K);
    auto base = run_all(eng, N, ps);
    std::vector<StubResultRecord> got(ps.size());
    std::atomic<size_t> next{0};
    std::atomic<u64> suspensions{0}, publishes{0}, restarts{0};
    auto work = [&](int tid) {
        ogr_test_lower_thread_priority();
        std::mt19937 rng(1234 + tid);
        for (;;) {
            size_t i = next.fetch_add(1);
            if (i >= ps.size()) break;
            StubControl ctl;
            Slot slot;
            StubSnapshot cur;
            bool have = false;
            for (;;) {
                StubWorkunit wu{};
                wu.stub_id = i; wu.nMarks = N; wu.diffs = ps[i]; wu.allow_custom_order = true;
                wu.ctl = &ctl; wu.publish = publish_cb; wu.publish_user = &slot;
                StubSnapshot out;
                wu.suspend_out = &out;
                if (have) wu.resume = &cur;
                ctl.stop.store(false);
                std::atomic<bool> done{false};
                ctl.poll_every = 1 + (int)(rng() % 8);
                const int us = 20 + (int)(rng() % 400);
                std::thread ctrl([&]() {
                    auto spin = [&](int u) { auto t0 = std::chrono::steady_clock::now();
                        while (!done.load() && std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count() < u) {} };
                    for (int k = 0; k < 3 && !done.load(); ++k) { spin(us); ctl.snap_gen.fetch_add(1); }
                    spin(us);
                    if (!done.load()) ctl.stop.store(true);
                });
                StubResultRecord r = eng.run_stub(wu);
                done.store(true);
                ctrl.join();
                publishes += slot.publishes;
                if (r.status != StubStatus::Ok) { check(false, "resume run status"); got[i] = r; break; }
                if (!r.suspended) { got[i] = r; break; }
                ++suspensions;
                cur = out; have = true;
                if (rng() % 7 == 0) {
                    // resume from a periodically published snapshot instead (loses progress, must stay exact)
                    std::lock_guard<std::mutex> lk(slot.mu);
                    if (!slot.last.bytes.empty()) { cur = slot.last; ++restarts; }
                }
            }
        }
    };
    std::vector<std::thread> pool;
    for (int t = 0; t < g_threads; ++t) pool.emplace_back(work, t);
    for (auto& t : pool) t.join();
    size_t bad = 0;
    Totals a, b;
    for (size_t i = 0; i < ps.size(); ++i) {
        a.add(base[i]); b.add(got[i]);
        if (base[i].nodes != got[i].nodes || base[i].found != got[i].found || base[i].solution_digest != got[i].solution_digest ||
            base[i].first_len != got[i].first_len) {
            if (++bad <= 5) printf("  MISMATCH %s: nodes %llu vs %llu\n", fmt_prefix(N, ps[i]).c_str(),
                                   (unsigned long long)base[i].nodes, (unsigned long long)got[i].nodes);
        }
    }
    printf("order %d K=%d: stubs=%zu suspensions=%llu published=%llu resumed_from_published=%llu | nodes %llu vs %llu | found %llu vs %llu | digest 0x%016llX vs 0x%016llX | first_len %d vs %d | mismatching stubs=%zu\n",
           N, K, ps.size(), (unsigned long long)suspensions.load(), (unsigned long long)publishes.load(), (unsigned long long)restarts.load(),
           (unsigned long long)a.nodes, (unsigned long long)b.nodes, (unsigned long long)a.found, (unsigned long long)b.found,
           (unsigned long long)a.digest, (unsigned long long)b.digest, a.first_len, b.first_len, bad);
    check(bad == 0 && a.nodes == b.nodes && a.found == b.found && a.digest == b.digest && a.first_len == b.first_len, "resume != uninterrupted");
    check(suspensions.load() > 0, "no suspension exercised");
    printf("%s resume\n", g_fail ? "FAILED" : "PASS");
    return g_fail ? 1 : 0;
}

static int cmd_gen(int N, int K, const char* out) {
    ChampionEngine eng;
    if (!init_engine(eng, N)) return 2;
    Space sp{N, eng.spec().target_len[N], eng};
    auto ps = sp.uniform(K);
    FILE* f = fopen(out, "wb");
    if (!f) return 2;
    for (size_t i = 0; i < ps.size(); ++i) fprintf(f, "%zu %s 0\n", i + 1, fmt_prefix(N, ps[i]).c_str());
    fclose(f);
    printf("wrote %zu stubs (order %d depth %d) to %s\n", ps.size(), N, K, out);
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// probex: independent brute-force check of the canonical accounting (MODE 2 probe + host replay) on random mixed-depth cuts.
// The reference is a plain recursive walk that keeps the marks and the used-difference set explicitly and rebuilds the DIST/COMP
// bitmaps from their mathematical definition at every node (no shifting machinery, no kernel code); it shares only the spec's
// per-node limit function (compute_canonical_child_limit, the same rule the CUDA streamer uses). The counting rule is the
// engine's: every free position within the node limit at depth d < M is a node, placements at depth M are not.
// ---------------------------------------------------------------------------------------------------------------------
struct Brute {
    const ogr_spec::CanonicalSpecTables& sp;
    int N, M, T, W, nw, hd, hd2;
    int marks[40];
    bool used[1100];
    explicit Brute(const ogr_spec::CanonicalSpecTables& s, int n) : sp(s), N(n) {
        M = N - 1; T = sp.target_len[N]; W = ogr_spec::canon_bitmap_bits_for_len(T); nw = W >> 6;
        const int mid = 2 - (M & 1);
        hd = (M - mid) / 2; hd2 = hd + mid;
        std::memset(used, 0, sizeof used); marks[0] = 0;
    }
    bool is_free(int d, int m) const { for (int c = 0; c <= d; ++c) if (used[m - marks[c]]) return false; return true; }
    void place(int d, int m) { for (int c = 0; c <= d; ++c) used[m - marks[c]] = true; marks[d + 1] = m; }
    void unplace(int d) { const int m = marks[d + 1]; for (int c = 0; c <= d; ++c) used[m - marks[c]] = false; }
    int root_limit() const { return sp.limit_at(N, 0ULL, 1); }
    // limit of the placements at depth d+1 after `d` marks (marks[1..d]) are placed
    int child_limit(int d) const {
        u64 nd[ogr_spec::MAX_CANON_WORDS] = {}, nc[ogr_spec::MAX_CANON_WORDS] = {};
        auto setb = [&](u64* a, int b) { if (b >= 1 && b <= W) a[(b - 1) >> 6] |= (1ULL << (63 - ((b - 1) & 63))); };
        const int mark = marks[d];
        for (int dd = 1; dd <= T && dd < 1100; ++dd) {
            if (!used[dd]) continue;
            setb(nd, dd);
            for (int c = 0; c <= d; ++c) setb(nc, marks[c] + dd - mark);
        }
        const int fb = ogr_spec::firstblank_W(nc, nw);
        const int hm = (d + 1 > hd) ? marks[hd] : 0, hm2 = (d + 1 > hd2) ? marks[hd2] : 0;
        return ogr_late::compute_child_limit(sp, ogr_late::bank_for_order(N), N, d + 1, mark, hm, hm2, nd, nc, fb, d >= 1 ? mark - marks[d - 1] : mark);
    }
    // counted placements below the node at depth d (limit = limit of depth d+1)
    u64 subtree(int d, int limit) {
        if (d >= M) return 0;
        u64 cnt = 0;
        for (int m = marks[d] + 1; m <= limit; ++m) {
            if (!is_free(d, m)) continue;
            if (d + 1 < M) {
                place(d, m);
                if (rule_reject(d + 1)) { unplace(d); continue; }
                ++cnt;
                cnt += subtree(d + 1, child_limit(d + 1));
                unplace(d);
            }
        }
        return cnt;
    }
    // replays a prefix; counted[l] (l = 1..k) = the parent search counts the placement at depth l; returns the number of valid levels
    int replay(const Prefix& p, std::vector<char>& counted) {
        counted.assign(p.size() + 1, 0);
        int limit = root_limit();
        int d = 0;
        for (size_t l = 1; l <= p.size(); ++l) {
            const int m = marks[d] + p[l - 1];
            if (p[l - 1] <= 0 || m > limit || m >= 1090 || !is_free(d, m)) break;
            place(d, m);
            if ((int)l < M && rule_reject(d + 1)) { unplace(d); break; }
            counted[l] = (int)l < M;
            ++d;
            if (d < M) limit = child_limit(d);
        }
        return d;
    }
    void reset(int valid) { for (int d = valid - 1; d >= 0; --d) unplace(d); }
    // The OGR-NG v3 node rules, written with explicit marks and difference sets (no bit-parallel code): true = the node placed at depth d (marks[1..d]) is rejected before it is counted.
    bool g1_naive(int d) const {
        const int P = marks[d], B = T - 2 * P - 1;
        const bool even = (M & 1) == 0;
        if (B > (even ? 65 : 129)) return false;                       // every window incomplete: the test abstains
        auto freeA = [&](int t) { for (int c = 0; c <= d; ++c) { const int df = P + t - marks[c]; if (df >= 1 && df < 1100 && used[df]) return false; } return true; };
        auto inD = [&](int w) { return w >= 1 && w < 1100 && used[w]; };
        auto inG = [&](int a) { for (int c = 0; c < d; ++c) if (P - marks[c] == a) return true; return false; };
        const int umax = even ? B - 1 : (B - 1) / 2;
        if (umax < 1) return true;
        const int known = umax < 64 ? umax : 64;
        std::vector<int> cand;
        for (int t = 1; t <= known; ++t) if (freeA(t)) cand.push_back(t);
        for (int tried = 0; tried < 2; ++tried) {
            if (tried >= (int)cand.size()) break;
            const int u = cand[tried];
            const int rp = even ? B - u : B - 2 * u;
            bool complete = true, partner = false;
            if (rp >= 1) {
                const int room = 64 - u;
                const int wmax = rp < room ? rp : room;
                if (rp > room) complete = false;
                for (int w = 1; w <= wmax && !partner; ++w) if (freeA(u + w) && !inD(w) && w != u && !(w > u && inG(w - u))) partner = true;
            }
            if (partner) return false;
            if (!complete) return false;
        }
        if ((int)cand.size() > 2) return false;
        return umax <= 64;
    }
    bool rule_reject(int d) const {
        const ogr_profile::CoreConfig cfg = ogr_profile::core_config(N);
        if (cfg.c2 && d <= cfg.c2_dmax && ogr_rules::c2_violated(M, d, marks[d], T)) return true;
        return d == cfg.dstar && g1_naive(d);
    }
    void children(const Prefix& p, std::vector<int>& out) {
        std::vector<char> cn;
        const int v = replay(p, cn);
        out.clear();
        if (v == (int)p.size() && v < M) {
            const int limit = v == 0 ? root_limit() : child_limit(v);
            for (int m = marks[v] + 1; m <= limit; ++m) if (is_free(v, m)) out.push_back(m - marks[v]);
        }
        reset(v);
    }
};

static std::string key_of(const Prefix& p, size_t n) { std::string k; for (size_t i = 0; i < n; ++i) { k += std::to_string(p[i]); k += '-'; } return k; }

static int cmd_probex(int N, unsigned seed, int nstubs, bool whole) {
    ChampionEngine eng;
    if (!init_engine(eng, N)) return 2;
    const auto& spec = eng.spec();
    Brute B(spec, N);
    const int M = N - 1;
    std::mt19937 rng(seed);
    printf("order %d (L=%d, M=%d) seed %u: random mixed-depth cuts, engine probe + host replay vs brute-force walk\n", N, spec.target_len[N], M, seed);

    // random stubs: walks of random depth 2..M (40% in the last four levels), some with an invalid final step
    std::vector<Prefix> cand;
    std::vector<int> ch;
    int attempts = 0;
    while ((int)cand.size() < nstubs * 2 && ++attempts < nstubs * 200) {
        const int k = (rng() % 100 < 40) ? std::max(2, M - (int)(rng() % 4)) : 2 + (int)(rng() % (M - 1));
        Prefix p;
        int budget = 20000;   // randomized depth-first search for a valid path of depth k (deep levels are narrow)
        std::function<bool()> walk = [&]() -> bool {
            if ((int)p.size() == k) return true;
            std::vector<int> kids;
            B.children(p, kids);
            std::shuffle(kids.begin(), kids.end(), rng);
            for (int d : kids) {
                if (--budget < 0) return false;
                p.push_back(d);
                if (walk()) return true;
                p.pop_back();
            }
            return false;
        };
        if (!walk()) continue;
        if (rng() % 8 == 0) p.back() = 1 + (int)(rng() % 60);   // possibly invalid last step
        cand.push_back(p);
    }
    // deep stubs: random walks rarely reach the last levels, so one prefix of the optimal ruler itself is added (depth M, M-1, M-2 or M-3 by seed)
    Prefix deep;
    {
        StubWorkunit wu{};
        wu.nMarks = N; wu.allow_custom_order = true;
        const auto r = eng.run_stub(wu);
        if (r.status == StubStatus::Ok && r.found) {
            Prefix p;
            const size_t len = (size_t)(M - (int)(seed % 4));
            for (size_t i = 1; i <= len; ++i) p.push_back(r.first_marks[i] - r.first_marks[i - 1]);
            deep = p;
            printf("  optimal ruler (L=%d): added its prefix of depth %zu as a stub\n", r.first_len, len);
        }
    }
    // disjoint: drop duplicates and every prefix that is an ancestor of another candidate
    std::sort(cand.begin(), cand.end());
    cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
    std::vector<Prefix> stubs;
    for (size_t i = 0; i < cand.size(); ++i) {
        const bool anc = i + 1 < cand.size() && cand[i].size() < cand[i + 1].size() && std::equal(cand[i].begin(), cand[i].end(), cand[i + 1].begin());
        if (!anc) stubs.push_back(cand[i]);
    }
    std::shuffle(stubs.begin(), stubs.end(), rng);
    if ((int)stubs.size() > nstubs) stubs.resize((size_t)nstubs);
    if (!deep.empty()) {   // keep the deep stub; random stubs on its path (ancestors) or below it are dropped to stay disjoint
        std::vector<Prefix> keep;
        for (auto& s : stubs) {
            const size_t n = std::min(s.size(), deep.size());
            if (!std::equal(s.begin(), s.begin() + (long)n, deep.begin())) keep.push_back(s);
        }
        keep.push_back(deep);
        stubs.swap(keep);
    }
    std::map<int, int> by_depth;
    for (auto& s : stubs) ++by_depth[(int)s.size()];
    printf("  %zu disjoint stubs, depths:", stubs.size());
    for (auto& kv : by_depth) printf(" %d:%d", kv.first, kv.second);
    printf("\n");

    // reference
    std::vector<u64> exp_nodes(stubs.size(), 0);
    std::vector<u64> exp_prefix(stubs.size(), 0);
    for (size_t i = 0; i < stubs.size(); ++i) {
        std::vector<char> cn;
        const int v = B.replay(stubs[i], cn);
        {   // brute-force carried prefix nodes: own root if counted, plus ancestors on the chain of lowest free children
            const Prefix& p = stubs[i];
            const int k = (int)p.size();
            auto lowest_free = [&](size_t len) {   // len = prefix length; returns the lowest free gap after it
                std::vector<int> mk{0};
                for (size_t q = 0; q < len; ++q) mk.push_back(mk.back() + p[q]);
                std::vector<char> used(2048, 0);
                for (size_t a = 0; a < mk.size(); ++a) for (size_t b2 = 0; b2 < a; ++b2) used[(size_t)(mk[a] - mk[b2])] = 1;
                for (int d = 1; d < 1000; ++d) { bool ok = true; for (size_t a = 0; a < mk.size() && ok; ++a) if (used[(size_t)(mk.back() + d - mk[a])]) ok = false; if (ok) return d; }
                return 0;
            };
            u64 e = (k >= 2 && cn[(size_t)k]) ? 1 : 0;
            bool chain = true;
            for (int len = k - 1; len >= 2 && chain; --len) {
                chain = (p[(size_t)len] == lowest_free((size_t)len));
                if (chain && cn[(size_t)len]) ++e;
            }
            exp_prefix[i] = e;
        }
        if (v == (int)stubs[i].size() && v < M) exp_nodes[i] = B.subtree(v, v == 0 ? B.root_limit() : B.child_limit(v));
        B.reset(v);
    }
    // engine
    auto recs = run_all(eng, N, stubs);
    size_t bad_nodes = 0, rejected = 0, bad_prefix = 0, bad_host = 0;
    for (size_t i = 0; i < stubs.size(); ++i) {
        if (recs[i].status != StubStatus::Ok) { ++rejected; continue; }
        if (recs[i].nodes != exp_nodes[i]) {
            if (++bad_nodes <= 5) printf("  NODES MISMATCH %s: engine %llu brute %llu\n", fmt_prefix(N, stubs[i]).c_str(), (unsigned long long)recs[i].nodes, (unsigned long long)exp_nodes[i]);
        }
    }
    for (size_t i = 0; i < stubs.size(); ++i) {
        if (recs[i].status != StubStatus::Ok) continue;
        if (recs[i].prefix_nodes != exp_prefix[i]) { if (++bad_prefix <= 5) printf("  PREFIX NODES MISMATCH %s: engine %llu brute %llu\n", fmt_prefix(N, stubs[i]).c_str(), (unsigned long long)recs[i].prefix_nodes, (unsigned long long)exp_prefix[i]); }
        u64 hn = 0;
        if (!host_count::prefix_nodes(spec, N, stubs[i], true, hn) || hn != exp_prefix[i]) ++bad_host;
    }
    u64 exp_sum = 0; for (size_t i = 0; i < stubs.size(); ++i) if (recs[i].status == StubStatus::Ok) exp_sum += exp_prefix[i];
    printf("  stubs rejected by validation: %zu | node mismatches: %zu | carried-prefix mismatches: engine %zu host %zu (carried in total: %llu)\n",
           rejected, bad_nodes, bad_prefix, bad_host, (unsigned long long)exp_sum);
    size_t rej_nonzero = 0;   // stubs with an invalid final step may be rejected by validation (0 nodes, as the brute force says)
    for (size_t i = 0; i < stubs.size(); ++i) if (recs[i].status != StubStatus::Ok && exp_nodes[i] != 0) ++rej_nonzero;
    check(rej_nonzero == 0, "a stub with nodes was rejected by validation");
    check(bad_nodes == 0, "engine stub nodes != brute-force subtree count");
    check(bad_prefix == 0, "engine carried prefix nodes != brute force");
    check(bad_host == 0, "host replay carried prefix nodes != brute force");

    if (whole) {
        // whole tree: total = counted placements of depth >= 2; engine K=2 cut must agree
        const u64 all = B.subtree(0, B.root_limit());
        u64 d1 = 0;
        for (int m = 1; m <= B.root_limit(); ++m) if (B.is_free(0, m) && 1 < M) ++d1;
        Space sp{N, spec.target_len[N], eng};
        auto k2 = sp.uniform(2);
        auto pr = eval_partition(eng, N, "K=2", k2);
        printf("  whole tree: brute %llu placements (depth 1: %llu) -> total %llu; engine K=2 total %llu\n",
               (unsigned long long)all, (unsigned long long)d1, (unsigned long long)(all - d1), (unsigned long long)pr.canon);
        check(pr.canon == all - d1, "engine node total != brute-force whole-tree count");
        if (g_expect) check(pr.canon == g_expect, "node total != expected reference value");
    }
    printf("%s probex order %d seed %u\n", g_fail ? "FAILED" : "PASS", N, seed);
    return g_fail ? 1 : 0;
}

// probefail: a prefix whose parent fails validation must be reported (never silently treated as 'not counted').
static int cmd_probefail(int N) {
    ChampionEngine eng;
    if (!init_engine(eng, N)) return 2;
    const auto& spec = eng.spec();
    Space sp{N, spec.target_len[N], eng};
    auto good = sp.uniform(3);
    good.resize(std::min<size_t>(good.size(), 50));
    size_t bad_good = 0;
    for (auto& p : good) { u64 a = 0, b = 0; if (!eng.prefix_nodes(N, p, true, a) || !host_count::prefix_nodes(spec, N, p, true, b) || a != b) ++bad_good; }
    check(bad_good == 0, "valid stubs must not report a probe failure");
    // parents rejected by validate_stub: non-positive gap, span overflow, too many gaps
    const std::vector<Prefix> bad = {{3, 0, 5}, {3, 9999, 4}, {3, -2, 1, 1}, Prefix(N + 2, 1)};
    for (size_t i = 0; i < bad.size(); ++i) {
        u64 a = 0, b = 0;
        const bool ea = eng.prefix_nodes(N, bad[i], true, a), hb = host_count::prefix_nodes(spec, N, bad[i], true, b);
        printf("  injected %-24s -> prefix_nodes accepted: engine %d host %d\n", fmt_prefix(N, bad[i]).c_str(), (int)ea, (int)hb);
        check(!ea && !hb, "rejected prefix not reported");
    }
    // an engine without verified tables rejects every probe
    ChampionEngine raw;
    std::vector<u8> cc;
    check(!raw.counted_children(N, {}, cc), "unverified engine must not probe");
    u64 x = 0;
    check(!raw.prefix_nodes(N, good[0], true, x), "unverified engine: failure not reported");
    printf("%s probefail\n", g_fail ? "FAILED" : "PASS");
    return g_fail ? 1 : 0;
}

static int cmd_fingerprint() {
    ChampionEngine eng;
    if (!init_engine(eng, 0)) return 2;
    printf("table fingerprint 0x%08X, late bank 0x%08X, rules word 0x%08X\n", eng.base_crc32(), ogr_late::bank_set_crc32(), (unsigned)ogr_late::LATE_RULES_WORD);
    for (int n = 12; n <= 31; ++n) { auto c = ogr_profile::core_config(n); printf("order %d: ceiling %d dstar %d c2 %d c2_dmax %d rules 0x%08X c2crc 0x%08X fingerprint 0x%08X\n", n, c.ceiling, c.dstar, (int)c.c2, c.c2_dmax, ogr_profile::rules_word(n), ogr_profile::c2_table_crc(n), eng.protocol_crc32_for(n)); }
    return 0;
}

int main(int argc, char** argv) {
    ogr_test_lower_process_priority();
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2) { fprintf(stderr, "usage: see header of engine_tests.cpp\n"); return 1; }
    std::vector<std::string> a(argv + 1, argv + argc);
    bool with_empty = false;
    for (size_t i = 0; i < a.size();) { if (a[i] == "--empty") { with_empty = true; a.erase(a.begin() + i); } else if (a[i] == "--light") { g_light = true; a.erase(a.begin() + i); } else if (a[i] == "--cache-dir" && i + 1 < a.size()) { g_cache = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); } else if (a[i] == "--choose16" && i + 1 < a.size()) { g_choose16 = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); } else if (a[i] == "--whole") { g_whole = true; a.erase(a.begin() + i); } else if (a[i] == "--only3") { g_only3 = true; a.erase(a.begin() + i); } else if (a[i] == "--expect" && i + 1 < a.size()) { g_expect = strtoull(a[i + 1].c_str(), nullptr, 10); a.erase(a.begin() + i, a.begin() + i + 2); } else ++i; }
    const std::string& c = a[0];
    if (c == "fingerprint") { if (a.size() > 1) g_cache = a[1]; return cmd_fingerprint(); }
    if (c == "golden") { bool emit = false; if (a.size() > 1 && a[1] == "--emit") { emit = true; a.erase(a.begin() + 1); } if (a.size() > 1) g_cache = a[1]; return cmd_golden(emit); }
    if (c == "manifest" && a.size() >= 3) { if (a.size() > 3) g_cache = a[3]; return cmd_manifest(a[1].c_str(), strtoull(a[2].c_str(), nullptr, 10)); }
    if (c == "counts" && a.size() >= 2) {
        if (a.size() > 2) g_threads = std::max(1, std::min(4, atoi(a[2].c_str())));
        if (a.size() > 3) g_cache = a[3];
        return cmd_counts(atoi(a[1].c_str()), with_empty);
    }
    if (c == "resume" && a.size() >= 3) {
        if (a.size() > 3) g_threads = std::max(1, std::min(4, atoi(a[3].c_str())));
        if (a.size() > 4) g_cache = a[4];
        return cmd_resume(atoi(a[1].c_str()), atoi(a[2].c_str()));
    }
    if (c == "probex" && a.size() >= 2) {   // probex <order> [seed] [nstubs] [threads]
        if (a.size() > 4) g_threads = std::max(1, std::min(4, atoi(a[4].c_str())));
        return cmd_probex(atoi(a[1].c_str()), a.size() > 2 ? (unsigned)strtoul(a[2].c_str(), nullptr, 10) : 1u, a.size() > 3 ? atoi(a[3].c_str()) : 300, g_whole);
    }
    if (c == "probefail" && a.size() >= 2) return cmd_probefail(atoi(a[1].c_str()));
    if (c == "gen" && a.size() >= 4) { if (a.size() > 4) g_cache = a[4]; return cmd_gen(atoi(a[1].c_str()), atoi(a[2].c_str()), a[3].c_str()); }
    fprintf(stderr, "bad arguments\n");
    return 1;
}
