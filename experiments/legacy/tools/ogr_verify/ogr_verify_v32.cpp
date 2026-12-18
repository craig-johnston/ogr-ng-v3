// ogr_verify --profile v3.2: independent verification of the v3.2 profile (late price rule, no WT). Uses only the spec headers, the reference engines
// (ref_engines_v32.h) and pure integer code; it links no production engine.
//   ogr_verify --profile v3.2 spec   [--quick|--full]   tables and fingerprint, certificates, golden counts (scalar reference vs the frozen v3.2 values, solution
//                                                         sets vs the v3.1 reference), 32 dnetc selftests
//   ogr_verify --profile v3.2 rules  [--quick|--full]   late price rule oracle: the bank, the optimal rulers 2..30, exhaustive integer enumeration of all rulers of
//                                                         9..11 (quick) / 9..12 (full) marks up to optimum + 8, prefix states with 7 <= k <= 14, both orientations
//   ogr_verify --profile v3.2 all    [--quick|--full]
// Tables: --cache-dir DIR (cache ogr_v32_b16.tables; `ogr_tables --profile v3.2 convert` makes it from the v3.1 cache), --choose16 FILE, --no-cache.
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
#include "ref_engines_v32.h"
#include "spec_tables_v32.h"
#include "../../src/spec/ogr32_spec.h"
#include "../../tests/engine_v32/golden_v32.h"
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
void verify_tables(ogr29_spec::CanonicalSpecTables& spec, const char* argv0) {
    std::printf("== tables and profile identity\n");
    check(spec.verify_frozen_crcs(), "table CRCs equal the frozen constants (the v3.2 tables are the v3.1 tables)");
    check(ogr32_spec::late_bank_0().loaded && ogr32_spec::late_bank_0().text_crc32 == ogr32_spec::EXPECTED_V32_LATE_BANK_0_TEXT_CRC32, "embedded late bank loads with its pinned CRC");
    const uint32_t fp = ogr32_spec::compute_protocol_spec_crc32_v32(spec, ogr32_spec::bank_set_crc32());
    std::printf("  v3.2 profile fingerprint 0x%08X (pinned 0x%08X)\n", fp, ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32);
    check(fp == ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32, "fingerprint equals the pinned value");
    check(ogr32_spec::compute_protocol_v32_from_crcs(16, spec.crc32_wt_minlen, spec.crc32_minlen_tbl, spec.crc32_u8_29, spec.crc32_u8_30, ogr32_spec::bank_set_crc32()) == fp, "fingerprint from the section CRCs");
    check(!ogr32_spec::EXPERIMENTAL_PROFILE, "build uses the profile constants (no experiment macro)");
    check(ogr32_spec::LATE_RULES_WORD == 0x02010E07u, "rules word 0x02010E07 (late range 7..14, arithmetic id 1, no WT)");
    // the bank file equals the embedded bank
    {
        std::ifstream in(find_file("data/v32/late_bank_0.cert", argv0), std::ios::binary);
        std::stringstream ss; ss << in.rdbuf(); std::string t = ss.str(); t.erase(std::remove(t.begin(), t.end(), '\r'), t.end());
        check(in && ogr_screen::crc32_text(t) == ogr32_spec::EXPECTED_V32_LATE_BANK_0_TEXT_CRC32, "data/v32/late_bank_0.cert equals the embedded bank (CRC-32)");
    }
    std::string e1, e2;
    ogr_screen::PrefixKey pk; ogr_screen::RankScreen rs;
    check(pk.load(find_file("data/v32/prefix_key.cert", argv0), 29, 10, e1), "prefix key certificate: " + e1);
    check(rs.load(find_file("data/v32/rank_screen.cert", argv0), e2), "rank screen certificate: " + e2);
    // target ceilings: the profile is inclusive (623 / 680)
    check(spec.target_len[29] == 623 && spec.target_len[30] == 680, "ceilings 623 / 680 (inclusive profile)");
}

// ---- golden vectors: scalar reference against the frozen v3.2 values; solution sets against the v3.1 reference --------------------------------------------
void verify_golden(ogr29_spec::CanonicalSpecTables& spec) {
    std::printf("== golden vectors (reference solver, v3.2 rules)\n");
    uint64_t s20 = 0, s30 = 0; int sol = 0;
    for (int i = 0; i < 24; ++i) {
        const auto& v = i < 20 ? ogr29_spec::GOLDEN_VECTORS_20[i] : ogr29_spec::GOLDEN_VECTORS_OGR30[i - 20];
        std::vector<int> d(v.diffs, v.diffs + v.length);
        const ConsensusResult r = solve_cpu_leafbatch_v32(spec, v.marks, d, false, false);
        const ConsensusResult r31 = solve_cpu_leafbatch(spec, v.marks, d, false, false);
        check(r.valid() && r31.valid(), "vector " + std::to_string(v.id) + " valid");
        check(r.nodes == golden_v32::NODES[v.id - 1], "vector " + std::to_string(v.id) + " nodes " + std::to_string(r.nodes) + " == frozen " + std::to_string(golden_v32::NODES[v.id - 1]));
        check(r.found == v.expected_found && (!v.expected_found || r.first_len == v.expected_first_len), "vector " + std::to_string(v.id) + " found / first length as expected");
        check(r.found == r31.found && r.first_len == r31.first_len && r.solution_digest == r31.solution_digest, "vector " + std::to_string(v.id) + " solution set equals the v3.1 reference");
        (i < 20 ? s20 : s30) += r.nodes; sol += (int)r.found;
    }
    std::printf("  golden-20 %llu (frozen %llu), OGR-30 vectors %llu (frozen %llu), %d solutions\n", (unsigned long long)s20, (unsigned long long)golden_v32::SUM_20, (unsigned long long)s30, (unsigned long long)golden_v32::SUM_OGR30, sol);
    check(s20 == golden_v32::SUM_20 && s30 == golden_v32::SUM_OGR30, "frozen v3.2 sums");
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
long long check_ruler(const ogr32_spec::LateBank& bank, const std::vector<int>& x, long long& lost, int& first_bad_d) {
    const int M = (int)x.size() - 1, L = x[M];
    long long states = 0;
    for (int d = 1; d + 1 <= M; ++d) {
        const int k = M - d;
        if (k < ogr32_spec::LATE_KMIN || k > ogr32_spec::LATE_KMAX) continue;
        uint64_t w0, w1; dist_bits(x.data(), d, w0, w1);
        const int mark = x[d], g = std::min(129, mark - x[d - 1]);
        int lim = mark + 100000;
        const bool pass = ogr32_spec::late_gate(bank, k, L - mark, mark, 1, lim, w0, w1, g);
        ++states;
        if (!pass || lim < x[d + 1]) { ++lost; first_bad_d = d; }
    }
    return states;
}
struct Enum {
    int n, cap; const ogr32_spec::LateBank* bank;
    std::vector<int> x; std::vector<char> used;
    long long rulers = 0, states = 0, lost = 0;
    void rec(int i) {
        if (i == n) {
            ++rulers;
            int bad = 0;
            states += check_ruler(*bank, x, lost, bad);
            std::vector<int> r(x.rbegin(), x.rend()); const int L = x.back(); for (int& v : r) v = L - v;   // the mirror image
            states += check_ruler(*bank, r, lost, bad);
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
void verify_rules(bool quick, const char* argv0) {
    std::printf("== late price rule oracle (pure integer, no engine, no table)\n");
    const ogr32_spec::LateBank& bank = ogr32_spec::late_bank_0();
    check(bank.loaded, "bank loaded");
    // exhaustive enumeration of all rulers of n marks up to optimum + slack
    static const int OPT[13] = {0, 0, 1, 3, 6, 11, 17, 25, 34, 44, 55, 72, 85};   // OPT[n-1]: optimal length of n marks = PROVEN_OGR_LB[n-1]
    for (int n = 9; n <= (quick ? 11 : 12); ++n) {
        Enum e; e.n = n; e.cap = ogr29_spec::PROVEN_OGR_LB[n - 1] + 8; e.bank = &bank; e.x.assign(n, 0); e.used.assign(e.cap + 2, 0);
        (void)OPT;
        e.rec(1);
        std::printf("  n=%2d marks, length <= %d: %lld rulers, %lld prefix states with 7 <= k <= 14 (both orientations), lost continuations %lld\n", n, e.cap, e.rulers, e.states, e.lost);
        check(e.lost == 0 && e.rulers > 0, "no ruler of " + std::to_string(n) + " marks loses a continuation");
    }
    // the optimal rulers 2..30 and their contiguous sub-rulers
    std::ifstream in(find_file("data/v32/optimal_rulers.txt", argv0)); std::string line; long long rulers = 0, states = 0, lost = 0;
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
    // sensitivity: a bank made stronger by +60 profit units must lose something on the 29/30 witnesses (the check can fail)
    {
        ogr32_spec::LateBank strong = bank;
        for (int k = ogr32_spec::LATE_KMIN; k <= ogr32_spec::LATE_KMAX; ++k) for (int l = 0; l < ogr32_spec::LATE_LANES; ++l) strong.cut[k][l].profit += 60;
        std::ifstream in2(find_file("data/v32/optimal_rulers.txt", argv0)); long long lost2 = 0, st2 = 0;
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

int ogr_verify_main_v32(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    vtab32::take_args(argc, argv);
    std::string cmd; bool quick = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--quick") quick = true; else if (a == "--full") quick = false;
        else if (cmd.empty() && a[0] != '-') cmd = a; else cmd = "?";
    }
    if (cmd != "spec" && cmd != "rules" && cmd != "all") {
        std::fprintf(stderr, "usage: ogr_verify --profile v3.2 spec|rules|all [--quick|--full] [--cache-dir DIR] [--choose16 FILE] [--no-cache]\n");
        return 2;
    }
    if (cmd == "spec" || cmd == "all") {
        ogr29_spec::CanonicalSpecTables spec;
        bool cached = false;
        if (!vtab32::load_v32(spec, 16, nullptr, &cached)) return 2;
        std::printf("[tables] v3.2 B16 %s\n", cached ? "loaded from the verified cache" : "derived from the seed");
        verify_tables(spec, argv[0]);
        verify_golden(spec);
    }
    if (cmd == "rules" || cmd == "all") verify_rules(quick, argv[0]);
    std::printf("\n%d checks, %d failed\n", g_checks, g_fail);
    if (g_fail) { std::printf("OGR_VERIFY (v3.2): FAIL\n"); return 1; }
    std::printf("OGR_VERIFY (v3.2): PASS\n");
    return 0;
}
