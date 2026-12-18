// ogr_verify: independent verification of the OGR-NG v3 profile. Uses only the spec headers, the reference engines (ref_engine.h) and pure integer code;
// it links no production engine.
//   ogr_verify spec  [--quick|--full]   tables and the two core fingerprints, certificates, golden counts (scalar reference vs the golden values, solution
//                                       sets vs the reference), the late-bank file against the embedded bank
//   ogr_verify rules [--quick|--full]   late price rule oracle: the bank, the optimal rulers 2..30, exhaustive integer enumeration of all rulers of 9..11
//                                       (quick) / 9..12 (full) marks up to optimum + 8, prefix states with 7 <= k <= 14, both orientations
//   ogr_verify all   [--quick|--full]
// Tables: --cache-dir DIR (cache ogr_b16.tables, built by ogr_tables build), --choose16 FILE, --no-cache.
// Exit code 0 = all checks passed, 1 = a check failed, 2 = usage or setup error.
#define NOMINMAX
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "ref_engine.h"
#include "spec_tables.h"
#include "../../src/spec/late_rule.h"
#include "../../src/spec/profile.h"
#include "../../src/spec/rules.h"
#include "../../tests/engine/golden.h"
#include "../common/screen_keys.h"

namespace {

int g_checks = 0, g_fail = 0;
void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) { ++g_fail; std::printf("  FAIL: %s\n", what.c_str()); }
}

std::string find_file(const std::string& rel, const char* argv0) {
    std::string s = argv0; size_t p = s.find_last_of("/\\"); const std::string d = p == std::string::npos ? "." : s.substr(0, p);
    for (const std::string& pre : {std::string(""), d + "/", d + "/../../", d + "/../../../"}) { std::ifstream f(pre + rel); if (f) return pre + rel; }
    return rel;
}

// ---- tables, fingerprint, certificates -----------------------------------------------------------------------------------------------------------------
void verify_tables(ogr_spec::CanonicalSpecTables& spec, const char* argv0) {
    std::printf("== tables and profile identity\n");
    check(spec.verify_frozen_crcs(), "table CRCs equal the frozen constants (B16 tables)");
    check(ogr_late::late_bank_0().loaded && ogr_late::late_bank_0().text_crc32 == ogr_late::EXPECTED_LATE_BANK_0_TEXT_CRC32, "embedded late bank loads with its pinned CRC");
    for (int order : {29, 30}) {
        const uint32_t fp = ogr_profile::compute_protocol_spec_crc32(order, spec, ogr_late::bank_set_crc32());
        const uint32_t want = order == 29 ? ogr_profile::EXPECTED_N29_SPEC_CRC32 : ogr_profile::EXPECTED_N30_SPEC_CRC32;
        std::printf("  order %d core fingerprint 0x%08X (pinned 0x%08X)\n", order, fp, want);
        check(fp == want, "order " + std::to_string(order) + " fingerprint equals the pinned value");
        check(ogr_profile::core_fingerprint(order) == fp, "order " + std::to_string(order) + ": the table-free fingerprint equals the one computed from the loaded tables");
    }
    check(ogr_late::LATE_RULES_WORD == 0x02010E07u, "rules word 0x02010E07 (late range 7..14, arithmetic id 1, no WT)");
    // the bank file equals the embedded bank
    {
        std::ifstream in(find_file("data/profile/late_bank.cert", argv0), std::ios::binary);
        std::stringstream ss; ss << in.rdbuf(); std::string t = ss.str(); t.erase(std::remove(t.begin(), t.end(), '\r'), t.end());
        check(in && ogr_screen::crc32_text(t) == ogr_late::EXPECTED_LATE_BANK_0_TEXT_CRC32, "data/profile/late_bank.cert equals the embedded bank (CRC-32)");
    }
    std::string e1, e2;
    ogr_screen::PrefixKey pk; ogr_screen::RankScreen rs;
    check(pk.load(find_file("data/profile/prefix_key.cert", argv0), 29, 10, e1), "prefix key certificate: " + e1);
    check(rs.load(find_file("data/profile/rank_screen.cert", argv0), e2), "rank screen certificate: " + e2);
    // target ceilings: the profile is inclusive (623 / 680)
    check(spec.target_len[29] == 623 && spec.target_len[30] == 680, "ceilings 623 / 680 (inclusive profile)");
}

// ---- golden vectors: scalar reference against the golden values; solution sets against the reference --------------------------------------------
void verify_golden(ogr_spec::CanonicalSpecTables& spec) {
    std::printf("== golden vectors (reference solver, OGR-NG v3 rules)\n");
    uint64_t s20 = 0, s30 = 0; int sol = 0;
    for (int i = 0; i < 24; ++i) {
        const auto& v = i < 20 ? ogr_spec::GOLDEN_VECTORS_20[i] : ogr_spec::GOLDEN_VECTORS_OGR30[i - 20];
        std::vector<int> d(v.diffs, v.diffs + v.length);
        const ConsensusResult r = solve_cpu_leafbatch(spec, v.marks, d, false, false);
        const ConsensusResult rw = solve_cpu_leafbatch_window(spec, v.marks, d, false, false);
        check(r.valid() && rw.valid(), "vector " + std::to_string(v.id) + " valid");
        check(r.nodes == golden::NODES[v.id - 1], "vector " + std::to_string(v.id) + " nodes " + std::to_string(r.nodes) + " == frozen " + std::to_string(golden::NODES[v.id - 1]));
        check(r.found == v.expected_found && (!v.expected_found || r.first_len == v.expected_first_len), "vector " + std::to_string(v.id) + " found / first length as expected");
        check(r.found == rw.found && r.first_len == rw.first_len && r.solution_digest == rw.solution_digest, "vector " + std::to_string(v.id) + " solution set equals the reference");
        (i < 20 ? s20 : s30) += r.nodes; sol += (int)r.found;
    }
    std::printf("  golden-20 %llu (frozen %llu), OGR-30 vectors %llu (frozen %llu), %d solutions\n", (unsigned long long)s20, (unsigned long long)golden::SUM_20, (unsigned long long)s30, (unsigned long long)golden::SUM_OGR30, sol);
    check(s20 == golden::SUM_20 && s30 == golden::SUM_OGR30, "frozen OGR-NG v3 sums");
}

// ---- late rule oracle ---------------------------------------------------------------------------------------------------------------------------------------
// Pure integer: bits of the differences 1..128 of the prefix marks x[0..d], offsets MSB first (offset t <-> bit 63 - ((t-1) & 63) of word (t-1) / 64)
void dist_bits(const int* x, int d, uint64_t& w0, uint64_t& w1) {
    w0 = w1 = 0;
    for (int i = 0; i <= d; ++i) for (int j = i + 1; j <= d; ++j) {
        const int t = x[j] - x[i];
        if (t <= 64) w0 |= 1ULL << (63 - (t - 1)); else if (t <= 128) w1 |= 1ULL << (63 - ((t - 1) - 64));
    }
}
// every prefix state with 7 <= k <= 14 of the ruler x[0..M]: the gate (ceiling = the ruler's length) must keep the real next mark
long long check_ruler(const ogr_late::LateBank& bank, const std::vector<int>& x, long long& lost, int& first_bad_d) {
    const int M = (int)x.size() - 1, L = x[M];
    long long states = 0;
    for (int d = 1; d + 1 <= M; ++d) {
        const int k = M - d;
        if (k < ogr_late::LATE_KMIN || k > ogr_late::LATE_KMAX) continue;
        uint64_t w0, w1; dist_bits(x.data(), d, w0, w1);
        const int mark = x[d], g = std::min(129, mark - x[d - 1]);
        int lim = mark + 100000;
        const bool pass = ogr_late::late_gate(bank, k, L - mark, mark, 1, lim, w0, w1, g);
        ++states;
        if (!pass || lim < x[d + 1]) { ++lost; first_bad_d = d; }
    }
    return states;
}
// G1 (central pair test, src/spec/rules.h): the test must never reject a prefix of a ruler that the search is required to keep. The ruler is taken in the
// canonical orientation of the search (x[p] + x[q] + 1 <= L, p = floor((n-2)/2), q = M - p) and the test sits at the node of mark d* = q - 2. The three inputs of
// the test are rebuilt here from the definitions, with plain integer arithmetic: DIST word 0 = distances among x[0..d*] at offsets 1..64, LIST word 0 =
// offsets from P = x[d*] back to the earlier marks, COMP word 0 = landing offsets u whose new distances u and u + a (a in LIST) hit an existing distance.
// Offset t of a word is bit 64 - t. Returns 1 if the test examined the state (a complete window), 0 if it abstained or the state is not canonical;
// a rejection is counted in 'lost'.
int check_g1(const std::vector<int>& x, int T, long long& lost) {
    const int n = (int)x.size(), M = n - 1, L = x[M], p = (n - 2) / 2, q = M - p, d = q - 2;
    if (d < 1 || d > M - 2 || x[p] + x[q] + 1 > L) return 0;
    const int P = x[d];
    std::vector<char> inD(2 * L + 140, 0);
    for (int i = 0; i <= d; ++i) for (int j = i + 1; j <= d; ++j) inD[x[j] - x[i]] = 1;
    uint64_t nd0 = 0, l0 = 0, freeA = 0;
    for (int t = 1; t <= 64; ++t) if (inD[t]) nd0 |= 1ULL << (64 - t);
    std::vector<int> offs; offs.push_back(0);
    for (int i = 0; i < d; ++i) { const int a = P - x[i]; offs.push_back(a); if (a <= 64) l0 |= 1ULL << (64 - a); }
    for (int u = 1; u <= 64; ++u) {
        bool ok = true;
        for (int a : offs) if (inD[u + a]) { ok = false; break; }
        if (ok) freeA |= 1ULL << (64 - u);
    }
    const bool even_type = (M % 2) == 0;
    const bool rej = ogr_rules::g1_node_reject(even_type, T, P, nd0, ~freeA, l0);
    if (rej) ++lost;
    return (even_type ? T - 2 * P - 1 <= 65 : T - 2 * P - 1 <= 129) ? 1 : 0;
}
struct Enum {
    int n, cap; const ogr_late::LateBank* bank;
    std::vector<int> x; std::vector<char> used;
    long long rulers = 0, states = 0, lost = 0, g1_states = 0, g1_lost = 0, g1_active = 0, g1_sens = 0;
    void rec(int i) {
        if (i == n) {
            ++rulers;
            int bad = 0;
            states += check_ruler(*bank, x, lost, bad);
            std::vector<int> r(x.rbegin(), x.rend()); const int L = x.back(); for (int& v : r) v = L - v;   // the mirror image
            states += check_ruler(*bank, r, lost, bad);
            for (const std::vector<int>* o : {&x, &r}) for (int slack : {0, 1, 4}) { ++g1_states; g1_active += check_g1(*o, L + slack, g1_lost); }
            for (const std::vector<int>* o : {&x, &r}) check_g1(*o, L - 8, g1_sens);   // sensitivity: with a ceiling 8 below the ruler the test must be able to reject
            return;
        }
        static const int LB[16] = {0, 1, 3, 6, 11, 17, 25, 34, 44, 55, 72, 85, 106, 127, 151, 177};
        const int rem = n - 1 - i;                        // marks still to place after this one
        for (int p = x[i - 1] + 1; p + LB[rem] <= cap; ++p) {
            bool ok = true;
            for (int j = 0; j < i; ++j) if (used[p - x[j]]) { ok = false; break; }
            if (!ok) continue;
            for (int j = 0; j < i; ++j) used[p - x[j]] = 1;
            x[i] = p; rec(i + 1);
            for (int j = 0; j < i; ++j) used[p - x[j]] = 0;
        }
    }
};
// ---- G1 on words: the bit-parallel test against a plain set-level definition of "a pair of next marks may exist" ------------------------------------------------------
// ogr_rules::g1_pair_reject works on 64-bit words (offset t = bit 64 - t). Here it is run on random words and windows, and every rejection is checked against a direct
// search for a candidate pair (u, v): free landings (known only inside the word, otherwise assumed possible), a new distance v - u, the canonical bound.
// A rejection with a candidate present would be a false prune. Non-vacuous: the test counts the rejections and requires some.
bool word_bit(uint64_t x, int t) { return t >= 1 && t <= 64 && ((x >> (64 - t)) & 1ULL); }
bool pair_candidate_exists(bool even, int B, uint64_t freeA, uint64_t D, uint64_t G) {
    for (int u = 1; u < B; ++u) {
        if (u <= 64 && !word_bit(freeA, u)) continue;
        const int vmax = even ? B : B - u;
        for (int v = u + 1; v <= vmax; ++v) {
            if (v <= 64 && !word_bit(freeA, v)) continue;
            const int w = v - u;
            if (w <= 64 && word_bit(D, w)) continue;
            if (w == u) continue;
            if (w > u && w - u <= 64 && word_bit(G, w - u)) continue;
            return true;
        }
    }
    return false;
}
void verify_g1_words(bool quick) {
    std::printf("== G1 bit-parallel test against the set-level definition (random words)\n");
    uint64_t s = 0x9E3779B97F4A7C15ULL;
    auto rnd = [&]() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; };
    auto word = [&](int density) { uint64_t x = 0; for (int b = 0; b < 64; ++b) if ((int)(rnd() % 100) < density) x |= 1ULL << b; return x; };
    const long long N = quick ? 3000000LL : 40000000LL;
    long long rejects = 0, false_prunes = 0, abstain_checked = 0;
    for (long long i = 0; i < N; ++i) {
        const bool even = rnd() & 1;
        const int B = (int)(rnd() % (even ? 66 : 130));
        const int dA = (i % 7 == 0) ? 3 : (int)(rnd() % 100), dD = (int)(rnd() % 100), dG = (int)(rnd() % 100);
        const uint64_t freeA = word(dA), D = word(dD), G = word(dG);
        const bool rej = ogr_rules::g1_pair_reject(even, B, freeA, D, G);
        if (rej) { ++rejects; if (pair_candidate_exists(even, B, freeA, D, G)) { ++false_prunes; if (false_prunes <= 5) std::printf("  FALSE PRUNE: even=%d B=%d freeA=%016llX D=%016llX G=%016llX\n", even, B, (unsigned long long)freeA, (unsigned long long)D, (unsigned long long)G); } }
        else ++abstain_checked;
    }
    std::printf("  %lld random states: %lld rejections, %lld of them with a candidate pair present (false prunes), %lld kept\n", N, rejects, false_prunes, abstain_checked);
    check(false_prunes == 0, "G1 on random words: every rejection has no candidate pair");
    check(rejects > N / 100, "G1 on random words: the test rejects often enough to be meaningful");
}

void verify_rules(bool quick, const char* argv0) {
    std::printf("== late price rule and G1 oracles (pure integer, no engine, no table)\n");
    const ogr_late::LateBank& bank = ogr_late::late_bank_0();
    check(bank.loaded, "bank loaded");
    // exhaustive enumeration of all rulers of n marks up to optimum + slack
    static const int OPT[13] = {0, 0, 1, 3, 6, 11, 17, 25, 34, 44, 55, 72, 85};   // OPT[n-1]: optimal length of n marks = PROVEN_OGR_LB[n-1]
    for (int n = 9; n <= (quick ? 11 : 12); ++n) {
        Enum e; e.n = n; e.cap = ogr_spec::PROVEN_OGR_LB[n - 1] + 8; e.bank = &bank; e.x.assign(n, 0); e.used.assign(e.cap + 2, 0);
        (void)OPT;
        e.rec(1);
        std::printf("  n=%2d marks, length <= %d: %lld rulers, %lld prefix states with 7 <= k <= 14 (both orientations), lost continuations %lld\n", n, e.cap, e.rulers, e.states, e.lost);
        check(e.lost == 0 && e.rulers > 0, "no ruler of " + std::to_string(n) + " marks loses a continuation");
        std::printf("  n=%2d marks: G1 central pair test on %lld (orientation, ceiling) states, %lld with a complete window, rejections of a ruler: %lld\n", n, e.g1_states, e.g1_active, e.g1_lost);
        check(e.g1_lost == 0 && e.g1_active > 0, "G1 never rejects a canonical ruler of " + std::to_string(n) + " marks, and it is exercised");
        check(e.g1_sens > 0, "G1 sensitivity at n=" + std::to_string(n) + ": with the ceiling 8 below the ruler length the test rejects (" + std::to_string(e.g1_sens) + " states)");
    }
    // the optimal rulers 2..30 and their contiguous sub-rulers
    std::ifstream in(find_file("data/profile/optimal_rulers.txt", argv0)); std::string line; long long rulers = 0, states = 0, lost = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line); std::vector<int> x; for (int v; is >> v;) x.push_back(v);
        if (x.size() < 9) continue;
        for (int orient = 0; orient < 2; ++orient) {
            std::vector<int> r = x; if (orient) { const int L = r.back(); std::reverse(r.begin(), r.end()); for (int& v : r) v = L - v; }
            int bad = 0; states += check_ruler(bank, r, lost, bad); ++rulers;
        }
    }
    std::printf("  known optimal rulers 2..30 (and the 29/30-mark witnesses): %lld ruler orientations, %lld prefix states, lost %lld\n", rulers, states, lost);
    check(rulers >= 40 && lost == 0, "known rulers keep every continuation");
    verify_g1_words(quick);
    // sensitivity: a bank made stronger by +60 profit units must lose something on the 29/30 witnesses (the check can fail)
    {
        ogr_late::LateBank strong = bank;
        for (int k = ogr_late::LATE_KMIN; k <= ogr_late::LATE_KMAX; ++k) for (int l = 0; l < ogr_late::LATE_LANES; ++l) strong.cut[k][l].profit += 60;
        std::ifstream in2(find_file("data/profile/optimal_rulers.txt", argv0)); long long lost2 = 0, st2 = 0;
        while (std::getline(in2, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream is(line); std::vector<int> x; for (int v; is >> v;) x.push_back(v);
            if (x.size() < 9) continue;
            int bad = 0; st2 += check_ruler(strong, x, lost2, bad);
        }
        std::printf("  sensitivity: a bank 60 units too strong loses %lld of %lld witness prefix states\n", lost2, st2);
        check(lost2 > 0, "sensitivity: an unsound bank is detected by the oracle");
    }
}

} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    vtab::take_args(argc, argv);
    std::string cmd; bool quick = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--quick") quick = true; else if (a == "--full") quick = false;
        else if (cmd.empty() && a[0] != '-') cmd = a; else cmd = "?";
    }
    if (cmd != "spec" && cmd != "rules" && cmd != "all") {
        std::fprintf(stderr, "usage: ogr_verify spec|rules|all [--quick|--full] [--cache-dir DIR] [--choose16 FILE] [--no-cache]\n");
        return 2;
    }
    if (cmd == "spec" || cmd == "all") {
        ogr_spec::CanonicalSpecTables spec;
        bool cached = false;
        if (!vtab::load_tables(spec, 16, nullptr, &cached)) return 2;
        std::printf("[tables] B16 %s\n", cached ? "loaded from the verified cache" : "derived from the seed");
        verify_tables(spec, argv[0]);
        verify_golden(spec);
    }
    if (cmd == "rules" || cmd == "all") verify_rules(quick, argv[0]);
    std::printf("\n%d checks, %d failed\n", g_checks, g_fail);
    if (g_fail) { std::printf("OGR_VERIFY (OGR-NG v3): FAIL\n"); return 1; }
    std::printf("OGR_VERIFY (OGR-NG v3): PASS\n");
    return 0;
}
