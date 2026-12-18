// dist_common.h - shared helpers for ogr_dist (portable C++17: MSVC + g++). No engine code.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
// NOTE: deliberately does NOT include the frozen spec header (it pulls <intrin.h>, MSVC-only). The two things we need are
// reproduced below and verified against the spec header by `ogr_dist selfcheck` on Windows (see spec_check.cpp).
#include <algorithm>
#include <array>
#include <cctype>
#include <exception>
#include <atomic>
#include <cstdarg>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;
static const int OGR_MAX_ORDER = 30;
static const int OGR_LB[32] = {0, 1, 3, 6, 11, 17, 25, 34, 44, 55, 72, 85, 106, 127, 151, 177, 199, 216, 246, 283, 333, 356, 372, 425, 480, 492, 553, 585, 586, 587, 588, 589};   // = PROVEN_OGR_LB (lower bound of the remaining segments)
static const int OGR_TARGET[32] = {0, 1, 3, 6, 11, 17, 25, 34, 44, 55, 72, 85, 106, 127, 151, 177, 199, 216, 246, 283, 333, 356, 372, 425, 480, 492, 553, 585, 623, 680, 747, 784};   // = DEFAULT_TARGET_LEN (search ceiling L by order-1; 623 for OGR-29, 680 for OGR-30)
inline uint32_t crc32_bytes_local(const void* data, size_t n, uint32_t seed = 0) {   // = ogr_spec::crc32_bytes (zlib CRC-32)
    const unsigned char* p = (const unsigned char*)data; uint32_t crc = ~seed;
    for (size_t i = 0; i < n; ++i) { crc ^= p[i]; for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u))); }
    return ~crc;
}
using u64 = uint64_t;
using u32 = uint32_t;
using Pfx = std::vector<int>;
using Str = std::string;

// ---- unsigned 128-bit counter (portable: no __int128, MSVC has none). Sticky overflow: a sum that exceeds 2^128-1 saturates and keeps `ovf`, so callers can add freely and test once. ----
struct U128 {
    u64 lo = 0, hi = 0; bool ovf = false;
    U128() {} U128(u64 v) : lo(v) {}
    void sat() { lo = hi = ~0ULL; ovf = true; }
    U128& operator+=(const U128& o) {
        if (ovf || o.ovf) { sat(); return *this; }
        u64 nl = lo + o.lo, c = nl < lo ? 1 : 0, nh = hi + o.hi; bool of = nh < hi; u64 nh2 = nh + c; of = of || nh2 < nh;
        if (of) sat(); else { lo = nl; hi = nh2; } return *this;
    }
    friend U128 operator+(U128 a, const U128& b) { a += b; return a; }
    bool operator==(const U128& o) const { return lo == o.lo && hi == o.hi && ovf == o.ovf; }
    bool operator!=(const U128& o) const { return !(*this == o); }
    bool operator<(const U128& o) const { return hi != o.hi ? hi < o.hi : lo < o.lo; }
    bool operator<=(const U128& o) const { return !(o < *this); }
    bool zero() const { return !lo && !hi && !ovf; }
    U128 minus(const U128& o) const { U128 r; r.lo = lo - o.lo; r.hi = hi - o.hi - (lo < o.lo ? 1 : 0); return r; }   // requires o <= *this
    double f64() const { return (double)hi * 18446744073709551616.0 + (double)lo; }
    static bool parse(const std::string& s, U128& out) {   // decimal digits only, no sign, no overflow
        out = U128(); if (s.empty() || s.size() > 39) return false;
        uint32_t l[4] = {0, 0, 0, 0};
        for (char ch : s) {
            if (ch < '0' || ch > '9') return false;
            u64 carry = (u64)(ch - '0'); for (int i = 0; i < 4; ++i) { u64 t = (u64)l[i] * 10 + carry; l[i] = (uint32_t)t; carry = t >> 32; }
            if (carry) return false;
        }
        out.lo = (u64)l[1] << 32 | l[0]; out.hi = (u64)l[3] << 32 | l[2]; return true;
    }
    std::string dec() const {
        if (ovf) return ">=2^128";
        uint32_t l[4] = {(uint32_t)lo, (uint32_t)(lo >> 32), (uint32_t)hi, (uint32_t)(hi >> 32)}; std::string r;
        for (;;) {
            u64 rem = 0; bool nz = false;
            for (int i = 3; i >= 0; --i) { u64 cur = (rem << 32) | l[i]; l[i] = (uint32_t)(cur / 1000000000u); rem = cur % 1000000000u; nz = nz || l[i]; }
            char b[16]; snprintf(b, sizeof b, nz ? "%09u" : "%u", (unsigned)rem); r.insert(0, b);
            if (!nz) break;
        }
        return r;
    }
    std::string sci() const { if (ovf) return ">=3.4e+38"; char b[32]; snprintf(b, sizeof b, "%.6g", f64()); return b; }
    std::string both() const { return dec() + " (" + sci() + ")"; }
};
inline bool parse_u64(const std::string& s, u64& v) { U128 x; if (!U128::parse(s, x) || x.hi) return false; v = x.lo; return true; }

inline Str utc_now() {
    time_t t = time(nullptr); tm g{};
#ifdef _WIN32
    gmtime_s(&g, &t);
#else
    gmtime_r(&t, &g);
#endif
    char b[40]; strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &g); return b;
}
inline Str fmt(const char* f, ...) {
    char b[2048]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); return b;
}
inline bool read_all(const Str& p, Str& out) {
    std::error_code ec; if (fs::is_directory(p, ec)) return false;   // libstdc++ opens a directory fine and throws while reading it
    std::ifstream in(p, std::ios::binary); if (!in) return false;
    try { out.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()); } catch (...) { out.clear(); return false; }
    return true;
}
inline bool write_atomic(const Str& path, const Str& data, bool replace = true) {
    if (!replace && fs::exists(path)) return false;
    static std::atomic<int> ctr{0};
    Str tmp = path + ".tmp" + std::to_string((long long)time(nullptr)) + "_" + std::to_string(ctr++);
    FILE* f = fopen(tmp.c_str(), "wb"); if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size() && fflush(f) == 0;
#ifdef _WIN32
    ok = ok && _commit(_fileno(f)) == 0;
#else
    ok = ok && fsync(fileno(f)) == 0;
#endif
    fclose(f);
    if (!ok) { std::error_code ec; fs::remove(tmp, ec); return false; }
    std::error_code ec; fs::rename(tmp, path, ec);
    if (ec) { fs::remove(tmp, ec); return false; }
    return true;
}
inline bool append_line(const Str& path, const Str& line) {
    FILE* f = fopen(path.c_str(), "ab"); if (!f) return false;
    fwrite(line.data(), 1, line.size(), f); fputc('\n', f); fflush(f); fclose(f); return true;
}
inline u32 crc32s(const Str& s) { return crc32_bytes_local(s.data(), s.size()); }
inline u64 fnv64(const void* d, size_t n, u64 h = 0xCBF29CE484222325ULL) {
    const unsigned char* p = (const unsigned char*)d;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 0x100000001B3ULL; } return h;
}

// ---- SHA-256 ----
struct Sha256 {
    u32 h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char buf[64]; size_t bl = 0; u64 total = 0;
    static u32 rr(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
    void block(const unsigned char* p) {
        static const u32 K[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        u32 w[64];
        for (int i = 0; i < 16; ++i) w[i] = (u32)p[4*i] << 24 | (u32)p[4*i+1] << 16 | (u32)p[4*i+2] << 8 | p[4*i+3];
        for (int i = 16; i < 64; ++i) {
            u32 s0 = rr(w[i-15], 7) ^ rr(w[i-15], 18) ^ (w[i-15] >> 3), s1 = rr(w[i-2], 17) ^ rr(w[i-2], 19) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            u32 t1 = hh + (rr(e, 6) ^ rr(e, 11) ^ rr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
            u32 t2 = (rr(a, 2) ^ rr(a, 13) ^ rr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    void update(const void* d, size_t n) {
        const unsigned char* p = (const unsigned char*)d; total += n;
        while (n) { size_t k = std::min(n, 64 - bl); memcpy(buf + bl, p, k); bl += k; p += k; n -= k; if (bl == 64) { block(buf); bl = 0; } }
    }
    Str hex() {
        u64 bits = total * 8; unsigned char pad = 0x80; update(&pad, 1); pad = 0;
        while (bl != 56) update(&pad, 1);
        unsigned char L[8]; for (int i = 0; i < 8; ++i) L[i] = (unsigned char)(bits >> (56 - 8 * i)); update(L, 8);
        char o[65]; for (int i = 0; i < 8; ++i) snprintf(o + 8 * i, 9, "%08x", h[i]); return o;
    }
};
inline Str sha256_str(const Str& s) { Sha256 h; h.update(s.data(), s.size()); return h.hex(); }
inline Str sha256_file(const Str& p) {
    FILE* f = fopen(p.c_str(), "rb"); if (!f) return ""; Sha256 h; std::vector<char> b(1 << 20); size_t n;
    while ((n = fread(b.data(), 1, b.size(), f)) > 0) h.update(b.data(), n); fclose(f); return h.hex();
}

inline std::vector<Str> split(const Str& s, char c = ' ') {
    std::vector<Str> o; Str t; std::istringstream is(s);
    while (std::getline(is, t, c)) if (!t.empty()) o.push_back(t); return o;
}
inline void parallel_for(size_t n, int threads, const std::function<void(size_t)>& fn) {
    std::atomic<size_t> next{0}; std::vector<std::thread> th;
    for (int t = 0; t < std::max(1, threads); ++t) th.emplace_back([&]() { for (;;) { size_t i = next.fetch_add(1); if (i >= n) break; fn(i); } });
    for (auto& t : th) t.join();
}

// ---- prefixes ----
inline Str pfx_str(int N, const Pfx& p) {
    Str s = std::to_string(N) + "/";
    for (size_t i = 0; i < p.size(); ++i) { if (i) s += '-'; s += std::to_string(p[i]); } return s;
}
inline Str pfx_dash(const Pfx& p) { Str s; for (size_t i = 0; i < p.size(); ++i) { if (i) s += '-'; s += std::to_string(p[i]); } return s.empty() ? "root" : s; }
inline bool parse_small(const Str& t, int maxv, int& v) {   // strict decimal 1..maxv
    if (t.empty() || t.size() > 5) return false; int x = 0;
    for (char ch : t) { if (ch < '0' || ch > '9') return false; x = x * 10 + (ch - '0'); }
    if (x < 1 || x > maxv) return false; v = x; return true;
}
inline bool parse_pfx(const Str& s, int& N, Pfx& p) {   // "N/1-2-3" (N/ alone = the empty prefix); N 3..OGR_MAX_ORDER, at most N-1 differences, each 1..1200
    size_t sl = s.find('/'); if (sl == Str::npos) return false; p.clear();
    if (!parse_small(s.substr(0, sl), OGR_MAX_ORDER, N) || N < 3) return false; Str rest = s.substr(sl + 1);
    if (rest.empty()) return true;
    size_t b = 0;
    for (;;) {
        size_t e = rest.find('-', b); int v; if (!parse_small(rest.substr(b, e == Str::npos ? Str::npos : e - b), 1199, v)) return false;
        if ((int)p.size() >= N - 1) return false; p.push_back(v); if (e == Str::npos) break; b = e + 1;
    }
    return true;
}
inline bool is_prefix_of(const Pfx& a, const Pfx& b) { return a.size() <= b.size() && std::equal(a.begin(), a.end(), b.begin()); }

// ---- legal-prefix walker: exactly gen_stubs' rule (distinct differences, mark + OGR(rem) <= L) ----
struct Walk {
    int N = 0, L = 0, depth = 0; int marks[40]; unsigned char used[1200];
    void init(int n) { N = n; L = OGR_TARGET[n - 1]; depth = 0; marks[0] = 0; memset(used, 0, sizeof used); }
    int maxd() const { int rem = N - 2 - depth; return rem < 0 ? 0 : L - OGR_LB[rem] - marks[depth]; }
    bool legal(int d) const {
        int nm = marks[depth] + d; for (int i = 0; i <= depth; ++i) if (used[nm - marks[i]]) return false; return true;
    }
    bool push(int d) {
        if (d < 1 || d > maxd() || !legal(d)) return false;
        int nm = marks[depth] + d; for (int i = 0; i <= depth; ++i) used[nm - marks[i]] = 1;
        marks[++depth] = nm; return true;
    }
    void pop() { int nm = marks[depth]; for (int i = 0; i < depth; ++i) used[nm - marks[i]] = 0; --depth; }
    bool push_all(const Pfx& p) { for (size_t i = 0; i < p.size(); ++i) if (!push(p[i])) { while (depth > 0) pop(); return false; } return true; }
};
inline bool legal_prefix(int N, const Pfx& p) { Walk w; w.init(N); return (int)p.size() <= N - 1 && w.push_all(p); }
inline u64 count_desc(Walk& w, int delta) {
    if (delta <= 0) return 1;
    int m = w.maxd(); u64 s = 0;
    if (delta == 1) { for (int d = 1; d <= m; ++d) s += w.legal(d); return s; }
    for (int d = 1; d <= m; ++d) if (w.push(d)) { s += count_desc(w, delta - 1); w.pop(); }
    return s;
}
// weighted count: leaves at depth +delta contribute pw[maxd()] (pw==nullptr: 1) -> proxy for remaining search room
inline double wcount(Walk& w, int delta, const double* pw) {
    if (delta <= 0) return pw ? pw[std::max(0, w.maxd())] : 1.0;
    int m = w.maxd(); double s = 0;
    for (int d = 1; d <= m; ++d) if (w.push(d)) { s += wcount(w, delta - 1, pw); w.pop(); }
    return s;
}
inline void enumerate(Walk& w, int K, Pfx& cur, const std::function<void(const Pfx&)>& cb, size_t* dead = nullptr) {
    if ((int)cur.size() == K) { cb(cur); return; }
    int m = w.maxd(); bool any = false;
    for (int d = 1; d <= m; ++d) if (w.push(d)) { any = true; cur.push_back(d); enumerate(w, K, cur, cb, dead); cur.pop_back(); w.pop(); }
    if (!any && dead) ++*dead;   // legal prefix shorter than K without a legal extension: it holds no stub
}
// dead (optional): number of legal prefixes shorter than K that have no legal child (see DESIGN.md, coverage proof)
inline std::vector<Pfx> enumerate_all(int N, int K, size_t* dead = nullptr) {
    std::vector<Pfx> v; Walk w; w.init(N); Pfx cur; if (dead) *dead = 0; enumerate(w, K, cur, [&](const Pfx& p) { v.push_back(p); }, dead); return v;
}

// ---- manifest ----
struct Manifest { int N = 0; std::vector<Pfx> st; Str sha; u64 qdigest = 0; Str path; };
inline u64 queue_digest(int N, const std::vector<Pfx>& st) {   // queue digest of the manifest (as computed by the GPU work queue)
    u64 h = 0xCBF29CE484222325ULL;
    auto mix = [&](u32 v) { for (int b = 0; b < 4; ++b) { h ^= (u64)((v >> (8 * b)) & 0xFF); h *= 0x100000001B3ULL; } };
    mix((u32)st.size());
    for (size_t i = 0; i < st.size(); ++i) { mix((u32)i); mix((u32)N); mix((u32)st[i].size()); for (int d : st[i]) mix((u32)d); }
    return h;
}
inline bool read_manifest(const Str& path, Manifest& m, Str& err) {
    Str c; if (!read_all(path, c)) { err = "cannot read " + path; return false; }
    m = Manifest{}; m.path = path; m.sha = sha256_str(c); std::istringstream is(c); Str line;
    while (std::getline(is, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line); long long id; Str sp; if (!(ls >> id >> sp)) continue;
        int n; Pfx p; if (!parse_pfx(sp, n, p)) { err = "bad manifest line: " + line; return false; }
        if (m.N && n != m.N) { err = "mixed orders in manifest"; return false; }
        m.N = n; m.st.push_back(p);
    }
    m.qdigest = queue_digest(m.N, m.st); return true;
}
inline Str manifest_text(int N, const std::vector<Pfx>& st, const Str& header = "") {
    Str s = header; long long id = 1; for (auto& p : st) s += std::to_string(id++) + " " + pfx_str(N, p) + " 0\n"; return s;
}
inline u64 list_hash(int N, const std::vector<Pfx>& st, size_t i, size_t j) {
    u64 h = 0xCBF29CE484222325ULL; for (size_t k = i; k < j; ++k) { Str s = pfx_str(N, st[k]) + "\n"; h = fnv64(s.data(), s.size(), h); } return h;
}

// per-level legal-prefix counts below the walker's node: cnt[l] = number of legal prefixes l levels below (l=1..delta)
inline void level_counts(Walk& w, int delta, double* cnt, int l = 1) {
    if (l > delta) return;
    int m = w.maxd();
    if (l == delta) { for (int d = 1; d <= m; ++d) cnt[l] += w.legal(d); return; }
    for (int d = 1; d <= m; ++d) if (w.push(d)) { cnt[l] += 1; level_counts(w, delta, cnt, l + 1); w.pop(); }
}
// mode 0: cnt[delta] only; 1: sum of all levels; 2: sum + geometric tail from the last branching ratio (rho clamped to [0,0.97])
inline double level_weight(const double* cnt, int delta, int mode) {
    if (mode == 0) return cnt[delta];
    double s = 0; for (int l = 1; l <= delta; ++l) s += cnt[l];
    if (mode == 2 && delta >= 2 && cnt[delta - 1] > 0) { double r = std::min(0.97, cnt[delta] / cnt[delta - 1]); s += cnt[delta] * r / (1 - r); }
    return s;
}
inline size_t count_dead_ends(int N, int K) { size_t d = 0; Walk w; w.init(N); Pfx cur; enumerate(w, K, cur, [](const Pfx&) {}, &d); return d; }
