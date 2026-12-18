// Table access for ogr_verify and ogr_survey (header-only, shared).
// The tables (the B16 table set, used unchanged by the OGR-NG v3 profile) come from the verified table cache (src/spec/table_cache.h, the same file the engines use): a warm start only loads and
// checks it. Only when the cache is missing or rejected are the tables derived from the choose16 seed (spec.init, the full generator) and the cache is written.
//   --cache-dir DIR   cache directory (default: $OGR_CACHE_DIR, else `cache` next to the executable)
//   --choose16 FILE   seed table for a (re)build (default: $OGR_CHOOSE16, else DIR/choose16.bin)
//   --no-cache        ignore and do not write any cache: derive every table from the seed (the original behaviour, slow)
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "../../src/spec/canonical_spec.h"
#include "../../src/spec/table_cache.h"

namespace vtab {
using ogr_spec::CanonicalSpecTables;
using ogr_spec::SpecVersion;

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
inline std::string dir() { return opts().dir.empty() ? ogr_cache::default_dir() : opts().dir; }

// Installs the choose16 seed for spec.init (complete file, Fletcher-16 checked). Returns false with a message on stderr.
inline bool install_seed() {
    std::string f = opts().choose16;
    if (f.empty()) if (const char* e = std::getenv("OGR_CHOOSE16")) f = e;
    if (f.empty()) f = (std::filesystem::path(dir()) / "choose16.bin").string();
    std::string err;
    const uint16_t* s = ogr_cache::seed_static(f, &err);
    if (!s) { std::fprintf(stderr, "error: no table cache and no usable choose16 seed (%s)\n  use --cache-dir DIR (with ogr_b16.tables or choose16.bin), --choose16 FILE, or OGR_CACHE_DIR / OGR_CHOOSE16 (see tools/ogr_tables)\n", err.c_str()); return false; }
    ogr_spec::set_choose_seed(s);
    return true;
}

// tables (bits 16 or 18). `share` (optional, an initialised B16 spec) only speeds up a cold B18 derivation. *cached = loaded from the cache.
inline bool load_tables(CanonicalSpecTables& s, int bits, const CanonicalSpecTables* share = nullptr, bool* cached = nullptr) {
    const std::string path = (std::filesystem::path(dir()) / (bits == 18 ? "ogr_b18.tables" : "ogr_b16.tables")).string();
    if (cached) *cached = false;
    if (!opts().no_cache) {
        ogr_cache::Cache c; std::string why;
        if (ogr_cache::load(path.c_str(), bits, c, &why, 2, 2)) { ogr_cache::fill_spec(c, s); if (cached) *cached = true; return true; }
        std::fprintf(stderr, "[tables] %s: %s -> deriving from the seed and writing the cache\n", path.c_str(), why.c_str());
    }
    if (!install_seed()) return false;
    s.init(bits, share, SpecVersion::Current);
    if (!opts().no_cache) {
        std::string err;
        if (!ogr_cache::write(path.c_str(), ogr_cache::primary_from_spec(s), &err)) std::fprintf(stderr, "warning: cannot write table cache %s: %s\n", path.c_str(), err.c_str());
    }
    return true;
}

} // namespace vtab
