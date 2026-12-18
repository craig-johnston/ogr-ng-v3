// Interface to the cj1 assembly cores (ogrng64-cj1-{generic,sse2,sse2-lzcnt}-asm.asm): our own definitions of the
// state layout the assembly reads, the per-order limit table, and the construction of the start state of a stub.
// Everything here is derived from the assembly itself (offsets, register use, loop structure) and from the
// published description of the algorithm; no code or data of the original client is used.
//
// The cores search the sub-tree below a state, node-budgeted and re-entrant:
//     int core(State* st, int* nodes, const u16* limits)
//   `*nodes` is the budget on entry and the number of nodes USED on return. The return value is the depth the search
//   stopped at (also stored by the caller into st->depth for the next call). Stop reasons:
//     - budget used up         : *nodes == budget (a node = one mark pushed to the next level)
//     - ruler complete         : returned depth == maxdepthm1 and *nodes < budget; st->levels[1..maxdepthm1].mark are the marks
//     - sub-tree exhausted     : returned depth <= st->stopdepth
//   Calling again with the returned state continues exactly where the search stopped.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace cj1 {

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

constexpr int MAX_LEVELS = 32;     // levels allocated; a ruler of n marks uses levels 1..n-1
constexpr int CHOOSE_BITS = 16;    // leading bits of dist[0] that index the limit table
constexpr int LIMIT_COLS = 32;     // limit table row: one u16 per depth

// One search level, 112 bytes. 256-bit bitmaps are four u64, word 0 = the most significant (nearest) part:
// bit i (counted from the MSB of word 0) refers to distance i + 1 from the mark of this level.
struct alignas(16) Level {
    u64 list[4];   // marks placed so far, as distances from the current mark of this level
    u64 dist[4];   // all differences used by the marks placed before this level
    u64 comp[4];   // distances forbidden for the next mark (dist plus what the candidate position blocks)
    int mark;      // absolute position of the current mark of this level (cumulative sum of the stub/search gaps)
    int limit;     // largest allowed position at this level
    int pad0, pad1;
};

struct alignas(32) State {
    int max;           // @0   ruler length searched (mark <= max)
    int maxdepth;      // @4   number of marks of the order (not read by the assembly)
    int maxdepthm1;    // @8   number of gaps = last level
    int half_depth;    // @12  first level of the middle segment is half_depth + 1
    int half_depth2;   // @16  last level of the middle segment
    int startdepth;    // @20  (not read by the assembly)
    int stopdepth;     // @24  the search ends when the depth falls to this value
    int depth;         // @28  level the next call starts at
    Level levels[MAX_LEVELS];   // @32; level 0 unused, level 1 = first gap
};

static_assert(sizeof(Level) == 112, "level size is hard coded in the assembly");
static_assert(offsetof(Level, list) == 0 && offsetof(Level, dist) == 32 && offsetof(Level, comp) == 64 &&
              offsetof(Level, mark) == 96 && offsetof(Level, limit) == 100, "level layout");
static_assert(offsetof(State, max) == 0 && offsetof(State, maxdepthm1) == 8 && offsetof(State, half_depth) == 12 &&
              offsetof(State, half_depth2) == 16 && offsetof(State, stopdepth) == 24 && offsetof(State, depth) == 28 &&
              offsetof(State, levels) == 32, "state layout");
static_assert(alignof(State) >= 32 && sizeof(State) == 32 + 112 * MAX_LEVELS, "state alignment");

typedef int (*CycleFn)(State*, int*, const u16*);

enum class Core { Generic, Sse2, Sse2Lzcnt };

inline const char* core_name(Core c) { return c == Core::Generic ? "generic" : c == Core::Sse2 ? "sse2" : "sse2-lzcnt"; }

// 256-bit helper (word 0 = most significant), used only to build start states; the assembly never sees it.
struct B256 {
    u64 w[4] = {0, 0, 0, 0};
    B256 shr(int s) const {
        B256 r;
        const int ws = s >> 6, bs = s & 63;
        for (int i = 0; i < 4; ++i) {
            const int a = i - ws;
            u64 v = a >= 0 ? w[a] >> bs : 0;
            if (bs && a - 1 >= 0) v |= w[a - 1] << (64 - bs);
            r.w[i] = v;
        }
        return r;
    }
    B256 shl(int s) const {
        B256 r;
        const int ws = s >> 6, bs = s & 63;
        for (int i = 0; i < 4; ++i) {
            const int a = i + ws;
            u64 v = a < 4 ? w[a] << bs : 0;
            if (bs && a + 1 < 4) v |= w[a + 1] >> (64 - bs);
            r.w[i] = v;
        }
        return r;
    }
    B256 operator|(const B256& o) const { B256 r; for (int i = 0; i < 4; ++i) r.w[i] = w[i] | o.w[i]; return r; }
    bool has_dist(int d) const { return d >= 1 && d <= 256 && ((w[(d - 1) >> 6] >> (63 - ((d - 1) & 63))) & 1); }
    void set_dist(int d) { if (d >= 1 && d <= 256) w[(d - 1) >> 6] |= 1ULL << (63 - ((d - 1) & 63)); }
    void store(u64* p) const { for (int i = 0; i < 4; ++i) p[i] = w[i]; }
    static B256 load(const u64* p) { B256 r; for (int i = 0; i < 4; ++i) r.w[i] = p[i]; return r; }
};

// Per-order table of the maximum position of the mark at every depth, indexed by the 16 leading bits of dist[0]:
//   lim[(dist0 >> 48) * 32 + depth] = max_len - (shortest possible remaining part) for a ruler of `order` marks and length
//   max_len, tightened for the first half of the ruler by the middle-segment (mirror) rule. It is computed from the
//   seed table choose16 only: choose16[16 * set + ns] = shortest ruler of ns segments none of whose differences is in the
//   16-bit blocked set `set` (distance d blocked <=> bit 16 - d). Parts of the remainder with 16 or more segments are bounded
//   by sums of two shorter parts and by the proven optimal lengths.
struct LimitTable {
    int order = 0, nsegs = 0, max_len = 0;
    std::vector<u16> lim;                // 65536 * 32

    // columns_done = number of valid columns 1..15 of choose16; ok iff enough for this order
    static int columns_needed(int order) { return std::min(15, std::max(2, order - 2)); }

    bool build(int ord, const u16* choose16, int columns_done, const int* proven_lb, const int* target_len) {
        order = ord; nsegs = ord - 1; max_len = target_len[nsegs];
        if (ord < 4 || ord > 29 || columns_done < columns_needed(ord)) return false;
        const size_t N = 65536;
        const int mid = 2 - (nsegs & 1), midpos = (nsegs - mid) / 2;
        lim.assign(N * LIMIT_COLS, 0);
        for (size_t dist = 0; dist < N; ++dist) {
            auto ml = [&](int ns) -> int { return ns <= 0 ? 0 : minlen(ns, (u32)dist, choose16, proven_lb); };
            u16* row = &lim[dist * LIMIT_COLS];
            const int ml_mid = ml(mid);
            for (int d = 1; d <= nsegs; ++d) {
                int v = max_len - ml(nsegs - d);
                if (d <= midpos) v = std::min(v, (max_len - 1 - ml_mid) / 2 - ml(midpos - d));
                row[d] = (u16)std::max(0, v);
            }
        }
        return true;
    }

    // lower bound for the length of `ns` segments avoiding the blocked set; exact from the seed table for ns < 16
    static int minlen(int ns, u32 set, const u16* c16, const int* proven_lb) {
        if (ns < 16) return c16[16 * (size_t)set + ns];
        int best = proven_lb[ns];
        for (int a = 1; a <= ns / 2; ++a)
            if (ns - a < 16) best = std::max(best, (int)c16[16 * (size_t)set + a] + (int)c16[16 * (size_t)set + ns - a]);
        best = std::max(best, (int)c16[16 * (size_t)set + 15] + minlen(ns - 15, set, c16, proven_lb));
        // the ns smallest distances that are not blocked (distances above 16 are never blocked)
        int sum = 0, rem = ns;
        for (int d = 1; rem > 0; ++d) if (d > 16 || !((set >> (16 - d)) & 1)) { sum += d; --rem; }
        return std::max(best, sum);
    }
};

// Limit of the level just entered (`depth`), given dist[0] of that level: table entry, tightened inside the middle segment.
inline int level_limit(const State& st, const LimitTable& T, int depth, u64 dist0) {
    int limit = T.lim[(size_t)(dist0 >> (64 - CHOOSE_BITS)) * LIMIT_COLS + depth];
    if (depth > st.half_depth && depth <= st.half_depth2) {
        int temp = st.max - 1 - st.levels[st.half_depth].mark;
        if (depth < st.half_depth2) {   // distance of the first blank in dist[0], counted from 1 (65 if none)
            int blank = 65;
            for (int i = 0; i < 64; ++i) if (!((dist0 >> (63 - i)) & 1)) { blank = i + 1; break; }
            temp -= blank;
        }
        limit = std::min(limit, temp);
    }
    return limit;
}

// Start state of a stub = the search state after the gaps `diffs[0..n-1]` have been placed (levels 1..n); the next call
// searches level n+1 and the search ends when the depth falls back to n. Returns false if the stub is not searchable
// (a mark beyond its limit, a repeated difference, or too many gaps).
inline bool make_state(State& st, const LimitTable& T, const int* diffs, int n) {
    std::memset(&st, 0, sizeof(st));
    st.maxdepth = T.order;
    st.maxdepthm1 = T.order - 1;
    st.max = T.max_len;
    const int midseg = 2 - (st.maxdepthm1 & 1);
    st.half_depth = (st.maxdepthm1 - midseg) / 2;
    st.half_depth2 = st.half_depth + midseg;
    if (n < 0 || n + 1 > st.maxdepthm1) return false;
    B256 list, dist, comp;                      // the level being filled: all empty at level 1
    int mark = 0, limit = T.lim[LIMIT_COLS * 0 + 1];
    st.levels[1].limit = limit;
    for (int depth = 1; depth <= n; ++depth) {
        const int s = diffs[depth - 1];
        if (s <= 0 || s > limit - mark) return false;   // (also keeps `mark + s` from overflowing on absurd input)
        mark += s;
        if (mark > limit) return false;
        if (comp.has_dist(s)) return false;     // the new mark would repeat a difference
        // the previous mark enters the list at distance s; list and comp move relative to the new mark
        B256 nl = list.shr(s);
        nl.set_dist(s);
        list = nl;
        comp = comp.shl(s);
        Level& L = st.levels[depth];
        list.store(L.list); dist.store(L.dist); comp.store(L.comp);   // L.dist: unchanged since the level was entered
        L.mark = mark; L.limit = limit;
        // next level: same list, dist gains the new differences, comp gains dist
        dist = dist | list;
        comp = comp | dist;
        Level& C = st.levels[depth + 1];
        list.store(C.list); dist.store(C.dist); comp.store(C.comp);
        C.mark = mark;
        limit = level_limit(st, T, depth + 1, dist.w[0]);
        C.limit = limit;
    }
    st.startdepth = st.stopdepth = n;
    st.depth = n + 1;
    return true;
}

}  // namespace cj1

extern "C" {
int ogrng64_cycle_256_cj1_generic(cj1::State*, int*, const uint16_t*);
int ogrng64_cycle_256_cj1_sse2(cj1::State*, int*, const uint16_t*);
int ogrng64_cycle_256_cj1_sse2_lzcnt(cj1::State*, int*, const uint16_t*);
}

namespace cj1 {
inline CycleFn core_fn(Core c) {
    return c == Core::Generic ? ogrng64_cycle_256_cj1_generic : c == Core::Sse2 ? ogrng64_cycle_256_cj1_sse2 : ogrng64_cycle_256_cj1_sse2_lzcnt;
}
}  // namespace cj1
