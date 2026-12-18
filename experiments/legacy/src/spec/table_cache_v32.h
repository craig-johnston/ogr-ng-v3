// Derived from src/spec/table_cache.h (frozen v3.1, not edited) by _internal/work/v32/tools/derive_cache.js for the v3.2 profile.
// Verified on-disk cache of all run-time lookup tables of the v3.1 profile (B = 16 or 18).
// One format for the CPU engine, the CUDA engine and tools/ogr_tables. Header-only, portable
// (Windows/Linux, little-endian hosts), no dependency on the spec header or any other project file.
//
// File layout (little-endian, every section starts on a 64-byte boundary):
//   header (128 B): "OGRTBL32", format u32, spec_version u32, choose_bits u32, nsec u32, file_size u64,
//                   protocol_crc u32 (@32), dir_crc u32 (@36), reserved (@40), header_crc u32 (@44, crc32 of bytes 0..43)
//   directory      : nsec x { id u32, elem_bytes u32, count u64, offset u64, crc u32, param u32 }
//   sections       : see SEC_* below; each has an IEEE CRC-32 over its bytes
// Every load recomputes all section CRCs (parallel) and compares the protocol-relevant ones against the
// frozen v3.1 constants, recomputes the protocol CRC, the Fletcher-16 of choose16 and the cheap derived
// relationships. Level 2 additionally rebuilds pchoose_u16/u8 for all orders from minlen and compares.
// Any mismatch rejects the file (the caller rebuilds and rewrites it; writes are temp file + rename).
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <memory>
#include <vector>
#if defined(_WIN32)
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace ogr_cache32 {

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t  s32;

static const u32 FORMAT_VERSION = 1;
static const u32 SPEC_VERSION   = 32;   // the table cache format of profile v3.2 (tables as v3.1, different artefact)
static const int MIN_ORDER = 20, MAX_ORDER = 30;
static const int WT_MAXC[4] = {2080, 4656, 8256, 12880};
static const int PROVEN_LB[32] = {0, 1, 3, 6, 11, 17, 25, 34, 44, 55, 72, 85, 106, 127, 151, 177, 199, 216, 246, 283,
                                  333, 356, 372, 425, 480, 492, 553, 585, 586, 587, 588, 589};
static const int TARGET_LEN[32] = {0, 1, 3, 6, 11, 17, 25, 34, 44, 55, 72, 85, 106, 127, 151, 177, 199, 216, 246, 283,
                                   333, 356, 372, 425, 480, 492, 553, 585, 623, 680, 747, 784};

// Frozen CRC-32 values of every table the engines consume. wt27..protocol are the spec header's constants (EXPECTED_V31_*). The rest
// (choose16, dts_sum and the pchoose tables of orders 20..27 / 20..28, `p20_27`, `u20_28`) were taken from the output of the spec's
// own generator (CanonicalSpecTables::init from the Fletcher-verified choose16 seed) and are cross-checked against a fresh rebuild
// by `ogr_tables verify` (full); the same values are in the spec header (EXPECTED_V31_*_PCHOOSE_U16_20_27 etc.).
struct Frozen {
    u32 wt27, wt28, minlen, p28, p29, u29, p30, u30, protocol;
    u32 choose16, dts_sum;
    u32 p20_27[8], u20_28[9];
};
static const u32 FLETCHER16_CHOOSE = 0x4328E149u;
static inline const Frozen& frozen(int bits) {
    static const Frozen b16 = {0x1AC43875u, 0x6D7F8764u, 0xE70CEC54u, 0x40C1C1A0u, 0x470D8BC1u, 0xE12CC338u, 0xEFCA3A85u, 0xFB2BB282u, 0x35A8243Du,
                               0xE9CBBE14u, 0x8A7348D7u,
                               {0x65D5FEC0u, 0x4C40DDF8u, 0x96F4FE56u, 0xBBA17BD5u, 0x7862D8A1u, 0x3E546DADu, 0xD3D9FF54u, 0x4AA75CA6u},
                               {0x1CE0E4E7u, 0xF881C218u, 0x84F7FAA6u, 0x6DF52E82u, 0xCAF98F38u, 0xDDC345B9u, 0xD6C8F7ADu, 0x67C0BDBAu, 0x3035D2DDu}};
    static const Frozen b18 = {0x1AC43875u, 0x6D7F8764u, 0xEF97BFB0u, 0xE8DC1F0Eu, 0x507C9DBDu, 0xEC2A4F70u, 0xAB7B3002u, 0x275BD4C2u, 0u,
                               0xE9CBBE14u, 0x8A7348D7u,
                               {0x79007BF3u, 0x9A8B45A7u, 0x8A903B48u, 0x45D3F6ADu, 0x54D638CDu, 0x93BC1EA4u, 0x120F773Du, 0xC45416CFu},
                               {0xEF131B70u, 0x26A77716u, 0x7CDD6F82u, 0x7B52CA1Cu, 0x06FC23F0u, 0xB2322588u, 0x164F083Fu, 0x22AEC96Bu, 0x92416938u}};
    return bits == 18 ? b18 : b16;
}

enum Sec : u32 {
    SEC_CHOOSE16 = 1, SEC_DTS_SUM = 2, SEC_MINLEN30 = 3, SEC_MINLEN32 = 4, SEC_WT_MINLEN = 5, SEC_WT_CUT = 6,
    SEC_WT_FLAT = 7, SEC_WT_OFF = 8, SEC_ET_PACK16 = 9, SEC_BASE_LIMIT = 10, SEC_TARGET_LEN = 11,
    SEC_PCHOOSE_U16 = 100, SEC_PCHOOSE_U8 = 200      // + order
};

// ---------------------------------------------------------------- checksums (bit-identical to the spec's)
namespace detail {
struct CrcTab {
    u32 t[8][256];
    CrcTab() {
        for (u32 i = 0; i < 256; ++i) {
            u32 c = i;
            for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
            t[0][i] = c;
        }
        for (u32 i = 0; i < 256; ++i)
            for (int k = 1; k < 8; ++k) t[k][i] = (t[k - 1][i] >> 8) ^ t[0][t[k - 1][i] & 0xFF];
    }
};
static inline const CrcTab& crc_tab() { static const CrcTab t; return t; }
} // namespace detail

// IEEE CRC-32; `seed` chaining identical to the spec (crc32_bytes(data, n, previous_result)).
static inline u32 crc32(const void* data, size_t n, u32 seed = 0) {
    const detail::CrcTab& T = detail::crc_tab();
    const u8* p = static_cast<const u8*>(data);
    u32 c = ~seed;
    while (n >= 8) {
        u64 w;
        std::memcpy(&w, p, 8);
        w ^= c;
        c = T.t[7][w & 0xFF] ^ T.t[6][(w >> 8) & 0xFF] ^ T.t[5][(w >> 16) & 0xFF] ^ T.t[4][(w >> 24) & 0xFF] ^
            T.t[3][(w >> 32) & 0xFF] ^ T.t[2][(w >> 40) & 0xFF] ^ T.t[1][(w >> 48) & 0xFF] ^ T.t[0][w >> 56];
        p += 8; n -= 8;
    }
    while (n--) c = (c >> 8) ^ T.t[0][(c ^ *p++) & 0xFF];
    return ~c;
}

static inline u32 fletcher16(const u16* data, size_t count) {
    u32 s1 = 0xFFFFu, s2 = 0xFFFFu;
    while (count) {
        size_t blk = count > 360 ? 360 : count;
        count -= blk;
        do { s1 += *data++; s2 += s1; } while (--blk);
        s1 = (s1 & 0xFFFFu) + (s1 >> 16);
        s2 = (s2 & 0xFFFFu) + (s2 >> 16);
    }
    s1 = (s1 & 0xFFFFu) + (s1 >> 16);
    s2 = (s2 & 0xFFFFu) + (s2 >> 16);
    return (s2 << 16) | s1;
}

static inline u32 protocol_crc(int bits, u32 wt28, u32 minlen, u32 u29, u32 u30) {
    const u32 w[6] = {SPEC_VERSION, (u32)bits, wt28, minlen, u29, u30};
    u8 b[24];
    for (int i = 0; i < 6; ++i) for (int k = 0; k < 4; ++k) b[4 * i + k] = (u8)(w[i] >> (8 * k));
    return crc32(b, sizeof(b));
}

// ---------------------------------------------------------------- derived-table definitions
static inline size_t wt_row_off(int wi, int m) {          // element offset of row (wi, m = 2..28) in SEC_WT_MINLEN
    size_t o = 0;
    for (int w = 0; w < wi; ++w) o += 27 * (size_t)(WT_MAXC[w] + 1);
    return o + (size_t)(m - 2) * (size_t)(WT_MAXC[wi] + 1);
}
static inline size_t wt_total() { return wt_row_off(3, 2) + 27 * (size_t)(WT_MAXC[3] + 1); }
static inline u32 et_pack16_at(int i) {
    u32 s = 0, c = 0;
    for (int d = 1; d <= 16; ++d) if ((i & (1 << (16 - d))) == 0) { s += (17 - d); ++c; }
    return (c << 16) | s;
}
// wt_cut = 1 + last C whose entry exceeds the proven bound (identical to both engines' rule).
static inline u32 wt_cut_of(const u16* row, int maxc, int lb) {
    u32 cut = 0;
    for (int c = 0; c <= maxc; ++c) if (row[c] > (u16)lb) cut = (u32)c + 1;
    return cut;
}
// Per-order tables (spec rules) from minlen30; out arrays hold rows * 32 u16 / rows * 16 u8.
static inline void build_base_limit(const u16* minlen30, int order, u16 bl[32]) {
    const int nsegs = order - 1, mid = 2 - (nsegs & 1), p = (nsegs - mid) / 2, q = p + mid, T = TARGET_LEN[order - 1];
    std::memset(bl, 0, 32 * sizeof(u16));
    for (int d = 1; d <= nsegs; ++d) {
        int lim = T - (int)minlen30[nsegs - d];
        if (d <= p) { int t0 = (T - 1 - (int)minlen30[p - d] - (int)minlen30[q - d]) / 2; if (t0 < lim) lim = t0; }
        bl[d] = (u16)std::max(0, lim);
    }
}
// One row (distance mask `dist`): r16[32] (zero beyond nsegs) and r8[16] (zero where unused).
static inline void build_pchoose_row(const u16* ml, int order, const u16* bl, u16* r16, u8* r8) {
    const int nsegs = order - 1, mid = 2 - (nsegs & 1), p = (nsegs - mid) / 2, q = p + mid, d_start = nsegs - 15, T = TARGET_LEN[order - 1];
    std::memset(r16, 0, 64);
    std::memset(r8, 0, 16);
    for (int d = 1; d <= nsegs; ++d) {
        int lim = T - (int)ml[nsegs - d];
        if (d <= p) { int t = (T - 1 - (int)ml[p - d] - (int)ml[q - d]) / 2; if (t < lim) lim = t; }
        if (lim < 0) lim = 0;
        r16[d] = (u16)lim;
        if (d >= std::max(1, d_start)) r8[d - d_start] = (u8)((int)bl[d] - lim);
    }
}

// ---------------------------------------------------------------- default location
static inline std::string default_dir(const char* argv0 = nullptr) {
    if (const char* e = std::getenv("OGR_CACHE_DIR")) if (*e) return e;
    std::filesystem::path exe;
    std::error_code ec;
#if defined(_WIN32)
    if (_pgmptr && *_pgmptr) exe = _pgmptr;
#else
    exe = std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
    if (exe.empty() && argv0) exe = argv0;
    if (!exe.empty()) return (exe.parent_path() / "cache").string();
    return "cache";
}
static inline std::string default_path(int bits, const char* argv0 = nullptr) {
    return (std::filesystem::path(default_dir(argv0)) / (bits == 18 ? "ogr_v32_b18.tables" : "ogr_v32_b16.tables")).string();
}

// ---------------------------------------------------------------- reader
struct Cache {
    int bits = 0;
    u32 protocol = 0;
    u64 file_bytes = 0;
    double read_ms = 0, verify_ms = 0;
    std::vector<u8> blob;            // whole file, 64-byte aligned start at `base`
    const u8* base = nullptr;

    const u16* choose16 = nullptr;   // [65536 * 16]
    const s32* dts_sum = nullptr;    // [32 * 32]
    const u16* minlen30 = nullptr;   // [(1 << bits) * 30]
    const u16* minlen32 = nullptr;   // [(1 << bits) * 32]
    const u16* wt_minlen = nullptr;  // rows (wi, m = 2..28), see wt_row_off
    const u32* wt_cut = nullptr;     // [4 * 32]
    const u16* wt_flat = nullptr;    // concatenated prefixes [0, wt_cut) of every row
    size_t wt_flat_elems = 0;
    const u32* wt_off = nullptr;     // [4 * 32] element offset of each prefix inside wt_flat
    const u32* et_pack16 = nullptr;  // [65536]
    const u16* base_limit = nullptr; // [32 * 32]
    const s32* target_len = nullptr; // [32]
    const u16* pchoose_u16[32] = {}; // orders 20..30: [(1 << bits) * 32]
    const u8*  pchoose_u8[32] = {};  // orders 20..30: [(1 << bits) * 16]
    u32 crc[256] = {};               // section CRCs by id (ids < 256)
    struct SecInfo { u32 id, elem; u64 count, offset; u32 crc; };
    std::vector<SecInfo> sections;   // directory, for tools

    const u16* wt_row(int wi, int m) const { return wt_minlen + wt_row_off(wi, m); }
    size_t rows() const { return (size_t)1 << bits; }
};

namespace detail {
struct DirEnt { u32 id, elem; u64 count, offset; u32 crc, param; };
static const size_t HDR = 128, DIRENT = 32;
static const long long MAX_FILE_BYTES = 1LL << 30;   // the B18 file is 256 MiB; refuse anything absurd before allocating

static inline u32 rd32(const u8* p) { u32 v; std::memcpy(&v, p, 4); return v; }
static inline u64 rd64(const u8* p) { u64 v; std::memcpy(&v, p, 8); return v; }
static inline void wr32(u8* p, u32 v) { std::memcpy(p, &v, 4); }
static inline void wr64(u8* p, u64 v) { std::memcpy(p, &v, 8); }

template <typename F>
static inline void parallel(unsigned nt, size_t n, F&& f) {
    nt = std::max(1u, nt);
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < nt; ++t) pool.emplace_back([&, t] { for (size_t i = t; i < n; i += nt) f(i); });
    for (size_t i = 0; i < n; i += nt) f(i);
    for (auto& th : pool) th.join();
}
} // namespace detail

static inline bool fail(std::string* err, const std::string& msg) { if (err) *err = msg; return false; }

// Verifies the file image held in c.blob / c.base (fsz bytes) for profile `bits` (see load()).
static inline bool load_blob(Cache& c, long long fsz, int bits, std::string* err, int verify_level, unsigned threads)
{
    using namespace detail;
    using clk = std::chrono::steady_clock;
    auto t0 = clk::now();
    const u8* b = c.base;
    if (std::memcmp(b, "OGRTBL32", 8) != 0) return fail(err, "bad magic");
    if (rd32(b + 8) != FORMAT_VERSION) return fail(err, "unsupported format version");
    if (rd32(b + 12) != SPEC_VERSION) return fail(err, "spec version mismatch");
    if (rd32(b + 16) != (u32)bits) return fail(err, "profile mismatch (choose_bits)");
    const u32 nsec = rd32(b + 20);
    if (rd64(b + 24) != (u64)fsz) return fail(err, "file size mismatch (truncated or padded)");
    if (rd32(b + 44) != crc32(b, 44)) return fail(err, "header CRC mismatch");
    for (size_t i = 48; i < HDR; ++i) if (b[i]) return fail(err, "header padding not zero");
    if (nsec == 0 || nsec > 64 || HDR + nsec * DIRENT > (u64)fsz) return fail(err, "bad directory");
    if (rd32(b + 36) != crc32(b + HDR, nsec * DIRENT)) return fail(err, "directory CRC mismatch");
    c.bits = bits;
    c.protocol = rd32(b + 32);

    std::vector<DirEnt> dir(nsec);
    for (u32 i = 0; i < nsec; ++i) {
        const u8* e = b + HDR + i * DIRENT;
        dir[i] = {rd32(e), rd32(e + 4), rd64(e + 8), rd64(e + 16), rd32(e + 24), rd32(e + 28)};
        // overflow-safe bounds: elem * count and offset + bytes are never formed unchecked
        const u64 el = dir[i].elem, cnt = dir[i].count, off0 = dir[i].offset;
        if (el == 0 || el > 8 || cnt > (u64)fsz / el) return fail(err, "bad section bounds");
        const u64 bytes = el * cnt;
        if (off0 % 64 || off0 < HDR + nsec * DIRENT || off0 > (u64)fsz || bytes > (u64)fsz - off0) return fail(err, "bad section bounds");
        for (u32 j = 0; j < i; ++j) if (dir[j].id == dir[i].id) return fail(err, "duplicate section id " + std::to_string(dir[i].id));
        if (dir[i].id < 256) c.crc[dir[i].id] = dir[i].crc;
        c.sections.push_back({dir[i].id, dir[i].elem, dir[i].count, dir[i].offset, dir[i].crc});
    }
    {   // exact layout (as written): sections in offset order, each at the next 64-byte boundary, zero padding, nothing after the last:
        // every byte of the file is then header, directory, a CRC-covered section or zero padding (no gaps, overlaps or trailing data)
        std::vector<u32> ord(nsec);
        for (u32 i = 0; i < nsec; ++i) ord[i] = i;
        std::sort(ord.begin(), ord.end(), [&](u32 x, u32 y) { return dir[x].offset < dir[y].offset; });
        u64 pos = (HDR + (u64)nsec * DIRENT + 63) & ~(u64)63;
        for (size_t i = HDR + (size_t)nsec * DIRENT; i < (size_t)std::min<u64>(pos, (u64)fsz); ++i) if (b[i]) return fail(err, "padding not zero");
        for (u32 k : ord) {
            if (dir[k].offset != pos) return fail(err, "section layout (gap, overlap or misplaced section)");
            const u64 end = pos + (u64)dir[k].elem * dir[k].count, nxt = (end + 63) & ~(u64)63;
            if (nxt > (u64)fsz) return fail(err, "section layout (file too short)");
            for (u64 i = end; i < nxt; ++i) if (b[i]) return fail(err, "padding not zero");
            pos = nxt;
        }
        if (pos != (u64)fsz) return fail(err, "file size != section layout (trailing data)");
    }
    // section CRCs, parallel
    std::vector<u32> got(nsec);
    parallel(threads, nsec, [&](size_t i) { got[i] = crc32(b + dir[i].offset, (size_t)dir[i].elem * dir[i].count); });
    for (u32 i = 0; i < nsec; ++i)
        if (got[i] != dir[i].crc) return fail(err, "section CRC mismatch (id " + std::to_string(dir[i].id) + ")");

    const size_t N = (size_t)1 << bits;
    auto find = [&](u32 id, u32 elem, u64 count) -> const u8* {
        for (auto& d : dir) if (d.id == id) return (d.elem == elem && d.count == count) ? b + d.offset : nullptr;
        return nullptr;
    };
    auto need = [&](const void* p, const char* what) { return p ? true : fail(err, std::string("missing/invalid section ") + what); };
    c.choose16   = (const u16*)find(SEC_CHOOSE16, 2, 65536 * 16);       if (!need(c.choose16, "choose16")) return false;
    c.dts_sum    = (const s32*)find(SEC_DTS_SUM, 4, 1024);              if (!need(c.dts_sum, "dts_sum")) return false;
    c.minlen30   = (const u16*)find(SEC_MINLEN30, 2, N * 30);           if (!need(c.minlen30, "minlen30")) return false;
    c.minlen32   = (const u16*)find(SEC_MINLEN32, 2, N * 32);           if (!need(c.minlen32, "minlen32")) return false;
    c.wt_minlen  = (const u16*)find(SEC_WT_MINLEN, 2, wt_total());      if (!need(c.wt_minlen, "wt_minlen")) return false;
    c.wt_cut     = (const u32*)find(SEC_WT_CUT, 4, 128);                if (!need(c.wt_cut, "wt_cut")) return false;
    c.wt_off     = (const u32*)find(SEC_WT_OFF, 4, 128);                if (!need(c.wt_off, "wt_off")) return false;
    c.et_pack16  = (const u32*)find(SEC_ET_PACK16, 4, 65536);           if (!need(c.et_pack16, "et_pack16")) return false;
    c.base_limit = (const u16*)find(SEC_BASE_LIMIT, 2, 1024);           if (!need(c.base_limit, "base_limit")) return false;
    c.target_len = (const s32*)find(SEC_TARGET_LEN, 4, 32);             if (!need(c.target_len, "target_len")) return false;
    for (auto& d : dir) if (d.id == SEC_WT_FLAT) { c.wt_flat = (const u16*)(b + d.offset); c.wt_flat_elems = (size_t)d.count; }
    if (!c.wt_flat || c.wt_flat_elems == 0) return fail(err, "missing section wt_flat");
    for (int o = MIN_ORDER; o <= MAX_ORDER; ++o) {
        c.pchoose_u16[o] = (const u16*)find(SEC_PCHOOSE_U16 + o, 2, N * 32);
        c.pchoose_u8[o]  = (const u8*)find(SEC_PCHOOSE_U8 + o, 1, N * 16);
        if (!c.pchoose_u16[o] || !c.pchoose_u8[o]) return fail(err, "missing per-order section " + std::to_string(o));
    }

    // frozen v3.1 values
    const Frozen& F = frozen(bits);
    u32 wt27 = 0;
    for (int wi = 0; wi < 4; ++wi) wt27 = crc32(c.wt_row(wi, 2), 26 * (size_t)(WT_MAXC[wi] + 1) * 2, wt27);
    if (wt27 != F.wt27) return fail(err, "wt_minlen (m=2..27) CRC != frozen");
    if (c.crc[SEC_WT_MINLEN] != F.wt28) return fail(err, "wt_minlen (m=2..28) CRC != frozen");
    if (c.crc[SEC_MINLEN30] != F.minlen) return fail(err, "minlen CRC != frozen");
    if (c.crc[SEC_PCHOOSE_U16 + 28] != F.p28 || c.crc[SEC_PCHOOSE_U16 + 29] != F.p29 || c.crc[SEC_PCHOOSE_U16 + 30] != F.p30)
        return fail(err, "pchoose CRC != frozen");
    if (c.crc[SEC_PCHOOSE_U8 + 29] != F.u29 || c.crc[SEC_PCHOOSE_U8 + 30] != F.u30) return fail(err, "pchoose u8 CRC != frozen");
    if (protocol_crc(bits, c.crc[SEC_WT_MINLEN], c.crc[SEC_MINLEN30], c.crc[SEC_PCHOOSE_U8 + 29], c.crc[SEC_PCHOOSE_U8 + 30]) != F.protocol ||
        c.protocol != F.protocol)
        return fail(err, "protocol CRC != frozen");
    if (fletcher16(c.choose16, 65536 * 16) != FLETCHER16_CHOOSE) return fail(err, "choose16 Fletcher-16 != 0x4328E149");
    // every other table the engines read: frozen CRC-32 of the section (the section CRCs were verified against the bytes above)
    if (c.crc[SEC_CHOOSE16] != F.choose16) return fail(err, "choose16 CRC-32 != frozen");
    if (c.crc[SEC_DTS_SUM] != F.dts_sum) return fail(err, "dts_sum CRC != frozen");
    for (int o = MIN_ORDER; o <= 27; ++o)
        if (c.crc[SEC_PCHOOSE_U16 + o] != F.p20_27[o - MIN_ORDER]) return fail(err, "pchoose u16 CRC != frozen (order " + std::to_string(o) + ")");
    for (int o = MIN_ORDER; o <= 28; ++o)
        if (c.crc[SEC_PCHOOSE_U8 + o] != F.u20_28[o - MIN_ORDER]) return fail(err, "pchoose u8 CRC != frozen (order " + std::to_string(o) + ")");

    // derived tables vs their definitions / primaries
    for (int i = 0; i < 65536; ++i) if (c.et_pack16[i] != et_pack16_at(i)) return fail(err, "et_pack16 != definition");
    for (size_t r = 0; r < N; ++r)
        if (std::memcmp(&c.minlen32[r * 32], &c.minlen30[r * 30], 60) != 0 || c.minlen32[r * 32 + 30] || c.minlen32[r * 32 + 31])
            return fail(err, "minlen32 != padded minlen30");
    size_t off = 0;
    for (int wi = 0; wi < 4; ++wi)
        for (int m = 2; m <= 28; ++m) {
            const u32 cut = wt_cut_of(c.wt_row(wi, m), WT_MAXC[wi], PROVEN_LB[m]);
            if (c.wt_cut[wi * 32 + m] != cut || c.wt_off[wi * 32 + m] != off) return fail(err, "wt_cut/wt_off != definition");
            if (off + cut > c.wt_flat_elems || std::memcmp(c.wt_flat + off, c.wt_row(wi, m), cut * 2) != 0) return fail(err, "wt_flat != wt_minlen prefixes");
            off += cut;
        }
    if (off != c.wt_flat_elems) return fail(err, "wt_flat size mismatch");
    for (int s = 0; s < 32; ++s) if (c.target_len[s] != (s ? TARGET_LEN[s - 1] : 0)) return fail(err, "target_len != frozen");
    for (int wi = 0; wi < 4; ++wi)    // entries of wt_cut / wt_off outside m = 2..28 are unused and zero
        for (int m = 0; m < 32; ++m)
            if ((m < 2 || m > 28) && (c.wt_cut[wi * 32 + m] || c.wt_off[wi * 32 + m])) return fail(err, "wt_cut/wt_off: unused entry not zero");
    for (int o = 0; o < 32; ++o)      // base_limit rows of the orders without a per-order table are unused and zero
        if (o < MIN_ORDER || o > MAX_ORDER) for (int d = 0; d < 32; ++d) if (c.base_limit[32 * o + d]) return fail(err, "base_limit: unused entry not zero");
    for (int o = MIN_ORDER; o <= MAX_ORDER; ++o) {
        u16 bl[32];
        build_base_limit(c.minlen30, o, bl);
        if (std::memcmp(bl, c.base_limit + 32 * o, 64) != 0) return fail(err, "base_limit != definition");
    }
    if (verify_level >= 2) {
        std::vector<int> bad(MAX_ORDER + 1, 0);
        parallel(threads, (size_t)(MAX_ORDER - MIN_ORDER + 1) * 8, [&](size_t job) {
            const int o = MIN_ORDER + (int)(job / 8);
            const size_t part = job % 8, lo = N * part / 8, hi = N * (part + 1) / 8;
            u16 bl[32], row16[32];
            u8 row8[16];
            build_base_limit(c.minlen30, o, bl);
            for (size_t r = lo; r < hi; ++r) {
                build_pchoose_row(&c.minlen30[r * 30], o, bl, row16, row8);
                if (std::memcmp(row16, c.pchoose_u16[o] + r * 32, 64) != 0 || std::memcmp(row8, c.pchoose_u8[o] + r * 16, 16) != 0) { bad[o] = 1; return; }
            }
        });
        for (int o = MIN_ORDER; o <= MAX_ORDER; ++o) if (bad[o]) return fail(err, "pchoose tables != rebuild (order " + std::to_string(o) + ")");
    }
    c.verify_ms = std::chrono::duration<double, std::milli>(clk::now() - t0).count();
    return true;
}

// Loads and verifies `path` for profile `bits`. verify_level: 1 = CRCs + frozen + structural (default), 2 = + full
// rebuild of the per-order tables. Returns false (cache untouched on disk) on any problem.
static inline bool load(const char* path, int bits, Cache& c, std::string* err = nullptr, int verify_level = 1,
                        unsigned threads = 4)
{
    using clk = std::chrono::steady_clock;
    c = Cache();
    if (bits != 16 && bits != 18) return fail(err, "unsupported choose_bits");
    auto t0 = clk::now();
    FILE* f = std::fopen(path, "rb");
    if (!f) return fail(err, "cache file not found");
    std::fseek(f, 0, SEEK_END);
    long long fsz = (long long)
#if defined(_WIN32)
        _ftelli64(f);
#else
        ftello(f);
#endif
    std::fseek(f, 0, SEEK_SET);
    if (fsz < (long long)detail::HDR) { std::fclose(f); return fail(err, "cache file truncated"); }
    if (fsz > detail::MAX_FILE_BYTES) { std::fclose(f); return fail(err, "cache file implausibly large"); }
    c.blob.resize((size_t)fsz + 64);
    c.base = c.blob.data() + ((64 - ((uintptr_t)c.blob.data() & 63)) & 63);
    const bool rd_ok = std::fread(const_cast<u8*>(c.base), 1, (size_t)fsz, f) == (size_t)fsz;
    std::fclose(f);
    if (!rd_ok) return fail(err, "short read");
    c.file_bytes = (u64)fsz;
    c.read_ms = std::chrono::duration<double, std::milli>(clk::now() - t0).count();
    return load_blob(c, fsz, bits, err, verify_level, threads);
}

// Same checks on a file image in memory (used by the tests to mutate a cache without touching the disk).
static inline bool load_bytes(const void* data, size_t n, int bits, Cache& c, std::string* err = nullptr, int verify_level = 1,
                              unsigned threads = 4)
{
    c = Cache();
    if (bits != 16 && bits != 18) return fail(err, "unsupported choose_bits");
    if (n < detail::HDR) return fail(err, "cache file truncated");
    if (n > (size_t)detail::MAX_FILE_BYTES) return fail(err, "cache file implausibly large");
    c.blob.resize(n + 64);
    c.base = c.blob.data() + ((64 - ((uintptr_t)c.blob.data() & 63)) & 63);
    std::memcpy(const_cast<u8*>(c.base), data, n);
    c.file_bytes = (u64)n;
    return load_blob(c, (long long)n, bits, err, verify_level, threads);
}


// ---------------------------------------------------------------- writer
struct Primary {
    int bits = 16;
    const u16* choose16 = nullptr;                      // [65536 * 16]
    const s32* dts_sum = nullptr;                       // [32 * 32]
    const u16* minlen30 = nullptr;                      // [(1 << bits) * 30]
    const u16* wt_row[4][32] = {};                      // m = 2..28, WT_MAXC[wi] + 1 entries each
    const u16* pchoose_u16[32] = {};                    // orders 20..30
    const u8*  pchoose_u8[32] = {};                     // orders 20..30
};

// Serializes all sections (derived ones are computed here), writes `path` atomically (temp file + rename).
static inline bool write(const char* path, const Primary& P, std::string* err = nullptr) {
    using namespace detail;
    const int bits = P.bits;
    if (bits != 16 && bits != 18) return fail(err, "unsupported choose_bits");
    const size_t N = (size_t)1 << bits;
    struct S { u32 id, elem; u64 count; std::vector<u8> own; const u8* ptr; };
    std::vector<S> secs;
    auto ref = [&](u32 id, u32 elem, u64 count, const void* p) { secs.push_back({id, elem, count, {}, (const u8*)p}); };
    auto own = [&](u32 id, u32 elem, u64 count, std::vector<u8>&& v) { secs.push_back({id, elem, count, std::move(v), nullptr}); secs.back().ptr = secs.back().own.data(); };

    ref(SEC_CHOOSE16, 2, 65536 * 16, P.choose16);
    ref(SEC_DTS_SUM, 4, 1024, P.dts_sum);
    ref(SEC_MINLEN30, 2, N * 30, P.minlen30);
    { std::vector<u8> v(N * 32 * 2, 0);
      for (size_t r = 0; r < N; ++r) std::memcpy(&v[r * 64], &P.minlen30[r * 30], 60);
      own(SEC_MINLEN32, 2, N * 32, std::move(v)); }
    { std::vector<u8> v(wt_total() * 2);
      for (int wi = 0; wi < 4; ++wi) for (int m = 2; m <= 28; ++m) std::memcpy(&v[wt_row_off(wi, m) * 2], P.wt_row[wi][m], (size_t)(WT_MAXC[wi] + 1) * 2);
      own(SEC_WT_MINLEN, 2, wt_total(), std::move(v)); }
    { std::vector<u32> cut(128, 0), off(128, 0);
      std::vector<u16> flat;
      for (int wi = 0; wi < 4; ++wi) for (int m = 2; m <= 28; ++m) {
          cut[wi * 32 + m] = wt_cut_of(P.wt_row[wi][m], WT_MAXC[wi], PROVEN_LB[m]);
          off[wi * 32 + m] = (u32)flat.size();
          flat.insert(flat.end(), P.wt_row[wi][m], P.wt_row[wi][m] + cut[wi * 32 + m]);
      }
      auto bytes = [](const void* p, size_t n) { return std::vector<u8>((const u8*)p, (const u8*)p + n); };
      own(SEC_WT_CUT, 4, 128, bytes(cut.data(), 512));
      own(SEC_WT_OFF, 4, 128, bytes(off.data(), 512));
      own(SEC_WT_FLAT, 2, flat.size(), bytes(flat.data(), flat.size() * 2)); }
    { std::vector<u32> e(65536);
      for (int i = 0; i < 65536; ++i) e[i] = et_pack16_at(i);
      own(SEC_ET_PACK16, 4, 65536, std::vector<u8>((u8*)e.data(), (u8*)e.data() + 65536 * 4)); }
    { std::vector<u16> bl(1024, 0);
      for (int o = MIN_ORDER; o <= MAX_ORDER; ++o) build_base_limit(P.minlen30, o, &bl[32 * o]);
      own(SEC_BASE_LIMIT, 2, 1024, std::vector<u8>((u8*)bl.data(), (u8*)bl.data() + 2048)); }
    { std::vector<s32> t(32, 0);
      for (int s = 1; s < 32; ++s) t[s] = TARGET_LEN[s - 1];
      own(SEC_TARGET_LEN, 4, 32, std::vector<u8>((u8*)t.data(), (u8*)t.data() + 128)); }
    for (int o = MIN_ORDER; o <= MAX_ORDER; ++o) {
        ref(SEC_PCHOOSE_U16 + o, 2, N * 32, P.pchoose_u16[o]);
        ref(SEC_PCHOOSE_U8 + o, 1, N * 16, P.pchoose_u8[o]);
    }

    const u32 nsec = (u32)secs.size();
    std::vector<u64> offs(nsec);
    u64 pos = (HDR + nsec * DIRENT + 63) & ~(u64)63;
    for (u32 i = 0; i < nsec; ++i) { offs[i] = pos; pos = (pos + (u64)secs[i].elem * secs[i].count + 63) & ~(u64)63; }
    std::vector<u32> crcs(nsec);
    parallel(4, nsec, [&](size_t i) { crcs[i] = crc32(secs[i].ptr, (size_t)secs[i].elem * secs[i].count); });
    auto crc_of = [&](u32 id) { for (u32 i = 0; i < nsec; ++i) if (secs[i].id == id) return crcs[i]; return 0u; };

    std::vector<u8> head((size_t)offs[0], 0);
    std::memcpy(head.data(), "OGRTBL32", 8);
    wr32(&head[8], FORMAT_VERSION); wr32(&head[12], SPEC_VERSION); wr32(&head[16], (u32)bits); wr32(&head[20], nsec);
    wr64(&head[24], pos);
    wr32(&head[32], protocol_crc(bits, crc_of(SEC_WT_MINLEN), crc_of(SEC_MINLEN30), crc_of(SEC_PCHOOSE_U8 + 29), crc_of(SEC_PCHOOSE_U8 + 30)));
    for (u32 i = 0; i < nsec; ++i) {
        u8* e = &head[HDR + i * DIRENT];
        wr32(e, secs[i].id); wr32(e + 4, secs[i].elem); wr64(e + 8, secs[i].count); wr64(e + 16, offs[i]); wr32(e + 24, crcs[i]); wr32(e + 28, 0);
    }
    wr32(&head[36], crc32(&head[HDR], nsec * DIRENT));
    wr32(&head[44], crc32(head.data(), 44));

    std::filesystem::path p(path);
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
#if defined(_WIN32)
    const int pid = _getpid();
#else
    const int pid = (int)getpid();
#endif
    const std::string tmp = std::string(path) + ".tmp" + std::to_string(pid);
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return fail(err, "cannot create " + tmp);
    bool ok = std::fwrite(head.data(), 1, head.size(), f) == head.size();
    static const u8 zeros[64] = {};
    u64 at = head.size();
    for (u32 i = 0; i < nsec && ok; ++i) {
        const size_t n = (size_t)secs[i].elem * secs[i].count;
        ok = std::fwrite(secs[i].ptr, 1, n, f) == n;
        at += n;
        const size_t padn = (size_t)(((at + 63) & ~(u64)63) - at);
        if (ok && padn) ok = std::fwrite(zeros, 1, padn, f) == padn;
        at += padn;
    }
    ok = ok && std::fflush(f) == 0;
#if defined(_WIN32)
    if (ok) ok = _commit(_fileno(f)) == 0;
#else
    if (ok) ok = fsync(fileno(f)) == 0;
#endif
    ok = (std::fclose(f) == 0) && ok;
    if (!ok) { std::filesystem::remove(tmp, ec); return fail(err, "write failed"); }
    std::filesystem::rename(tmp, p, ec);
    if (ec) { std::filesystem::remove(tmp, ec); return fail(err, "rename failed"); }
    return true;
}

// ---------------------------------------------------------------- engine glue (duck-typed, no spec include)
// Copies a verified cache into a spec-like container (members as in ogr29_spec::CanonicalSpecTables).
template <typename Spec>
static inline void fill_spec(const Cache& c, Spec& s) {
    const size_t N = c.rows();
    s = Spec();
    s.version = static_cast<decltype(s.version)>(31);   // the table semantics are v3.1's
    s.choose_bits = c.bits;
    s.choose16.assign(c.choose16, c.choose16 + 65536 * 16);
    for (int i = 0; i < 32; ++i) { s.lb_segs[i] = PROVEN_LB[i]; s.target_len[i] = c.target_len[i]; }
    for (int i = 0; i < 1024; ++i) { (&s.dts_sum[0][0])[i] = c.dts_sum[i]; (&s.base_limit[0][0])[i] = c.base_limit[i]; }
    s.minlen_tbl.assign(c.minlen30, c.minlen30 + N * 30);
    s.et_pack16.assign(c.et_pack16, c.et_pack16 + 65536);
    for (int i = 0; i < 256; ++i) {
        u32 sum = 0, cnt = 0;
        for (int d = 1; d <= 8; ++d) if ((i & (1 << (8 - d))) == 0) { sum += (9 - d); ++cnt; }
        s.et_pack8[i] = (u16)((cnt << 8) | sum);
    }
    for (int wi = 0; wi < 4; ++wi)
        for (int m = 0; m < 32; ++m) {
            s.wt_minlen[wi][m].assign((size_t)WT_MAXC[wi] + 1, 0);
            s.wt_cut[wi][m] = 0;
            if (m >= 2 && m <= 28) {
                s.wt_minlen[wi][m].assign(c.wt_row(wi, m), c.wt_row(wi, m) + WT_MAXC[wi] + 1);
                s.wt_cut[wi][m] = c.wt_cut[wi * 32 + m];
            }
        }
    for (int o = MIN_ORDER; o <= MAX_ORDER; ++o) {
        s.pchoose_u16[o].assign(c.pchoose_u16[o], c.pchoose_u16[o] + N * 32);
        s.pchoose_u8_16[o].assign(c.pchoose_u8[o], c.pchoose_u8[o] + N * 16);
    }
    s.crc32_wt_minlen_2_27 = frozen(c.bits).wt27;
    s.crc32_wt_minlen = frozen(c.bits).wt28;
    s.crc32_minlen_tbl = c.crc[SEC_MINLEN30];
    s.crc32_pchoose_28 = c.crc[SEC_PCHOOSE_U16 + 28];
    s.crc32_pchoose_29 = c.crc[SEC_PCHOOSE_U16 + 29];
    s.crc32_pchoose_30 = c.crc[SEC_PCHOOSE_U16 + 30];
    s.crc32_u8_29 = c.crc[SEC_PCHOOSE_U8 + 29];
    s.crc32_u8_30 = c.crc[SEC_PCHOOSE_U8 + 30];
    s.initialized = true;
}

// Builds the writer input from a fully built spec-like container (members as above).
template <typename Spec>
static inline Primary primary_from_spec(const Spec& s) {
    Primary P;
    P.bits = s.choose_bits;
    P.choose16 = s.choose16.data();
    P.dts_sum = &s.dts_sum[0][0];
    P.minlen30 = s.minlen_tbl.data();
    for (int wi = 0; wi < 4; ++wi) for (int m = 2; m <= 28; ++m) P.wt_row[wi][m] = s.wt_minlen[wi][m].data();
    for (int o = MIN_ORDER; o <= MAX_ORDER; ++o) { P.pchoose_u16[o] = s.pchoose_u16[o].data(); P.pchoose_u8[o] = s.pchoose_u8_16[o].data(); }
    return P;
}

// ---------------------------------------------------------------- choose16 seed file
// "OGRCH16\0", columns_done u32, reserved u32, u16[65536 * 16] (out[16 * set + ns]), crc32 of everything before.
// Produced by tools/ogr_tables (choose-gen / build); columns_done == 15 means complete.
static inline bool save_choose16(const std::string& path, const std::vector<u16>& t, u32 cols, std::string* err = nullptr) {
    std::vector<u8> buf(16 + t.size() * 2 + 4, 0);
    std::memcpy(buf.data(), "OGRCH16", 8);
    std::memcpy(&buf[8], &cols, 4);
    std::memcpy(&buf[16], t.data(), t.size() * 2);
    const u32 c = crc32(buf.data(), buf.size() - 4);
    std::memcpy(&buf[buf.size() - 4], &c, 4);
    std::error_code ec;
    if (std::filesystem::path(path).has_parent_path()) std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return fail(err, "cannot create " + tmp);
    bool ok = std::fwrite(buf.data(), 1, buf.size(), f) == buf.size();
    ok = (std::fclose(f) == 0) && ok;
    if (!ok) return fail(err, "write failed");
    std::filesystem::rename(tmp, path, ec);
    return ec ? fail(err, "rename failed") : true;
}

static inline bool load_choose16(const std::string& path, std::vector<u16>& t, u32& cols, std::string* err = nullptr) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return fail(err, "choose16 file not found: " + path);
    std::vector<u8> buf(16 + 65536 * 16 * 2 + 4);
    const bool ok = std::fread(buf.data(), 1, buf.size(), f) == buf.size();
    std::fclose(f);
    if (!ok || std::memcmp(buf.data(), "OGRCH16", 8) != 0) return fail(err, "not a choose16 file: " + path);
    u32 c;
    std::memcpy(&c, &buf[buf.size() - 4], 4);
    if (c != crc32(buf.data(), buf.size() - 4)) return fail(err, "choose16 file CRC mismatch: " + path);
    std::memcpy(&cols, &buf[8], 4);
    t.resize(65536 * 16);
    std::memcpy(t.data(), &buf[16], t.size() * 2);
    return true;
}

// Loads a complete choose16 file into static storage (for tools that call spec.init directly: set_choose_seed(seed_static(path))).
static inline const u16* seed_static(const std::string& path, std::string* err = nullptr) {
    static std::vector<u16> t;
    u32 cols = 0;
    if (!load_choose16(path, t, cols, err)) return nullptr;
    if (cols != 15 || fletcher16(t.data(), t.size()) != FLETCHER16_CHOOSE) { fail(err, "choose16 file incomplete or wrong Fletcher-16: " + path); return nullptr; }
    return t.data();
}

// ---------------------------------------------------------------- one-call entry point for engines
// Loads and verifies the cache for `bits` into `spec` (fill_spec). If the cache is missing or rejected it is rebuilt:
// the seed table comes from <dir>/choose16.bin (complete and Fletcher-16 verified), `set_seed(const u16*)` hands it to the
// spec code, `spec.init(bits)` builds and certifies everything, and the cache is rewritten atomically.
// `c` (optional) receives the loaded cache (zero-copy views for GPU upload); it is empty after a rebuild.
template <typename Spec, typename SetSeed>
static inline bool load_or_build(Spec& spec, int bits, SetSeed&& set_seed, std::string* err = nullptr, Cache* c_out = nullptr,
                                 const std::string& dir = std::string(), unsigned threads = 4, const std::string& choose16_file = std::string())
{
    const std::string d = dir.empty() ? default_dir() : dir;
    const std::string path = (std::filesystem::path(d) / (bits == 18 ? "ogr_v32_b18.tables" : "ogr_v32_b16.tables")).string();
    Cache local;
    Cache& c = c_out ? *c_out : local;
    std::string why;
    if (load(path.c_str(), bits, c, &why, 1, threads)) { fill_spec(c, spec); return true; }
    std::vector<u16> seed;
    u32 cols = 0;
    std::string e2;
    if (!load_choose16(choose16_file.empty() ? (std::filesystem::path(d) / "choose16.bin").string() : choose16_file, seed, cols, &e2) || cols != 15 ||
        fletcher16(seed.data(), seed.size()) != FLETCHER16_CHOOSE)
        return fail(err, "table cache unusable (" + why + ") and no complete choose16.bin in " + d + " (run: ogr_tables build)");
    set_seed(seed.data());
    spec.init(bits);
    if (!write(path.c_str(), primary_from_spec(spec), &e2)) std::fprintf(stderr, "warning: cannot write table cache %s: %s\n", path.c_str(), e2.c_str());
    c = Cache();
    return true;
}

} // namespace ogr_cache32
