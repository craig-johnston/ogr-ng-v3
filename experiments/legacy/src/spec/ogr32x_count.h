// Round 3, group 3 (table-derived candidates, addenda A1 and A2): counting instruments only. Nothing here changes a search.
//   C1  per-rank gap caps (signed6 shape tables), C3 long gaps (gap * (n - 1) > 4 T: at most two, never adjacent),
//   C5  position boxes lo[i][j] <= x[j] - x[i] <= hi[i][j] (signed7 widths), classified by span.
// Every one of them is a bound on the next mark given the path, so a violating placement is never made: it is not counted and neither are its descendants.
// x3_visit() classifies, for every node v3.2 counts, the violations on its path (own placement and ancestors).
// Box classes c: 0 gap (i = k - 1), 1 prefix (i = 0, span >= 2), 2 span 2, 3 span 3, 4 span 4..5, 5 span 6..9, 6 span 10..14, 7 span 15..19, 8 span >= 20.
// Path mask bits: hi class c = bit c, lo class c = bit 10 + c, C1 = bit 20, C3 = bit 21.
#pragma once
#include <cstdint>
#include <intrin.h>
#include <map>

struct X3Cfg {
    const int* cap = nullptr; int T = 0; int nm1 = 0;
    bool box = false; int lo[32][32] = {}, hi[32][32] = {};
    unsigned pairmask = ~0u;
    bool holes = false; int hb[9] = {};   // C4: budgets of missing distances in 1..W for the windows below   // restrict the box to the classes whose bit (hi c, lo 10 + c) is set (for the incremental tables)
};
static X3Cfg g_x3;
static inline int x3_class(int i, int k) {
    const int s = k - i;
    if (s == 1) return 0;
    if (i == 0) return 1;
    return s == 2 ? 2 : s == 3 ? 3 : s <= 5 ? 4 : s <= 9 ? 5 : s <= 14 ? 6 : s <= 19 ? 7 : 8;
}
static const int X3_HW[9] = { 16, 27, 32, 37, 64, 96, 128, 160, 192 };
// C4 hole state along the current path: distance bitset (bits 1..192) and violation mask per depth, valid while the stored prefix matches
static int hp_pm[40]; static unsigned long long hp_bits[40][4]; static unsigned hp_viol[40]; static int hp_valid = 0;
static inline void x3_reset() { hp_valid = 0; }
static inline unsigned x3_hole_mask(int k, const int* pm) {   // violation of window w at the node of depth k (state test)
    int pc[9] = {};
    for (int w = 0; w < 9; ++w) {
        const int W = X3_HW[w]; int present = 0;
        for (int b = 0; b < 4; ++b) { unsigned long long m = hp_bits[k][b]; const int lo = b * 64, hi = lo + 63; if (hi < 1 || lo > W) continue; if (lo == 0) m &= ~1ULL; if (hi > W) m &= (W - lo >= 63) ? ~0ULL : ((1ULL << (W - lo + 1)) - 1ULL); present += (int)__popcnt64(m); }
        pc[w] = present;
    }
    const int r = g_x3.nm1 - k;   // marks still to place (indices k+1 .. n-1)
    unsigned v = 0;
    for (int w = 0; w < 9; ++w) {
        const int W = X3_HW[w]; int q = 0;
        for (int i = 0; i <= k; ++i) if (pm[k] - pm[i] <= W) ++q;
        const int missing = W - pc[w], allow = r * (r - 1) / 2 + r * q;
        if (missing - allow > g_x3.hb[w]) v |= 1u << w;
    }
    return v;
}
struct X3Stats {
    unsigned long long nodes = 0;
    std::map<unsigned, unsigned long long> hist;            // nodes by the set of violation classes on their path
    unsigned long long self_hi[40][10] = {}, self_lo[40][10] = {};   // nodes whose own placement violates class c
    unsigned long long first_lo[40] = {}, first_hi[40] = {}, first_any[40] = {};
};
static X3Stats g_x3s;

// pm[0..depth]: absolute marks of the path (pm[0] = 0, pm[depth] = the node just placed)
static inline void x3_visit(const int* pm, int depth) {
    ++g_x3s.nodes;
    unsigned hole_any = 0, hole_anc = 0;
    if (g_x3.holes) {
        int j = 0; while (j < hp_valid && j < depth && hp_pm[j + 1] == pm[j + 1]) ++j;   // longest valid prefix (depth j)
        if (j > hp_valid) j = hp_valid;
        hp_pm[0] = 0; hp_bits[0][0] = hp_bits[0][1] = hp_bits[0][2] = hp_bits[0][3] = 0; hp_viol[0] = 0;
        for (int k = j + 1; k <= depth; ++k) {
            for (int b = 0; b < 4; ++b) hp_bits[k][b] = hp_bits[k - 1][b];
            for (int i = 0; i < k; ++i) { const int dd = pm[k] - pm[i]; if (dd >= 1 && dd <= 192) hp_bits[k][dd >> 6] |= 1ULL << (dd & 63); }
            hp_pm[k] = pm[k];
            hp_viol[k] = x3_hole_mask(k, pm);
        }
        hp_valid = depth;
        for (int k = 1; k <= depth; ++k) { hole_any |= hp_viol[k]; if (k < depth) hole_anc |= hp_viol[k]; }
    }
    unsigned path = 0; int nlong = 0, flo = 0, fhi = 0, fany = 0;
    bool prev_long = false, adj = false, v3 = false;
    for (int k = 1; k <= depth; ++k) {
        unsigned own = 0;
        if (g_x3.cap && pm[k] - pm[k - 1] > g_x3.cap[k]) own |= 1u << 20;
        const bool lg = (long long)(pm[k] - pm[k - 1]) * g_x3.nm1 > 4LL * g_x3.T;
        if (lg) { ++nlong; if (prev_long) adj = true; }
        if (!v3 && (nlong > 2 || adj)) { v3 = true; own |= 1u << 21; }
        prev_long = lg;
        if (g_x3.box) for (int i = 0; i < k; ++i) {
            const int w = pm[k] - pm[i], c = x3_class(i, k);
            if (w > g_x3.hi[i][k] && (g_x3.pairmask >> c & 1)) { own |= 1u << c; if (k == depth) ++g_x3s.self_hi[depth][c]; }
            if (w < g_x3.lo[i][k] && (g_x3.pairmask >> (10 + c) & 1)) { own |= 1u << (10 + c); if (k == depth) ++g_x3s.self_lo[depth][c]; }
        }
        if ((own & 0xFFC00u) && !flo) flo = k;
        if ((own & 0x3FFu) && !fhi) fhi = k;
        if (own && !fany) fany = k;
        path |= own;
    }
    path |= hole_any << 22; if (hole_anc) path |= 1u << 31;
    ++g_x3s.hist[path];
    if (flo) ++g_x3s.first_lo[flo];
    if (fhi) ++g_x3s.first_hi[fhi];
    if (fany) ++g_x3s.first_any[fany];
}
#define X3_HOOK(dep) do { if (g_x3.cap || g_x3.box) x3_visit(placed_marks, (dep)); } while (0)
