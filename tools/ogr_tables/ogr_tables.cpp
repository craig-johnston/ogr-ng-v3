// ogr_tables: builds, verifies and inspects the verified table cache (src/spec/table_cache.h, container ogr_b16.tables: the container
// format version is 32; its content is the B16 table set, which the OGR-NG v3 profile uses unchanged) and
// regenerates the 16-bit "choose" seed table from first principles (choose_gen.h).
//
//   ogr_tables build   [--bits 16|18|both] [--cache-dir D] [--choose16 FILE] [--threads N] [--force] [--generate]
//                      (without a complete seed file it stops with instructions; the hours-long generator only starts with --generate)
//   ogr_tables verify  [--bits 16|18|both] [--cache-dir D] [--quick]
//   ogr_tables info    [--bits 16|18|both] [--cache-dir D]
//   ogr_tables choose-gen [--max-ns N] [--threads N] [--cache-dir D] [--out FILE] [--compare FILE]
//   ogr_tables choose-gen --claims FILE --from NS --max-ns N [--part I --parts P] [--threads N]   verify an existing table (recompute one part of the masks, compare)
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../../src/spec/canonical_spec.h"
#include "../../src/spec/late_rule.h"
#include "../../src/spec/profile.h"
#include "../../src/spec/table_cache.h"
#include "choose_gen.h"


using clk = std::chrono::steady_clock;
static double ms_since(clk::time_point t) { return std::chrono::duration<double, std::milli>(clk::now() - t).count(); }

static std::string g_dir;
static unsigned g_threads = 4;

static std::string path_in_dir(const char* name) { return (std::filesystem::path(g_dir) / name).string(); }
static std::string table_path(int b) { return path_in_dir(b == 18 ? "ogr_b18.tables" : "ogr_b16.tables"); }

static bool save_choose(const std::string& p, const std::vector<uint16_t>& t, uint32_t cols) { return ogr_cache::save_choose16(p, t, cols); }
static bool load_choose(const std::string& p, std::vector<uint16_t>& t, uint32_t& cols) { return ogr_cache::load_choose16(p, t, cols); }

// The spec header reads the seed table through this pointer: `t` must stay alive and unmoved while a spec is initialised.
static void install_choose(const std::vector<uint16_t>& t) { ogr_spec::set_choose_seed(t.data()); }

// Obtains a complete, Fletcher-verified choose16 table: --choose16 FILE, else <cache>/choose16.bin. The first-principles generator
// (many hours) only starts when `generate` is set (build --generate); otherwise a missing seed is a fatal error with instructions.
static bool obtain_choose(const std::string& explicit_file, std::vector<uint16_t>& t, bool generate) {
    const std::string file = explicit_file.empty() ? path_in_dir("choose16.bin") : explicit_file;
    uint32_t cols = 0;
    bool have_file = false;
    if (load_choose(file, t, cols)) {
        have_file = true;
        if (cols == 15) {
            if (ogr_cache::fletcher16(t.data(), t.size()) == ogr_cache::FLETCHER16_CHOOSE) return true;
            std::fprintf(stderr, "choose16: %s fails the frozen Fletcher-16 check, ignoring it\n", file.c_str());
        }
    }
    if (!explicit_file.empty()) { std::fprintf(stderr, "choose16: cannot use %s\n", file.c_str()); return false; }
    if (!generate) {
        std::fprintf(stderr,
            "FATAL: no complete choose16 seed table (%s%s).\n"
            "  The table cache is built from the 2 MiB seed table choose16 (the same file for every machine). Either\n"
            "    1. put a complete seed file at %s or pass --choose16 FILE, then run build again (a first build takes about 30-45 s), or\n"
            "    2. generate the seed from first principles: `ogr_tables choose-gen` (takes many hours, resumable with Ctrl+C / re-run,\n"
            "       writes %s), then run build again; `ogr_tables build --generate` does both in one go.\n"
            "  Nothing was started.\n",
            file.c_str(), have_file ? (", " + std::to_string(cols) + " of 15 columns present").c_str() : ", not found or not a valid seed file", file.c_str(), file.c_str());
        return false;
    }
    std::fprintf(stderr, "choose16.bin missing or incomplete: generating it from first principles (--generate; resumable, can take very long;\n"
                         "stop with Ctrl+C and re-run to resume, see README)\n");
    int start = 1;
    if (load_choose(file, t, cols) && cols >= 1 && cols < 15) start = (int)cols + 1;
    else t.assign(65536 * 16, 0);
    auto t0 = clk::now();
    ogr_tables::generate_choose(t, 15, start, g_threads, [&](int ns) {
        std::fprintf(stderr, "  column %2d done (%.1f s)\n", ns, ms_since(t0) / 1000.0);
        save_choose(file, t, (uint32_t)ns);
    });
    if (ogr_cache::fletcher16(t.data(), t.size()) != ogr_cache::FLETCHER16_CHOOSE) {
        std::fprintf(stderr, "FATAL: generated choose16 fails the frozen Fletcher-16 check\n");
        return false;
    }
    return true;
}

static bool same(const char* what, const void* a, const void* b, size_t n) {
    if (std::memcmp(a, b, n) == 0) return true;
    std::fprintf(stderr, "MISMATCH: %s\n", what);
    return false;
}

// Field by field comparison of a cache with an independently built spec container.
static bool compare_with_spec(const ogr_cache::Cache& c, const ogr_spec::CanonicalSpecTables& s) {
    using namespace ogr_cache;
    bool ok = true;
    const size_t N = c.rows();
    ok &= same("choose16", c.choose16, s.choose16.data(), 65536 * 16 * 2);
    ok &= same("dts_sum", c.dts_sum, &s.dts_sum[0][0], 4096);
    ok &= same("minlen", c.minlen30, s.minlen_tbl.data(), N * 30 * 2);
    ok &= same("et_pack16", c.et_pack16, s.et_pack16.data(), 65536 * 4);
    ok &= same("base_limit", c.base_limit, &s.base_limit[0][0], 2048);
    for (int i = 0; i < 32; ++i) ok &= (c.target_len[i] == s.target_len[i]);
    for (int wi = 0; wi < 4; ++wi)
        for (int m = 2; m <= 28; ++m) {
            ok &= same("wt_minlen row", c.wt_row(wi, m), s.wt_minlen[wi][m].data(), (size_t)(ogr_cache::WT_MAXC[wi] + 1) * 2);
            if (c.wt_cut[wi * 32 + m] != s.wt_cut[wi][m]) { std::fprintf(stderr, "MISMATCH: wt_cut\n"); ok = false; }
        }
    for (int o = MIN_ORDER; o <= MAX_ORDER; ++o) {
        ok &= same("pchoose_u16", c.pchoose_u16[o], s.pchoose_u16[o].data(), N * 64);
        ok &= same("pchoose_u8", c.pchoose_u8[o], s.pchoose_u8_16[o].data(), N * 16);
    }
    // the frozen CRCs of table_cache.h (choose16, dts_sum, pchoose 20..28) must equal what the spec code just produced
    const Frozen& F = frozen(c.bits);
    if (crc32(s.choose16.data(), 65536 * 32) != F.choose16) { std::fprintf(stderr, "MISMATCH: frozen choose16 CRC\n"); ok = false; }
    if (crc32(&s.dts_sum[0][0], 4096) != F.dts_sum) { std::fprintf(stderr, "MISMATCH: frozen dts_sum CRC\n"); ok = false; }
    for (int o = MIN_ORDER; o <= 28; ++o) {
        if (o <= 27 && crc32(s.pchoose_u16[o].data(), N * 64) != F.p20_27[o - MIN_ORDER]) { std::fprintf(stderr, "MISMATCH: frozen pchoose u16 CRC order %d\n", o); ok = false; }
        if (crc32(s.pchoose_u8_16[o].data(), N * 16) != F.u20_28[o - MIN_ORDER]) { std::fprintf(stderr, "MISMATCH: frozen pchoose u8 CRC order %d\n", o); ok = false; }
    }
    ok &= (s.crc32_u8_29 == c.crc[SEC_PCHOOSE_U8 + 29] && s.crc32_u8_30 == c.crc[SEC_PCHOOSE_U8 + 30] &&
           s.crc32_minlen_tbl == c.crc[SEC_MINLEN30] && s.crc32_wt_minlen == c.crc[SEC_WT_MINLEN] &&
           ogr_cache::protocol_crc(16, s.crc32_wt_minlen, s.crc32_minlen_tbl, s.crc32_u8_29, s.crc32_u8_30) == c.protocol);
    return ok;
}

// The frozen constants duplicated in table_cache.h must equal the spec header's.
static bool frozen_constants_match() {
    using namespace ogr_spec;
    const ogr_cache::Frozen& a = ogr_cache::frozen(16);
    const ogr_cache::Frozen& b = ogr_cache::frozen(18);
    for (int i = 0; i < 8; ++i) if (a.p20_27[i] != EXPECTED_B16_PCHOOSE_U16_20_27[i] || b.p20_27[i] != EXPECTED_B18_PCHOOSE_U16_20_27[i]) return false;
    for (int i = 0; i < 9; ++i) if (a.u20_28[i] != EXPECTED_B16_PCHOOSE_U8_20_28[i] || b.u20_28[i] != EXPECTED_B18_PCHOOSE_U8_20_28[i]) return false;
    if (a.choose16 != EXPECTED_CRC32_CHOOSE16 || b.choose16 != EXPECTED_CRC32_CHOOSE16 || a.dts_sum != EXPECTED_CRC32_DTS_SUM || b.dts_sum != EXPECTED_CRC32_DTS_SUM) return false;
    return a.wt27 == EXPECTED_CRC32_WT_MINLEN_2_27 && a.wt28 == EXPECTED_CRC32_WT_MINLEN && a.minlen == EXPECTED_CRC32_B16_MINLEN &&
           a.p28 == EXPECTED_CRC32_B16_PCHOOSE_28 && a.p29 == EXPECTED_CRC32_B16_PCHOOSE_29 && a.u29 == EXPECTED_CRC32_B16_U8_29 &&
           a.p30 == EXPECTED_CRC32_B16_PCHOOSE_30 && a.u30 == EXPECTED_CRC32_B16_U8_30 && a.protocol == 0x35A8243Du &&
           b.minlen == EXPECTED_CRC32_B18_MINLEN && b.p28 == EXPECTED_CRC32_B18_PCHOOSE_28 && b.p29 == EXPECTED_CRC32_B18_PCHOOSE_29 &&
           b.u29 == EXPECTED_CRC32_B18_U8_29 && b.p30 == EXPECTED_CRC32_B18_PCHOOSE_30 && b.u30 == EXPECTED_CRC32_B18_U8_30 &&
           b.protocol == 0u && ogr_cache::FLETCHER16_CHOOSE == EXPECTED_FLETCHER16_CHOOSE_DAT &&
           std::memcmp(ogr_cache::PROVEN_LB, PROVEN_OGR_LB, sizeof(PROVEN_OGR_LB)) == 0 &&
           std::memcmp(ogr_cache::TARGET_LEN, DEFAULT_TARGET_LEN, sizeof(DEFAULT_TARGET_LEN)) == 0 &&
           std::memcmp(ogr_cache::WT_MAXC, WT_MAXC, sizeof(WT_MAXC)) == 0;
}

static int cmd_build(const std::vector<int>& bits_list, const std::string& choose_file, bool force, bool generate) {
    std::vector<uint16_t> t;
    std::unique_ptr<ogr_spec::CanonicalSpecTables> b16;
    bool need_any = force;
    for (int b : bits_list) {
        ogr_cache::Cache c;
        std::string err;
        const std::string path = table_path(b);
        if (ogr_cache::load(path.c_str(), b, c, &err, 2, g_threads)) {
            std::printf("B%d: cache %s is valid (read %.1f ms, verify %.1f ms), nothing to do\n", b, path.c_str(), c.read_ms, c.verify_ms);
            if (!force) continue;
        } else std::printf("B%d: %s (%s)\n", b, path.c_str(), err.c_str());
        need_any = true;
    }
    if (!need_any) return 0;
    auto t_choose = clk::now();
    if (!obtain_choose(choose_file, t, generate)) return 2;
    install_choose(t);
    std::printf("choose16 ready and verified (Fletcher-16 0x%08X) in %.1f ms\n", ogr_cache::fletcher16(t.data(), t.size()), ms_since(t_choose));
    for (int b : bits_list) {
        const std::string path = table_path(b);
        if (!force) {
            ogr_cache::Cache c;
            std::string err;
            if (ogr_cache::load(path.c_str(), b, c, &err, 2, g_threads)) continue;
        }
        auto t0 = clk::now();
        auto spec = std::make_unique<ogr_spec::CanonicalSpecTables>();
        spec->init(b, (b == 18 && b16) ? b16.get() : nullptr, ogr_spec::SpecVersion::Current);
        const double init_ms = ms_since(t0);
        std::string err;
        t0 = clk::now();
        if (!ogr_cache::write(path.c_str(), ogr_cache::primary_from_spec(*spec), &err)) { std::fprintf(stderr, "B%d: write failed: %s\n", b, err.c_str()); return 2; }
        const double write_ms = ms_since(t0);
        ogr_cache::Cache c;
        if (!ogr_cache::load(path.c_str(), b, c, &err, 2, g_threads)) { std::fprintf(stderr, "B%d: written cache fails verification: %s\n", b, err.c_str()); return 2; }
        std::printf("B%d: built in %.0f ms (spec init + frozen CRC check), written in %.0f ms, %.1f MiB, protocol CRC 0x%08X; reload verified (read %.1f ms, verify L2 %.1f ms)\n",
                    b, init_ms, write_ms, c.file_bytes / 1048576.0, c.protocol, c.read_ms, c.verify_ms);
        if (b == 16) b16 = std::move(spec);
    }
    return 0;
}

static int cmd_verify(const std::vector<int>& bits_list, bool quick, const std::string& choose_file) {
    int rc = 0;
    if (!frozen_constants_match()) { std::fprintf(stderr, "FAIL: constants in table_cache.h differ from the spec header\n"); return 1; }
    std::printf("constants in table_cache.h match the spec header (tables) and OGR-NG v3 constants\n");
    std::vector<uint16_t> t;
    std::unique_ptr<ogr_spec::CanonicalSpecTables> b16;
    for (int b : bits_list) {
        const std::string path = table_path(b);
        ogr_cache::Cache c;
        std::string err;
        if (!ogr_cache::load(path.c_str(), b, c, &err, 2, g_threads)) { std::fprintf(stderr, "B%d: FAIL %s\n", b, err.c_str()); rc = 1; continue; }
        std::printf("B%d: all section CRCs, frozen CRCs, protocol CRC 0x%08X, structural checks and per-order rebuild OK (verify %.1f ms)\n", b, c.protocol, c.verify_ms);
        if (quick) continue;
        if (t.empty()) {
            uint32_t cols = 0;
            if (!load_choose(choose_file.empty() ? path_in_dir("choose16.bin") : choose_file, t, cols) || cols != 15) { std::fprintf(stderr, "B%d: choose16.bin needed for the full comparison (use --quick to skip)\n", b); rc = 1; continue; }
            install_choose(t);
        }
        auto t0 = clk::now();
        auto spec = std::make_unique<ogr_spec::CanonicalSpecTables>();
        spec->init(b, (b == 18 && b16) ? b16.get() : nullptr, ogr_spec::SpecVersion::Current);
        const bool ok = spec->verify_frozen_crcs() && compare_with_spec(c, *spec);
        std::printf("B%d: independent rebuild by the spec code %s (%.0f ms)\n", b, ok ? "matches the cache bit for bit" : "DIFFERS", ms_since(t0));
        if (!ok) rc = 1;
        if (b == 16) b16 = std::move(spec);
    }
    return rc;
}

static int cmd_info(const std::vector<int>& bits_list) {
    int rc = 0;
    for (int b : bits_list) {
        const std::string path = table_path(b);
        ogr_cache::Cache c;
        std::string err;
        if (!ogr_cache::load(path.c_str(), b, c, &err, 1, g_threads)) { std::printf("B%d: %s: %s\n", b, path.c_str(), err.c_str()); rc = 1; continue; }
        std::printf("B%d: %s\n  tables for OGR-NG v3, choose_bits=%d, %.2f MiB, table protocol CRC 0x%08X (frozen 0x%08X)\n  load: read %.2f ms + verify %.2f ms (%u threads)\n",
                    b, path.c_str(), b, c.file_bytes / 1048576.0, c.protocol, ogr_cache::frozen(b).protocol, c.read_ms, c.verify_ms, g_threads);
        std::printf("  OGR-NG v3 fingerprints (tables + late bank 0x%08X + rules word): order 29 0x%08X, order 30 0x%08X\n", ogr_late::bank_set_crc32(),
                    ogr_profile::core_fingerprint(29), ogr_profile::core_fingerprint(30));
        for (auto& s : c.sections) {
            const char* name = "";
            switch (s.id) {
                case ogr_cache::SEC_CHOOSE16: name = "choose16"; break;
                case ogr_cache::SEC_DTS_SUM: name = "dts_sum"; break;
                case ogr_cache::SEC_MINLEN30: name = "minlen (30 cols)"; break;
                case ogr_cache::SEC_MINLEN32: name = "minlen (32 cols padded)"; break;
                case ogr_cache::SEC_WT_MINLEN: name = "wt_minlen m=2..28"; break;
                case ogr_cache::SEC_WT_CUT: name = "wt_cut"; break;
                case ogr_cache::SEC_WT_FLAT: name = "wt_flat"; break;
                case ogr_cache::SEC_WT_OFF: name = "wt_off"; break;
                case ogr_cache::SEC_ET_PACK16: name = "et_pack16"; break;
                case ogr_cache::SEC_BASE_LIMIT: name = "base_limit"; break;
                case ogr_cache::SEC_TARGET_LEN: name = "target_len"; break;
                default: name = s.id >= 200 ? "pchoose u8 (order = id-200)" : "pchoose u16 (order = id-100)"; break;
            }
            std::printf("  id %3u  %-28s %10.1f KiB  crc 0x%08X\n", s.id, name, (double)s.elem * s.count / 1024.0, s.crc);
        }
    }
    return rc;
}

// Verification of an existing seed table (claims mode of the generator): recomputes the masks of one part of columns from_ns..max_ns and compares them with the table.
static int cmd_choose_verify(const std::string& claims_file, int from_ns, int max_ns, int part, int parts) {
    std::vector<uint16_t> t;
    uint32_t cols = 0;
    if (!load_choose(claims_file, t, cols) || cols < (uint32_t)max_ns) { std::fprintf(stderr, "cannot read %s with %d columns\n", claims_file.c_str(), max_ns); return 2; }
    std::printf("verifying %s (Fletcher-16 0x%08X): columns %d..%d, part %d of %d, %u threads\n", claims_file.c_str(), ogr_cache::fletcher16(t.data(), t.size()), from_ns, max_ns, part, parts, g_threads);
    std::fflush(stdout);
    const std::vector<uint16_t> claims = t;
    auto t0 = clk::now();
    std::vector<std::array<uint32_t, 3>> mism;
    std::vector<uint64_t> nodes;
    long long reported = 0;
    ogr_tables::generate_choose(t, max_ns, from_ns, g_threads, [&](int ns) {
        std::printf("column %2d: part %d/%d done at %.1f s, mismatches so far %zu\n", ns, part, parts, ms_since(t0) / 1000.0, mism.size());
        for (; reported < (long long)mism.size() && reported < 20; ++reported) std::printf("  MISMATCH mask %u claim %u computed %u\n", mism[reported][0], mism[reported][1], mism[reported][2]);
        std::fflush(stdout);
    }, &nodes, &claims, part, parts, &mism);
    std::printf("VERIFY part %d/%d columns %d..%d: %s (%zu mismatches)\n", part, parts, from_ns, max_ns, mism.empty() ? "OK" : "FAILED", mism.size());
    return mism.empty() ? 0 : 1;
}

static int cmd_choose_gen(int max_ns, const std::string& out_file, const std::string& compare_file) {
    const std::string file = out_file.empty() ? path_in_dir("choose16.bin") : out_file;
    std::vector<uint16_t> t, ref;
    uint32_t cols = 0, rcols = 0;
    if (!compare_file.empty() && (!load_choose(compare_file, ref, rcols))) { std::fprintf(stderr, "cannot read %s\n", compare_file.c_str()); return 2; }
    int start = 1;
    if (load_choose(file, t, cols) && cols >= 1) start = (int)cols + 1; else t.assign(65536 * 16, 0);
    if (start > max_ns) { std::printf("%s already holds %u columns\n", file.c_str(), cols); }
    auto t0 = clk::now();
    std::vector<uint64_t> nodes;
    ogr_tables::generate_choose(t, max_ns, start, g_threads, [&](int ns) {
        long mism = 0;
        if (!ref.empty()) for (int s = 0; s < 65536; ++s) if (t[16 * s + ns] != ref[16 * s + ns]) ++mism;
        std::printf("column %2d done at %.1f s%s\n", ns, ms_since(t0) / 1000.0, ref.empty() ? "" : (mism ? "  MISMATCH vs reference" : "  == reference"));
        std::fflush(stdout);
        save_choose(file, t, (uint32_t)ns);
    }, &nodes);
    if (max_ns >= 15) std::printf("Fletcher-16 of the table: 0x%08X (frozen 0x%08X)\n", ogr_cache::fletcher16(t.data(), t.size()), ogr_cache::FLETCHER16_CHOOSE);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: ogr_tables build|verify|info|choose-gen [options]  (see README.md)\n");
        return 2;
    }
    std::string cmd = argv[1], choose_file, out_file, compare_file, bits_s = "16";
    bool force = false, quick = false, generate = false;
    int from_ns = 1, part = 0, parts = 1;
    std::string claims_file;
    int max_ns = 15;
    g_dir = ogr_cache::default_dir(argv[0]);
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--bits") bits_s = val();
        else if (a == "--cache-dir") g_dir = val();
        else if (a == "--choose16") choose_file = val();
        else if (a == "--threads") g_threads = (unsigned)std::max(1, std::min(256, std::atoi(val().c_str())));
        else if (a == "--force") force = true;
        else if (a == "--generate") generate = true;
        else if (a == "--quick") quick = true;
        else if (a == "--max-ns") max_ns = std::max(1, std::min(15, std::atoi(val().c_str())));
        else if (a == "--out") out_file = val();
        else if (a == "--claims") claims_file = val();
        else if (a == "--from") from_ns = std::max(1, std::atoi(val().c_str()));
        else if (a == "--part") part = std::atoi(val().c_str());
        else if (a == "--parts") parts = std::max(1, std::atoi(val().c_str()));
        else if (a == "--compare") compare_file = val();
        else { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
    }
    std::vector<int> bits_list;
    if (bits_s == "both") bits_list = {16, 18}; else if (bits_s == "16" || bits_s == "18") bits_list = {std::atoi(bits_s.c_str())};
    else { std::fprintf(stderr, "--bits must be 16, 18 or both\n"); return 2; }
    if (bits_s != "16") { std::fprintf(stderr, "OGR-NG v3 uses the B16 tables only (--bits 16)\n"); return 2; }
    if (cmd == "build") return cmd_build(bits_list, choose_file, force, generate);
    if (cmd == "verify") return cmd_verify(bits_list, quick, choose_file);
    if (cmd == "info") return cmd_info(bits_list);
    if (cmd == "choose-gen" && !claims_file.empty()) return cmd_choose_verify(claims_file, from_ns, max_ns, part, parts);
    if (cmd == "choose-gen") return cmd_choose_gen(max_ns, out_file, compare_file);
    std::fprintf(stderr, "unknown command %s\n", cmd.c_str());
    return 2;
}
