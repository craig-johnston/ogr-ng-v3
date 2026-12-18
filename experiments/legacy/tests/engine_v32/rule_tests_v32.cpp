// v3.2 rule tests: soundness and exactness of the late price rule (docs/SPEC_V32.md).
//   rule_tests_v32 bank                     embedded bank: CRC, loader, mutation fuzz (every digit of every line), structural negatives
//   rule_tests_v32 simd [trials]            AVX2 gate == scalar spec gate, random states, all k
//   rule_tests_v32 witness [rulers.txt]     known optimal rulers 2..28 and the 29/30 witnesses, both orientations, every prefix state: the
//                                           scalar gate never rejects the real continuation and never limits it below the real next gap;
//                                           the full v3.2 per-node limit never rejects the canonical orientation
//   rule_tests_v32 solve [cache]            deep stubs of orders 16..19 (rule active) and witness suffixes of orders 21..30: CPU engine ==
//                                           scalar v3.2 reference node for node; solution set (found, first length, XOR digest) == v3.1
//   rule_tests_v32 all [rulers.txt] [cache] everything
#include "../../src/cpu/ogr_v32_champion.h"
#include "../../tools/ogr_verify/ref_engines_v32.h"
#include <fstream>
#include <random>
#include <sstream>
#include <thread>

using namespace ogr_v32_cpu;

static int g_fail = 0;
static std::string g_cache;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++g_fail; std::printf("  FAIL: %s\n", what.c_str()); }
}

static bool init_engine(V32ChampionEngine& e) {
    std::string err;
    if (!e.init_cached(16, &err, g_cache)) { std::fprintf(stderr, "engine init failed: %s\n", err.c_str()); return false; }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------------------
static void test_bank() {
    using namespace ogr32_spec;
    const LateBank& b = late_bank_0();
    check(b.loaded && b.text_crc32 == EXPECTED_V32_LATE_BANK_0_TEXT_CRC32, "bank 0 loaded with the pinned CRC");
    check(bank_set_crc32() == b.text_crc32, "bank set CRC");
    // every k in 7..14 has 8 cuts with sane coefficients
    for (int k = LATE_KMIN; k <= LATE_KMAX; ++k)
        for (int l = 0; l < LATE_LANES; ++l) {
            const LateCut& c = b.cut[k][l];
            check(c.v > 0 && c.b >= 0 && c.b <= c.v && c.profit > 0, "cut " + std::to_string(k) + "/" + std::to_string(l) + " sane");
        }
    // mutation fuzz: change each digit of each line to another digit: the text CRC must change, and the loader must never crash
    long long muts = 0, parse_rejected = 0;
    std::vector<std::string> lines(LATE_BANK_0_LINES, LATE_BANK_0_LINES + LATE_BANK_0_NLINES);
    std::vector<const char*> ptr(lines.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        for (size_t j = 0; j < lines[i].size(); ++j) {
            if (!std::isdigit((unsigned char)lines[i][j])) continue;
            const char old = lines[i][j];
            lines[i][j] = (char)('0' + ((old - '0') + 1 + (int)((i + j) % 9)) % 10);
            if (lines[i][j] == old) lines[i][j] = (char)('0' + ((old - '0') + 1) % 10);
            for (size_t t = 0; t < lines.size(); ++t) ptr[t] = lines[t].c_str();
            LateBank tmp; std::string err;
            const bool ok = parse_late_bank(ptr.data(), (int)lines.size(), tmp, &err);
            const u32 crc = late_bank_text_crc32(ptr.data(), (int)lines.size());
            ++muts;
            if (!ok) ++parse_rejected;
            if (crc == EXPECTED_V32_LATE_BANK_0_TEXT_CRC32) check(false, "mutation not detected by CRC");
            lines[i][j] = old;
        }
    }
    std::printf("  bank: %lld single-digit mutations, CRC detected all, loader rejected %lld structurally\n", muts, parse_rejected);
    // structural negatives
    auto reject = [&](std::vector<std::string> v, const char* what) {
        std::vector<const char*> p; for (auto& s : v) p.push_back(s.c_str());
        LateBank tmp; std::string err;
        check(!parse_late_bank(p.data(), (int)v.size(), tmp, &err), std::string("loader must reject: ") + what);
    };
    { auto v = lines; v.pop_back(); reject(v, "missing line"); }
    { auto v = lines; v[3] += " 5"; reject(v, "trailing token"); }
    { auto v = lines; v[0][0] = '8'; reject(v, "wrong k"); }
    { auto v = lines; v[5] = "7 1 1 1 33 1 4 4"; reject(v, "repeated pair id"); }
    { auto v = lines; v[5] = "7 1 1 300 33 1 4"; reject(v, "multiplier over 270"); }
    { auto v = lines; v[5] = "7 1 1 1 34 1 4"; reject(v, "width not 1 mod 16"); }
    { auto v = lines; v[5] = "7 1 1 1 33 9999 4"; reject(v, "subset size over the pair count"); }
    std::printf("  bank: CRC 0x%08X, %d lines\n", b.text_crc32, LATE_BANK_0_NLINES);
}

// ---------------------------------------------------------------------------------------------------------------------------------
static void test_simd(long long trials_per_k) {
    V32ChampionEngine eng;
    if (!init_engine(eng)) { ++g_fail; return; }
    const V32HotContext* ctx = &eng.mutable_hot_ctx_for_testing();
    const auto& bank = ogr32_spec::late_bank_0();
    std::mt19937_64 rng(0x32C0FFEEULL);
    long long n = 0, bad = 0, rejects = 0, narrowed = 0;
    for (int k = 7; k <= 14; ++k) {
        for (long long it = 0; it < trials_per_k; ++it) {
            const u64 dens = rng() % 4;
            auto rnd = [&]() { u64 x = rng(); if (dens == 1) x &= rng(); if (dens == 2) x |= rng(); if (dens == 3) x = rng() & rng() & rng(); return x; };
            const u64 d0 = rnd(), d1 = rnd();
            const int H = 1 + (int)(rng() % 700), g = 1 + (int)(rng() % 140), mark = 1 + (int)(rng() % 700), fb = 1 + (int)(rng() % 70);
            const int lim0 = mark + (int)(rng() % 400);
            u64 l0 = 0, l1 = 0;
            if (g <= 64) l0 = 1ULL << (64 - g); else if (g <= 128) l1 = 1ULL << (128 - g);
            int la = lim0, lb = lim0;
            const bool ra = late_gate_avx2(ctx, ctx->late[LATE_BANK_INDEX][k], H, mark, fb, la, d0, d1, l0, l1);
            const bool rb = ogr32_spec::late_gate(bank, k, H, mark, fb, lb, d0, d1, g < 129 ? g : 129);
            ++n; if (!rb) ++rejects; if (lb < lim0) ++narrowed;
            if (ra != rb || la != lb) { if (bad++ < 5) std::printf("  MISMATCH k=%d H=%d g=%d mark=%d fb=%d: avx2 %d/%d scalar %d/%d\n", k, H, g, mark, fb, (int)ra, la, (int)rb, lb); }
        }
    }
    std::printf("  simd: %lld random states, %lld mismatches (%lld rejected, %lld narrowed)\n", n, bad, rejects, narrowed);
    check(bad == 0, "AVX2 gate equals the scalar gate");
    check(rejects > n / 20 && narrowed > n / 10, "random states exercise rejection and narrowing");
}

// ---------------------------------------------------------------------------------------------------------------------------------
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

static void test_witness(const std::string& rulers_path) {
    auto rulers = load_rulers(rulers_path);
    check(rulers.size() >= 30, "ruler file has the optimal rulers 2..28 and the 29/30 witnesses");
    V32ChampionEngine eng;
    if (!init_engine(eng)) { ++g_fail; return; }
    const auto& bank = ogr32_spec::late_bank_0();
    long long gate_states = 0, gate_active = 0, spec_states = 0, narrowing = 0;
    int orders_seen = 0; unsigned seen = 0;
    for (auto r : rulers) {
        const int n = (int)r.size();
        if (n < 8) continue;
        seen |= 1u << n;
        for (int orient = 0; orient < 2; ++orient) {
            std::vector<int> x = r;
            if (orient) { const int L = x.back(); std::reverse(x.begin(), x.end()); for (int& a : x) a = L - a; }
            const int M = n - 1, L = x.back();
            // (1) scalar gate on every prefix state with 7 <= k <= 14, ceiling = the ruler's own length (hk = L - mark): the real
            //     continuation (next mark and everything after it) must survive; no orientation or symmetry assumption is used
            for (int d = 1; d + 1 <= M; ++d) {
                const int k = M - d;   // marks still to place after the mark at depth d (k = M - next_d + 1 with next_d = d + 1)
                if (k < ogr32_spec::LATE_KMIN || k > ogr32_spec::LATE_KMAX) continue;
                u64 nd[6], nc[6];
                build_state(x, d, 384, nd, nc, 6);
                const int mark = x[d], g = std::min(129, mark - x[d - 1]), H = L - mark;
                const int next_gap = x[d + 1] - x[d];
                int lim = mark + 100000;
                const bool pass = ogr32_spec::late_gate(bank, k, H, mark, 1, lim, nd[0], nd[1], g);
                ++gate_states;
                if (!pass || lim < mark + next_gap) {
                    check(false, "late gate lost the real continuation: n=" + std::to_string(n) + " orient=" + std::to_string(orient) + " d=" + std::to_string(d));
                }
                if (lim < mark + 400) ++narrowing;
                ++gate_active;
            }
            // (2) the full v3.2 per-node limit on the canonical orientation (the symmetry rule picks one of the two)
            const int mid = 2 - (M & 1), p = (M - mid) / 2, q = p + mid;
            if (n < 20 && !(n >= 4)) continue;
            if (x[p] + x[q] > x[M] - 1) continue;   // not the canonical orientation
            ogr29_spec::CanonicalSpecTables& spec = eng.mutable_spec_for_testing();
            if (n < 20) { std::string err; if (!eng.build_custom_order(n, L, &err)) { check(false, "custom order " + std::to_string(n) + ": " + err); continue; } }
            const int T = spec.target_len[n];
            check(T >= L, "target length covers the ruler");
            const int W = ogr29_spec::canon_bitmap_bits_for_len(T), words = W >> 6;
            for (int d = 1; d + 1 <= M; ++d) {
                u64 nd[6], nc[6];
                build_state(x, d, W, nd, nc, words);
                const int next_d = d + 1, mark = x[d];
                const int hm = (next_d > p) ? x[p] : 0, hm2 = (next_d > q) ? x[q] : 0;
                const int fb = ogr29_spec::firstblank_W(nc, words);
                const int lim = ogr32_spec::compute_canonical_child_limit_v32(spec, &bank, n, next_d, mark, hm, hm2, nd, nc, fb, mark - x[d - 1]);
                ++spec_states;
                if (lim == 0 || mark + fb > lim || x[d + 1] > lim)
                    check(false, "v3.2 limit lost the real continuation: n=" + std::to_string(n) + " d=" + std::to_string(d));
            }
        }
    }
    ++orders_seen;
    std::printf("  witness: %lld late-gate prefix states (both orientations), %lld full-spec prefix states (canonical orientation), orders seen mask 0x%X\n",
                gate_states, spec_states, seen);
    check(gate_states >= 250 && spec_states >= 300, "enough witness states");
    for (int n = 8; n <= 30; ++n) check(seen & (1u << n), "order " + std::to_string(n) + " present in the ruler file");
}

// ---------------------------------------------------------------------------------------------------------------------------------
// true if the stub finishes within about 0.15 s on the engine (a watchdog suspends larger ones through the engine's own stop control)
static bool small_enough(const V32ChampionEngine& eng, int n, const std::vector<int>& stub) {
    V32StubControl ctl; V32StubSnapshot snap;
    V32StubWorkunit w{}; w.nMarks = n; w.diffs = stub; w.allow_custom_order = n < 20; w.ctl = &ctl; w.suspend_out = &snap;
    std::thread dog([&] { std::this_thread::sleep_for(std::chrono::milliseconds(150)); ctl.stop.store(true); });
    auto r = eng.run_stub(w);
    dog.join();
    return r.valid() && !r.suspended;
}

// Optional large corpus: every Golomb ruler with n = 8..16 marks and length <= optimum + 15 (files rulers_<n>_15.txt, one ruler per line,
// 265,775 rulers in total; from the earlier v3.1 audit, not part of the repository). The scalar late gate must keep the real continuation of
// every ruler, both orientations, at every prefix state with 7 <= k <= 14 (ceiling = the ruler's length).
static void test_corpus(const std::string& dir, int mutate = 0) {
    ogr32_spec::LateBank bank = ogr32_spec::late_bank_0();
    // mutate > 0: make every cut stronger by that many units of profit (an UNSOUND bank); the corpus must then lose continuations (test power)
    for (int k = ogr32_spec::LATE_KMIN; k <= ogr32_spec::LATE_KMAX; ++k) for (int l = 0; l < ogr32_spec::LATE_LANES; ++l) bank.cut[k][l].profit += mutate;
    long long rulers = 0, states = 0, narrowed = 0, bad = 0;
    for (int n = 8; n <= 16; ++n) {
        auto list = load_rulers(dir + "/rulers_" + std::to_string(n) + "_15.txt");
        if (list.empty()) { std::printf("  corpus file for n=%d not found in %s\n", n, dir.c_str()); ++g_fail; return; }
        for (auto x0 : list) {
            for (int orient = 0; orient < 2; ++orient) {
                std::vector<int> x = x0;
                if (orient) { const int L = x.back(); std::reverse(x.begin(), x.end()); for (int& a : x) a = L - a; }
                const int M = n - 1, L = x.back();
                u64 nd[2] = {0, 0};
                for (int d = 1; d + 1 <= M; ++d) {
                    for (int c = 0; c < d; ++c) { const int diff = x[d] - x[c]; if (diff <= 64) nd[0] |= 1ULL << (64 - diff); else if (diff <= 128) nd[1] |= 1ULL << (128 - diff); }
                    const int k = M - d;
                    if (k < ogr32_spec::LATE_KMIN || k > ogr32_spec::LATE_KMAX) continue;
                    const int mark = x[d], g = std::min(129, mark - x[d - 1]);
                    int lim = mark + 100000;
                    const bool pass = ogr32_spec::late_gate(bank, k, L - mark, mark, 1, lim, nd[0], nd[1], g);
                    ++states;
                    if (!pass || lim < x[d + 1]) { if (bad++ < 5) std::printf("  LOST n=%d d=%d\n", n, d); }
                    if (lim - x[d + 1] <= 2) ++narrowed;
                }
            }
            ++rulers;
        }
    }
    std::printf("  corpus: %lld rulers (both orientations), %lld prefix states, %lld within 2 of the real next mark, %lld lost continuations\n", rulers, states, narrowed, bad);
    if (mutate) check(bad > 0, "test power: an unsound bank (profit + " + std::to_string(mutate) + ") must lose continuations");
    else check(bad == 0 && rulers == 265775, "corpus: no continuation lost, 265,775 rulers");
}

static void test_solve(const std::string& rulers_path) {
    auto rulers = load_rulers(rulers_path);
    V32ChampionEngine eng;
    if (!init_engine(eng)) { ++g_fail; return; }
    int cases = 0; u64 nodes31 = 0, nodes32 = 0;
    auto compare = [&](int n, const std::vector<int>& stub, const char* tag) {
        V32StubWorkunit wu{}; wu.nMarks = n; wu.diffs = stub; wu.allow_custom_order = n < 20;
        auto r = eng.run_stub(wu);
        auto ref = solve_cpu_leafbatch_v32(eng.spec(), n, stub, false, n < 20);
        auto ref31 = solve_cpu_leafbatch(eng.spec(), n, stub, false, n < 20);
        const bool ok = r.valid() && ref.valid() && ref31.valid() && r.nodes == ref.nodes && r.found == ref.found && r.first_len == ref.first_len &&
                        r.solution_digest == ref.solution_digest && ref.found == ref31.found && ref.first_len == ref31.first_len &&
                        ref.solution_digest == ref31.solution_digest;
        if (!ok) std::printf("  MISMATCH %s n=%d: engine %llu/%llu ref %llu/%llu v3.1 %llu/%llu\n", tag, n, (unsigned long long)r.nodes, (unsigned long long)r.found,
                             (unsigned long long)ref.nodes, (unsigned long long)ref.found, (unsigned long long)ref31.nodes, (unsigned long long)ref31.found);
        check(ok, std::string(tag) + " n=" + std::to_string(n));
        ++cases; nodes31 += ref31.nodes; nodes32 += r.nodes;
        return std::make_pair(r, ref31);
    };
    // Random legal prefixes of the custom orders 16..19, where the late rule is active (k = 7, 8 past the midpoint), at ceilings T = L (the optimum),
    // L + 3 and L + 6 (more solutions): CPU engine == scalar v3.2 reference node for node, and the complete solution set equals the v3.1 one.
    // Prefixes are drawn as random Golomb gap sequences; only subtrees of 2,000 to a few million nodes are kept.
    std::mt19937_64 rng(0xC0DE32ULL);
    u64 found_total = 0; int kept = 0;
    for (const auto& r : rulers) {
        const int n = (int)r.size();
        if (n < 16 || n > 19) continue;
        if (r[1] - r[0] > r.back() - r[n - 2]) continue;   // one orientation of each optimal ruler gives the ceiling; both are the same length
        const int L = r.back(), M = n - 1;
        for (int extra : {0, 3, 6}) {
            const int T = L + extra;
            std::string err;
            if (!eng.build_custom_order(n, T, &err)) { check(false, "custom order: " + err); continue; }
            int accepted = 0;
            for (int trial = 0; trial < 600 && accepted < 14; ++trial) {
                const int depth = 5 + (int)(rng() % (unsigned)(M - 9 - 5 + 1));   // 5 .. M - 9
                std::vector<int> stub; std::vector<char> used(T + 2, 0); std::vector<int> marks{0};
                bool ok = true;
                const bool along = (trial & 1) == 0;   // half of the prefixes follow the optimal ruler (canonical orientation): solutions exist below them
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
                if (ogr29_spec::validate_stub(eng.spec(), n, stub, true) != ogr29_spec::StubStatus::Ok) continue;
                V32StubWorkunit w{}; w.nMarks = n; w.diffs = stub; w.allow_custom_order = true;
                if (!small_enough(eng, n, stub)) continue;
                auto probe = eng.run_stub(w);
                if (probe.nodes < 2000) continue;
                const auto both = compare(n, stub, "random prefix");
                found_total += both.first.found; ++accepted; ++kept;
            }
        }
    }
    std::printf("  solve: %d random prefixes kept (found %llu solutions in total)\n", kept, (unsigned long long)found_total);
    check(kept >= 100 && found_total > 0, "enough non-trivial random prefixes with solutions");
    // witness suffixes of the canonical orders 20..30 (frozen ceilings): the engine must find the ruler (found >= 1, first length = its length)
    for (auto r : rulers) {
        const int n = (int)r.size();
        if (n < 21) continue;
        const int M = n - 1, mid = 2 - (M & 1), p = (M - mid) / 2, q = p + mid;
        if (r[p] + r[q] > r[M] - 1) { const int L = r.back(); std::reverse(r.begin(), r.end()); for (int& v : r) v = L - v; }   // canonical orientation
        std::vector<int> stub;
        const int depth = (n == 30) ? 18 : n - 11;
        for (int i = 1; i <= depth; ++i) stub.push_back(r[i] - r[i - 1]);
        const auto both = compare(n, stub, "witness suffix");
        check(both.first.found >= 1 && both.first.first_len == r.back(), "witness suffix finds the ruler n=" + std::to_string(n));
    }
    std::printf("  solve: %d cases, v3.1 reference nodes %llu, v3.2 engine nodes %llu\n", cases, (unsigned long long)nodes31, (unsigned long long)nodes32);
}

// Strict ceilings (622 / 679) next to the inclusive ones (623 / 680): the per-order tables are rebuilt for the ceiling in memory; the CPU engine must equal the
// scalar reference node for node and solution for solution on survey stubs, the strict count of every stub must not exceed its inclusive count, and the
// bitmap width and the proven lower bounds must allow the ceiling (PROVEN_OGR_LB[n - 1] <= T).
static void test_strict(const std::string& dir) {
    long long stubs_total = 0, fewer = 0, equal_ = 0;
    for (int n : {29, 30}) {
        auto items = load_rulers(dir + "/strict_stubs_n" + std::to_string(n) + ".txt");   // "id n d1 d2 ...": the first two numbers are not gaps
        if (items.empty()) { check(false, "strict stub file missing"); return; }
        const int inclusive = n == 29 ? 623 : 680;
        std::vector<u64> nodes_inc;
        for (int T : {inclusive, inclusive - 1}) {
            V32ChampionEngine eng;
            if (!init_engine(eng)) { ++g_fail; return; }
            auto& spec = eng.mutable_spec_for_testing();
            check(ogr29_spec::PROVEN_OGR_LB[n - 1] <= T, "proven lower bound allows the ceiling");
            check(ogr29_spec::canon_bitmap_bits_for_len(T) == ogr29_spec::canon_bitmap_bits_for_len(inclusive), "bitmap width equal at the strict ceiling");
            spec.build_order_pchoose(n, T, 4);
            eng.rebuild_hot_context_from_spec();
            u64 total = 0; int mism = 0;
            for (size_t i = 0; i < items.size(); ++i) {
                std::vector<int> d(items[i].begin() + 2, items[i].end());
                V32StubWorkunit w{}; w.nMarks = n; w.diffs = d;
                auto r = eng.run_stub(w);
                auto ref = solve_cpu_leafbatch_v32(eng.spec(), n, d, false, false);
                if (!(r.valid() && ref.valid() && r.nodes == ref.nodes && r.found == ref.found && r.solution_digest == ref.solution_digest)) ++mism;
                total += r.nodes;
                if (T == inclusive) nodes_inc.push_back(r.nodes);
                else { ++stubs_total; if (r.nodes > nodes_inc[i]) check(false, "strict count above the inclusive count"); else if (r.nodes < nodes_inc[i]) ++fewer; else ++equal_; }
            }
            std::printf("  strict test: order %d ceiling %d: %zu stubs, nodes %llu, engine != reference on %d stubs\n", n, T, items.size(), (unsigned long long)total, mism);
            check(mism == 0, "engine equals the scalar reference at ceiling " + std::to_string(T));
        }
    }
    std::printf("  strict test: strict count lower than the inclusive count on %lld of %lld stubs, equal on %lld\n", fewer, stubs_total, equal_);
}

int main(int argc, char** argv) {
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::vector<std::string> a(argv + 1, argv + argc);
    std::string rulers = "data/v32/optimal_rulers.txt";
    for (size_t i = 0; i < a.size();) {
        if (a[i] == "--cache-dir" && i + 1 < a.size()) { g_cache = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); }
        else if (a[i] == "--rulers" && i + 1 < a.size()) { rulers = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); }
        else ++i;
    }
    const std::string c = a.empty() ? "all" : a[0];
    if (c == "bank" || c == "all") { std::printf("== bank\n"); test_bank(); }
    if (c == "simd" || c == "all") { std::printf("== simd\n"); test_simd(a.size() > 1 ? atoll(a[1].c_str()) : 1500000); }
    if (c == "witness" || c == "all") { std::printf("== witness\n"); test_witness(rulers); }
    if (c == "corpus") { std::printf("== corpus\n"); test_corpus(a.size() > 1 ? a[1] : "corpus", a.size() > 2 ? atoi(a[2].c_str()) : 0); }
    if (c == "strict" || c == "all") { std::printf("== strict\n"); test_strict(a.size() > 1 ? a[1] : "tests/engine_v32/cases"); }
    if (c == "solve" || c == "all") { std::printf("== solve\n"); test_solve(rulers); }
    std::printf("%s\n", g_fail ? "FAILED" : "PASS");
    return g_fail ? 1 : 0;
}
