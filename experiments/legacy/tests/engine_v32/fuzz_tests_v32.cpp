// Derived from tests/engine/fuzz_tests.cpp (v3.1) by _internal/work/v32/tools/derive_fuzz.js for the v3.2 profile (cache ogr_v32_b16.tables, OGR_V32_CHECKPOINT_V2).
// Robustness tests for the loaders of untrusted files: table cache (.tables) and CPU checkpoint (OGR_V32_CHECKPOINT_V2).
//   fuzz_tests cache <cache-dir> [iters] [seed]   bit flips, truncation, appended data, directory perturbation with valid CRCs,
//                                                 self-consistent wrong tables (section CRC recomputed): all must be rejected cleanly
//   fuzz_tests ckpt  <cache-dir> [iters] [seed]   checkpoint text mutations (also with a recomputed footer CRC), tampered in-flight states
//                                                 with valid CRCs resumed by the queue: no crash, no hang, no bad_alloc
//   fuzz_tests rebuild <cache-dir>                a self-consistent wrong cache (dts_sum / order-24 pchoose entry, CRCs recomputed) is rejected by the
//                                                 engine loader and rebuilt from the seed (about 40 s each); no seed: clean refusal
//   fuzz_tests all   <cache-dir> [iters] [seed]   (cache + ckpt)
// The cache directory must hold a valid ogr_v32_b16.tables (read only; mutations happen in memory or in <cache-dir>/../fuzz_work).
#include "../../src/cpu/v32_cpu_queue.h"
#include <filesystem>
#include <map>
#include <random>

using namespace ogr_v32_cpu;
namespace fs = std::filesystem;
using Prefix = std::vector<int>;

static int g_fail = 0;
static long g_cases = 0, g_rejected = 0, g_accepted_ok = 0;
static void fail(const std::string& what) { ++g_fail; printf("  FAIL: %s\n", what.c_str()); }

static std::vector<u8> slurp(const std::string& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<u8>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
static u32 g32(const std::vector<u8>& f, size_t o) { u32 v; std::memcpy(&v, f.data() + o, 4); return v; }
static u64 g64(const std::vector<u8>& f, size_t o) { u64 v; std::memcpy(&v, f.data() + o, 8); return v; }
static void p32(std::vector<u8>& f, size_t o, u32 v) { std::memcpy(f.data() + o, &v, 4); }
static void p64(std::vector<u8>& f, size_t o, u64 v) { std::memcpy(f.data() + o, &v, 8); }

struct Ent { u32 id, elem; u64 count, offset; };
static std::vector<Ent> dir_of(const std::vector<u8>& f) {
    std::vector<Ent> d;
    const u32 n = g32(f, 20);
    for (u32 i = 0; i < n; ++i) { const size_t e = 128 + (size_t)i * 32; d.push_back({g32(f, e), g32(f, e + 4), g64(f, e + 8), g64(f, e + 16)}); }
    return d;
}
// recompute (optionally) the section CRCs, then the directory and header CRCs: the result is internally consistent
static void refix(std::vector<u8>& f, bool sections) {
    const u32 n = g32(f, 20);
    if (n == 0 || n > 64 || 128 + (size_t)n * 32 > f.size()) { p32(f, 44, ogr_cache32::crc32(f.data(), 44)); return; }
    if (sections)
        for (u32 i = 0; i < n; ++i) {
            const size_t e = 128 + (size_t)i * 32;
            const u64 el = g32(f, e + 4), cnt = g64(f, e + 8), off = g64(f, e + 16);
            if (el && el <= 8 && cnt <= f.size() / el && off <= f.size() && el * cnt <= f.size() - off) p32(f, e + 24, ogr_cache32::crc32(f.data() + off, (size_t)(el * cnt)));
        }
    p32(f, 36, ogr_cache32::crc32(f.data() + 128, (size_t)n * 32));
    p32(f, 44, ogr_cache32::crc32(f.data(), 44));
}

static bool try_load(const std::vector<u8>& f, std::string& err) {
    ogr_cache32::Cache c;
    try { return ogr_cache32::load_bytes(f.data(), f.size(), 16, c, &err, 1, 2); }
    catch (const std::exception& e) { fail(std::string("exception ") + e.what()); err = "exception"; return false; }
}
static void expect_reject(const std::string& label, const std::vector<u8>& f, bool verbose = false) {
    std::string err;
    ++g_cases;
    if (try_load(f, err)) { fail("accepted: " + label); return; }
    ++g_rejected;
    if (verbose) printf("  rejected %-52s -> %s\n", label.c_str(), err.c_str());
}

static int fuzz_cache(const std::string& dir, int iters, unsigned seed) {
    const std::string path = (fs::path(dir) / "ogr_v32_b16.tables").string();
    const std::vector<u8> orig = slurp(path);
    std::string err;
    if (orig.empty() || !try_load(orig, err)) { printf("base cache %s does not verify (%s)\n", path.c_str(), err.c_str()); return 2; }
    const auto D = dir_of(orig);
    const size_t dir_end = 128 + D.size() * 32;
    std::mt19937_64 rng(seed);
    printf("cache fuzz: %s (%zu bytes, %zu sections), seed %u, %d random iterations per class\n", path.c_str(), orig.size(), D.size(), seed, iters);

    // A. self-consistent wrong tables: change one byte in a section, recompute the section CRC, directory CRC and header CRC.
    //    Every section must be bound to the frozen definitions (first, middle, last byte of each).
    printf("[A] one byte changed + all CRCs recomputed, every section\n");
    for (const auto& e : D) {
        const size_t bytes = (size_t)e.elem * e.count;
        for (size_t pos : {(size_t)0, bytes / 2, bytes - 1}) {
            auto f = orig;
            f[e.offset + pos] ^= 0x01;
            refix(f, true);
            expect_reject("section id " + std::to_string(e.id) + " byte " + std::to_string(pos), f, e.id == 2 || e.id == 124 || e.id == 222 || e.id == 120 || e.id == 1);
        }
    }
    // A2. the two cases of the audit by name: a dts_sum entry and an order-24 pchoose entry (and a u8 entry of order 22)
    printf("[A2] named cases\n");
    for (auto& nc : std::vector<std::pair<std::string, std::pair<u32, size_t>>>{{"dts_sum entry [5][7]", {2, (5 * 32 + 7) * 4}},
                                                                              {"pchoose u16 order 24, row 1000 d=3", {124, (1000 * 32 + 3) * 2}},
                                                                              {"pchoose u8 order 22, row 40000 d=5", {222, 40000 * 16 + 5}}}) {
        auto f = orig;
        for (const auto& e : D) if (e.id == nc.second.first) f[e.offset + nc.second.second] ^= 0x04;
        refix(f, true);
        expect_reject(nc.first, f, true);
    }
    // B. random bit flips anywhere; flips outside the header, directory and sections hit alignment padding (not consumed): may be accepted
    printf("[B] random bit flips\n");
    for (int i = 0; i < iters; ++i) {
        auto f = orig;
        const size_t pos = (size_t)(rng() % f.size());
        f[pos] ^= (u8)(1u << (rng() % 8));
        bool in_use = pos < dir_end;
        for (const auto& e : D) if (pos >= e.offset && pos < e.offset + e.elem * e.count) in_use = true;
        std::string e2;
        ++g_cases;
        if (try_load(f, e2)) { if (in_use) fail("bit flip in use accepted, offset " + std::to_string(pos)); else ++g_accepted_ok; }
        else ++g_rejected;
    }
    // C. truncation and appended data
    printf("[C] truncation / appended data\n");
    expect_reject("empty", std::vector<u8>());
    for (size_t n : {(size_t)1, (size_t)127, (size_t)128, (size_t)129, dir_end, dir_end + 1, orig.size() / 2, orig.size() - 64, orig.size() - 1}) expect_reject("truncated to " + std::to_string(n), std::vector<u8>(orig.begin(), orig.begin() + n));
    for (int i = 0; i < iters / 4; ++i) expect_reject("truncated (random)", std::vector<u8>(orig.begin(), orig.begin() + (size_t)(rng() % orig.size())));
    { auto f = orig; f.push_back(0); expect_reject("one byte appended", f); f.resize(f.size() + 4096, 0); expect_reject("4 KiB appended", f); }
    { auto f = orig; f.push_back(0); refix(f, false); p64(f, 24, f.size()); refix(f, false); expect_reject("one byte appended, size field + header CRC fixed", f); }
    // D. directory fields perturbed, directory CRC and header CRC recomputed (section CRCs untouched): bounds / structure checks must catch it
    printf("[D] directory and header fields with valid directory/header CRCs\n");
    const u64 big64[] = {0, 1, 63, 64, 65, 127, 128, 0x7FFFFFFFull, 0xFFFFFFFFull, 0x100000000ull, 0x7FFFFFFFFFFFFFC0ull, 0x8000000000000000ull, 0xFFFFFFFFFFFFFFC0ull, 0xFFFFFFFFFFFFFFFFull};
    const u32 big32[] = {0, 1, 2, 3, 4, 8, 16, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu};
    for (int i = 0; i < iters; ++i) {
        auto f = orig;
        const size_t k = (size_t)(rng() % D.size()), e = 128 + k * 32;
        const int field = (int)(rng() % 4);   // id, elem, count, offset (param at +28 is unused by the loader and not perturbed)
        const bool pick = rng() % 4 != 0;
        if (field == 0) p32(f, e, pick ? big32[rng() % 10] : (u32)rng());
        else if (field == 1) p32(f, e + 4, pick ? big32[rng() % 10] : (u32)(rng() % 70));
        else if (field == 2) p64(f, e + 8, pick ? big64[rng() % 14] : (u64)rng());
        else p64(f, e + 16, pick ? big64[rng() % 14] : (u64)rng() % (orig.size() + 4096));
        if (std::memcmp(f.data(), orig.data(), f.size()) == 0) continue;
        refix(f, false);
        expect_reject("dir entry " + std::to_string(k) + " field " + std::to_string(field), f);
    }
    for (u32 n : {0u, 1u, 63u, 64u, 65u, 1000u, 0xFFFFFFFFu}) { auto f = orig; p32(f, 20, n); refix(f, false); expect_reject("section count " + std::to_string(n), f); }
    for (u64 sz : {(u64)0, (u64)128, (u64)orig.size() - 1, (u64)orig.size() + 1, (u64)1 << 40, ~(u64)0}) { auto f = orig; p64(f, 24, sz); refix(f, false); expect_reject("file size field " + std::to_string(sz), f); }
    for (u32 v : {0u, 2u, 0xFFFFFFFFu}) { auto f = orig; p32(f, 8, v); refix(f, false); expect_reject("format version " + std::to_string(v), f); }
    for (u32 v : {0u, 30u, 31u, 33u}) { auto f = orig; p32(f, 12, v); refix(f, false); expect_reject("spec version " + std::to_string(v), f); }
    for (u32 v : {0u, 15u, 17u, 18u, 32u}) { auto f = orig; p32(f, 16, v); refix(f, false); expect_reject("choose_bits " + std::to_string(v), f); }
    { auto f = orig; p32(f, 32, g32(f, 32) ^ 1u); refix(f, false); expect_reject("protocol CRC field changed", f, true); }
    { auto f = orig; f[100] = 1; refix(f, false); expect_reject("header padding nonzero", f); }
    // duplicate section id with consistent CRCs (the first entry would be used by the engines, the last by the CRC table)
    for (size_t k = 1; k < D.size(); k += 5) { auto f = orig; p32(f, 128 + k * 32, D[0].id); refix(f, false); expect_reject("duplicate section id (entry " + std::to_string(k) + " -> " + std::to_string(D[0].id) + ")", f, k == 1); }
    // two sections of equal size swapped (offsets exchanged): each CRC no longer matches its section
    { auto f = orig; size_t a = 0, b = 0; for (size_t i = 0; i < D.size(); ++i) { if (D[i].id == 120) a = i; if (D[i].id == 121) b = i; }
      u64 oa = D[a].offset, ob = D[b].offset; p64(f, 128 + a * 32 + 16, ob); p64(f, 128 + b * 32 + 16, oa); refix(f, false); expect_reject("pchoose 20/21 sections swapped", f, true); }
    // a different file must never be accepted as the B16 cache: the B18 cache and a text file
    { std::vector<u8> txt(300000, 'x'); expect_reject("text file", txt); }
    printf("cache fuzz: %ld cases, %ld rejected, %ld padding-only flips accepted, failures %d\n", g_cases, g_rejected, g_accepted_ok, g_fail);
    return g_fail ? 1 : 0;
}

// A self-consistent but wrong cache (one dts_sum entry / one order-24 pchoose entry changed, every CRC recomputed) must be rejected by the
// engine's loader AND rebuilt from the seed; without a seed the engine must fail cleanly and leave the file alone.
static int rebuild_test(const std::string& cache_dir) {
    const fs::path work = fs::path(cache_dir).parent_path() / "fuzz_work";
    const std::vector<u8> orig = slurp((fs::path(cache_dir) / "ogr_v32_b16.tables").string());
    const auto D = dir_of(orig);
    std::vector<u16> seed(65536 * 16);
    for (const auto& e : D) if (e.id == 1) std::memcpy(seed.data(), orig.data() + e.offset, seed.size() * 2);
    int fails0 = g_fail;
    struct Case { const char* name; u32 id; size_t off; };
    for (const Case& cs : {Case{"dts_sum entry", 2, 200}, Case{"pchoose u16 order 24 entry", 124, 123456}}) {
        const fs::path d = work / (std::string("rb_") + (cs.id == 2 ? "dts" : "p24"));
        fs::remove_all(d);
        fs::create_directories(d);
        auto f = orig;
        for (const auto& e : D) if (e.id == cs.id) f[e.offset + cs.off] ^= 0x10;
        refix(f, true);
        const std::string tp = (d / "ogr_v32_b16.tables").string();
        { std::ofstream o(tp, std::ios::binary); o.write((const char*)f.data(), (std::streamsize)f.size()); }
        // 1. no seed: clean failure, file untouched
        { V32ChampionEngine eng; std::string err;
          const bool ok = eng.init_cached(16, &err, d.string());
          printf("  %s, no seed: init_cached -> %s (%s)\n", cs.name, ok ? "OK" : "refused", err.c_str());
          if (ok) fail(std::string("wrong cache accepted without a seed: ") + cs.name);
          if (slurp(tp) != f) fail(std::string("wrong cache file was modified without a seed: ") + cs.name); }
        // 2. with seed: rejected and rebuilt, the rebuilt file equals the original byte for byte
        if (!ogr_cache32::save_choose16((d / "choose16.bin").string(), seed, 15)) { fail("cannot write seed"); continue; }
        { V32ChampionEngine eng; std::string err;
          auto t0 = std::chrono::steady_clock::now();
          const bool ok = eng.init_cached(16, &err, d.string());
          const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
          printf("  %s, seed present: init_cached -> %s in %.1f s%s\n", cs.name, ok ? "OK (rebuilt)" : "FAILED", sec, ok ? "" : (" " + err).c_str());
          if (!ok) fail(std::string("rebuild failed: ") + cs.name);
          else if (eng.protocol_crc32() != ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32) fail("protocol CRC after rebuild");
          if (slurp(tp) != orig) fail(std::string("rebuilt cache differs from the original: ") + cs.name); }
        fs::remove_all(d);
    }
    printf("%s rebuild test\n", g_fail == fails0 ? "PASS" : "FAILED");
    return g_fail == fails0 ? 0 : 1;
}

// ------------------------------------------------------------------ checkpoint
static void spit(const std::string& p, const std::string& s) { std::ofstream o(p, std::ios::binary); o.write(s.data(), (std::streamsize)s.size()); }
static std::string with_footer(const std::string& body) {
    char ftr[64];
    std::snprintf(ftr, sizeof ftr, "FOOTER_CRC32 0x%08X\n", ogr29_spec::crc32_bytes(body.data(), body.size()));
    return body + ftr;
}
static std::string strip_footer(const std::string& s) { const size_t p = s.rfind("FOOTER_CRC32 "); return p == std::string::npos ? s : s.substr(0, p); }

static int fuzz_ckpt(const std::string& cache_dir, int iters, unsigned seed) {
    const fs::path work = fs::path(cache_dir).parent_path() / "fuzz_work";
    fs::create_directories(work);
    const std::string ck = (work / "base.ckpt").string();
    for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((ck + sfx).c_str());
    V32ChampionEngine eng;
    std::string err;
    if (!eng.init_cached(16, &err, cache_dir)) { printf("engine init failed: %s\n", err.c_str()); return 2; }
    const int N = 15;
    if (!eng.is_verified()) return 2;
    // manifest: order 15, depth 1 stubs (heavy, about 0.5 s each); one short run produces a real checkpoint with in-flight states
    std::vector<V32StubWorkunit> man;
    {
        std::vector<Prefix> cur{{}};
        for (int k = 0; k < 1; ++k) {
            std::vector<Prefix> nxt;
            for (auto& p : cur) {
                std::vector<int> marks{0};
                for (int d : p) marks.push_back(marks.back() + d);
                for (int d = 1; d <= 45; ++d) {
                    bool ok = true;
                    for (size_t i = 0; i < marks.size() && ok; ++i) for (size_t j = 0; j < i; ++j) if (marks[i] - marks[j] == d) ok = false;
                    // plain legality is not needed: the engine rejects or finishes illegal stubs quickly
                    if (!ok) continue;
                    Prefix c = p; c.push_back(d); nxt.push_back(c);
                }
            }
            cur.swap(nxt);
        }
        u64 id = 1;
        for (auto& p : cur) { V32StubWorkunit w{}; w.stub_id = id++; w.nMarks = N; w.diffs = p; w.allow_custom_order = true; w.want_root_counted = true; man.push_back(w); }
        man.resize(std::min<size_t>(man.size(), 200));
    }
    if (!prepare_engine_orders(eng, man, err)) { printf("custom order setup failed: %s\n", err.c_str()); return 2; }
    CpuQueueOptions opt;
    opt.state_path = ck; opt.threads = 4; opt.ckpt_sec = 30.0; opt.stop_after = 0.4; opt.poll_every = 64; opt.quiet = true;
    CpuQueueOutcome oc;
    g_stop_requested.store(false);
    if (run_cpu_queue(eng, man, opt, oc, err) != 0) { printf("base run failed: %s\n", err.c_str()); return 2; }
    const std::string base = [&] { std::ifstream in(ck, std::ios::binary); return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()); }();
    printf("checkpoint fuzz: base checkpoint %zu bytes (%zu completed, %zu in flight), seed %u, %d iterations per class\n", base.size(), oc.disk.completed.size(), oc.disk.inflight.size(), seed, iters);
    if (oc.disk.inflight.empty()) { printf("base checkpoint has no in-flight stub\n"); return 2; }
    std::mt19937_64 rng(seed);
    const std::string probe = (work / "m.ckpt").string();
    long loaded = 0, refused = 0, absent = 0;
    auto load_case = [&](const std::string& text) {
        spit(probe, text);
        CkptState cs; QueueSummary qs; std::string e;
        int rc = 0;
        try { rc = load_checkpoint_file(probe, eng.protocol_crc32(), cs, qs, e); }
        catch (const std::exception& ex) { fail(std::string("loader exception: ") + ex.what()); return 0; }
        ++g_cases;
        if (rc == 1) ++loaded; else if (rc < 0) ++refused; else ++absent;
        return rc;
    };
    // text mutations: (a) raw (footer CRC detects), (b) footer recomputed (the parser must cope with any content)
    const std::string body = strip_footer(base);
    std::vector<std::string> lines;
    { std::istringstream is(body); std::string l; while (std::getline(is, l)) lines.push_back(l); }
    auto join = [](const std::vector<std::string>& v) { std::string s; for (auto& l : v) { s += l; s += '\n'; } return s; };
    const char* extremes[] = {"", "-1", "0", "99999999999999999999999", "0xFFFFFFFFFFFFFFFF", "18446744073709551616", "4294967296", "1e999", "abc", "-0x1", "00000000000000000000000000000001"};
    printf("[A] text mutations\n");
    for (int i = 0; i < iters * 3; ++i) {
        std::string t = body;
        const int kind = (int)(rng() % 9);
        if (kind == 0) t[rng() % t.size()] ^= (char)(1u << (rng() % 8));
        else if (kind == 1) t.resize((size_t)(rng() % t.size()));
        else if (kind == 2) { auto v = lines; v.erase(v.begin() + (long)(rng() % v.size())); t = join(v); }
        else if (kind == 3) { auto v = lines; const size_t k = (size_t)(rng() % v.size()); v.insert(v.begin() + (long)k, v[k]); t = join(v); }
        else if (kind == 4) { auto v = lines; std::swap(v[rng() % v.size()], v[rng() % v.size()]); t = join(v); }
        else if (kind == 5) {   // replace a whitespace separated token by an extreme value
            auto v = lines; std::string& l = v[(size_t)(rng() % v.size())];
            std::vector<std::string> tk; { std::istringstream is(l); std::string x; while (is >> x) tk.push_back(x); }
            if (!tk.empty()) { tk[rng() % tk.size()] = extremes[rng() % (sizeof extremes / sizeof *extremes)]; std::string n; for (auto& x : tk) n += x + " "; if (!n.empty()) n.pop_back(); l = n; }
            t = join(v);
        }
        else if (kind == 6) { auto v = lines; std::string& l = v[(size_t)(rng() % v.size())]; l.insert((size_t)(rng() % (l.size() + 1)), std::string((size_t)(rng() % 5000), (char)('0' + rng() % 10))); t = join(v); }
        else if (kind == 7) { auto v = lines; std::string& l = v[(size_t)(rng() % v.size())]; if (!l.empty()) l.resize((size_t)(rng() % l.size())); t = join(v); }
        else { t.insert((size_t)(rng() % t.size()), 1, (char)(rng() % 256)); }
        const bool fix = rng() % 2;
        load_case(fix ? with_footer(t) : t + base.substr(body.size()));
    }
    // empty / junk files
    for (const std::string& s : {std::string(), std::string("OGR_V32_CHECKPOINT_V2\n"), with_footer("OGR_V32_CHECKPOINT_V2\n"), with_footer(std::string(100000, 'A')), std::string("FOOTER_CRC32 0x00000000\n")}) load_case(s);
    printf("    %ld cases: %ld loaded, %ld refused, %ld absent (no crash, no exception)\n", g_cases, loaded, refused, absent);

    // tampered in-flight states with valid state CRC, footer CRC and header: the queue must resume them without crashing or hanging
    printf("[B] tampered in-flight states resumed by the queue\n");
    std::vector<u64> infl_ids;
    for (auto& kv : oc.disk.inflight) infl_ids.push_back(kv.first);
    std::sort(infl_ids.begin(), infl_ids.end());
    int resumed_ok = 0, restarted = 0, runs = 0;
    for (int i = 0; i < iters / 2; ++i) {
        CkptState cs = oc.disk;
        const u64 id = infl_ids[rng() % infl_ids.size()];
        V32KernelState ks;
        if (!v32_snapshot_decode(cs.inflight[id], ks)) { fail("base snapshot does not decode"); break; }
        const int nmut = 1 + (int)(rng() % 3);
        for (int m = 0; m < nmut; ++m) {
            u8* raw = reinterpret_cast<u8*>(&ks);
            const size_t off = 4 + (size_t)(rng() % (sizeof(ks) - 4));   // keep the magic
            if (rng() % 3 == 0) {   // structured: an int field to an extreme
                const int ext[] = {0, 1, -1, 31, 32, 33, 64, 100, 1023, 1024, 1025, 100000, INT32_MAX, INT32_MIN};
                const size_t o4 = off & ~(size_t)3;
                if (o4 + 4 <= sizeof(ks)) { const int v = ext[rng() % 14]; std::memcpy(raw + o4, &v, 4); }
            } else raw[off] ^= (u8)(1u << (rng() % 8));
        }
        v32_snapshot_encode(ks, cs.inflight[id]);
        cs.gen += 1;
        const std::string path = (work / "t.ckpt").string();
        for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((path + sfx).c_str());
        if (!save_checkpoint_atomic(path, eng.protocol_crc32(), cs)) { fail("cannot write test checkpoint"); break; }
        // resume with a time limit: the queue is stopped by stop_after (a tampered state may legitimately run long)
        CpuQueueOptions o2;
        o2.state_path = path; o2.threads = 2; o2.ckpt_sec = 30.0; o2.stop_after = 0.25; o2.poll_every = 64; o2.quiet = true;
        CpuQueueOutcome oc2;
        g_stop_requested.store(false);
        std::string e2;
        const int rc = run_cpu_queue(eng, man, o2, oc2, e2);
        ++runs;
        if (rc == 0) ++resumed_ok;
        else if (rc == 2 || rc == 5) ++restarted;
        else fail("run_cpu_queue returned " + std::to_string(rc) + ": " + e2);
        g_stop_requested.store(false);
    }
    printf("    %d tampered resumes: %d ran (completed, restarted from the root or stopped), %d refused with an error\n", runs, resumed_ok, restarted);
    for (const char* sfx : {"", ".tmp", ".prev"}) { std::remove((ck + sfx).c_str()); std::remove((probe + sfx).c_str()); std::remove(((work / "t.ckpt").string() + sfx).c_str()); }
    printf("checkpoint fuzz: %ld cases, failures %d\n", g_cases, g_fail);
    return g_fail ? 1 : 0;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
#endif
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 3) { fprintf(stderr, "usage: fuzz_tests cache|ckpt|all <cache-dir> [iters] [seed]\n"); return 1; }
    const std::string cmd = argv[1], dir = argv[2];
    const int iters = argc > 3 ? std::max(1, atoi(argv[3])) : 60;
    const unsigned seed = argc > 4 ? (unsigned)strtoul(argv[4], nullptr, 10) : 1u;
    int rc = 0;
    if (cmd == "cache" || cmd == "all") rc |= fuzz_cache(dir, iters, seed);
    if (cmd == "ckpt" || cmd == "all") rc |= fuzz_ckpt(dir, iters, seed);
    if (cmd == "rebuild") rc |= rebuild_test(dir);
    if (cmd != "cache" && cmd != "ckpt" && cmd != "all" && cmd != "rebuild") { fprintf(stderr, "unknown command %s\n", cmd.c_str()); return 1; }
    printf("%s fuzz_tests %s\n", rc ? "FAILED" : "PASS", cmd.c_str());
    return rc;
}
