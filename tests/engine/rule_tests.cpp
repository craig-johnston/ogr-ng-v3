// OGR-NG v3 rule tests: soundness and exactness of the two node rules G1 (central pair test, every order) and C2 (suffix span screen, order 29) -- docs/SPEC.md.
//   rule_tests unit                      fingerprints, core configs, C2 table = G(k) + 1 from the proven lower bounds, rule functions on hand-made states
//   rule_tests witness [--rulers F]      known optimal rulers 2..28 and the 29/30 witnesses, both orientations, every prefix state: C2 never rejects a ruler of
//                                            length <= ceiling; G1 never rejects the canonical orientation (ceiling = the ruler's length and the default ceiling)
//   rule_tests oracle [trials]           G1 against an exhaustive pair oracle on random prefixes at d* (orders 14..30): a rejection is never feasible;
//                                            negative tests: states built so that the next pair is just outside / inside the bound
//   rule_tests solve [--rulers F]        deep stubs of orders 16..19 (G1 active, stubs cross d*) and witness suffixes of orders 21..30: CPU engine == scalar OGR-NG v3
//                                            reference node for node; solution set (found, first length, XOR digest) == the reference
//   rule_tests panel <manifest> [stride] CPU engine == scalar OGR-NG v3 reference on every stride-th stub of a manifest ("id n d1 d2..."), totals against the baseline reference
//   rule_tests probes <order> [samples]  counted_children of random prefixes at depths 1..6: engine == host replay (CUDA path accounting); C2 / G1 definitions
//   rule_tests all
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

#include <fstream>
#include <random>
#include <sstream>
#include <thread>

using namespace ogr_cpu_engine;

static int g_fail = 0;
static std::string g_cache;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++g_fail; std::printf("  FAIL: %s\n", what.c_str()); }
}
static bool init_engine(ChampionEngine& e, int order = 0) {
    std::string err;
    if (!e.init_cached(16, &err, g_cache)) { std::fprintf(stderr, "engine init failed: %s\n", err.c_str()); return false; }
    if (order > 0) e.set_order(order);
    return true;
}
static std::vector<std::vector<int>> load_rulers(const std::string& path) {
    std::vector<std::vector<int>> out;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line);
        std::vector<int> x;
        for (int a; is >> a;) x.push_back(a);
        if (x.size() >= 2) out.push_back(x);
    }
    return out;
}
// exact DIST / COMP bitmaps of a prefix marks[0..d] (the definition used by the engines and the spec contract)
static void build_state(const std::vector<int>& marks, int d, int W, u64* nd, u64* nc, int words) {
    for (int w = 0; w < words; ++w) nd[w] = nc[w] = 0;
    auto setb = [&](u64* a, int b) { if (b >= 1 && b <= W) a[(b - 1) >> 6] |= 1ULL << (63 - ((b - 1) & 63)); };
    const int mark = marks[d];
    for (int a = 0; a <= d; ++a)
        for (int b = a + 1; b <= d; ++b) {
            const int diff = marks[b] - marks[a];
            setb(nd, diff);
            for (int c = 0; c <= d; ++c) setb(nc, marks[c] + diff - mark);
        }
}
static u64 list_word0(const std::vector<int>& x, int d) {   // LIST of the mark at depth d: offsets P - x[c] (c < d), bit 64 - offset
    u64 l = 0;
    for (int c = 0; c < d; ++c) { const int a = x[d] - x[c]; if (a >= 1 && a <= 64) l |= 1ULL << (64 - a); }
    return l;
}
// exhaustive oracle: is there a pair of next marks P+u < P+v that keeps the prefix a Golomb ruler within the canonical bound?
static bool oracle_pair(const std::vector<int>& x, int d, int T, bool even_type) {
    const int P = x[d], B = T - 2 * P - 1;
    std::vector<char> used(4096, 0);
    for (int a = 0; a <= d; ++a) for (int b = a + 1; b <= d; ++b) used[x[b] - x[a]] = 1;
    auto fits = [&](const std::vector<int>& add, std::vector<int>& cur) {   // add one mark at a time
        (void)add; (void)cur; return true;
    };
    (void)fits;
    for (int u = 1; u <= B; ++u) {
        // first mark P+u
        std::vector<int> nd;
        bool ok = true;
        for (int c = 0; c <= d && ok; ++c) { const int df = P + u - x[c]; if (used[df]) ok = false; else if (std::find(nd.begin(), nd.end(), df) != nd.end()) ok = false; else nd.push_back(df); }
        if (!ok) continue;
        const int vmax = even_type ? B : B - u;
        for (int v = u + 1; v <= vmax; ++v) {
            std::vector<int> nd2 = nd;
            bool ok2 = true;
            for (int c = 0; c <= d && ok2; ++c) { const int df = P + v - x[c]; if (used[df] || std::find(nd2.begin(), nd2.end(), df) != nd2.end()) ok2 = false; else nd2.push_back(df); }
            if (!ok2) continue;
            const int w = v - u;
            if (used[w] || std::find(nd2.begin(), nd2.end(), w) != nd2.end()) continue;
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------------------
static void test_unit() {
    namespace r = ogr_rules;
    // C2 table = G(k) + 1 from the proven lower bounds (A1)
    for (int k = 24; k <= 28; ++k) check(r::C2_SPAN[k - 24] == ogr_spec::PROVEN_OGR_LB[k - 1] + 1, "C2 span of " + std::to_string(k) + " marks = G(k) + 1");
    for (int i = 0; i < 4; ++i) check(r::C2_SPAN[i] < r::C2_SPAN[i + 1], "C2 spans increase with k");
    for (int i = 0; i < 5; ++i) check(r::c2_span(i) == r::C2_SPAN[i], "device-callable C2 span copy equals the table");
    check(ogr_profile::core_fingerprint(29) == ogr_profile::EXPECTED_N29_SPEC_CRC32 && ogr_profile::core_fingerprint(30) == ogr_profile::EXPECTED_N30_SPEC_CRC32, "table-free fingerprints equal the pinned ones");
    // core configs
    const auto c29 = ogr_profile::core_config(29), c30 = ogr_profile::core_config(30), c20 = ogr_profile::core_config(20);
    const bool c2opt = OGR_C2_OPTION != 0;   // the optional rule C2 is off in the final profile
    check(c29.ceiling == 623 && c29.c2 == c2opt && c29.dstar == 13 && c29.c2_dmax == (c2opt ? 5 : 0), c2opt ? "core 29 (C2 option build): ceiling 623, C2 on (depths 1..5), d* = 13" : "core 29: ceiling 623, G1 only, d* = 13");
    check(c30.ceiling == 680 && !c30.c2 && c30.dstar == 13 && c30.c2_dmax == 0, "core 30: ceiling 680, G1 only, d* = 13");
    check(!c20.c2 && c20.dstar == 8, "core 20: G1 only, d* = 8");
    check(ogr_profile::rules_word(29) == (c2opt ? 0x33001D03u : 0x33001D01u) && ogr_profile::rules_word(30) == 0x33001E01u, "rules words");
    // C2 on hand-made states: the placed mark leaves T - mark; k = M - d + 1
    check(r::c2_violated(28, 1, 623 - 585, 623) && !r::c2_violated(28, 1, 623 - 586, 623), "C2 at depth 1: span 585 rejected, 586 kept");
    check(r::c2_violated(28, 5, 623 - 425, 623) && !r::c2_violated(28, 5, 623 - 426, 623), "C2 at depth 5 (24 marks): span 425 rejected, 426 kept");
    check(!r::c2_violated(28, 6, 623 - 100, 623) && !r::c2_violated(28, 0, 0, 623), "C2 does not act outside depths 1..5");
    // G1: abstains when the window is incomplete
    check(!r::g1_node_reject(true, 623, 100, 0, 0, 0), "G1 abstains when B > 65 (even type)");
    check(!r::g1_node_reject(false, 680, 100, 0, 0, 0), "G1 abstains when B > 129 (odd type)");
    // G1 rejects when no two first positions exist: P so large that B < 2
    check(r::g1_node_reject(true, 623, 311, 0, 0, 0), "G1 rejects when B = 0 (P = 311, T = 623)");
    std::printf("  unit: C2 table, core configs, rule functions\n");
}

// ---------------------------------------------------------------------------------------------------------------------------------
static void test_witness(const std::string& rulers_path) {
    auto rulers = load_rulers(rulers_path);
    check(rulers.size() >= 30, "ruler file has the optimal rulers 2..28 and the 29/30 witnesses");
    long long g1_states = 0, g1_active = 0, c2_states = 0, c2_active = 0; unsigned seen = 0;
    for (auto r : rulers) {
        const int n = (int)r.size();
        if (n < 8 || n > 30) continue;
        seen |= 1u << n;
        const ogr_profile::CoreConfig cfg = ogr_profile::core_config(n);
        for (int orient = 0; orient < 2; ++orient) {
            std::vector<int> x = r;
            if (orient) { const int L = x.back(); std::reverse(x.begin(), x.end()); for (int& a : x) a = L - a; }
            const int M = n - 1, L = x.back();
            for (int T : {L, cfg.ceiling}) {
                if (T < L) continue;
                // C2: every mark of the ruler, both orientations, ceiling = the ruler's length and the order's ceiling
                if (cfg.c2) for (int d = 1; d <= M; ++d) { ++c2_states; if (d <= cfg.c2_dmax) ++c2_active; check(!ogr_rules::c2_violated(M, d, x[d], T), "C2 rejected a prefix of the witness n=" + std::to_string(n) + " d=" + std::to_string(d)); }
                // G1: canonical orientation only (the test uses the canonical reflection bound), the node at depth d*
                const int mid = 2 - (M & 1), p = (M - mid) / 2, q = p + mid;
                if (x[p] + x[q] > x[M] - 1) continue;   // not the canonical orientation
                const int ds = cfg.dstar;
                if (ds < 1 || ds + 2 > M) continue;
                const int W = 384, words = 6;
                u64 nd[6], nc[6];
                build_state(x, ds, W, nd, nc, words);
                const bool even = (M & 1) == 0;
                const bool rej = ogr_rules::g1_node_reject(even, T, x[ds], nd[0], nc[0], list_word0(x, ds));
                ++g1_states;
                if (T - 2 * x[ds] - 1 <= (even ? 65 : 129)) ++g1_active;
                check(!rej, "G1 rejected the canonical witness n=" + std::to_string(n) + " T=" + std::to_string(T));
            }
        }
    }
    std::printf("  witness: G1 %lld canonical states (%lld with a complete window), C2 %lld states (%lld at depths 1..5), orders seen mask 0x%X\n", g1_states, g1_active, c2_states, c2_active, seen);
    check(g1_states >= 40 && c2_states >= (OGR_C2_OPTION ? 100 : 0), "enough witness states");
    for (int n = 8; n <= 30; ++n) check(seen & (1u << n), "order " + std::to_string(n) + " present in the ruler file");
}

// ---------------------------------------------------------------------------------------------------------------------------------
static void test_oracle(long long trials) {
    std::mt19937_64 rng(0x6733ULL);
    long long audited = 0, rejected = 0, kept_feasible = 0, kept_infeasible = 0, negative_ok = 0;
    for (int n = 14; n <= 30; ++n) {
        const ogr_profile::CoreConfig cfg = ogr_profile::core_config(n);
        const int M = n - 1, d = cfg.dstar, T = cfg.ceiling;
        const bool even = (M & 1) == 0;
        long long made = 0;
        for (long long trial = 0; trial < trials * 40 && made < trials; ++trial) {
            // random Golomb prefix of d marks: gaps around the average; keep P so that the window is complete (B <= 65 / 129)
            std::vector<int> x{0}; std::vector<char> used(4096, 0);
            bool ok = true;
            for (int i = 1; i <= d && ok; ++i) {
                bool placed = false;
                for (int tries = 0; tries < 60 && !placed; ++tries) {
                    const int avg = std::max(2, T / M);
                    const int g = 1 + (int)(rng() % (unsigned)(2 * avg + 8));
                    const int m = x.back() + g;
                    bool fr = true; for (int c : x) if (used[m - c]) { fr = false; break; }
                    if (!fr) continue;
                    for (int c : x) used[m - c] = 1;
                    x.push_back(m); placed = true;
                }
                ok = placed;
            }
            if (!ok) continue;
            const int P = x[d], B = T - 2 * P - 1;
            if (B < -2 || B > (even ? 66 : 130)) continue;   // outside the range where the test can act (it abstains above) or hopeless
            u64 nd[6], nc[6];
            build_state(x, d, 384, nd, nc, 6);
            const bool rej = ogr_rules::g1_node_reject(even, T, P, nd[0], nc[0], list_word0(x, d));
            const bool feas = oracle_pair(x, d, T, even);
            ++made; ++audited;
            if (rej) { ++rejected; check(!feas, "G1 rejected a feasible node: order " + std::to_string(n) + " P=" + std::to_string(P)); }
            else if (feas) ++kept_feasible; else ++kept_infeasible;
        }
    }
    std::printf("  oracle: %lld random prefixes at d* (orders 14..30): %lld rejected (all infeasible), %lld kept feasible, %lld kept infeasible (budget / window abstentions)\n", audited, rejected, kept_feasible, kept_infeasible);
    check(rejected > 0 && kept_feasible > 0, "the audit exercises rejection and acceptance");
    // negative / boundary tests on a fixed state: order 20 (even type? M = 19: odd), the bound B decides
    {
        const int n = 20, M = 19, d = ogr_profile::core_config(n).dstar;
        const std::vector<int> x{0, 1, 5, 12, 25, 27, 35, 41, 44};   // the optimal 9-mark ruler: a legal prefix of depth d* = 8 (only its DIST / COMP matter for the test)
        check((int)x.size() == d + 1, "boundary prefix has d* + 1 marks");
        // choose the ceiling so that the pair is just in or out of the bound: T = 2P + 1 + B with B scanned 0..70
        const int P = x[d];
        u64 nd[6], nc[6];
        build_state(x, d, 384, nd, nc, 6);
        int first_keep = -1;
        for (int B = 0; B <= 140; ++B) {
            const int Tt = 2 * P + 1 + B;
            const bool rej = ogr_rules::g1_node_reject((M & 1) == 0, Tt, P, nd[0], nc[0], list_word0(x, d));
            const bool feas = oracle_pair(x, d, Tt, (M & 1) == 0);
            if (rej) check(!feas, "boundary: rejected feasible B=" + std::to_string(B));
            if (!rej && first_keep < 0) first_keep = B;
            if (!rej && !feas) ++negative_ok;
        }
        check(first_keep > 0, "boundary: small B rejected, a bound with a feasible pair kept");
        std::printf("  boundary scan (order 20, P=%d): first kept B = %d, %lld kept-but-infeasible bounds (conservative abstentions)\n", P, first_keep, negative_ok);
    }
}

// ---------------------------------------------------------------------------------------------------------------------------------
static bool small_enough(const ChampionEngine& eng, int n, const std::vector<int>& stub) {
    StubControl ctl; StubSnapshot snap;
    StubWorkunit w{}; w.nMarks = n; w.diffs = stub; w.allow_custom_order = n < 20; w.ctl = &ctl; w.suspend_out = &snap;
    std::thread dog([&] { std::this_thread::sleep_for(std::chrono::milliseconds(150)); ctl.stop.store(true); });
    auto r = eng.run_stub(w);
    dog.join();
    return r.valid() && !r.suspended;
}

static void test_solve(const std::string& rulers_path) {
    auto rulers = load_rulers(rulers_path);
    ChampionEngine eng;
    if (!init_engine(eng)) { ++g_fail; return; }
    int cases = 0; u64 nodes32 = 0, nodes33 = 0;
    auto compare = [&](int n, const std::vector<int>& stub, const char* tag) {
        eng.set_order(n);
        StubWorkunit wu{}; wu.nMarks = n; wu.diffs = stub; wu.allow_custom_order = n < 20;
        auto r = eng.run_stub(wu);
        auto ref = solve_cpu_leafbatch(eng.spec(), n, stub, false, n < 20);
        auto ref32 = solve_cpu_leafbatch_baseline(eng.spec(), n, stub, false, n < 20);
        auto refw = solve_cpu_leafbatch_window(eng.spec(), n, stub, false, n < 20);
        const bool ok = r.valid() && ref.valid() && refw.valid() && ref32.valid() && r.nodes == ref.nodes && r.found == ref.found && r.first_len == ref.first_len &&
                        r.solution_digest == ref.solution_digest && ref.found == refw.found && ref.first_len == refw.first_len && ref.solution_digest == refw.solution_digest &&
                        r.nodes <= ref32.nodes + 0;
        if (!ok) std::printf("  MISMATCH %s n=%d: engine %llu/%llu ref %llu/%llu baseline %llu reference %llu/%llu\n", tag, n, (unsigned long long)r.nodes, (unsigned long long)r.found,
                             (unsigned long long)ref.nodes, (unsigned long long)ref.found, (unsigned long long)ref32.nodes, (unsigned long long)refw.nodes, (unsigned long long)refw.found);
        check(ok, std::string(tag) + " n=" + std::to_string(n));
        ++cases; nodes32 += ref32.nodes; nodes33 += r.nodes;
        return std::make_pair(r, refw);
    };
    std::mt19937_64 rng(0xC0DE33ULL);
    u64 found_total = 0; int kept = 0, crossing = 0;
    for (const auto& r : rulers) {
        const int n = (int)r.size();
        if (n < 16 || n > 19) continue;
        if (r[1] - r[0] > r.back() - r[n - 2]) continue;
        const int L = r.back(), M = n - 1, dstar = ogr_rules::dstar(M);
        for (int extra : {0, 3, 6}) {
            const int T = L + extra;
            std::string err;
            if (!eng.build_custom_order(n, T, &err)) { check(false, "custom order: " + err); continue; }
            int accepted = 0;
            for (int trial = 0; trial < 600 && accepted < 14; ++trial) {
                const int lo = (trial % 4 == 0) ? 4 : std::max(4, dstar - 1);       // a quarter of the trials start shallow (search loops), the rest straddle d* (replay)
                const int depth = lo + (int)(rng() % (unsigned)(M - 9 - lo + 1));   // lo .. M - 9
                std::vector<int> stub; std::vector<char> used(T + 2, 0); std::vector<int> marks{0};
                bool ok = true;
                const bool along = (trial & 1) == 0;
                std::vector<int> canon = r;
                { const int mid = 2 - (M & 1), p = (M - mid) / 2, q = p + mid;
                  if (canon[p] + canon[q] > canon[M] - 1) { std::reverse(canon.begin(), canon.end()); for (int& v : canon) v = L - v; } }
                for (int i = 1; i <= depth && ok; ++i) {
                    if (along) { const int g = canon[i] - canon[i - 1]; const int m = marks.back() + g; for (int c : marks) used[m - c] = 1; marks.push_back(m); stub.push_back(g); continue; }
                    int gap = 0;
                    for (int tries = 0; tries < 40; ++tries) {
                        const int avg = std::max(2, L / M);
                        const int g = 1 + (int)(rng() % (unsigned)(2 * avg + 6));
                        const int m = marks.back() + g;
                        if (m > T) continue;
                        bool free_ = true;
                        for (int c : marks) if (used[m - c]) { free_ = false; break; }
                        if (!free_) continue;
                        gap = g; break;
                    }
                    if (!gap) { ok = false; break; }
                    const int m = marks.back() + gap;
                    for (int c : marks) used[m - c] = 1;
                    marks.push_back(m); stub.push_back(gap);
                }
                if (!ok) continue;
                eng.set_order(n);
                if (ogr_spec::validate_stub(eng.spec(), n, stub, true) != ogr_spec::StubStatus::Ok) continue;
                StubWorkunit w{}; w.nMarks = n; w.diffs = stub; w.allow_custom_order = true;
                if (!small_enough(eng, n, stub)) continue;
                auto probe = eng.run_stub(w);
                if (probe.nodes < ((int)stub.size() >= dstar ? 150 : 2000)) continue;
                const auto both = compare(n, stub, "random prefix");
                found_total += both.first.found; ++accepted; ++kept;
                if ((int)stub.size() >= dstar) ++crossing;
            }
        }
    }
    std::printf("  solve: %d random prefixes kept (%d with the stub depth >= d*; found %llu solutions in total)\n", kept, crossing, (unsigned long long)found_total);
    check(kept >= 100 && found_total > 0 && crossing >= 20, "enough non-trivial random prefixes with solutions, some below d*");
    // witness suffixes of the canonical orders 20..30 (frozen ceilings): the engine must find the ruler
    for (auto r : rulers) {
        const int n = (int)r.size();
        if (n < 21) continue;
        const int M = n - 1, mid = 2 - (M & 1), p = (M - mid) / 2, q = p + mid;
        if (r[p] + r[q] > r[M] - 1) { const int L = r.back(); std::reverse(r.begin(), r.end()); for (int& v : r) v = L - v; }
        std::vector<int> stub;
        const int depth = (n == 30) ? 18 : n - 11;
        for (int i = 1; i <= depth; ++i) stub.push_back(r[i] - r[i - 1]);
        const auto both = compare(n, stub, "witness suffix");
        check(both.first.found >= 1 && both.first.first_len == r.back(), "witness suffix finds the ruler n=" + std::to_string(n));
        // depth below d*: the same ruler from a shallower stub (G1 / C2 act inside the search loops)
        if (n >= 25) {
            std::vector<int> shallow(stub.begin(), stub.begin() + std::min<int>((int)stub.size(), n - 5 > 14 ? 12 : 10));
            if (small_enough(eng, n, shallow)) { const auto b2 = compare(n, shallow, "witness shallow"); check(b2.first.found >= 1, "shallow witness stub finds the ruler n=" + std::to_string(n)); }
        }
    }
    std::printf("  solve: %d cases, baseline reference nodes %llu, OGR-NG v3 engine nodes %llu\n", cases, (unsigned long long)nodes32, (unsigned long long)nodes33);
}

// ---------------------------------------------------------------------------------------------------------------------------------
static std::string g_csv;
static void test_panel(const std::string& path, int stride) {
    std::ifstream in(path);
    if (!in) { check(false, "cannot open " + path); return; }
    ChampionEngine eng;
    if (!init_engine(eng)) { ++g_fail; return; }
    FILE* csv = g_csv.empty() ? nullptr : std::fopen(g_csv.c_str(), "w");
    std::string line; int idx = 0, compared = 0, bad = 0, order = 0;
    u64 n33 = 0, n32 = 0, found = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line);
        long long id; int n; is >> id >> n;
        std::vector<int> d; for (int g; is >> g;) d.push_back(g);
        if (idx++ % stride) continue;
        if (n != order) { order = n; eng.set_order(n); }
        StubWorkunit wu{}; wu.nMarks = n; wu.diffs = d;
        auto r = eng.run_stub(wu);
        auto ref = solve_cpu_leafbatch(eng.spec(), n, d, false, false);
        auto r32 = solve_cpu_leafbatch_baseline(eng.spec(), n, d, false, false);
        const bool ok = r.valid() && ref.valid() && r.nodes == ref.nodes && r.found == ref.found && r.first_len == ref.first_len && r.solution_digest == ref.solution_digest;
        if (!ok && bad++ < 5) std::printf("  MISMATCH id=%lld n=%d: engine %llu ref %llu\n", id, n, (unsigned long long)r.nodes, (unsigned long long)ref.nodes);
        n33 += r.nodes; n32 += r32.nodes; found += r.found; ++compared;
        if (csv) std::fprintf(csv, "%llu %llu %llu %llu\n", (unsigned long long)id, (unsigned long long)r.nodes, (unsigned long long)r.found, (unsigned long long)r.solution_digest);
    }
    if (csv) std::fclose(csv);
    std::printf("  panel %s: %d stubs, engine == reference on all but %d; nodes OGR-NG v3 %llu, baseline %llu (%.4f), found %llu\n", path.c_str(), compared, bad, (unsigned long long)n33, (unsigned long long)n32, n32 ? (double)n33 / n32 : 0.0, (unsigned long long)found);
    check(bad == 0 && compared > 0, "panel: engine equals the scalar reference");
}

// ---------------------------------------------------------------------------------------------------------------------------------
static void test_probes(int order, int samples) {
    ChampionEngine eng;
    if (!init_engine(eng)) { ++g_fail; return; }
    eng.set_order(order);
    if (order < 20) { std::string e; if (!eng.build_custom_order(order, ogr_spec::PROVEN_OGR_LB[order - 1], &e)) { check(false, "custom order: " + e); return; } }
    const ogr_profile::CoreConfig cfg = ogr_profile::core_config(order);
    const int M = order - 1, T = eng.spec().target_len[order];
    std::mt19937_64 rng(0x7777ULL + (unsigned)order);
    int compared = 0, c2_cut = 0, g1_cut = 0; long long counted_total = 0;
    for (int s = 0; s < samples; ++s) {
        const int depth = 1 + (int)(rng() % 6);
        std::vector<int> d; std::vector<char> used(1100, 0); std::vector<int> marks{0};
        bool ok = true;
        for (int i = 1; i <= depth && ok; ++i) {
            bool placed = false;
            for (int tries = 0; tries < 60 && !placed; ++tries) {
                const int avg = std::max(2, T / M);
                const int g = 1 + (int)(rng() % (unsigned)(2 * avg + 6));
                const int m = marks.back() + g;
                bool fr = m < T; for (int c : marks) if (used[m - c]) { fr = false; break; }
                if (!fr) continue;
                for (int c : marks) used[m - c] = 1;
                marks.push_back(m); d.push_back(g); placed = true;
            }
            ok = placed;
        }
        if (!ok) continue;
        std::vector<u8> ce, ch;
        const bool a = eng.counted_children(order, d, ce, order < 20);
        const bool b = host_count::counted_children(eng.spec(), order, d, ch, order < 20);
        if (a != b) { check(false, "counted_children validity differs"); continue; }
        if (!a) continue;
        ++compared;
        long long ne = 0;
        for (int m = 0; m < 1024; ++m) { if (ce[m] != ch[m]) { check(false, "counted_children differs at mark " + std::to_string(m)); break; } ne += ce[m]; }
        counted_total += ne;
        // C2 at depth+1 <= c2_dmax: the counted children are exactly the free positions within the limit whose span is allowed (checked through the definition)
        if (cfg.c2 && depth + 1 <= cfg.c2_dmax) for (int m = 0; m < 1024; ++m) if (ce[m]) { check(!ogr_rules::c2_violated(M, depth + 1, m, T), "a C2-violating child was counted"); ++c2_cut; }
        if (depth + 1 == cfg.dstar) ++g1_cut;
    }
    std::printf("  probes order %d: %d random prefixes (depths 1..6), engine == host replay, %lld counted children (C2-checked %d)\n", order, compared, counted_total, c2_cut);
    check(compared >= samples / 2, "enough valid prefixes");
}

int main(int argc, char** argv) {
    ogr_test_lower_process_priority();
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::vector<std::string> a(argv + 1, argv + argc);
    std::string rulers = "data/profile/optimal_rulers.txt";
    for (size_t i = 0; i < a.size();) {
        if (a[i] == "--cache-dir" && i + 1 < a.size()) { g_cache = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); }
        else if (a[i] == "--csv" && i + 1 < a.size()) { g_csv = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); }
        else if (a[i] == "--rulers" && i + 1 < a.size()) { rulers = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); }
        else ++i;
    }
    const std::string c = a.empty() ? "all" : a[0];
    if (c == "unit" || c == "all") { std::printf("== unit\n"); test_unit(); }
    if (c == "witness" || c == "all") { std::printf("== witness\n"); test_witness(rulers); }
    if (c == "oracle" || c == "all") { std::printf("== oracle\n"); test_oracle(a.size() > 1 ? atoll(a[1].c_str()) : 4000); }
    if (c == "solve" || c == "all") { std::printf("== solve\n"); test_solve(rulers); }
    if (c == "panel" && a.size() > 1) { std::printf("== panel\n"); test_panel(a[1], a.size() > 2 ? std::max(1, atoi(a[2].c_str())) : 1); }
    if (c == "probes" || c == "all") { std::printf("== probes\n"); for (int n : {29, 30, 20, 16}) test_probes(n, a.size() > 2 ? atoi(a[2].c_str()) : 400); }
    std::printf("%s\n", g_fail ? "FAILED" : "PASS");
    return g_fail ? 1 : 0;
}
