// Clean-room generator for the 16-bit "choose" seed table.
//
// Definition (pure mathematics): for a blocked-distance mask D over the distances 1..16 and ns >= 0,
//   choose(D, ns) = minimum length of a Golomb ruler with ns + 1 marks (ns segments, first mark at 0)
//                   none of whose pairwise differences lies in D.
// Table layout: out[16 * set + ns], set bit (16 - d) <=> distance d is blocked (d = 1..16), ns = 0..15.
// Internally masks are "allowed" masks A (bit d - 1 <=> distance d allowed), A = ~D.
//
// Algorithm. Columns ns = 1, 2, ... are solved in order, every mask by an exact branch & bound over the
// rulers (bit-parallel shift algorithm). Pruning: with r marks still to place and U the set of differences
// used so far, the completion needs at least choose(~U, r) -- exact because columns < ns are final.
// Masks run in decreasing popcount so that choose(A | bit, ns) <= choose(A, ns) is a lower bound (more are
// OGR-n and superadditive splits). The upper bound is a one-mark extension of the optimal ruler of the
// previous column; the search then only has to find something shorter or refute it. Mirror symmetry
// (first segment < last segment) is used. Only this definition and the proven optimal ruler lengths
// OGR-1..16 enter; no table of any other project is consulted.
#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <array>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace ogr_tables {

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

static inline int ctz64(u64 x) {
#if defined(_MSC_VER)
    unsigned long i; _BitScanForward64(&i, x); return (int)i;
#else
    return __builtin_ctzll(x);
#endif
}
static inline int popcnt32(u32 x) { int c = 0; while (x) { x &= x - 1; ++c; } return c; }

static const int CHOOSE_COLS = 16;
static const int CHOOSE_ROWS = 65536;
static const u32 CHOOSE_FLETCHER16 = 0x4328E149u;

// Optimal lengths of rulers with n marks (n = 1..16): OGR-1..OGR-16.
static const int OGR_OPT[17] = {0, 0, 1, 3, 6, 11, 17, 25, 34, 44, 55, 72, 85, 106, 127, 151, 177};

static inline int choose_set_from_allowed(int a) {
    int blocked = ~a & 0xFFFF, r = 0;
    for (int i = 0; i < 16; ++i) if (blocked >> i & 1) r |= 1 << (15 - i);
    return r;
}

namespace detail {

struct ChooseState {
    const u16* ans = nullptr;          // [ns * 65536 + A], columns < K exact
    int K = 0;
    int L = 0;
    u16 best_len = 0xFFFF;
    u16 best_marks[CHOOSE_COLS + 1];
    u16 marks[CHOOSE_COLS + 1];
    u64 nodes = 0;
};

template <int W>
static void choose_dfs(ChooseState& st, int j, int pos, const u64* list, const u64* dist, const u64* bad) {
    const int rem = st.K - j;
    if (rem == 0) {
        if (pos <= st.L) {
            st.best_len = (u16)pos;
            std::memcpy(st.best_marks, st.marks, sizeof(st.marks));
            st.L = pos - 1;
        }
        return;
    }
    const int ac = (int)(~(dist[0] >> 1) & 0xFFFF);
    if (j > 0 && pos + (int)st.ans[(size_t)rem * CHOOSE_ROWS + ac] > st.L) return;
    const int smin = (rem == 1 && st.K >= 2) ? (int)(st.marks[1] - st.marks[0]) + 1 : 1;
    const u16* sub = (rem > 1) ? &st.ans[(size_t)(rem - 1) * CHOOSE_ROWS] : nullptr;
    for (int s = smin;; ++s) {
        if (s > st.L - pos - (sub ? (int)sub[ac] : 0)) break;
        int w = s >> 6;
        u64 fb = ~bad[w] & (~0ULL << (s & 63));
        while (!fb) {
            if (++w >= W) return;
            fb = ~bad[w];
        }
        s = (w << 6) + ctz64(fb);
        if (s > st.L - pos - (sub ? (int)sub[ac] : 0)) break;
        u64 nl[W], nd[W], nb[W];
        const int q = s >> 6, b = s & 63;
        for (int i = W - 1; i >= 0; --i) {
            u64 v = 0;
            const int k0 = i - q;
            if (k0 >= 0) { v = list[k0] << b; if (b && k0 >= 1) v |= list[k0 - 1] >> (64 - b); }
            nl[i] = v;
            nd[i] = dist[i] | v;
            u64 sh = 0;
            const int k1 = i + q;
            if (k1 < W) { sh = bad[k1] >> b; if (b && k1 + 1 < W) sh |= bad[k1 + 1] << (64 - b); }
            nb[i] = nd[i] | sh;
        }
        nb[0] |= 1;
        nl[0] |= 1;
        st.marks[j + 1] = (u16)(pos + s);
        st.nodes++;
        choose_dfs<W>(st, j + 1, pos + s, nl, nd, nb);
    }
}

static inline void choose_run(ChooseState& st, int a) {
    u64 list[6] = {1, 0, 0, 0, 0, 0}, dist[6] = {0, 0, 0, 0, 0, 0}, bad[6];
    for (int d = 1; d <= 16; ++d) if (!(a >> (d - 1) & 1)) dist[0] |= 1ULL << d;
    for (int i = 0; i < 6; ++i) bad[i] = dist[i];
    bad[0] |= 1;
    st.marks[0] = 0;
    const int need = st.L + 1;
    if (need <= 64)       choose_dfs<1>(st, 0, 0, list, dist, bad);
    else if (need <= 128) choose_dfs<2>(st, 0, 0, list, dist, bad);
    else if (need <= 192) choose_dfs<3>(st, 0, 0, list, dist, bad);
    else if (need <= 256) choose_dfs<4>(st, 0, 0, list, dist, bad);
    else if (need <= 320) choose_dfs<5>(st, 0, 0, list, dist, bad);
    else                  choose_dfs<6>(st, 0, 0, list, dist, bad);
}

// Greedy one-mark extension of a ruler (n marks) valid for allowed mask `a`; returns the new length.
static inline int choose_extend(const u16* m, int n, int a, u16* out) {
    bool used[1024] = {};
    for (int d = 1; d <= 16; ++d) if (!(a >> (d - 1) & 1)) used[d] = true;
    for (int i = 0; i < n; ++i) for (int k = i + 1; k < n; ++k) used[m[k] - m[i]] = true;
    for (int s = 1;; ++s) {
        bool ok = true;
        for (int i = 0; i < n && ok; ++i) if (used[s + m[n - 1] - m[i]]) ok = false;
        if (ok) {
            std::memcpy(out, m, n * sizeof(u16));
            out[n] = (u16)(m[n - 1] + s);
            return out[n];
        }
    }
}

} // namespace detail

// Computes columns 1..max_ns into `out` (CHOOSE_ROWS * CHOOSE_COLS entries). Columns 1..start_ns-1 must
// already be present in `out` (resume). `done(ns)` is called after each finished column.
//
// Claims mode (verification of an existing table, split over machines): `claims` is the table to verify, in the same layout. Columns 1..max_ns of it are used as the exact
// lower columns and as the values of the supersets of a mask (valid by induction over the columns and over the popcount: a claim that is wrong is caught when its own mask is
// recomputed, and every mask is recomputed by exactly one part). Only the masks of this part (position in the popcount list modulo `parts` == `part`) are recomputed, for
// columns start_ns..max_ns; each recomputed value is compared with the claim and `mismatches` (if given) collects the (mask, claim, computed) triples. A complete verification
// is: every part, all columns up to the one verified, no mismatch.
static inline void generate_choose(std::vector<u16>& out, int max_ns, int start_ns, unsigned threads,
                                   const std::function<void(int)>& done = nullptr,
                                   std::vector<u64>* nodes_per_col = nullptr,
                                   const std::vector<u16>* claims = nullptr, int part = 0, int parts = 1,
                                   std::vector<std::array<u32, 3>>* mismatches = nullptr)
{
    out.resize((size_t)CHOOSE_ROWS * CHOOSE_COLS, 0);
    const unsigned nt = std::max(1u, threads);
    std::vector<u16> ans((size_t)CHOOSE_COLS * CHOOSE_ROWS, 0);   // ans[ns * 65536 + A]
    const int fill_to = claims ? std::min(max_ns + 1, CHOOSE_COLS) : start_ns;
    for (int ns = 1; ns < fill_to; ++ns)
        for (int a = 0; a < CHOOSE_ROWS; ++a)
            ans[(size_t)ns * CHOOSE_ROWS + a] = out[16 * choose_set_from_allowed(a) + ns];
    std::vector<std::vector<int>> by_pop_pre(17);
    std::vector<char> own;
    if (claims) { own.assign(CHOOSE_ROWS, 0); }
    if (nodes_per_col) nodes_per_col->assign(CHOOSE_COLS, 0);
    std::vector<std::vector<int>> by_pop(17);
    for (int a = 0; a < CHOOSE_ROWS; ++a) by_pop[popcnt32((u32)a)].push_back(a);
    if (claims) for (int p = 0; p <= 16; ++p) for (size_t i = 0; i < by_pop[p].size(); ++i) if ((int)(i % (size_t)parts) == part) own[by_pop[p][i]] = 1;

    // witness rulers of the previous column (ns marks each); on resume a valid greedy chain is rebuilt
    std::vector<u16> wit_prev((size_t)CHOOSE_ROWS * std::max(start_ns, 1), 0), wit_cur;
    for (int a = 0; a < CHOOSE_ROWS && start_ns > 1; ++a) {
        if (claims && !own[a]) continue;
        u16 m[CHOOSE_COLS + 1] = {0}, e[CHOOSE_COLS + 1];
        for (int n = 1; n < start_ns; ++n) { detail::choose_extend(m, n, a, e); std::memcpy(m, e, (n + 1) * sizeof(u16)); }
        std::memcpy(&wit_prev[(size_t)a * start_ns], m, start_ns * sizeof(u16));
    }

    for (int ns = std::max(start_ns, 1); ns <= max_ns && ns < CHOOSE_COLS; ++ns) {
        std::atomic<u64> total_nodes{0};
        std::mutex mm;
        const int nm = ns + 1;
        wit_cur.assign((size_t)CHOOSE_ROWS * nm, 0);
        u16* col = &ans[(size_t)ns * CHOOSE_ROWS];
        // Generation walks the popcount levels in decreasing order (a mask needs the values of its supersets). In claims mode the supersets come from the table, so there is no
        // dependency between masks: one queue, the expensive masks first (nothing waits at a level boundary).
        std::vector<std::vector<int>> levels;
        if (claims) {
            static const int ORDER[17] = {0, 1, 2, 16, 15, 3, 14, 13, 4, 12, 11, 5, 10, 9, 6, 8, 7};
            std::vector<int> all;
            for (int k = 0; k < 17; ++k) for (int a : by_pop[ORDER[k]]) if (own[a]) all.push_back(a);
            levels.push_back(std::move(all));
        } else {
            for (int p = 16; p >= 0; --p) levels.push_back(by_pop[p]);
        }
        for (size_t lv = 0; lv < levels.size(); ++lv) {
            const int pop = claims ? -1 : 16 - (int)lv;
            const std::vector<int>& lst = levels[lv];
            std::atomic<size_t> next{0};
            std::atomic<u64> lvl_searched{0}, lvl_nodes{0};
            const auto lvl_t0 = std::chrono::steady_clock::now();
            auto work = [&]() {
                detail::ChooseState st;
                st.ans = ans.data();
                st.K = ns;
                u64 nodes = 0;
                for (;;) {
                    const size_t idx = next.fetch_add(1);
                    if (idx >= lst.size()) break;
                    const int a = lst[idx];
                    if (claims && !own[a]) continue;
                    const u16 claim = col[a];
                    int lb = std::max(OGR_OPT[ns + 1], (int)ans[(size_t)(ns - 1) * CHOOSE_ROWS + a] + 1);
                    for (int b = 0; b < 16; ++b) if (!(a >> b & 1)) lb = std::max(lb, (int)col[a | (1 << b)]);
                    for (int x = 1; x <= ns / 2; ++x)
                        lb = std::max(lb, (int)ans[(size_t)x * CHOOSE_ROWS + a] + (int)ans[(size_t)(ns - x) * CHOOSE_ROWS + a]);
                    u16 ext[CHOOSE_COLS + 1];
                    const int ub = detail::choose_extend(&wit_prev[(size_t)a * ns], ns, a, ext);
                    u16* w = &wit_cur[(size_t)a * nm];
                    if (lb >= ub) { col[a] = (u16)ub; std::memcpy(w, ext, nm * sizeof(u16)); if (claims && col[a] != claim) { std::lock_guard<std::mutex> g(mm); if (mismatches) mismatches->push_back({(u32)a, (u32)claim, (u32)col[a]}); } continue; }
                    st.L = ub - 1;
                    st.best_len = 0xFFFF;
                    st.nodes = 0;
                    detail::choose_run(st, a);
                    nodes += st.nodes; lvl_searched++; lvl_nodes += st.nodes;
                    if (st.best_len != 0xFFFF) { col[a] = st.best_len; std::memcpy(w, st.best_marks, nm * sizeof(u16)); }
                    else                       { col[a] = (u16)ub;     std::memcpy(w, ext, nm * sizeof(u16)); }
                    if (claims && col[a] != claim) { std::lock_guard<std::mutex> g(mm); if (mismatches) mismatches->push_back({(u32)a, (u32)claim, (u32)col[a]}); }
                }
                total_nodes += nodes;
            };
            std::vector<std::thread> pool;
            for (unsigned t = 1; t < nt; ++t) pool.emplace_back(work);
            work();
            for (auto& th : pool) th.join();
            if (std::getenv("OGR_GEN_STATS")) std::fprintf(stderr, "  ns %d pop %2d: %6zu masks, %6llu searched, %.3e nodes, %.1f s\n", ns, pop, lst.size(), (unsigned long long)lvl_searched.load(), (double)lvl_nodes.load(), std::chrono::duration<double>(std::chrono::steady_clock::now() - lvl_t0).count());
        }
        for (int a = 0; a < CHOOSE_ROWS; ++a) out[16 * choose_set_from_allowed(a) + ns] = col[a];
        wit_prev.swap(wit_cur);
        if (nodes_per_col) (*nodes_per_col)[ns] = total_nodes.load();
        if (done) done(ns);
    }
}

} // namespace ogr_tables
