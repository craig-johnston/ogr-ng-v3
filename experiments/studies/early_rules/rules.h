// Dead-end rules on the free-offset conflict graph. Included by colab.cpp after lab.cpp (needs u64, topmask, cover<W>).
// Layout is the engine's: offset o (1-based) is bit 63-((o-1)&63) of word (o-1)>>6; distance t is the same index in D.
#pragma once
#include <string>

struct RuleCfg {
    int mode[32] = {};
    int zmax = 96;   // skip when more free slots than this (cost cap)
    int trig = 0;    // wl mode: run the clique cover only if window count <= k + trig
    long budget = 4000;  // ex mode node budget
    int fmin = 0;    // trigger: skip when fewer than fmin free slots are below the next-mark limit
};
struct RuleStats {
    u64 nodes[32] = {};
    double calls[32] = {}, rej[32] = {}, narrow[32] = {}, zsum[32] = {};
    void add_weighted(const RuleStats& s, int k, double w) {
        calls[k] += w * s.calls[k]; rej[k] += w * s.rej[k]; narrow[k] += w * s.narrow[k]; zsum[k] += w * s.zsum[k];
    }
};
enum { R_NONE = 0, R_BOT = 1, R_TOP = 2, R_LIM = 3, R_WIN = 4, R_WL = 5, R_EX = 6 };
static int rule_mode(const std::string& s) {
    if (s == "bot") return R_BOT;
    if (s == "top") return R_TOP;
    if (s == "lim") return R_LIM;
    if (s == "win") return R_WIN;
    if (s == "wl") return R_WL;
    if (s == "ex") return R_EX;
    fprintf(stderr, "unknown rule %s\n", s.c_str()); exit(1);
}

static __forceinline u64 rev64(u64 x) {
    x = _byteswap_uint64(x);
    x = ((x >> 4) & 0x0F0F0F0F0F0F0F0FULL) | ((x & 0x0F0F0F0F0F0F0F0FULL) << 4);
    x = ((x >> 2) & 0x3333333333333333ULL) | ((x & 0x3333333333333333ULL) << 2);
    x = ((x >> 1) & 0x5555555555555555ULL) | ((x & 0x5555555555555555ULL) << 1);
    return x;
}

// Build up to `cnt` cliques greedily from the lowest remaining index; true if slots remain afterwards.
template<int W>
static __forceinline bool cliques(u64* pool, const u64* d, int cnt) {
    for (int j = 0; j < cnt; ++j) {
        u64 can[W];
        for (int i = 0; i < W; ++i) can[i] = pool[i];
        for (int i = 0; i < W; ++i) while (can[i]) {
            int b = (int)_lzcnt_u64(can[i]);
            pool[i] ^= 1ULL << (63 - b);
            int shift = b + 1;
            for (int t = i; t < W; ++t) {
                u64 here = shift == 64 ? 0 : d[t - i] >> shift;
                if (t > i) here |= d[t - i - 1] << (64 - shift);
                can[t] &= here;
            }
        }
        u64 any = 0;
        for (int i = 0; i < W; ++i) any |= pool[i];
        if (!any) return false;
    }
    return true;
}

// Top-seeded cover: reflect the slot set so that the highest offset becomes the lowest index.
// Returns false if k-1 cliques cover everything (dead). Otherwise M = offset of the k-th clique's maximum.
template<int W>
static __forceinline bool top_cover(const u64* pool, const u64* d, int k, int& M) {
    u64 r[W];
    for (int i = 0; i < W; ++i) r[i] = rev64(pool[W - 1 - i]);
    if (!cliques<W>(r, d, k - 1)) return false;
    for (int i = 0; i < W; ++i) if (r[i]) { M = 64 * W - (64 * i + (int)_lzcnt_u64(r[i])); return true; }
    return false;
}

// Window cover: distances 1..w-1 are all used, so slots closer than w pairwise conflict.
// Greedy from the top: seeds s_1 > s_2 > ... with s_{j+1} <= s_j - w. Returns the number of seeds found
// (capped at cap) and the k-th seed in `Mk` when at least k exist.
template<int W>
static __forceinline int window_cover(const u64* pool, const u64* d, int h, int k, int cap, int& Mk, int& wout) {
    int w = 1;
    for (int i = 0; i < W; ++i) if (d[i] != ~0ULL) { w = 64 * i + (int)_lzcnt_u64(~d[i]) + 1; break; }
    wout = w;
    int pos = h, cnt = 0;
    while (cnt < cap && pos >= 1) {
        int iw = (pos - 1) >> 6, r = (pos - 1) & 63;
        u64 x = pool[iw] & (~0ULL << (63 - r));
        while (!x && iw > 0) x = pool[--iw];
        if (!x) break;
        int o = 64 * iw + (63 - (int)_tzcnt_u64(x)) + 1;
        ++cnt;
        if (cnt == k) Mk = o;
        pos = o - w;
    }
    return cnt;
}

// Diagnostics: uncapped clique counts.
template<int W>
static int full_cover_count(u64* pool, const u64* d) {
    int c = 0;
    for (;;) {
        u64 any = 0;
        for (int i = 0; i < W; ++i) any |= pool[i];
        if (!any) return c;
        cliques<W>(pool, d, 1);
        ++c;
    }
}

// Oracle: exact independent-set test with a clique-cover bound (budgeted; exhaustion counts as alive, which is sound).
template<int W>
static __forceinline void conflict_row(const u64* d, int i, int b, u64* here) {
    int shift = b + 1;
    for (int t = 0; t < W; ++t) here[t] = 0;
    for (int t = i; t < W; ++t) {
        u64 v = shift == 64 ? 0 : d[t - i] >> shift;
        if (t > i) v |= d[t - i - 1] << (64 - shift);
        here[t] = v;
    }
}
template<int W>
struct ExactIS {
    const u64* d; long budget; long used = 0;
    bool has(const u64* cand, int need) {
        if (need <= 0) return true;
        int z = 0;
        for (int i = 0; i < W; ++i) z += (int)__popcnt64(cand[i]);
        if (z < need) return false;
        if (++used > budget) return true;
        if (need == 1) return true;
        u64 p[W];
        for (int i = 0; i < W; ++i) p[i] = cand[i];
        if (!cliques<W>(p, d, need - 1)) return false;
        int i = 0;
        while (!cand[i]) ++i;
        int b = (int)_lzcnt_u64(cand[i]);
        u64 rest[W], row[W], inc[W];
        for (int t = 0; t < W; ++t) rest[t] = cand[t];
        rest[i] ^= 1ULL << (63 - b);
        conflict_row<W>(d, i, b, row);
        for (int t = 0; t < W; ++t) inc[t] = rest[t] & ~row[t];
        if (has(inc, need - 1)) return true;
        return has(rest, need);
    }
};

template<int W, bool Count>
static __declspec(noinline) bool apply_rule(const RuleCfg& cfg, RuleStats& st, int k, int h, int m, int& lim,
                                            const u64* d, const u64* c) {
    const int mode = cfg.mode[k];
    u64 pool[W];
    int z = 0;
    for (int i = 0; i < W; ++i) { pool[i] = ~c[i] & topmask(h - 64 * i); z += (int)__popcnt64(pool[i]); }
    if (z > cfg.zmax || k < 2) return true;
    if (cfg.fmin > 1) {
        int first = 0;
        for (int i = 0; i < W; ++i) first += (int)__popcnt64(pool[i] & topmask(lim - m - 64 * i));
        if (first < cfg.fmin) return true;
    }
    if constexpr (Count) { st.calls[k] += 1; st.zsum[k] += z; }
    bool alive = true;
    int M = 0;
    switch (mode) {
    case R_BOT: {
        u64 p[W]; for (int i = 0; i < W; ++i) p[i] = pool[i];
        const int We = (h + 63) >> 6;
        if constexpr (W >= 6) { if (We >= 6) { alive = cliques<6>(p, d, k - 1); break; } }
        if constexpr (W >= 5) { if (We == 5) { alive = cliques<5>(p, d, k - 1); break; } }
        if constexpr (W >= 4) { if (We == 4) { alive = cliques<4>(p, d, k - 1); break; } }
        if constexpr (W >= 3) { if (We == 3) { alive = cliques<3>(p, d, k - 1); break; } }
        if constexpr (W >= 2) { if (We == 2) { alive = cliques<2>(p, d, k - 1); break; } }
        alive = cliques<1>(p, d, k - 1);
        break;
    }
    case R_TOP: { int mm; alive = top_cover<W>(pool, d, k, mm); break; }
    case R_LIM: alive = top_cover<W>(pool, d, k, M); break;
    case R_EX: { ExactIS<W> e{d, cfg.budget}; alive = e.has(pool, k); break; }
    case R_WIN: case R_WL: {
        int Mk = 0, w;
        int cap = mode == R_WIN ? k : k + cfg.trig + 1;
        int cnt = window_cover<W>(pool, d, h, k, cap, Mk, w);
        if (cnt < k) { alive = false; break; }
        M = Mk;
        if (mode == R_WL && cnt <= k + cfg.trig) {
            int mm;
            if (!top_cover<W>(pool, d, k, mm)) { alive = false; break; }
            if (mm < M) M = mm;
        }
        break;
    }
    }
    if (!alive) { if constexpr (Count) st.rej[k] += 1; return false; }
    if (M && m + M < lim) { lim = m + M; if constexpr (Count) st.narrow[k] += 1; }
    return true;
}
