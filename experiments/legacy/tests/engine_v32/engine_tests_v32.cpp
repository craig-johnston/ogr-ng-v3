// Derived from tests/engine/engine_tests.cpp (frozen) by _internal/work/v32/tools/derive_tests.js for the v3.2 profile.
// CPU engine tests: golden/selftest node counts, stub-invariant node counting, suspend/resume exactness.
//   engine_tests golden [cache]                          frozen golden-20 / OGR-30 node counts
//   engine_tests manifest <file> <expect_nodes> [cache]  raw node total of a stub manifest (e.g. the 32 selftests)
//   engine_tests counts <order> [threads] [cache] [--empty] [--light] [--only3 [--expect N]]   canonical-count proof over several cuts
//       --empty: also run the uninterrupted root search; --light: fewer full passes; --only3: K=3 + one mixed cut only
//   engine_tests resume <order> <K> [threads] [cache]    random suspend/resume chains vs. uninterrupted runs
//   engine_tests gen <order> <K> <out>                   write the depth-K stub manifest
//   engine_tests probex <order> [seed] [nstubs] [threads] [--whole [--expect N]]   canonical_extra_nodes / probe / host replay vs an independent
//       brute-force walk on random mixed-depth cuts (orders 12-14; --whole also compares the whole-tree canonical total)
//   engine_tests probefail <order>                       ancestors rejected by validation must be reported (probe_failures), not ignored
#include "../../src/cpu/ogr_v32_champion.h"
#include "../../src/gpu/v32_host_count.h"
#include "../../tools/ogr_verify/ref_engines_v32.h"
#include "golden_v32.h"
#include <fstream>
#include <sstream>
#include <thread>
#include <mutex>
#include <random>
#include <map>
#include <unordered_set>
#include <functional>

using namespace ogr_v32_cpu;
using Prefix = std::vector<int>;

static std::string g_cache;         // table cache directory (empty: $OGR_CACHE_DIR or ./cache next to the executable)
static std::string g_choose16;      // optional seed file, used only when the cache has to be built
static int g_threads = 4;
static int g_fail = 0;

static void check(bool ok, const char* what) {
    if (!ok) { ++g_fail; printf("  FAIL: %s\n", what); }
}

static bool init_engine(V32ChampionEngine& eng, int order) {
    std::string err;
    if (!eng.init_cached(16, &err, g_cache, g_choose16)) { fprintf(stderr, "engine init failed: %s\n", err.c_str()); return false; }
    if (order > 0 && order < ogr29_spec::MIN_CANON_MARKS) {
        if (!eng.build_custom_order(order, ogr29_spec::PROVEN_OGR_LB[order - 1], &err)) {
            fprintf(stderr, "custom order %d failed: %s\n", order, err.c_str());
            return false;
        }
    }
    return true;
}

struct Totals {
    u64 nodes = 0, found = 0, digest = 0;
    int first_len = 0;
    void add(const V32StubResultRecord& r) {
        nodes += r.nodes; found += r.found; digest ^= r.solution_digest;
        if (r.found && (first_len == 0 || r.first_len < first_len)) first_len = r.first_len;
    }
    bool same_result(const Totals& o) const { return found == o.found && digest == o.digest && first_len == o.first_len; }
};

static std::vector<V32StubResultRecord> run_all(const V32ChampionEngine& eng, int order, const std::vector<Prefix>& ps,
                                                bool stop_first = false) {
    std::vector<V32StubResultRecord> out(ps.size());
    std::atomic<size_t> next{0};
    auto work = [&]() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            size_t i = next.fetch_add(1);
            if (i >= ps.size()) break;
            V32StubWorkunit wu{};
            wu.stub_id = i; wu.nMarks = order; wu.diffs = ps[i]; wu.allow_custom_order = true; wu.stop_on_first = stop_first;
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
    const V32ChampionEngine& eng;
    void children(const Prefix& p, std::vector<Prefix>& out) const {
        std::vector<int> marks{0};
        for (int d : p) marks.push_back(marks.back() + d);
        std::vector<char> used(2048, 0);
        for (size_t i = 0; i < marks.size(); ++i)
            for (size_t j = 0; j < i; ++j) used[marks[i] - marks[j]] = 1;
        const int depth = (int)p.size();
        const int rem = N - 1 - (depth + 1);
        const int maxd = L - ogr29_spec::PROVEN_OGR_LB[rem] - marks.back();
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

static PartResult eval_partition(const V32ChampionEngine& eng, int N, const char* name, const std::vector<Prefix>& ps) {
    auto recs = run_all(eng, N, ps);
    PartResult r{};
    r.stubs = ps.size();
    for (auto& x : recs) { check(x.status == StubStatus::Ok, "stub status"); r.t.add(x); }
    r.raw = r.t.nodes;
    std::vector<u8> flags;
    r.extra = eng.canonical_extra_nodes(N, ps, &flags);
    r.canon = r.raw + r.extra;
    size_t rc = 0;
    for (auto f : flags) rc += f;
    std::vector<u8> hflags;
    const u64 hextra = v32_host::canonical_extra(eng.spec(), N, ps, &hflags);
    check(hextra == r.extra && hflags == flags, "host-side (CUDA path) counting differs from the CPU engine");
    printf("  %-14s stubs=%-8zu raw=%-16llu extra=%-9llu roots_counted=%-8zu canonical=%-16llu found=%llu first_len=%d digest=0x%016llX\n",
           name, r.stubs, (unsigned long long)r.raw, (unsigned long long)r.extra, rc, (unsigned long long)r.canon,
           (unsigned long long)r.t.found, r.t.first_len, (unsigned long long)r.t.digest);
    return r;
}

static bool g_light = false, g_only3 = false, g_whole = false;
static u64 g_expect = 0;

static int cmd_counts(int N, bool with_empty) {
    V32ChampionEngine eng;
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
        check(res[i].canon == res[0].canon, "canonical total differs between cuts");
        check(res[i].t.same_result(res[0].t), "found/first_len/digest differ between cuts");
    }
    if (g_expect) check(res[0].canon == g_expect, "canonical total != expected reference value");
    bool raw_differs = false;
    for (size_t i = 1; i < res.size(); ++i) raw_differs |= res[i].raw != res[0].raw;
    printf("  raw sums %s across cuts; canonical totals %s\n", raw_differs ? "DIFFER" : "equal",
           g_fail ? "MISMATCH" : "identical");

    if (with_empty) {
        std::vector<Prefix> root{Prefix{}};
        auto rr = run_all(eng, N, root);
        std::vector<u8> c0;
        eng.counted_children(N, {}, c0);
        u64 lvl1 = 0;
        for (auto b : c0) lvl1 += b;
        printf("  uninterrupted search from the root: nodes=%llu, depth-1 placements counted=%llu, canonical(K=1)+depth1=%llu\n",
               (unsigned long long)rr[0].nodes, (unsigned long long)lvl1, (unsigned long long)(res[0].canon + lvl1));
        check(rr[0].nodes == res[0].canon + lvl1, "uninterrupted root search != canonical + depth-1 placements");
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
    check(pa.canon == pb.canon, "partial-set canonical totals differ");
    check(pa.t.same_result(pb.t), "partial-set results differ");
    if (!g_light) {
        auto pc = eval_partition(eng, N, "subset ->K=4", sp.expand(sub, 4));
        auto pd = eval_partition(eng, N, "subset ->mixed", sp.expand_mixed(sub, 5, 3, 5));
        check(pa.canon == pc.canon && pa.canon == pd.canon, "partial-set canonical totals differ");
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
    V32ChampionEngine eng;
    if (!init_engine(eng, 0)) return 2;
    u64 sum20 = 0, sum30 = 0, sum20_v31 = 0, sum30_v31 = 0;
    auto run = [&](const ogr29_spec::GoldenConsensusVector& g, u64& sum, u64& sum31) {
        V32StubWorkunit wu{};
        wu.nMarks = g.marks; wu.diffs.assign(g.diffs, g.diffs + g.length);
        auto r = eng.run_stub(wu);
        std::vector<int> d(g.diffs, g.diffs + g.length);
        auto ref = solve_cpu_leafbatch_v32(eng.spec(), g.marks, d);
        auto ref31 = solve_cpu_leafbatch(eng.spec(), g.marks, d);
        sum += r.nodes; sum31 += ref31.nodes;
        bool ok = r.valid() && ref.valid() && r.nodes == ref.nodes && r.found == ref.found && r.first_len == ref.first_len && r.solution_digest == ref.solution_digest;
        ok = ok && r.found == ref31.found && r.first_len == ref31.first_len && r.solution_digest == ref31.solution_digest && r.found == g.expected_found;
        if (!emit) ok = ok && r.nodes == golden_v32::NODES[g.id - 1];
        if (emit) printf("    %llu,  // %d %s (v3.1: %llu)\n", (unsigned long long)r.nodes, g.id, g.name, (unsigned long long)ref31.nodes);
        if (!ok) { printf("  FAIL vector %d: engine %llu reference %llu frozen %llu (found %llu/%llu)\n", g.id, (unsigned long long)r.nodes, (unsigned long long)ref.nodes, (unsigned long long)golden_v32::NODES[g.id - 1], (unsigned long long)r.found, (unsigned long long)ref.found); ++g_fail; }
    };
    for (auto& g : ogr29_spec::GOLDEN_VECTORS_20) run(g, sum20, sum20_v31);
    for (auto& g : ogr29_spec::GOLDEN_VECTORS_OGR30) run(g, sum30, sum30_v31);
    printf("golden v3.2: golden-20 nodes=%llu (v3.1 %llu)  ogr30 nodes=%llu (v3.1 %llu)\n", (unsigned long long)sum20, (unsigned long long)sum20_v31, (unsigned long long)sum30, (unsigned long long)sum30_v31);
    if (!emit) {
        check(sum20 == golden_v32::SUM_20, "golden-20 total (frozen v3.2)");
        check(sum30 == golden_v32::SUM_OGR30, "OGR-30 total (frozen v3.2)");
        check(sum20_v31 == 43038540ULL && sum30_v31 == 3527551ULL, "v3.1 reference totals unchanged");
    }
    printf("%s golden\n", g_fail ? "FAILED" : "PASS");
    return g_fail ? 1 : 0;
}

static int cmd_manifest(const char* path, u64 expect) {
    V32ChampionEngine eng;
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
        V32StubWorkunit wu{};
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

struct Slot { std::mutex mu; V32StubSnapshot last; int publishes = 0; };
static void publish_cb(void* user, const V32StubSnapshot& s) {
    Slot* sl = (Slot*)user;
    std::lock_guard<std::mutex> lk(sl->mu);
    sl->last = s; ++sl->publishes;
}

// Runs every stub of the cut while a controller thread suspends it at random times; each suspension is
// resumed (from the serialized bytes) until completion. Results must equal the uninterrupted run.
static int cmd_resume(int N, int K) {
    V32ChampionEngine eng;
    if (!init_engine(eng, N)) return 2;
    Space sp{N, eng.spec().target_len[N], eng};
    auto ps = sp.uniform(K);
    auto base = run_all(eng, N, ps);
    std::vector<V32StubResultRecord> got(ps.size());
    std::atomic<size_t> next{0};
    std::atomic<u64> suspensions{0}, publishes{0}, restarts{0};
    auto work = [&](int tid) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::mt19937 rng(1234 + tid);
        for (;;) {
            size_t i = next.fetch_add(1);
            if (i >= ps.size()) break;
            V32StubControl ctl;
            Slot slot;
            V32StubSnapshot cur;
            bool have = false;
            for (;;) {
                V32StubWorkunit wu{};
                wu.stub_id = i; wu.nMarks = N; wu.diffs = ps[i]; wu.allow_custom_order = true;
                wu.ctl = &ctl; wu.publish = publish_cb; wu.publish_user = &slot;
                V32StubSnapshot out;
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
                V32StubResultRecord r = eng.run_stub(wu);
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
    V32ChampionEngine eng;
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
    const ogr29_spec::CanonicalSpecTables& sp;
    int N, M, T, W, nw, hd, hd2;
    int marks[40];
    bool used[1100];
    explicit Brute(const ogr29_spec::CanonicalSpecTables& s, int n) : sp(s), N(n) {
        M = N - 1; T = sp.target_len[N]; W = ogr29_spec::canon_bitmap_bits_for_len(T); nw = W >> 6;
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
        u64 nd[ogr29_spec::MAX_CANON_WORDS] = {}, nc[ogr29_spec::MAX_CANON_WORDS] = {};
        auto setb = [&](u64* a, int b) { if (b >= 1 && b <= W) a[(b - 1) >> 6] |= (1ULL << (63 - ((b - 1) & 63))); };
        const int mark = marks[d];
        for (int dd = 1; dd <= T && dd < 1100; ++dd) {
            if (!used[dd]) continue;
            setb(nd, dd);
            for (int c = 0; c <= d; ++c) setb(nc, marks[c] + dd - mark);
        }
        const int fb = ogr29_spec::firstblank_W(nc, nw);
        const int hm = (d + 1 > hd) ? marks[hd] : 0, hm2 = (d + 1 > hd2) ? marks[hd2] : 0;
        return ogr32_spec::compute_canonical_child_limit_v32(sp, ogr32_spec::bank_for_order(N), N, d + 1, mark, hm, hm2, nd, nc, fb, d >= 1 ? mark - marks[d - 1] : mark);
    }
    // counted placements below the node at depth d (limit = limit of depth d+1)
    u64 subtree(int d, int limit) {
        if (d >= M) return 0;
        u64 cnt = 0;
        for (int m = marks[d] + 1; m <= limit; ++m) {
            if (!is_free(d, m)) continue;
            if (d + 1 < M) {
                ++cnt;
                place(d, m);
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
            counted[l] = (int)l < M;
            place(d, m);
            ++d;
            if (d < M) limit = child_limit(d);
        }
        return d;
    }
    void reset(int valid) { for (int d = valid - 1; d >= 0; --d) unplace(d); }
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
    V32ChampionEngine eng;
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
        V32StubWorkunit wu{};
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
    std::vector<u8> exp_flags(stubs.size(), 0);
    std::unordered_set<std::string> counted_keys;
    for (size_t i = 0; i < stubs.size(); ++i) {
        std::vector<char> cn;
        const int v = B.replay(stubs[i], cn);
        for (size_t l = 2; l <= stubs[i].size(); ++l) if (cn[l]) counted_keys.insert(key_of(stubs[i], l));
        exp_flags[i] = cn[stubs[i].size()] ? 1 : 0;
        if (v == (int)stubs[i].size() && v < M) exp_nodes[i] = B.subtree(v, v == 0 ? B.root_limit() : B.child_limit(v));
        B.reset(v);
    }
    // engine
    auto recs = run_all(eng, N, stubs);
    size_t bad_nodes = 0, rejected = 0;
    for (size_t i = 0; i < stubs.size(); ++i) {
        if (recs[i].status != StubStatus::Ok) { ++rejected; continue; }
        if (recs[i].nodes != exp_nodes[i]) {
            if (++bad_nodes <= 5) printf("  NODES MISMATCH %s: engine %llu brute %llu\n", fmt_prefix(N, stubs[i]).c_str(), (unsigned long long)recs[i].nodes, (unsigned long long)exp_nodes[i]);
        }
    }
    std::vector<u8> flags, hflags;
    size_t pf_e = 0, pf_h = 0;
    std::vector<Prefix> counted_e, counted_h;
    const u64 extra = eng.canonical_extra_nodes(N, stubs, &flags, true, &counted_e, &pf_e);
    const u64 hextra = v32_host::canonical_extra(spec, N, stubs, &hflags, true, &counted_h, &pf_h);
    size_t bad_flags = 0, ef = 0;
    for (size_t i = 0; i < stubs.size(); ++i) { if (flags[i] != exp_flags[i]) ++bad_flags; ef += exp_flags[i]; }
    std::unordered_set<std::string> got_keys;
    for (auto& q : counted_e) got_keys.insert(key_of(q, q.size()));
    printf("  stubs rejected by validation: %zu | node mismatches: %zu | root flag mismatches: %zu (roots counted %zu) | extra: engine %llu host %llu brute %zu\n",
           rejected, bad_nodes, bad_flags, ef, (unsigned long long)extra, (unsigned long long)hextra, counted_keys.size());
    size_t rej_nonzero = 0;   // stubs with an invalid final step may be rejected by validation (0 nodes, as the brute force says)
    for (size_t i = 0; i < stubs.size(); ++i) if (recs[i].status != StubStatus::Ok && exp_nodes[i] != 0) ++rej_nonzero;
    check(rej_nonzero == 0, "a stub with nodes was rejected by validation");
    check(bad_nodes == 0, "engine stub nodes != brute-force subtree count");
    check(bad_flags == 0, "engine root flags != brute force");
    check(extra == counted_keys.size(), "canonical_extra_nodes != brute-force count of counted prefixes");
    check(got_keys == counted_keys, "counted prefix set != brute force");
    check(hextra == extra && hflags == flags, "host replay != engine probe");
    check(pf_e == 0 && pf_h == 0, "unexpected probe failures");

    if (whole) {
        // whole tree: canonical total = counted placements of depth >= 2; engine K=2 cut must agree
        const u64 all = B.subtree(0, B.root_limit());
        u64 d1 = 0;
        for (int m = 1; m <= B.root_limit(); ++m) if (B.is_free(0, m) && 1 < M) ++d1;
        Space sp{N, spec.target_len[N], eng};
        auto k2 = sp.uniform(2);
        auto pr = eval_partition(eng, N, "K=2", k2);
        printf("  whole tree: brute %llu placements (depth 1: %llu) -> canonical %llu; engine K=2 canonical %llu\n",
               (unsigned long long)all, (unsigned long long)d1, (unsigned long long)(all - d1), (unsigned long long)pr.canon);
        check(pr.canon == all - d1, "engine canonical total != brute-force whole-tree count");
        if (g_expect) check(pr.canon == g_expect, "canonical total != expected reference value");
    }
    printf("%s probex order %d seed %u\n", g_fail ? "FAILED" : "PASS", N, seed);
    return g_fail ? 1 : 0;
}

// probefail: an ancestor that fails validation must be reported (never silently treated as 'not counted').
static int cmd_probefail(int N) {
    V32ChampionEngine eng;
    if (!init_engine(eng, N)) return 2;
    const auto& spec = eng.spec();
    Space sp{N, spec.target_len[N], eng};
    auto good = sp.uniform(3);
    good.resize(std::min<size_t>(good.size(), 50));
    size_t pe = 99, ph = 99;
    eng.canonical_extra_nodes(N, good, nullptr, true, nullptr, &pe);
    v32_host::canonical_extra(spec, N, good, nullptr, true, nullptr, &ph);
    check(pe == 0 && ph == 0, "valid stubs must report no probe failure");
    // ancestors rejected by validate_stub: non-positive gap, span overflow, too many gaps
    const std::vector<Prefix> bad = {{3, 0, 5}, {3, 9999, 4}, {3, -2, 1, 1}, Prefix(N + 2, 1)};
    const size_t expect_fail[] = {1, 1, 1, 1};
    for (size_t i = 0; i < bad.size(); ++i) {
        std::vector<Prefix> one{bad[i]};
        pe = ph = 0;
        std::vector<u8> fl;
        const u64 x = eng.canonical_extra_nodes(N, one, &fl, true, nullptr, &pe);
        const u64 h = v32_host::canonical_extra(spec, N, one, nullptr, true, nullptr, &ph);
        printf("  injected %-24s -> probe failures: engine %zu host %zu (extra %llu / %llu)\n", fmt_prefix(N, bad[i]).c_str(), pe, ph, (unsigned long long)x, (unsigned long long)h);
        check(pe >= expect_fail[i] && ph >= expect_fail[i], "rejected ancestor not reported");
    }
    // a good set with one injected bad stub: the failure count is reported for that stub only
    auto mix = good;
    mix.push_back({3, 0, 5});
    pe = ph = 0;
    eng.canonical_extra_nodes(N, mix, nullptr, true, nullptr, &pe);
    v32_host::canonical_extra(spec, N, mix, nullptr, true, nullptr, &ph);
    check(pe == 1 && ph == 1, "exactly one failing ancestor expected in the mixed set");
    // an engine without verified tables rejects every probe
    V32ChampionEngine raw;
    std::vector<u8> cc;
    check(!raw.counted_children(N, {}, cc), "unverified engine must not probe");
    size_t pr = 0;
    raw.canonical_extra_nodes(N, good, nullptr, true, nullptr, &pr);
    check(pr > 0, "unverified engine: failures not reported");
    printf("%s probefail\n", g_fail ? "FAILED" : "PASS");
    return g_fail ? 1 : 0;
}

int main(int argc, char** argv) {
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2) { fprintf(stderr, "usage: see header of engine_tests.cpp\n"); return 1; }
    std::vector<std::string> a(argv + 1, argv + argc);
    bool with_empty = false;
    for (size_t i = 0; i < a.size();) { if (a[i] == "--empty") { with_empty = true; a.erase(a.begin() + i); } else if (a[i] == "--light") { g_light = true; a.erase(a.begin() + i); } else if (a[i] == "--cache-dir" && i + 1 < a.size()) { g_cache = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); } else if (a[i] == "--choose16" && i + 1 < a.size()) { g_choose16 = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); } else if (a[i] == "--whole") { g_whole = true; a.erase(a.begin() + i); } else if (a[i] == "--only3") { g_only3 = true; a.erase(a.begin() + i); } else if (a[i] == "--expect" && i + 1 < a.size()) { g_expect = strtoull(a[i + 1].c_str(), nullptr, 10); a.erase(a.begin() + i, a.begin() + i + 2); } else ++i; }
    const std::string& c = a[0];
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
