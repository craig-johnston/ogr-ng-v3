// Host-side lower bounds on the length of every ruler that completes a stub prefix (dispatcher screens, DECISIONS.md D05).
// A stub whose key exceeds the search ceiling cannot contain a solution, so it need not be searched. Both keys are exact integer computations
// from certificate files (data/profile/prefix_key.cert, data/profile/rank_screen.cert, pinned by CRC-32); neither calls a solver.
//   PrefixKey: certified assignment key of the lengths working study (not part of this repository) (cheapest unused distances against the largest pair weights).
//   RankScreen: all-anchor projection of the bridges working study, section 4 (not part of this repository) (eight packed-capacity rows per rank); scalar port of the
//               AVX2 evaluation of bridges/rank.inc (same integer arithmetic: 16-bit multiply-add pairs, no floating point).
// Header only, no dependency on the engines or the spec header.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace ogr_screen {

typedef uint32_t u32; typedef uint64_t u64; typedef int64_t s64;
static const u32 PREFIX_KEY_CERT_CRC32  = 0x7C5914C6u;   // data/profile/prefix_key.cert
static const u32 RANK_SCREEN_CERT_CRC32 = 0x9B540F9Cu;   // data/profile/rank_screen.cert

static inline u32 crc32_text(const std::string& s) {
    u32 c = ~0u;
    for (unsigned char b : s) { c ^= b; for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
    return ~c;
}
static inline bool read_cert(const std::string& path, u32 expected_crc, std::string& out, std::string& err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) { err = "cannot read certificate " + path; return false; }
    std::stringstream ss; ss << in.rdbuf();
    out = ss.str();
    out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());
    if (crc32_text(out) != expected_crc) { char b[96]; std::snprintf(b, sizeof b, "certificate %s fails its pinned CRC-32 (0x%08X, expected 0x%08X)", path.c_str(), crc32_text(out), expected_crc); err = b; return false; }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------------------
struct PrefixKey {
    int n = 0, depth = 0, K = 0, w[30][30] = {};
    std::vector<int> open;           // weights of the pairs with a mark beyond the prefix, largest first
    bool load(const std::string& path, int order, int split, std::string& err) {
        std::string text;
        if (!read_cert(path, PREFIX_KEY_CERT_CRC32, text, err)) return false;
        if (order < 29 || order > 30 || split < 0 || split >= order) { err = "prefix key: certificates exist for orders 29 and 30, split below the order"; return false; }
        std::istringstream in(text);
        for (int o = 29; o <= order; ++o) {
            int m = 0;
            if (!(in >> m >> K) || m != o || K <= 0 || K > 20000) { err = "prefix key: bad certificate header"; return false; }
            for (int i = 0; i < m; ++i) for (int j = i + 1; j < m; ++j) if (!(in >> w[i][j]) || w[i][j] < 0 || w[i][j] > K) { err = "prefix key: bad weight"; return false; }
        }
        n = order; depth = split; open.clear();
        int loads[30] = {};
        for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) {
            if (j > split && w[i][j]) open.push_back(w[i][j]);
            for (int t = i; t < j; ++t) loads[t] += w[i][j];
        }
        std::sort(open.rbegin(), open.rend());
        for (int i = 0; i < n - 1; ++i) if (loads[i] != K) { err = "prefix key: gap load differs from K"; return false; }
        return true;
    }
    // lower bound of the length of any ruler with this prefix (gaps of the first `depth` marks)
    int key(const std::vector<int>& g) const {
        int x[30] = {};
        bool used[769] = {};
        s64 total = 0;
        for (int j = 1; j <= (int)g.size(); ++j) {
            x[j] = x[j - 1] + g[j - 1];
            for (int i = 0; i < j; ++i) { int r = x[j] - x[i]; if (r >= 769) return 1 << 30; used[r] = true; total += s64(w[i][j]) * r; }
        }
        int f = 0;
        for (int v : open) { do ++f; while (f < 769 && used[f]); if (f >= 769) return 1 << 30; total += s64(v) * f; }
        return int((total + K - 1) / K);
    }
};

// ---------------------------------------------------------------------------------------------------------------------------------
struct RankScreen {
    struct Region { int cell[16][8], past[10][8], goal[8], steps[8], constant[8], cap[8], inv[8], length[8]; bool active = false; };
    Region screen[31][19];
    std::vector<unsigned> et_pack16;   // (zero count << 16) | sum(17 - position) over the zero bits of a 16-bit word, as in the spec

    static int madd(int a, int b) { return (int)(int16_t)a * (int)(int16_t)b + (int)(int16_t)(a >> 16) * (int)(int16_t)(b >> 16); }
    static int dotl(int a, int l, int h) { return madd(a, (int)((unsigned(l) & 65535u) | (unsigned(h) << 16))); }
    static int lz64(u64 v) { if (!v) return 64; int c = 0; while (!(v >> 63)) { v <<= 1; ++c; } return c; }

    bool load(const std::string& path, std::string& err) {
        std::string text;
        if (!read_cert(path, RANK_SCREEN_CERT_CRC32, text, err)) return false;
        et_pack16.assign(65536, 0);
        for (int i = 0; i < 65536; ++i) { unsigned s = 0, c = 0; for (int d = 1; d <= 16; ++d) if ((i & (1 << (16 - d))) == 0) { s += (17 - d); ++c; } et_pack16[i] = (c << 16) | s; }
        std::istringstream in(text);
        auto get = [&](int l, int h, int& x) { return bool(in >> x) && x >= l && x <= h; };
        for (int order : {29, 30, 8, 9, 10, 11, 12}) for (int k = order >= 29 ? 18 : order - 3; k >= (order >= 29 ? 11 : order - 4); --k) {
            Region& out = screen[order][k];
            const int d = order - 1 - k, p = (order - 2) / 2, q = order - 1 - p;
            std::vector<std::pair<int, int>> edges;
            for (int j = 1; j <= k; ++j) for (int i = -d; i < j; ++i) edges.emplace_back(i, j);
            int data[31][8] = {};
            for (int z = 0; z < 8; ++z) {
                int t = 0;
                if (!get(order, order, t) || !get(d, d, t)) { err = "rank screen: header"; return false; }
                int u = 0, count = 0;
                if (!get(0, 4096, u) || !get(0, 64, count)) { err = "rank screen: row header"; return false; }
                int freq[16] = {}, back[20] = {}, coef[18] = {}, rhs = 0, total = 0;
                for (int i = 0; i < k; ++i) coef[i] = u * (1 - (d + i < p) - (d + i < q));
                for (int i = 0; i < count; ++i) {
                    int a = 0, W = 0, s = 0;
                    if (!get(1, 2048, a) || !get(17, 257, W) || !get(1, (int)edges.size(), s)) { err = "rank screen: capacity"; return false; }
                    if ((W - 1) % 16 != 0 || (total += a) > 2048) { err = "rank screen: capacity range"; return false; }
                    rhs += a * W * s; freq[(W - 17) / 16] += a;
                    std::vector<char> seen(edges.size(), 0);
                    for (int j = 0; j < s; ++j) {
                        int id = 0;
                        if (!get(0, (int)edges.size() - 1, id) || seen[id]) { err = "rank screen: edge"; return false; }
                        seen[id] = 1;
                        const int l = edges[id].first, r = edges[id].second;
                        if (l < 0) back[-l - 1] += a;
                        for (int h = std::max(l, 0); h < r; ++h) coef[h] += a;
                    }
                }
                const int V = *std::max_element(coef, coef + k), b = V - coef[0];
                if (!(V >= 1 && V <= 5000 && b <= 8192 && rhs <= 20000000)) { err = "rank screen: range"; return false; }
                int sum = 0;
                for (int h = 1; h < k; ++h) sum += V - coef[h];
                auto pack = [&](int a, int b2, bool& ok) { if (std::abs(a) >= 32768 || std::abs(b2) >= 32768) ok = false; return int((unsigned(a) & 65535u) | (unsigned(b2) << 16)); };
                bool ok = true;
                for (int i = 0; i < 16; ++i) {
                    int weight = 0, pop = 0;
                    for (int j = i; j < 16; ++j) { weight += freq[j]; pop += 16 * (j - i) * freq[j]; }
                    data[i][z] = pack(weight, pop, ok);
                }
                for (int i = 0; i < 10; ++i) data[16 + i][z] = pack(back[2 * i], back[2 * i + 1], ok);
                data[26][z] = pack(V, -u, ok);
                data[27][z] = pack(-b, -sum, ok);
                data[28][z] = -rhs;
                data[29][z] = b ? 769 * b : 1;
                data[30][z] = b ? ((1 << 20) + b - 1) / b : 769 << 20;
                if (!ok || s64(data[29][z]) * data[30][z] >= INT32_MAX) { err = "rank screen: coefficient range"; return false; }
                out.length[z] = V;
            }
            std::memcpy(out.cell, data, sizeof(int) * 16 * 8); std::memcpy(out.past, data[16], sizeof(int) * 10 * 8);
            std::memcpy(out.goal, data[26], 32); std::memcpy(out.steps, data[27], 32); std::memcpy(out.constant, data[28], 32);
            std::memcpy(out.cap, data[29], 32); std::memcpy(out.inv, data[30], 32);
            out.active = true;
        }
        std::string rest;
        if (in >> rest) { err = "rank screen: trailing data"; return false; }
        return true;
    }
    // orders 29 and 30: splits with 11..18 marks left; orders 8..12 (test bed of the certificate): k = n-4 or n-3
    bool supports(int n, int depth) const {
        if (n < 8 || n > 30 || depth < 1 || depth >= n - 1) return false;
        const int k = n - 1 - depth;
        if (n >= 29) return k >= 11 && k <= 18 && screen[n][k].active;
        return n <= 12 && k >= n - 4 && k <= n - 3 && screen[n][k].active;
    }

    // lower bound of the length of any ruler with this prefix (gaps of the first `depth` marks), depth 10..17 at orders 29/30
    int key(int n, const std::vector<int>& g) const {
        int x[32]; x[0] = 0;
        for (size_t i = 0; i < g.size(); ++i) x[i + 1] = x[i] + g[i];
        const int d = (int)g.size(), k = n - 1 - d, p = (n - 2) / 2;
        const Region& r = screen[n][k];
        const int m = x[d], B = x[std::min(p, d)] + x[std::min(n - 1 - p, d)] + 1 - m;
        u64 D[4] = {};
        for (int i = 1; i <= d; ++i) for (int j = 0; j < i; ++j) { int z = x[i] - x[j] - 1; if (z < 256) D[z / 64] |= 1ULL << (63 - z % 64); }
        int fb = 1;
        for (; fb <= 256; ++fb) {
            bool clear = true;
            for (int j = d; j >= 0; --j) {
                int z = m + fb - x[j] - 1;
                if (z >= 256) break;
                if ((D[z / 64] >> (63 - z % 64)) & 1) { clear = false; break; }
            }
            if (clear) break;
        }
        int bound = 0;
        for (int z = 0; z < 8; ++z) {
            auto cell = [&](int i, u64 w) { return madd(r.cell[i][z], (int)et_pack16[w & 65535]); };
            auto word = [&](int i, u64 w) { return cell(i, w >> 48) + cell(i + 1, w >> 32) + cell(i + 2, w >> 16) + cell(i + 3, w); };
            int a = word(0, D[0]) + word(4, D[1]), b = word(8, D[2]) + word(12, D[3]);
            int c = r.constant[z] + dotl(r.goal[z], 0 - m, B);
            int e = dotl(r.steps[z], fb, 1 + lz64(~D[0]));
            for (int j = 0; j < d; j += 2) {
                int h = dotl(r.past[j / 2][z], m - x[d - j - 1], d - j >= 2 ? m - x[d - j - 2] : 0);
                if (j & 2) e += h; else c += h;
            }
            const int s = a + b + c + e;
            if (s < 0) bound = std::max(bound, (-s + r.length[z] - 1) / r.length[z]);
        }
        return bound;
    }
};

} // namespace ogr_screen
