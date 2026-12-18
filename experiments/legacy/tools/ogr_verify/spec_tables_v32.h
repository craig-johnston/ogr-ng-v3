// Derived from tools/ogr_verify/spec_tables.h (v3.1) by _internal/work/v32/tools/derive_tools.js for the v3.2 profile (cache ogr_v32_b16.tables).
// Table access for ogr_verify and ogr_survey (header-only, shared).
// The v3.1 tables come from the verified table cache (src/spec/table_cache_v32.h, the same file the engines use): a warm start only loads and
// checks it. Only when the cache is missing or rejected are the tables derived from the choose16 seed (spec.init, the full generator) and the cache is written.
// The superseded v3.0 profile (ogr_verify only) has no engine cache; it gets a small private dump file next to the v3.1 caches.
//   --cache-dir DIR   cache directory (default: $OGR_CACHE_DIR, else `cache` next to the executable)
//   --choose16 FILE   seed table for a (re)build (default: $OGR_CHOOSE16, else DIR/choose16.bin)
//   --no-cache        ignore and do not write any cache: derive every table from the seed (the original behaviour, slow)
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "../../src/spec/ogr29_canonical_spec.h"
#include "../../src/spec/table_cache_v32.h"

namespace vtab32 {
using ogr29_spec::CanonicalSpecTables;
using ogr29_spec::SpecVersion;

struct Opts { std::string dir, choose16; bool no_cache = false; };
inline Opts& opts() { static Opts o; return o; }

// Removes --cache-dir/--choose16/--no-cache from argv (other arguments are left in place).
inline void take_args(int& argc, char** argv) {
    int w = 1;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if ((a == "--cache-dir" || a == "--choose16") && i + 1 < argc) (a == "--cache-dir" ? opts().dir : opts().choose16) = argv[++i];
        else if (a == "--no-cache") opts().no_cache = true;
        else argv[w++] = argv[i];
    }
    argc = w;
}
inline std::string dir() { return opts().dir.empty() ? ogr_cache32::default_dir() : opts().dir; }

// Installs the choose16 seed for spec.init (complete file, Fletcher-16 checked). Returns false with a message on stderr.
inline bool install_seed() {
    std::string f = opts().choose16;
    if (f.empty()) if (const char* e = std::getenv("OGR_CHOOSE16")) f = e;
    if (f.empty()) f = (std::filesystem::path(dir()) / "choose16.bin").string();
    std::string err;
    const uint16_t* s = ogr_cache32::seed_static(f, &err);
    if (!s) { std::fprintf(stderr, "error: no table cache and no usable choose16 seed (%s)\n  use --cache-dir DIR (with ogr_v32_b16.tables or choose16.bin), --choose16 FILE, or OGR_CACHE_DIR / OGR_CHOOSE16 (see tools/ogr_tables)\n", err.c_str()); return false; }
    ogr29_spec::set_choose_seed(s);
    return true;
}

// v3.1 tables (bits 16 or 18). `share` (optional, an initialised v3.1 B16 spec) only speeds up a cold B18 derivation. *cached = loaded from the cache.
inline bool load_v32(CanonicalSpecTables& s, int bits, const CanonicalSpecTables* share = nullptr, bool* cached = nullptr) {
    const std::string path = (std::filesystem::path(dir()) / (bits == 18 ? "ogr_v32_b18.tables" : "ogr_v32_b16.tables")).string();
    if (cached) *cached = false;
    if (!opts().no_cache) {
        ogr_cache32::Cache c; std::string why;
        if (ogr_cache32::load(path.c_str(), bits, c, &why, 2, 2)) { ogr_cache32::fill_spec(c, s); if (cached) *cached = true; return true; }
        std::fprintf(stderr, "[tables] %s: %s -> deriving from the seed and writing the cache\n", path.c_str(), why.c_str());
    }
    if (!install_seed()) return false;
    s.init(bits, share, SpecVersion::V3_1);
    if (!opts().no_cache) {
        std::string err;
        if (!ogr_cache32::write(path.c_str(), ogr_cache32::primary_from_spec(s), &err)) std::fprintf(stderr, "warning: cannot write table cache %s: %s\n", path.c_str(), err.c_str());
    }
    return true;
}

// ---- superseded v3.0 profile: private dump (magic, payload, CRC-32); rejected when it does not pass verify_frozen_crcs() ----
struct Wr {
    std::vector<uint8_t> b;
    void raw(const void* p, size_t n) { b.insert(b.end(), (const uint8_t*)p, (const uint8_t*)p + n); }
    void arr(void* p, size_t n) { raw(p, n); }
    template <class V> void vec(V& v) { uint64_t n = v.size(); raw(&n, 8); raw(v.data(), n * sizeof(typename V::value_type)); }
};
struct Rd {
    const uint8_t* p; size_t n, pos = 0; bool ok = true;
    void raw(void* q, size_t m) { if (!ok || n - pos < m) { ok = false; return; } std::memcpy(q, p + pos, m); pos += m; }
    void arr(void* q, size_t m) { raw(q, m); }
    template <class V> void vec(V& v) {
        uint64_t c = 0; raw(&c, 8);
        if (!ok || c > (n - pos) / sizeof(typename V::value_type)) { ok = false; return; }
        v.resize((size_t)c); raw(v.data(), (size_t)c * sizeof(typename V::value_type));
    }
};
template <class IO> inline void visit_spec(CanonicalSpecTables& s, IO& io) {
    io.vec(s.choose16); io.arr(s.dts_sum, sizeof s.dts_sum); io.arr(s.lb_segs, sizeof s.lb_segs); io.arr(s.target_len, sizeof s.target_len);
    io.vec(s.minlen_tbl); io.arr(s.et_pack8, sizeof s.et_pack8); io.vec(s.et_pack16); io.arr(s.wt_cut, sizeof s.wt_cut);
    for (int wi = 0; wi < 4; ++wi) for (int m = 0; m < 32; ++m) io.vec(s.wt_minlen[wi][m]);
    io.arr(s.base_limit, sizeof s.base_limit);
    for (int m = 0; m < 32; ++m) { io.vec(s.pchoose_u16[m]); io.vec(s.pchoose_u8_16[m]); }
    uint32_t* crc[8] = {&s.crc32_wt_minlen_2_27, &s.crc32_wt_minlen, &s.crc32_minlen_tbl, &s.crc32_pchoose_28, &s.crc32_pchoose_29, &s.crc32_pchoose_30, &s.crc32_u8_29, &s.crc32_u8_30};
    for (auto* c : crc) io.arr(c, 4);
}
inline bool load_v30(CanonicalSpecTables& s, bool* cached = nullptr) {
    const std::string path = (std::filesystem::path(dir()) / "ogr_v30_b16.verify").string();
    if (cached) *cached = false;
    static const char MAGIC[8] = {'O', 'G', 'R', 'V', '3', '0', 'D', '1'};
    if (!opts().no_cache) {
        std::vector<uint8_t> f;
        if (FILE* fp = std::fopen(path.c_str(), "rb")) {
            std::fseek(fp, 0, SEEK_END); long n = std::ftell(fp); std::fseek(fp, 0, SEEK_SET);
            if (n > 12) { f.resize((size_t)n); if (std::fread(f.data(), 1, f.size(), fp) != f.size()) f.clear(); }
            std::fclose(fp);
        }
        uint32_t crc = 0;
        if (f.size() > 12 && std::memcmp(f.data(), MAGIC, 8) == 0 && (std::memcpy(&crc, &f[f.size() - 4], 4), crc == ogr_cache32::crc32(f.data(), f.size() - 4))) {
            CanonicalSpecTables t; Rd rd{f.data() + 8, f.size() - 12};
            visit_spec(t, rd);
            t.version = SpecVersion::V3_0; t.choose_bits = 16; t.initialized = true;
            if (rd.ok && rd.pos == rd.n && t.verify_frozen_crcs()) { s = std::move(t); if (cached) *cached = true; return true; }
        }
        std::fprintf(stderr, "[tables] %s: missing or rejected -> deriving the v3.0 reference profile from the seed\n", path.c_str());
    }
    if (!install_seed()) return false;
    s.init(16, nullptr, SpecVersion::V3_0);
    if (!opts().no_cache) {
        Wr w; w.raw(MAGIC, 8); visit_spec(s, w);
        const uint32_t crc = ogr_cache32::crc32(w.b.data(), w.b.size()); w.raw(&crc, 4);
        const std::string tmp = path + ".tmp";
        std::error_code ec; std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        FILE* fp = std::fopen(tmp.c_str(), "wb");
        bool ok = fp && std::fwrite(w.b.data(), 1, w.b.size(), fp) == w.b.size();
        if (fp) ok = (std::fclose(fp) == 0) && ok;
        if (ok) std::filesystem::rename(tmp, path, ec);
        if (!ok || ec) std::fprintf(stderr, "warning: cannot write %s\n", path.c_str());
    }
    return true;
}
} // namespace vtab3232
