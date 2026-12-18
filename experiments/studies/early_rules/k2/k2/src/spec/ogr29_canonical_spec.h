#pragma once
// ============================================================================
// Canonical "OGR-NG v3.1 (OGR-29 / OGR-30)" Hardened Specification & Generator
// File: src/spec/ogr29_canonical_spec.h
//
// Version History:
//   - v3.1 (Default, Frozen Hardened Spec):
//       1. Explicit Canonical State & Stub Validation Contract (`StubStatus`,
//          `validate_stub`, `validate_canonical_state`, `verify_golomb_marks`):
//          rejects non-positive gaps, trailing gaps, span overflows, unsupported
//          orders/lengths, and uninitialized tables in both CPU and GPU paths.
//       2. Sound Primal + Explicit-Dual Certificate (`verify_wt_primal_dual_certificate`):
//          verifies primal feasibility on original `[PROVEN_OGR_LB, R - dts_sum]`
//          bounds, explicit supporting slopes at `{l_0, u_0, W}`, and zero interior
//          divergence (catching primal-infeasible fault injections).
//       3. Separation of `PROVEN_OGR_LB` (exact 0..27, elementary >=586 for 28+)
//          from `DEFAULT_TARGET_LEN` (623 for OGR-29, 680 for OGR-30), eliminating
//          unproved-target circularity at rank 28+.
//       4. Exact Width Rule derived from `L_max`:
//          `W_bmap = max(320, align64(ceil(L_max / 2)))` -> `320` bits ONLY for
//          `L_max <= 640` (orders 20..29), `384` bits for `641 <= L_max <= 768`
//          (supporting OGR-30 `L_max = 680` with 100% CPU `384b` == GPU `512b`
//          single-node consensus!).
//       5. Upgraded `wt_minlen` Table Profile (`m = 7..14` strengthened via
//          3-block difference-ownership flows + exact short-span Golomb
//          enumeration + two-sided rank-stencil cuts; matches `wt-rank-overlay.bin`
//          `0xCF3DE1E8` bit-for-bit on all active OGR-20..29 rows `m = 2..27`).
//       6. Fixed 32-bit midpoint `firstblank32_top` sentinel (`min(33, fb64)`).
//   - v3.0 (Superseded Legacy Profile, preserved intact via `SpecVersion::V3_0`):
//       Reproduces original v3.0 CRCs (`0x7F56390A`, `0x825C81F6`, `0xE12CC338`)
//       and original 20-vector node counts (`43,581,478` B16 / `43,486,306` B18).
// ============================================================================

#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <array>
#include <vector>
#include <queue>
#include <thread>
#include <atomic>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace ogr29_spec {

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s32 = int32_t;
using s64 = int64_t;

// Seed table (choose16: 65536 x 16 u16, out[16 * set + ns], Fletcher-16 0x4328E149) is supplied at run time and must be
// set before CanonicalSpecTables::init(): tools/ogr_tables generates it from first principles, src/spec/table_cache.h loads it.
inline const u16*& choose_seed() { static const u16* p = nullptr; return p; }
inline void set_choose_seed(const u16* p) { choose_seed() = p; }

enum class SpecVersion : int {
    V3_0 = 30, // Superseded initial freeze (orders 20..29, L_max <= 640)
    V3_1 = 31  // Hardened canonical freeze (orders 20..30, L_max <= 768)
};

enum class StubStatus : u8 {
    Ok = 0,               // Well-formed canonical stub (search executed)
    InvalidTables,        // Uninitialized or mismatched table container
    InvalidOrder,         // Mark count outside supported profile range
    InvalidTargetLength,  // Target ceiling out of supported range [PROVEN_LB, 768]
    StubTooLong,          // stub_diffs.size() > nMarks - 1 (trailing gaps)
    NonPositiveGap,       // Gap <= 0 (zero or negative gap)
    SpanOverflow,         // Cumulative mark exceeds target_len (or overflows)
    InvalidStateContract  // State contract violation (marks/depth/bitmaps inconsistent)
};

static inline const char* stub_status_name(StubStatus st) {
    switch (st) {
        case StubStatus::Ok:                  return "Ok";
        case StubStatus::InvalidTables:       return "InvalidTables";
        case StubStatus::InvalidOrder:        return "InvalidOrder";
        case StubStatus::InvalidTargetLength: return "InvalidTargetLength";
        case StubStatus::StubTooLong:         return "StubTooLong";
        case StubStatus::NonPositiveGap:      return "NonPositiveGap";
        case StubStatus::SpanOverflow:        return "SpanOverflow";
        case StubStatus::InvalidStateContract:return "InvalidStateContract";
    }
    return "Unknown";
}

// Mathematically PROVEN unconditional lower bounds by segment count s = 0..31.
// Exact optimal Golomb lengths for 0 <= s <= 27 (OEIS A003022: OGR-1 .. OGR-28 = 585).
// For s >= 28 (unproved orders), ONLY `585 + (s - 27)` is assumed unconditionally!
static constexpr int PROVEN_OGR_LB[32] = {
    /*  0 */   0,   1,   3,   6,  11,  17,  25,  34,  44,  55,
    /* 10 */  72,  85, 106, 127, 151, 177, 199, 216, 246, 283,
    /* 20 */ 333, 356, 372, 425, 480, 492, 553, 585, 586, 587,
    /* 30 */ 588, 589
};

// Default search ceilings L_max indexed by segment count M = nMarks - 1.
// Indices 0..27 are exact optima; 28..31 are best-known upper-bound constructions
// (623 for OGR-29, 680 for OGR-30, 747 for OGR-31, 784 for OGR-32).
static constexpr int DEFAULT_TARGET_LEN[32] = {
    /*  0 */   0,   1,   3,   6,  11,  17,  25,  34,  44,  55,
    /* 10 */  72,  85, 106, 127, 151, 177, 199, 216, 246, 283,
    /* 20 */ 333, 356, 372, 425, 480, 492, 553, 585, 623, 680,
    /* 30 */ 747, 784
};

// Legacy alias kept for source compatibility with read-only v3.0 callers:
static constexpr int OGR_LEN[32] = {
    /*  0 */   0,   1,   3,   6,  11,  17,  25,  34,  44,  55,
    /* 10 */  72,  85, 106, 127, 151, 177, 199, 216, 246, 283,
    /* 20 */ 333, 356, 372, 425, 480, 492, 553, 585, 623, 680,
    /* 30 */ 747, 784
};

// Supported order & bitmap width constants:
static constexpr int MIN_CANON_MARKS          = 20;
static constexpr int MAX_CANON_MARKS_V30      = 29;
static constexpr int MAX_CANON_MARKS_V31      = 30;
static constexpr int MAX_SUPPORTED_TARGET_LEN = 768; // Max L_max for 384b (6x64) CPU == 512b SubWarp-16 GPU
static constexpr int MAX_CANON_WORDS          = 6;   // 6 x u64 = 384 bits max outer CPU state
static constexpr int CANON_BITMAP_BITS_OGR29  = 320; // Valid ONLY for L_max <= 640
static constexpr int CANON_BITMAP_BITS_OGR30  = 384; // Valid for 641 <= L_max <= 768 (e.g. OGR-30 L_max=680)
static constexpr int CANON_BITMAP_BITS        = 320; // Legacy constant for L_max <= 640 callers
static constexpr int CANON_MIN_WT_K           = 7;   // WT active when remaining marks k >= 7
static constexpr int WT_SATURATION_CAP        = 659; // Frozen v3.1 saturating cap (raising to >=680 for OGR-30 is a v3.2 candidate; do NOT change in v3.1.x!)
static constexpr int WT_WINDOWS[4]            = {65, 97, 129, 161};
static constexpr int WT_MAXC[4]               = {2080, 4656, 8256, 12880};

// Exact Width Rule as a deterministic function of target length L_max:
//   - Collision exactness requires W_bmap >= floor(L_max / 2).
//   - Active-span zero-support (`r_max > W_bmap => P = L_max - r_max < W_bmap`)
//     requires L_max <= 2 * W_bmap, i.e., W_bmap >= ceil(L_max / 2) = (L_max + 1) / 2.
//   - Rounded up to a 64-bit word boundary (with minimum 320 bits):
//       * L_max <= 640       -> 320 bits (5 x u64 CPU, 10 active scan lanes in 512b GPU)
//       * 641 <= L_max <= 768 -> 384 bits (6 x u64 CPU, 12 active scan lanes in 512b GPU)
static constexpr int min_exact_bitmap_bits(int max_len) {
    return (max_len > 0) ? (max_len / 2) : 0;
}

static constexpr int canon_bitmap_bits_for_len(int max_len) {
    int req = (max_len + 1) / 2;
    int aligned64 = ((req + 63) / 64) * 64;
    return (aligned64 < 320) ? 320 : aligned64;
}

static constexpr int canon_bitmap_margin_bits(int max_len) {
    return canon_bitmap_bits_for_len(max_len) - min_exact_bitmap_bits(max_len);
}

// ============================================================================
// 1. Portable Bit Manipulation & Deterministic Checksums (Fletcher-16, CRC-32)
// ============================================================================

static inline int clz64(u64 x) {
    if (x == 0) return 64;
#if defined(_MSC_VER)
    unsigned long idx;
    _BitScanReverse64(&idx, x);
    return 63 - (int)idx;
#else
    return __builtin_clzll(x);
#endif
}

static inline int ctz64(u64 x) {
    if (x == 0) return 64;
#if defined(_MSC_VER)
    unsigned long idx;
    _BitScanForward64(&idx, x);
    return (int)idx;
#else
    return __builtin_ctzll(x);
#endif
}

static inline int popcnt64(u64 x) {
#if defined(_MSC_VER)
    return (int)__popcnt64(x);
#else
    return __builtin_popcountll(x);
#endif
}

static inline int popcnt32(u32 x) {
#if defined(_MSC_VER)
    return (int)__popcnt(x);
#else
    return __builtin_popcount(x);
#endif
}

static inline int firstblank64(u64 x) {
    return clz64(~x) + 1;
}

// Exact 32-bit leading-ones first-blank on top 32 bits of a 64-bit bitmap word.
// Returns 1..32 if a zero bit exists in bits [1..32], or sentinel 33 if all 32
// leading bits are 1 (fixing v3.0's `nd[0] | 0xFFFFFFFFULL` sentinel-65 bug!).
static inline int firstblank32_top(u64 x) {
    int fb = firstblank64(x);
    return (fb > 33) ? 33 : fb;
}

static inline int nth_set_bit_lsb64(u64 x, int q) {
#if defined(_MSC_VER) && defined(__AVX2__)
    return ctz64(_pdep_u64(1ULL << (q - 1), x));
#else
    int pos = 0;
    for (int shift = 32; shift >= 1; shift >>= 1) {
        u64 lo = x & ((shift == 32) ? 0xFFFFFFFFULL : ((1ULL << shift) - 1ULL));
        int c = popcnt64(lo);
        if (q > c) {
            q -= c;
            x >>= shift;
            pos += shift;
        }
    }
    return pos;
#endif
}

static inline int nth_set_bit_lsb32(u32 x, int q) {
    int pos = 0;
    for (int shift = 16; shift >= 1; shift >>= 1) {
        u32 lo = x & ((1u << shift) - 1u);
        int c = popcnt32(lo);
        if (q > c) {
            q -= c;
            x >>= shift;
            pos += shift;
        }
    }
    return pos;
}

static inline u32 fletcher16_u16(const u16* data, size_t count) {
    u32 sum1 = 0xFFFFu, sum2 = 0xFFFFu;
    while (count) {
        size_t blk = (count > 360) ? 360 : count;
        count -= blk;
        do { sum1 += *data++; sum2 += sum1; } while (--blk);
        sum1 = (sum1 & 0xFFFFu) + (sum1 >> 16);
        sum2 = (sum2 & 0xFFFFu) + (sum2 >> 16);
    }
    sum1 = (sum1 & 0xFFFFu) + (sum1 >> 16);
    sum2 = (sum2 & 0xFFFFu) + (sum2 >> 16);
    return (sum2 << 16) | sum1;
}

static inline u32 crc32_bytes(const void* data, size_t nbytes, u32 seed = 0u) {
    const u8* p = static_cast<const u8*>(data);
    u32 crc = ~seed;
    for (size_t i = 0; i < nbytes; ++i) {
        crc ^= p[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static inline u32 crc32_u16_le(const u16* arr, size_t count, u32 seed = 0u) {
    u32 crc = ~seed;
    for (size_t i = 0; i < count; ++i) {
        u8 b0 = (u8)(arr[i] & 0xFFu);
        u8 b1 = (u8)(arr[i] >> 8);
        for (u8 byte_v : {b0, b1}) {
            crc ^= byte_v;
            for (int b = 0; b < 8; ++b)
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

// Collision-resistant 64-bit FNV-1a digest for a single canonical ruler mark vector.
// CONSENSUS RULE (v3.1.1 Clarification):
//   - Always pass `prev_digest = 0ULL` and combine multiple discovered rulers via
//     order-independent bitwise XOR: `solution_digest ^= hash_ruler_marks(0ULL, marks, nMarks)`
//     (see `combine_solution_digest` below). Chaining a nonzero `prev_digest` is NOT the
//     consensus rule because parallel GPU warps discover multiple solutions out of order!
//   - Production OGR-29 / OGR-30 workunits MUST use `stop_on_first = false` (`stop_on_first = true`
//     is deterministic only for single-threaded sequential DFS and legacy `dnetc` selftests).
static inline u64 hash_ruler_marks(u64 prev_digest, const int* marks, int nMarks) {
    u64 h = (prev_digest == 0ULL) ? 0xCBF29CE484222325ULL : prev_digest;
    auto mix32 = [&](u32 v) {
        for (int b = 0; b < 4; ++b) {
            h ^= (u64)((v >> (8 * b)) & 0xFFu);
            h *= 0x100000001B3ULL;
        }
    };
    mix32((u32)nMarks);
    for (int i = 0; i < nMarks; ++i) mix32((u32)marks[i]);
    return h;
}

static inline void combine_solution_digest(u64& inout_digest, const int* marks, int nMarks) {
    inout_digest ^= hash_ruler_marks(0ULL, marks, nMarks);
}

// ============================================================================
// 2. Hardened Primal + Explicit-Dual Certificate & WT Table Generators
// ============================================================================

namespace detail {

struct DinicFlow {
    struct Edge { int to, rev; s64 cap; };
    int N;
    std::vector<std::vector<Edge>> G;
    std::vector<int> level, it;

    explicit DinicFlow(int n) : N(n), G(n), level(n), it(n) {}

    int add_edge(int u, int v, s64 cap) {
        if (u == v) return -1;
        Edge fwd{v, (int)G[v].size(), cap};
        Edge bwd{u, (int)G[u].size(), 0};
        G[u].push_back(fwd);
        G[v].push_back(bwd);
        return (int)G[u].size() - 1;
    }

    bool bfs(int s, int t) {
        std::fill(level.begin(), level.end(), -1);
        std::queue<int> q;
        level[s] = 0; q.push(s);
        while (!q.empty()) {
            int u = q.front(); q.pop();
            for (const auto& e : G[u]) {
                if (e.cap > 0 && level[e.to] < 0) {
                    level[e.to] = level[u] + 1;
                    q.push(e.to);
                }
            }
        }
        return level[t] >= 0;
    }

    s64 dfs(int u, int t, s64 f) {
        if (u == t || f == 0) return f;
        for (int& i = it[u]; i < (int)G[u].size(); ++i) {
            auto& e = G[u][i];
            if (e.cap > 0 && level[e.to] == level[u] + 1) {
                s64 d = dfs(e.to, t, std::min(f, e.cap));
                if (d > 0) { e.cap -= d; G[e.to][e.rev].cap += d; return d; }
            }
        }
        return 0;
    }

    s64 max_flow(int s, int t) {
        s64 flow = 0;
        constexpr s64 INF = (1LL << 58);
        while (bfs(s, t)) {
            std::fill(it.begin(), it.end(), 0);
            while (s64 f = dfs(s, t, INF)) flow += f;
        }
        return flow;
    }
};

// Standalone Primal + Explicit-Dual Optimality Certificate Verifier!
// Trusts NEITHER Dinic NOR Floyd-Warshall:
//   1. Verifies primal witness `y` satisfies `y[0] == 0`, `y[n-1] == R`, strict
//      monotonicity, and every original constraint `lb_segs[b-a] <= y[b]-y[a] <= R - dts_sum[a][n-1-b]`.
//   2. Verifies every explicit integer slope `lam[a][b]` satisfies the subgradient
//      inequality `K_W(t) >= K_W(y[b]-y[a]) + lam[a][b] * (t - (y[b]-y[a]))` across
//      the entire original interval `[l0, u0]` (checked at `{l0, u0, W}`).
//   3. Verifies exact flow conservation `sum_{a<r} lam[a][r] == sum_{r<b} lam[r][b]`
//      at every interior vertex `1 <= r <= n - 2`.
static inline bool verify_wt_primal_dual_certificate(
    int n, int R, int W,
    const int dts_sum[32][32],
    const int* lb_segs,
    const int* y,
    const s64 lam[32][32])
{
    if (n < 2 || R < 0 || W < 1 || !y) return false;
    if (y[0] != 0 || y[n - 1] != R) return false;
    for (int i = 1; i < n; ++i) {
        if (y[i] <= y[i - 1]) return false;
    }

    auto eval_K = [W](int d) -> s64 { return (d >= 0 && d < W) ? (s64)(W - d) : 0LL; };

    for (int a = 0; a < n; ++a) {
        for (int b = a + 1; b < n; ++b) {
            int l0 = lb_segs[b - a];
            int u0 = R - dts_sum[a][n - 1 - b];
            int ts = y[b] - y[a];
            if (l0 < 1 || l0 > u0 || ts < l0 || ts > u0) return false;

            s64 sl = (a == 0 && b == n - 1) ? 0LL : lam[a][b];
            s64 ks = eval_K(ts);
            if (eval_K(l0) < ks + sl * (s64)(l0 - ts)) return false;
            if (eval_K(u0) < ks + sl * (s64)(u0 - ts)) return false;
            if (l0 <= W && W <= u0) {
                if (eval_K(W) < ks + sl * (s64)(W - ts)) return false;
            }
        }
    }

    for (int r = 1; r <= n - 2; ++r) {
        s64 inflow = 0, outflow = 0;
        for (int a = 0; a < r; ++a)     inflow  += lam[a][r];
        for (int b = r + 1; b < n; ++b) outflow += lam[r][b];
        if (inflow != outflow) return false;
    }
    return true;
}

// Extracts an explicit integer circulation `lam[a][b]` wrt `[l0, u0]` and runs
// `verify_wt_primal_dual_certificate`. If `check_primal == false`, reproduces
// the legacy v3.0 flow-only check for fault-injection regression testing!
static inline bool compute_and_verify_wt_certificate(
    int n, int R, int W,
    const int dts_sum[32][32],
    const int* lb_segs,
    const int* y,
    bool check_primal = true)
{
    s64 lam[32][32] = {};
    if (n >= 3) {
        auto eval_K = [W](int d) -> s64 { return (d >= 0 && d < W) ? (s64)(W - d) : 0LL; };
        constexpr s64 INF_S = 2000LL;
        s64 L_sl[32][32] = {}, U_sl[32][32] = {}, dem[32] = {};
        int edge_idx[32][32];
        std::memset(edge_idx, -1, sizeof(edge_idx));

        DinicFlow cert(n + 2);
        int SS = n, TT = n + 1;
        auto mp = [n](int v) { return (v == n - 1) ? 0 : v; };
        for (int a = 0; a < n; ++a) {
            for (int b = a + 1; b < n; ++b) {
                int l0 = lb_segs[b - a];
                int u0 = R - dts_sum[a][n - 1 - b];
                int t  = y[b] - y[a];
                L_sl[a][b] = (t > l0) ? (eval_K(t) - eval_K(t - 1)) : -INF_S;
                U_sl[a][b] = (t < u0) ? (eval_K(t + 1) - eval_K(t)) : +INF_S;
                int ua = mp(a), ub = mp(b);
                if (ua == ub) continue;
                if (U_sl[a][b] < L_sl[a][b]) return false;
                dem[ub] += L_sl[a][b];
                dem[ua] -= L_sl[a][b];
                edge_idx[a][b] = cert.add_edge(ua, ub, U_sl[a][b] - L_sl[a][b]);
            }
        }
        s64 pos_dem = 0;
        for (int v = 0; v < n - 1; ++v) {
            if (dem[v] > 0) { cert.add_edge(SS, v, dem[v]); pos_dem += dem[v]; }
            else if (dem[v] < 0) cert.add_edge(v, TT, -dem[v]);
        }
        if (cert.max_flow(SS, TT) != pos_dem) return false;
        if (!check_primal) return true;

        for (int a = 0; a < n; ++a) {
            for (int b = a + 1; b < n; ++b) {
                if (a == 0 && b == n - 1) { lam[a][b] = 0; continue; }
                int ua = mp(a), idx = edge_idx[a][b];
                s64 cap_tot = U_sl[a][b] - L_sl[a][b];
                s64 used = cap_tot - cert.G[ua][idx].cap;
                lam[a][b] = L_sl[a][b] + used;
            }
        }
    }
    return verify_wt_primal_dual_certificate(n, R, W, dts_sum, lb_segs, y, lam);
}

static inline void enum_golomb_64(int segs, int max_len, std::vector<std::pair<int, u64>>& out) {
    if (segs == 0) { out.push_back({0, 0ULL}); return; }
    int marks[16] = {0};
    auto dfs = [&](auto& self, int d, u64 used) -> void {
        int lim = max_len - PROVEN_OGR_LB[segs - d];
        for (int m = marks[d - 1] + 1; m <= lim; ++m) {
            u64 add = 0;
            bool ok = true;
            for (int j = 0; j < d; ++j) {
                int diff = m - marks[j];
                u64 bit = (diff <= 63) ? (1ULL << diff) : 0ULL;
                if ((used | add) & bit) { ok = false; break; }
                add |= bit;
            }
            if (!ok) continue;
            marks[d] = m;
            if (d == segs) out.push_back({m, used | add});
            else self(self, d + 1, used | add);
        }
    };
    dfs(dfs, 1, 0ULL);
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
}

static inline void build_dts_sum_table(const u16* choose16, const int* lb_segs, int dts_sum[32][32]) {
    for (int a = 0; a < 32; ++a)
        for (int b = 0; b < 32; ++b)
            dts_sum[a][b] = lb_segs[a] + lb_segs[b];

    for (int a = 1; a <= 15; ++a) {
        for (int b = a; b <= 15; ++b) {
            int best16 = 1000000;
            for (u32 S = 0; S < 65536u; ++S) {
                u32 invS = (~S) & 0xFFFFu;
                int v = (int)choose16[invS * 16 + a] + (int)choose16[S * 16 + b];
                if (v < best16) best16 = v;
            }
            if (best16 > dts_sum[a][b]) dts_sum[a][b] = dts_sum[b][a] = best16;
        }
    }

    std::vector<std::pair<int, u64>> rulers[7];
    const int caps[7] = {0, 10, 16, 24, 35, 48, 44};
    for (int s = 1; s <= 6; ++s) enum_golomb_64(s, caps[s], rulers[s]);
    for (int a = 1; a <= 6; ++a) {
        for (int b = a; b <= 6; ++b) {
            if (a == 6 && b == 6) continue;
            int best = caps[a] + caps[b] + 1;
            for (const auto& ra : rulers[a]) {
                if (ra.first + PROVEN_OGR_LB[b] >= best) break;
                for (const auto& rb : rulers[b]) {
                    if (ra.first + rb.first >= best) break;
                    if ((ra.second & rb.second) == 0ULL) { best = ra.first + rb.first; break; }
                }
            }
            int safe_v = std::min(best, std::min(caps[a] + 1 + PROVEN_OGR_LB[b], PROVEN_OGR_LB[a] + caps[b] + 1));
            if (safe_v > dts_sum[a][b]) dts_sum[a][b] = dts_sum[b][a] = safe_v;
        }
    }

    bool chg = true;
    while (chg) {
        chg = false;
        for (int a = 0; a < 32; ++a) {
            for (int b = 0; b < 32; ++b) {
                for (int a1 = 0; a1 <= a; ++a1) {
                    int a2 = a - a1;
                    for (int b1 = 0; b1 <= b; ++b1) {
                        int b2 = b - b1;
                        if ((a1 == a && b1 == b) || (a2 == a && b2 == b)) continue;
                        int cand = dts_sum[a1][b1] + dts_sum[a2][b2];
                        if (cand > dts_sum[a][b]) { dts_sum[a][b] = dts_sum[b][a] = cand; chg = true; }
                    }
                }
            }
        }
    }
}

static inline s64 solve_wt_lconvex_certified(
    int n, int R, int W,
    const int dts_sum[32][32],
    const int* lb_segs,
    int warm_y[32])
{
    if (n <= 1) return 0;
    if (R < lb_segs[n - 1]) return (1LL << 50);

    if (R >= (n - 1) * W && R >= dts_sum[n / 2][n - 1 - n / 2] + W) {
        int ty[32] = {}; ty[0] = 0; ty[n - 1] = R;
        for (int i = 1; i < n - 1; ++i) ty[i] = i * W;
        s64 zero_lam[32][32] = {};
        if (verify_wt_primal_dual_certificate(n, R, W, dts_sum, lb_segs, ty, zero_lam)) {
            if (warm_y) std::memcpy(warm_y, ty, sizeof(int) * n);
            return 0;
        }
    }

    int l[32][32] = {}, u[32][32] = {};
    for (int a = 0; a < n; ++a) {
        for (int b = a + 1; b < n; ++b) {
            l[a][b] = lb_segs[b - a];
            u[a][b] = R - dts_sum[a][n - 1 - b];
            if (l[a][b] > u[a][b]) return (1LL << 50);
        }
    }

    constexpr s64 INF_D = (1LL << 40);
    s64 max_d[32][32];
    int nxt[32][32];
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            max_d[i][j] = (i == j) ? 0LL : INF_D;
            nxt[i][j] = j;
        }
    }
    max_d[0][n - 1] = R; max_d[n - 1][0] = -R;
    for (int a = 0; a < n; ++a) {
        for (int b = a + 1; b < n; ++b) {
            if ((s64)u[a][b] < max_d[a][b])  max_d[a][b] = u[a][b];
            if ((s64)-l[a][b] < max_d[b][a]) max_d[b][a] = -l[a][b];
        }
    }

    auto orig_arc_cap = [&](int i, int j) -> s64 {
        s64 c = INF_D;
        if (i == 0 && j == n - 1) c = std::min<s64>(c, R);
        if (i == n - 1 && j == 0) c = std::min<s64>(c, -R);
        if (i < j) c = std::min<s64>(c, R - dts_sum[i][n - 1 - j]);
        if (i > j) c = std::min<s64>(c, -lb_segs[i - j]);
        return c;
    };

    for (int k = 0; k < n; ++k) {
        for (int i = 0; i < n; ++i) {
            if (max_d[i][k] >= INF_D / 2) continue;
            for (int j = 0; j < n; ++j) {
                if (max_d[k][j] >= INF_D / 2) continue;
                if (max_d[i][k] + max_d[k][j] < max_d[i][j]) {
                    max_d[i][j] = max_d[i][k] + max_d[k][j];
                    nxt[i][j] = nxt[i][k];
                }
            }
            if (max_d[i][i] < 0) {
                // Verify Farkas negative-cycle infeasibility witness on original arc capacities!
                s64 cyc_sum = 0;
                int cur = i, steps = 0;
                do {
                    int nh = nxt[cur][i];
                    cyc_sum += orig_arc_cap(cur, nh);
                    cur = nh;
                    ++steps;
                } while (cur != i && steps <= n + 1);
                if (cur != i || cyc_sum >= 0) {
                    fprintf(stderr, "FATAL: Invalid Farkas negative-cycle witness at n=%d R=%d!\n", n, R);
                    std::abort();
                }
                return (1LL << 50);
            }
        }
    }

    for (int a = 0; a < n; ++a) {
        for (int b = a + 1; b < n; ++b) {
            l[a][b] = std::max(l[a][b], (int)(-max_d[b][a]));
            u[a][b] = std::min(u[a][b], (int)( max_d[a][b]));
        }
    }

    auto eval_K = [W](int d) -> s64 { return (d >= 0 && d < W) ? (s64)(W - d) : 0LL; };
    auto eval_obj = [&](const int* py) -> s64 {
        s64 s = 0;
        for (int a = 0; a < n; ++a)
            for (int b = a + 1; b < n; ++b)
                s += eval_K(py[b] - py[a]);
        return s;
    };

    int y[32] = {};
    bool warm_ok = (warm_y && warm_y[0] == 0 && warm_y[n - 1] == R - 1);
    if (warm_ok) {
        for (int i = 0; i < n - 1; ++i) y[i] = warm_y[i];
        y[n - 1] = R;
        for (int a = 0; a < n && warm_ok; ++a)
            for (int b = a + 1; b < n; ++b)
                if (y[b] - y[a] < l[a][b] || y[b] - y[a] > u[a][b]) warm_ok = false;
    }
    if (!warm_ok) {
        for (int i = 0; i < n; ++i) y[i] = (int)max_d[0][i];
        for (int pass = 0; pass < 4; ++pass) {
            bool chg = false;
            for (int i = 1; i <= n - 2; ++i) {
                int lo_i = 0, hi_i = R;
                for (int a = 0; a < i; ++a) { lo_i = std::max(lo_i, y[a] + l[a][i]); hi_i = std::min(hi_i, y[a] + u[a][i]); }
                for (int b = i + 1; b < n; ++b) { lo_i = std::max(lo_i, y[b] - u[i][b]); hi_i = std::min(hi_i, y[b] - l[i][b]); }
                if (lo_i >= hi_i) continue;
                auto f1 = [&](int val) {
                    s64 s = 0;
                    for (int a = 0; a < i; ++a) s += eval_K(val - y[a]);
                    for (int b = i + 1; b < n; ++b) s += eval_K(y[b] - val);
                    return s;
                };
                int L0 = lo_i, R0 = hi_i;
                while (L0 < R0) {
                    int mid = L0 + (R0 - L0) / 2;
                    if (f1(mid + 1) < f1(mid)) L0 = mid + 1; else R0 = mid;
                }
                if (L0 != y[i]) { y[i] = L0; chg = true; }
            }
            if (!chg) break;
        }
    }

    constexpr s64 BIG = (1LL << 42);
    for (;;) {
        bool moved = false;
        for (int dir : {+1, -1}) {
            DinicFlow mf(n);
            int S_src = 0, T_snk = n - 1;
            s64 unary[32] = {};
            for (int a = 0; a < n; ++a) {
                for (int b = a + 1; b < n; ++b) {
                    int t = y[b] - y[a];
                    bool ok01 = (dir == +1) ? (t + 1 <= u[a][b]) : (t - 1 >= l[a][b]);
                    bool ok10 = (dir == +1) ? (t - 1 >= l[a][b]) : (t + 1 <= u[a][b]);
                    s64 v01 = ok01 ? (eval_K(t + dir) - eval_K(t)) : BIG;
                    s64 v10 = ok10 ? (eval_K(t - dir) - eval_K(t)) : BIG;
                    auto pen01 = [&](s64 cap) {
                        if (cap <= 0 || b == n - 1) return;
                        if (a == 0) mf.add_edge(b, T_snk, cap); else mf.add_edge(b, a, cap);
                    };
                    auto pen10 = [&](s64 cap) {
                        if (cap <= 0 || a == 0) return;
                        if (b == n - 1) mf.add_edge(a, T_snk, cap); else mf.add_edge(a, b, cap);
                    };
                    if (!ok01 && !ok10) { pen01(BIG); pen10(BIG); }
                    else if (!ok10) { unary[b] += v01; unary[a] -= v01; pen10(BIG); }
                    else if (!ok01) { unary[a] += v10; unary[b] -= v10; pen01(BIG); }
                    else { unary[b] += v01; unary[a] -= v01; pen10(v01 + v10); }
                }
            }
            s64 neg_sum = 0;
            for (int v = 1; v <= n - 2; ++v) {
                if (unary[v] < 0) { neg_sum += unary[v]; mf.add_edge(S_src, v, -unary[v]); }
                else if (unary[v] > 0) mf.add_edge(v, T_snk, unary[v]);
            }
            s64 cut = neg_sum + mf.max_flow(S_src, T_snk);
            if (cut < 0) {
                mf.bfs(S_src, T_snk);
                for (int v = 1; v <= n - 2; ++v) if (mf.level[v] >= 0) y[v] += dir;
                moved = true;
                break;
            }
        }
        if (!moved) break;
    }

    if (!compute_and_verify_wt_certificate(n, R, W, dts_sum, lb_segs, y, true)) {
        fprintf(stderr, "FATAL: Primal+Dual WT certificate verification failed at n=%d R=%d W=%d!\n", n, R, W);
        std::abort();
    }

    if (warm_y) std::memcpy(warm_y, y, sizeof(int) * n);
    return eval_obj(y);
}

// v3.1 WT Table Strengthening for ranks m = 7..14 (`1a` 3-block ownership flow +
// `1b` exact short-span Golomb enumeration + `1c` two-sided rank-stencil closure).
// Uses ONLY proven `PROVEN_OGR_LB[0..14]`, `choose16`, and `dts_sum[1..7][1..7]`.
static inline void flow_curve_v31(int m, int W, int h, int s, const int lo[20][20], int out[WT_SATURATION_CAP + 1]) {
    struct Arc {
        int floor, toll[3], flow;
        int next(int f) const { return (f <= 3) ? toll[f - 1] : floor; }
    };
    Arc g[20][20]{};
    int hard[20]{}, pot[20]{};
    for (int b = 1; b <= m; ++b) {
        for (int a = 0; a < b; ++a) {
            int l = lo[a][b];
            g[a][b] = {l, {std::max(l, W + h), std::max(l, W - h), std::max(l, s)}, 0};
            hard[b] = std::max(hard[b], hard[a] + l);
            pot[b]  = std::max(pot[b],  pot[a] + g[a][b].next(1));
        }
    }
    const int penalty = h * h + (s * (s - 1)) / 2;
    constexpr int INF_E = 10000000;
    int last = WT_SATURATION_CAP, profit = 0, units = 0;
    for (;;) {
        int dist[20], prev[20]{};
        std::fill_n(dist, m + 1, INF_E);
        dist[0] = 0;
        unsigned seen = 0;
        for (int step = 0; step <= m; ++step) {
            int a = -1;
            for (int i = 0; i <= m; ++i)
                if (!(seen & (1u << i)) && (a < 0 || dist[i] < dist[a])) a = i;
            seen |= 1u << a;
            auto relax = [&](int b, int gain) {
                int rc = pot[b] - pot[a] - gain;
                if (rc < 0) std::abort();
                int t = dist[a] + rc;
                if (t < dist[b]) { dist[b] = t; prev[b] = a; }
            };
            for (int b = a + 1; b <= m; ++b) relax(b, g[a][b].next(g[a][b].flow + 1));
            for (int b = 0; b < a; ++b) if (g[b][a].flow) relax(b, -g[b][a].next(g[b][a].flow));
        }
        for (int a = 0; a <= m; ++a) pot[a] -= dist[a];
        int gain = pot[m] - pot[0];
        for (; last >= std::max(hard[m], gain); --last) {
            int lb2 = profit - units * last - penalty;
            out[last] = std::max(out[last], (lb2 + 1) / 2);
        }
        if (gain <= hard[m]) break;
        for (int b = m; b; b = prev[b]) {
            int a = prev[b];
            if (a < b) ++g[a][b].flow; else --g[b][a].flow;
        }
        ++units;
        profit += gain;
    }
    for (; last >= 0; --last) out[last] = INF_E;
}

static inline void owner_curve_v31(const u16* choose16, int m, int W, int out[WT_SATURATION_CAP + 1]) {
    constexpr int INF_E = 10000000;
    std::fill_n(out, WT_SATURATION_CAP + 1, INF_E);
    for (int code = 0; code < 81; ++code) {
        int owner[4], v = code;
        for (int& x : owner) { x = v % 3; v /= 3; }
        int lo[20][20]{}, curve[WT_SATURATION_CAP + 1]{};
        for (int a = 0; a < m; ++a) {
            for (int b = a + 1; b <= m; ++b) {
                int mask = 0;
                for (int d = 0; d < 4; ++d)
                    if (owner[d] < (3 * a) / m || owner[d] > (3 * (b - 1)) / m)
                        mask |= (0x8000 >> d);
                lo[a][b] = choose16[mask * 16 + (b - a)];
            }
        }
        for (int h : {0, 2, 5, 9})
            for (int s : {0, 6, 12})
                flow_curve_v31(m, W, h, s, lo, curve);
        for (int R = 0; R <= WT_SATURATION_CAP; ++R) out[R] = std::min(out[R], curve[R]);
    }
}

static inline void short_enum_v31(const u16* choose16, int m, int cap, int min_e[4][201]) {
    constexpr int INF_E = 10000000;
    for (int w = 0; w < 4; ++w) std::fill_n(min_e[w], 201, INF_E);
    int x[20]{};
    u64 count = 0;
    auto ml16 = [&](u64 d0, int ns) -> int {
        return (ns <= 0) ? 0 : (int)choose16[(size_t)(d0 >> 48) * 16 + ns];
    };
    const int p = (m - (2 - (m & 1))) / 2;
    const int q = m - p;

    auto visit = [&](auto& self, int i, u64 l0, u64 l1, u64 d0, u64 d1, u64 c0, u64 c1) -> void {
        int hi = cap - ml16(d0, m - i);
        if (i <= p)      hi = std::min(hi, (cap - 1 - ml16(d0, p - i) - ml16(d0, q - i)) / 2);
        else if (i <= q) hi = std::min(hi, cap - 1 - x[p] - ml16(d0, q - i));
        int y = x[i - 1];
        u64 nb = 1ULL;
        for (;;) {
            int step = std::min(64, firstblank64(c0));
            y += step;
            if (y > hi) break;
            bool skip = (c0 == ~0ULL);
            if (step == 64) {
                l1 = l0; l0 = nb; c0 = c1; c1 = 0ULL;
            } else {
                l1 = (l1 >> step) | (l0 << (64 - step));
                l0 = (l0 >> step) | (nb << (64 - step));
                c0 = (c0 << step) | (c1 >> (64 - step));
                c1 <<= step;
            }
            nb = 0ULL;
            if (skip) continue;
            x[i] = y;
            if (i == m) {
                if (x[p] + x[q] >= y) continue;
                ++count;
                bool used[201]{};
                int z[4]{};
                for (int a = 0; a < i; ++a) {
                    for (int b = a + 1; b <= i; ++b) {
                        int delta = x[b] - x[a];
                        if (used[delta]) std::abort();
                        used[delta] = true;
                        for (int w = 0; w < 4; ++w)
                            if (delta < WT_WINDOWS[w]) z[w] += WT_WINDOWS[w] - delta;
                    }
                }
                for (int w = 0; w < 4; ++w) min_e[w][y] = std::min(min_e[w][y], z[w]);
            } else {
                self(self, i + 1, l0, l1, d0 | l0, d1 | l1, c0 | d0 | l0, c1 | d1 | l1);
            }
        }
    };
    visit(visit, 1, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL);
    if (count == 0) std::abort();
}

static inline void upgrade_wt_v31_ranks_7_to_14(
    const u16* choose16,
    const int dts_sum[32][32],
    std::vector<u16> wt_minlen[4][32],
    u32 wt_cut[4][32],
    unsigned nThreads)
{
    static constexpr int slack[8] = {16, 14, 12, 8, 5, 3, 1, 0}; // m = 7..14
    int min_e_all[8][4][201];
    {
        std::atomic<int> next_m{7};
        std::vector<std::thread> pool;
        unsigned workers = std::max(1u, std::min(8u, nThreads));
        for (unsigned tid = 0; tid < workers; ++tid) {
            pool.emplace_back([&]() {
                for (;;) {
                    int m = next_m.fetch_add(1);
                    if (m > 14) break;
                    short_enum_v31(choose16, m, PROVEN_OGR_LB[m] + slack[m - 7], min_e_all[m - 7]);
                }
            });
        }
        for (auto& th : pool) th.join();
    }

    // Parallelize all 32 `(m, w)` flow curves across up to 20 threads:
    {
        std::atomic<int> next_job{0};
        std::vector<std::thread> pool;
        unsigned workers = std::max(1u, std::min(32u, nThreads));
        for (unsigned tid = 0; tid < workers; ++tid) {
            pool.emplace_back([&]() {
                for (;;) {
                    int job = next_job.fetch_add(1);
                    if (job >= 32) break;
                    int m = 7 + (job >> 2);
                    int w = job & 3;
                    const int cap = PROVEN_OGR_LB[m] + slack[m - 7];
                    const int W   = WT_WINDOWS[w];
                    int curve[WT_SATURATION_CAP + 1];
                    owner_curve_v31(choose16, m, W, curve);

                    auto& row = wt_minlen[w][m];
                    u32 new_cut = 0;
                    int rf = 0, re = 0;
                    for (int c = WT_MAXC[w]; c >= 0; --c) {
                        while (rf < WT_SATURATION_CAP && curve[rf] > c) ++rf;
                        while (re <= cap && min_e_all[m - 7][w][re] > c) ++re;
                        int v = std::max({(int)row[c], rf, re});
                        row[c] = (u16)v;
                        if (v > PROVEN_OGR_LB[m]) new_cut = std::max(new_cut, (u32)(c + 1));
                    }

                    // Rank-stencil two-sided distinctness closure (1c):
                    int qmax = 0;
                    for (int C = 0; C <= WT_MAXC[w]; ++C) {
                        while (qmax < W - 1 && ((qmax + 1) * (qmax + 2)) / 2 <= C) ++qmax;
                        int v = row[C];
                        for (int s = 1; s <= m; ++s) {
                            int b = s * m - (s * (s - 1)) / 2;
                            int q = std::min(b, qmax);
                            int need = b * W + ((b - q) * (b - q - 1)) / 2 - std::min(C, q * W - (q * (q + 1)) / 2);
                            int mult = (s * (s + 1)) / 2;
                            for (int j = 1; j < s; ++j) {
                                if (2 * j <= m) need += (s - j) * dts_sum[j][j];
                                else { need += (s - j) * PROVEN_OGR_LB[2 * j - m]; mult -= (s - j); }
                            }
                            v = std::max(v, std::min(WT_SATURATION_CAP, (need + mult - 1) / mult));
                        }
                        if (v > (int)row[C]) row[C] = (u16)v;
                        if (v > PROVEN_OGR_LB[m]) new_cut = std::max(new_cut, (u32)(C + 1));
                    }
                    wt_cut[w][m] = new_cut;
                }
            });
        }
        for (auto& th : pool) th.join();
    }
}

} // namespace detail

// ============================================================================
// 3. Canonical Tables Container (`v3.1` Default & Versioned `v3.0` Support)
// ============================================================================

struct CanonicalSpecTables {
    bool        initialized = false;
    SpecVersion version     = SpecVersion::V3_1;
    int         choose_bits = 16;             // 16 (Default: 1 MiB u8) or 18 (Optional: 4 MiB u8)

    std::vector<u16> choose16;                // Exact FLEGE choose_dat (Fletcher16 == 0x4328E149)
    int              dts_sum[32][32]{};       // 2-Ruler Difference Triangle Set sum lower bounds
    int              lb_segs[32]{};           // Active segment lower-bound table (`PROVEN_OGR_LB` in v3.1)
    int              target_len[32]{};        // Active target ceiling `L_max` per mark count `nMarks` (`1..30`)
    std::vector<u16> minlen_tbl;              // [(1 << B) * 32]: constrained `min_length(distB, ns)`

    // WT Lookup Tables (allocated up to m = 31; active m = 2..28):
    u16              et_pack8[256]{};         // 512B L1D / GPU-SMEM byte LUT: (zero_cnt << 8) | sum(9 - i)
    std::vector<u32> et_pack16;               // 256 KiB CPU 16-bit LUT: (zero_cnt << 16) | sum(17 - i)
    u32              wt_cut[4][32]{};         // Cutoff C where wt_minlen[wi][m][C] drops to lb_segs[m]
    std::vector<u16> wt_minlen[4][32];        // Saturating inverse `min(659, min{R : Psi_W <= C})`

    // Per-order `pchoose` tables indexed by `nMarks` in `[0..30]`:
    u16              base_limit[32][32]{};
    std::vector<u16> pchoose_u16[32];         // [nMarks]: (1 << B) * 32 u16
    std::vector<u8>  pchoose_u8_16[32];       // [nMarks]: (1 << B) * 16 u8 (lossless delta for depths M-15..M)

    // Deterministic Checksums for Cross-Client Consensus Verification:
    u32 crc32_wt_minlen_2_27 = 0; // Active OGR-20..29 rows (m = 2..27)
    u32 crc32_wt_minlen      = 0; // Active OGR-20..30 rows (m = 2..28)
    u32 crc32_minlen_tbl     = 0;
    u32 crc32_pchoose_28     = 0;
    u32 crc32_pchoose_29     = 0;
    u32 crc32_pchoose_30     = 0;
    u32 crc32_u8_29          = 0;
    u32 crc32_u8_30          = 0;

    inline int max_supported_marks() const {
        return (version == SpecVersion::V3_0) ? MAX_CANON_MARKS_V30 : MAX_CANON_MARKS_V31;
    }

    inline bool is_valid_order(int nMarks, bool allow_custom_order = false) const {
        if (!initialized || (choose_bits != 16 && choose_bits != 18)) return false;
        int min_m = allow_custom_order ? 4 : MIN_CANON_MARKS;
        int max_m = max_supported_marks();
        if (nMarks < min_m || nMarks > max_m) return false;
        if (pchoose_u16[nMarks].empty() || pchoose_u8_16[nMarks].empty()) return false;
        int T = target_len[nMarks];
        return (T >= lb_segs[nMarks - 1] && T <= MAX_SUPPORTED_TARGET_LEN);
    }

    void build_order_pchoose(int nMarks, int T_ceiling, unsigned nThreads = 1) {
        if (nMarks < 4 || nMarks > 30 || T_ceiling <= 0 || T_ceiling > MAX_SUPPORTED_TARGET_LEN) {
            fprintf(stderr, "FATAL: Invalid build_order_pchoose(nMarks=%d, T=%d)\n", nMarks, T_ceiling);
            std::abort();
        }
        target_len[nMarks] = T_ceiling;
        const int nsegs     = nMarks - 1;
        const int midseg_sz = 2 - (nsegs & 1);
        const int p         = (nsegs - midseg_sz) / 2;
        const int q         = p + midseg_sz;
        const int d_start   = nsegs - 15; // may be <= 0 for small synthetic test orders
        const size_t N_rows = 1ULL << choose_bits;
        const size_t stride = (version == SpecVersion::V3_0) ? 30 : 30; // keep 30-col stride for CRC compatibility

        pchoose_u16[nMarks].assign(N_rows * 32, 0);
        pchoose_u8_16[nMarks].assign(N_rows * 16, 0);

        for (int d = 1; d <= nsegs; ++d) {
            int lim0 = T_ceiling - minlen_tbl[0 * stride + (nsegs - d)];
            if (d <= p) {
                int t0 = (T_ceiling - 1 - minlen_tbl[0 * stride + (p - d)] - minlen_tbl[0 * stride + (q - d)]) / 2;
                if (t0 < lim0) lim0 = t0;
            }
            base_limit[nMarks][d] = (u16)std::max(0, lim0);
        }

        unsigned workers = std::max(1u, std::min(nThreads, 20u));
        std::vector<std::thread> pool;
        for (unsigned tid = 0; tid < workers; ++tid) {
            pool.emplace_back([&, tid]() {
                size_t chunk = N_rows / workers;
                size_t lo = tid * chunk, hi = (tid + 1 == workers) ? N_rows : (lo + chunk);
                for (size_t dist = lo; dist < hi; ++dist) {
                    const u16* ml = &minlen_tbl[dist * stride];
                    u16* r16 = &pchoose_u16[nMarks][dist * 32];
                    u8*  r8  = &pchoose_u8_16[nMarks][dist * 16];
                    r16[0] = 0;
                    for (int d = 1; d <= nsegs; ++d) {
                        int lim = T_ceiling - (int)ml[nsegs - d];
                        if (d <= p) {
                            int tmp = (T_ceiling - 1 - (int)ml[p - d] - (int)ml[q - d]) / 2;
                            if (tmp < lim) lim = tmp;
                        }
                        if (lim < 0) lim = 0;
                        r16[d] = (u16)lim;
                        if (d >= std::max(1, d_start)) {
                            int delta = (int)base_limit[nMarks][d] - lim;
                            if (delta < 0 || delta > 255) {
                                fprintf(stderr, "FATAL u8 delta overflow (%d) at nMarks=%d d=%d!\n", delta, nMarks, d);
                                std::abort();
                            }
                            r8[d - d_start] = (u8)delta;
                        }
                    }
                }
            });
        }
        for (auto& th : pool) th.join();
    }

    void init(
        int B_mode = 16,
        const CanonicalSpecTables* share_wt_from = nullptr,
        SpecVersion ver = SpecVersion::V3_1)
    {
        initialized = false;
        version     = ver;
        choose_bits = B_mode;

        for (int s = 0; s < 32; ++s) {
            lb_segs[s] = (version == SpecVersion::V3_0) ? DEFAULT_TARGET_LEN[s] : PROVEN_OGR_LB[s];
            target_len[s] = 0;
        }
        for (int nMarks = 1; nMarks <= 31; ++nMarks) {
            target_len[nMarks] = DEFAULT_TARGET_LEN[nMarks - 1];
        }

        if (!choose_seed()) {
            fprintf(stderr, "FATAL: choose16 seed table not set (ogr29_spec::set_choose_seed)!\n");
            std::abort();
        }
        choose16.assign(choose_seed(), choose_seed() + 65536 * 16);
        et_pack16.assign(65536, 0);
        if (fletcher16_u16(choose16.data(), 65536 * 16) != 0x4328E149u) {
            fprintf(stderr, "FATAL: choose16 Fletcher16 mismatch!\n");
            std::abort();
        }

        const bool can_share = (share_wt_from && share_wt_from->initialized && share_wt_from->version == version);
        if (can_share) {
            std::memcpy(dts_sum, share_wt_from->dts_sum, sizeof(dts_sum));
        } else {
            detail::build_dts_sum_table(choose16.data(), lb_segs, dts_sum);
        }

        // Step A: Build B=16 `ml16[65536 * 30]` using `lb_segs` (in v3.1: `PROVEN_OGR_LB` + `ml[27]+ml[1]` at ns >= 28!)
        std::vector<u16> ml16;
        unsigned nThreads = std::max(1u, std::min(20u, std::thread::hardware_concurrency()));
        if (can_share && share_wt_from->choose_bits == 16) {
            ml16 = share_wt_from->minlen_tbl;
        } else {
            ml16.assign(65536 * 30, 0);
            for (u32 dist = 0; dist < 65536u; ++dist) {
                for (int ns = 0; ns < 30; ++ns) {
                    int len;
                    if (ns < 16) len = choose16[dist * 16 + ns];
                    else {
                        len = choose16[dist * 16 + 15] + choose16[dist * 16 + (ns - 15)];
                        if (len < lb_segs[ns]) len = lb_segs[ns];
                        int min_l = 0, d = 1, rem = ns;
                        u32 msk = 1u << 15, ds = dist;
                        while (rem > 0) {
                            if ((ds & msk) == 0) { min_l += d; --rem; }
                            ds <<= 1; ++d;
                        }
                        if (min_l > len) len = min_l;
                    }
                    ml16[dist * 30 + ns] = (u16)len;
                }
            }
            std::vector<u16> f_allow(30 * 65536, 0);
            for (u32 dist = 0; dist < 65536u; ++dist) {
                u32 A = (~dist) & 0xFFFFu;
                for (int ns = 0; ns < 30; ++ns) f_allow[ns * 65536 + A] = ml16[dist * 30 + ns];
            }
            for (int ns = 16; ns <= 19; ++ns) {
                int a = ns - 15, b = 15;
                std::vector<std::thread> pool;
                for (unsigned tid = 0; tid < nThreads; ++tid) {
                    pool.emplace_back([&, tid, ns, a, b]() {
                        for (u32 A = tid; A < 65536u; A += nThreads) {
                            u16 best_lb = f_allow[ns * 65536 + A], min_sum = 0xFFFFu;
                            u32 S = A;
                            for (;;) {
                                u16 cand = (u16)(f_allow[a * 65536 + S] + f_allow[b * 65536 + (A ^ S)]);
                                if (cand < min_sum) min_sum = cand;
                                if (S == 0) break;
                                S = (S - 1) & A;
                            }
                            if (min_sum > best_lb) best_lb = min_sum;
                            f_allow[ns * 65536 + A] = best_lb;
                        }
                    });
                }
                for (auto& th : pool) th.join();
            }
            for (u32 dist = 0; dist < 65536u; ++dist) {
                u32 A = (~dist) & 0xFFFFu;
                for (int ns = 16; ns <= 19; ++ns) ml16[dist * 30 + ns] = f_allow[ns * 65536 + A];
                if (version == SpecVersion::V3_1) {
                    // Sound superadditive split for unproved orders (ns = 28, 29) without touching ns = 0..27!
                    for (int ns = 28; ns <= 29; ++ns) {
                        int best = ml16[dist * 30 + ns];
                        for (int a = 1; a <= ns - 27; ++a) {
                            int sp = (int)ml16[dist * 30 + a] + (int)ml16[dist * 30 + (ns - a)];
                            if (sp > best) best = sp;
                        }
                        ml16[dist * 30 + ns] = (u16)best;
                    }
                }
            }
        }

        // Step B: Select B=16 or build B=18 via capped SOS + superadditive splits:
        if (choose_bits == 16) {
            minlen_tbl = std::move(ml16);
        } else if (choose_bits == 18) {
            constexpr int B = 18;
            constexpr size_t N = 1ULL << B;
            constexpr int M_EX = 9;
            minlen_tbl.assign(N * 30, 0);
            for (size_t d18 = 0; d18 < N; ++d18)
                minlen_tbl[d18 * 30 + 1] = (u16)firstblank64((u64)d18 << (64 - B));

            for (int k = 2; k < M_EX; ++k) {
                const int enum_cap = PROVEN_OGR_LB[k] + ((k <= 5) ? 20 : ((k == 6) ? 14 : ((k == 7) ? 9 : 6)));
                const int mid_sz   = 2 - (k & 1);
                const int half_d   = (k - mid_sz) / 2;
                const int half_d2  = half_d + mid_sz;
                auto sos_lim = [&](int d, u64 d0, int hm) -> int {
                    int rem = k - d;
                    int lim = rem ? (enum_cap - (int)minlen_tbl[(d0 >> (64 - B)) * 30 + rem]) : enum_cap;
                    if (d <= half_d) {
                        int a = half_d - d;
                        int t = (enum_cap - 1
                               - (a ? (int)minlen_tbl[(d0 >> (64 - B)) * 30 + a] : 0)
                               - (int)minlen_tbl[(d0 >> (64 - B)) * 30 + (a + mid_sz)]) / 2;
                        if (t < lim) lim = t;
                    } else if (d <= half_d2) {
                        int t = (enum_cap - 1) - hm - ((d < half_d2) ? firstblank64(d0) : 0);
                        if (t < lim) lim = t;
                    }
                    return lim;
                };
                int top_lim = sos_lim(1, 0ULL, 0);
                std::vector<std::vector<u16>> loc(nThreads, std::vector<u16>(N, 0xFFFFu));
                std::atomic<int> next_s1{1};
                std::vector<std::thread> pool;
                for (unsigned tid = 0; tid < nThreads; ++tid) {
                    pool.emplace_back([&, tid, k, enum_cap, half_d, top_lim]() {
                        u16* out = loc[tid].data();
                        struct ELev { u64 list[3], dist[3], comp[3]; int mark, limit; } levs[14];
                        for (;;) {
                            int s1 = next_s1.fetch_add(1);
                            if (s1 > top_lim) break;
                            std::memset(levs, 0, sizeof(levs));
                            levs[1].mark = s1;
                            if (s1 < 64) levs[2].list[0] = 1ULL << (64 - s1);
                            else if (s1 == 64) levs[2].list[0] = 1ULL;
                            else levs[2].list[1] = 1ULL << (128 - s1);
                            levs[2].dist[0] = levs[2].comp[0] = levs[2].list[0];
                            levs[2].dist[1] = levs[2].comp[1] = levs[2].list[1];
                            levs[2].mark = s1;
                            levs[2].limit = (k == 2) ? enum_cap : sos_lim(2, levs[2].dist[0], (half_d == 1) ? s1 : 0);
                            int d = 2; u64 c0 = levs[2].comp[0], nb = 1ULL;
                            do {
                                ELev* l = &levs[d]; int lim = l->limit, mk = l->mark;
                                for (;;) {
                                    if (c0 < ~1ULL) {
                                        int s = firstblank64(c0);
                                        if ((mk += s) > lim) break;
                                        int ss = 64 - s;
                                        l->list[2] = (l->list[2] >> s) | (l->list[1] << ss);
                                        l->list[1] = (l->list[1] >> s) | (l->list[0] << ss);
                                        l->list[0] = (l->list[0] >> s) | (nb << ss);
                                        l->comp[0] = (l->comp[0] << s) | (l->comp[1] >> ss);
                                        l->comp[1] = (l->comp[1] << s) | (l->comp[2] >> ss);
                                        l->comp[2] <<= s; c0 = l->comp[0]; nb = 0;
                                    } else {
                                        if ((mk += 64) > lim) break;
                                        bool a1 = (c0 == ~0ULL);
                                        l->comp[0] = l->comp[1]; l->comp[1] = l->comp[2]; l->comp[2] = 0; c0 = l->comp[0];
                                        l->list[2] = l->list[1]; l->list[1] = l->list[0]; l->list[0] = nb; nb = 0;
                                        if (a1) continue;
                                    }
                                    l->mark = mk;
                                    if (d == k) {
                                        u32 um = (u32)((l->dist[0] | l->list[0]) >> (64 - B));
                                        if ((u16)mk < out[um]) out[um] = (u16)mk;
                                        continue;
                                    }
                                    ELev* l2 = l + 1;
                                    for (int w = 0; w < 3; ++w) {
                                        u64 t = l->list[w]; l2->list[w] = t;
                                        t |= l->dist[w]; l2->dist[w] = t; l2->comp[w] = l->comp[w] | t;
                                    }
                                    c0 = l2->comp[0]; nb = 1ULL; ++d; l = l2;
                                    lim = l->limit = (d == k) ? enum_cap : sos_lim(d, l->dist[0], (d > half_d) ? levs[half_d].mark : 0);
                                    l->mark = mk;
                                }
                                --d; if (d >= 2) { c0 = levs[d].comp[0]; nb = 0; }
                            } while (d >= 2);
                        }
                    });
                }
                for (auto& th : pool) th.join();
                std::vector<u16> dp(N, 0xFFFFu);
                for (unsigned t = 0; t < nThreads; ++t)
                    for (size_t m = 0; m < N; ++m) if (loc[t][m] < dp[m]) dp[m] = loc[t][m];
                for (int bit = 0; bit < B; ++bit) {
                    size_t step = 1ULL << bit;
                    for (size_t blk = 0; blk < N; blk += (step << 1))
                        for (size_t i = blk; i < blk + step; ++i)
                            if (dp[i] < dp[i | step]) dp[i | step] = dp[i];
                }
                // Capped SOS is exact within `enum_cap`; misses are proven >= `enum_cap + 1`
                // and receive admissible lower bounds `max(enum_cap+1, ml16, split, greedy)`.
                for (u32 d18 = 0; d18 < (u32)N; ++d18) {
                    u16 v = dp[(~d18) & ((u32)N - 1u)];
                    if (v != 0xFFFFu) {
                        minlen_tbl[(size_t)d18 * 30 + k] = v;
                    } else {
                        int lb = std::max<int>(enum_cap + 1, ml16[(d18 >> 2) * 30 + k]);
                        for (int a = 1; a <= k / 2; ++a) {
                            int sp = minlen_tbl[(size_t)d18 * 30 + a] + minlen_tbl[(size_t)d18 * 30 + (k - a)];
                            if (sp > lb) lb = sp;
                        }
                        int gsum = 0, d = 1, rem = k;
                        u32 msk = 1u << (B - 1), ds = d18;
                        while (rem > 0) {
                            if (d > B || (ds & msk) == 0) { gsum += d; --rem; }
                            if (d <= B) ds <<= 1;
                            ++d;
                        }
                        if (gsum > lb) lb = gsum;
                        minlen_tbl[(size_t)d18 * 30 + k] = (u16)lb;
                    }
                }
            }

            for (size_t d18 = 0; d18 < N; ++d18) {
                u16* row = &minlen_tbl[d18 * 30];
                const u16* r16 = &ml16[(d18 >> 2) * 30];
                for (int ns = M_EX; ns < 30; ++ns) {
                    int best = r16[ns];
                    for (int a = 1; a <= std::min(ns / 2, M_EX - 1); ++a) {
                        int sp = row[a] + row[ns - a];
                        if (sp > best) best = sp;
                    }
                    int min_l = 0, d = 1, rem = ns;
                    u32 msk = 1u << (B - 1), ds = (u32)d18;
                    while (rem > 0) {
                        if (d > B || (ds & msk) == 0) { min_l += d; --rem; }
                        if (d <= B) ds <<= 1;
                        ++d;
                    }
                    if (min_l > best) best = min_l;
                    row[ns] = (u16)best;
                }
            }
        } else {
            fprintf(stderr, "Unsupported choose_bits=%d (expected 16 or 18)\n", choose_bits);
            std::abort();
        }

        // Step C: Build per-order `pchoose_u16` and lossless 16-col `pchoose_u8_16`:
        std::memset(base_limit, 0, sizeof(base_limit));
        for (int nMarks = 0; nMarks < 32; ++nMarks) {
            pchoose_u16[nMarks].clear();
            pchoose_u8_16[nMarks].clear();
        }
        const int max_m = max_supported_marks();
        for (int nMarks = MIN_CANON_MARKS; nMarks <= max_m; ++nMarks) {
            build_order_pchoose(nMarks, DEFAULT_TARGET_LEN[nMarks - 1], nThreads);
        }

        // Step D: Build WT Pack LUTs & Certified `wt_minlen[4][32]`!
        for (int i = 0; i < 256; ++i) {
            u32 s = 0, c = 0;
            for (int d = 1; d <= 8; ++d) if ((i & (1 << (8 - d))) == 0) { s += (9 - d); ++c; }
            et_pack8[i] = (u16)((c << 8) | s);
        }
        for (int i = 0; i < 65536; ++i) {
            u32 s = 0, c = 0;
            for (int d = 1; d <= 16; ++d) if ((i & (1 << (16 - d))) == 0) { s += (17 - d); ++c; }
            et_pack16[i] = (c << 16) | s;
        }

        for (int wi = 0; wi < 4; ++wi) {
            for (int m = 0; m < 32; ++m) {
                wt_minlen[wi][m].assign(WT_MAXC[wi] + 1, 0);
                wt_cut[wi][m] = 0;
            }
        }

        if (can_share) {
            for (int wi = 0; wi < 4; ++wi) {
                for (int m = 0; m < 32; ++m) {
                    wt_minlen[wi][m] = share_wt_from->wt_minlen[wi][m];
                    wt_cut[wi][m]    = share_wt_from->wt_cut[wi][m];
                }
            }
        } else {
            std::atomic<int> next_wt_job{0};
            std::vector<std::thread> pool;
            for (unsigned tid = 0; tid < nThreads; ++tid) {
                pool.emplace_back([&]() {
                    for (;;) {
                        int job = next_wt_job.fetch_add(1);
                        if (job >= 27 * 4) break;
                        int m  = 2 + (job >> 2);
                        int wi = job & 3;
                        int n  = m + 1;
                        int W  = WT_WINDOWS[wi], maxC = WT_MAXC[wi];
                        std::vector<s64> p_vals(WT_SATURATION_CAP + 1);
                        int wy[32] = {};
                        for (int R = 0; R <= WT_SATURATION_CAP; ++R)
                            p_vals[R] = detail::solve_wt_lconvex_certified(n, R, W, dts_sum, lb_segs, wy);
                        int R_cur = WT_SATURATION_CAP, cut = maxC + 1;
                        for (int C = 0; C <= maxC; ++C) {
                            while (R_cur > 0 && p_vals[R_cur - 1] <= C) --R_cur;
                            wt_minlen[wi][m][C] = (u16)R_cur;
                            if (R_cur <= lb_segs[m] && cut == maxC + 1) cut = C;
                        }
                        wt_cut[wi][m] = (u32)cut;
                    }
                });
            }
            for (auto& th : pool) th.join();

            if (version == SpecVersion::V3_1) {
                detail::upgrade_wt_v31_ranks_7_to_14(choose16.data(), dts_sum, wt_minlen, wt_cut, nThreads);
            }
        }

        // Step E: Compute deterministic IEEE 802.3 CRC-32 checksums!
        u32 wt_crc_27 = 0, wt_crc_28 = 0;
        for (int wi = 0; wi < 4; ++wi) {
            for (int m = 2; m <= 27; ++m)
                wt_crc_27 = crc32_u16_le(wt_minlen[wi][m].data(), wt_minlen[wi][m].size(), wt_crc_27);
            for (int m = 2; m <= 28; ++m)
                wt_crc_28 = crc32_u16_le(wt_minlen[wi][m].data(), wt_minlen[wi][m].size(), wt_crc_28);
        }
        crc32_wt_minlen_2_27 = wt_crc_27;
        crc32_wt_minlen      = wt_crc_28;
        crc32_minlen_tbl     = crc32_u16_le(minlen_tbl.data(), minlen_tbl.size());
        crc32_pchoose_28     = crc32_u16_le(pchoose_u16[28].data(), pchoose_u16[28].size());
        crc32_pchoose_29     = crc32_u16_le(pchoose_u16[29].data(), pchoose_u16[29].size());
        crc32_u8_29          = crc32_bytes(pchoose_u8_16[29].data(), pchoose_u8_16[29].size());
        crc32_pchoose_30     = pchoose_u16[30].empty() ? 0u : crc32_u16_le(pchoose_u16[30].data(), pchoose_u16[30].size());
        crc32_u8_30          = pchoose_u8_16[30].empty() ? 0u : crc32_bytes(pchoose_u8_16[30].data(), pchoose_u8_16[30].size());
        initialized          = true;
        if (!verify_frozen_crcs()) {
            fprintf(stderr, "FATAL: CanonicalSpecTables::init() failed verify_frozen_crcs()!\n");
            initialized = false;
            std::abort();
        }
    }

    // Recomputes all checksums from live table memory and verifies exact match
    // against the frozen specification constants (`V3_1` or `V3_0`).
    inline bool verify_frozen_crcs() const;
    inline u32  protocol_spec_crc32() const;

    inline int minlen(u64 d0, int ns) const {
        if (ns <= 0) return 0;
        size_t idx = (size_t)(d0 >> (64 - choose_bits));
        return (int)minlen_tbl[idx * 30 + ns];
    }

    inline int limit_at(int nMarks, u64 d0, int d) const {
        size_t idx = (size_t)(d0 >> (64 - choose_bits));
        int nsegs = nMarks - 1;
        int d_start = nsegs - 15;
        if (d >= std::max(1, d_start)) {
            return (int)base_limit[nMarks][d] - (int)pchoose_u8_16[nMarks][(idx << 4) + (d - d_start)];
        }
        return (int)pchoose_u16[nMarks][(idx << 5) + d];
    }
};

// ============================================================================
// 4. Canonical Input, State & Solution Witness Validation Contracts
// ============================================================================

// Validates a caller-supplied workunit stub BEFORE addition, indexing, or replay.
static inline StubStatus validate_stub(
    const CanonicalSpecTables& spec,
    int nMarks,
    const std::vector<int>& stub_diffs,
    bool allow_custom_order = false)
{
    if (!spec.initialized || (spec.choose_bits != 16 && spec.choose_bits != 18))
        return StubStatus::InvalidTables;
    int min_m = allow_custom_order ? 4 : MIN_CANON_MARKS;
    int max_m = spec.max_supported_marks();
    if (nMarks < min_m || nMarks > max_m ||
        spec.pchoose_u16[nMarks].empty() || spec.pchoose_u8_16[nMarks].empty())
        return StubStatus::InvalidOrder;

    const int M = nMarks - 1;
    const int T = spec.target_len[nMarks];
    if (T < spec.lb_segs[M] || T > MAX_SUPPORTED_TARGET_LEN)
        return StubStatus::InvalidTargetLength;
    if (stub_diffs.size() > (size_t)M)
        return StubStatus::StubTooLong;

    int mark = 0;
    for (int s : stub_diffs) {
        if (s <= 0) return StubStatus::NonPositiveGap;
        if (s > T - mark) return StubStatus::SpanOverflow;
        mark += s;
    }
    return StubStatus::Ok;
}

// Independently verifies that `marks[0..nMarks-1]` is a strictly increasing,
// collision-free canonical Golomb ruler (`m_p + m_q <= m_M - 1`) of length <= `max_len`.
static inline bool verify_canonical_golomb_marks(
    const int* marks,
    int nMarks,
    int max_len)
{
    if (!marks || nMarks < 4 || nMarks > 31 || max_len <= 0 || max_len > MAX_SUPPORTED_TARGET_LEN)
        return false;
    const int M = nMarks - 1;
    if (marks[0] != 0 || marks[M] > max_len) return false;

    bool seen[MAX_SUPPORTED_TARGET_LEN + 1] = {};
    for (int i = 1; i <= M; ++i) {
        if (marks[i] <= marks[i - 1]) return false;
        for (int j = 0; j < i; ++j) {
            int d = marks[i] - marks[j];
            if (d <= 0 || d > max_len || seen[d]) return false;
            seen[d] = true;
        }
    }
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    return (marks[half_depth] + marks[half_depth2] <= marks[M] - 1);
}

static inline u64 mask_ones_above_in_word(int cap, int w) {
    int lo = w * 64;
    if (cap <= lo) return ~0ULL;
    if (cap >= lo + 64) return 0ULL;
    return ~0ULL >> (cap - lo);
}

static inline int firstblank_W(const u64* bmap, int n_words) {
    for (int w = 0; w < n_words; ++w)
        if (bmap[w] != ~0ULL) return (w << 6) + firstblank64(bmap[w]);
    return (n_words << 6) + 1;
}

static inline int firstblank_320(const u64 bmap[5]) {
    return firstblank_W(bmap, 5);
}

static inline int prev_avail_W(const u64* comp, int u, int W_bmap) {
    if (u <= 0) return 0;
    if (u > W_bmap) u = W_bmap;
    int w = (u - 1) >> 6, b = (u - 1) & 63;
    u64 zw = (~comp[w]) & (~0ULL << (63 - b));
    if (zw) return (w << 6) + (64 - ctz64(zw));
    for (int ww = w - 1; ww >= 0; --ww) {
        u64 z = ~comp[ww];
        if (z) return (ww << 6) + (64 - ctz64(z));
    }
    return 0;
}

static inline int prev_avail_320(const u64 comp[5], int u) {
    return prev_avail_W(comp, u, 320);
}

// Verifies the full Canonical State Contract at child depth `next_d`:
//   - `marks[0..next_d-1]` has `marks[0] == 0`, strictly positive gaps, `marks[next_d-1] == mark < L_max`,
//     and pairwise distinct differences.
//   - `2 <= next_d <= M`, `half_mark` and `half2_mark` match `marks[p]` / `marks[q]`.
//   - `nd[0..n_words-1]` and `nc[0..n_words-1]` match the exact mathematical definition
//     across `[1 .. min(W_bmap, r_max)]` (and across `[1 .. W_bmap]` for full-width states).
static inline StubStatus validate_canonical_state_contract(
    const CanonicalSpecTables& spec,
    int nMarks,
    int next_d,
    const int* placed_marks, // array of `next_d` marks: m_0 = 0 < m_1 < ... < m_{next_d-1} = mark
    int mark,
    int half_mark,
    int half2_mark,
    const u64* nd,
    const u64* nc,
    int fb_nc,
    bool allow_custom_order = false)
{
    if (!spec.is_valid_order(nMarks, allow_custom_order)) return StubStatus::InvalidTables;
    const int M = nMarks - 1;
    const int T = spec.target_len[nMarks];
    if (!placed_marks || next_d < 2 || next_d > M) return StubStatus::InvalidStateContract;
    if (placed_marks[0] != 0 || placed_marks[next_d - 1] != mark || mark <= 0 || mark >= T)
        return StubStatus::InvalidStateContract;

    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    const int exp_hm  = (next_d > half_depth)  ? placed_marks[half_depth]  : 0;
    const int exp_hm2 = (next_d > half_depth2) ? placed_marks[half_depth2] : 0;
    if (half_mark != exp_hm || half2_mark != exp_hm2) return StubStatus::InvalidStateContract;

    bool seen[MAX_SUPPORTED_TARGET_LEN + 1] = {};
    for (int b = 1; b < next_d; ++b) {
        if (placed_marks[b] <= placed_marks[b - 1]) return StubStatus::NonPositiveGap;
        for (int a = 0; a < b; ++a) {
            int d = placed_marks[b] - placed_marks[a];
            if (d <= 0 || d > T || seen[d]) return StubStatus::InvalidStateContract;
            seen[d] = true;
        }
    }

    const int W_bmap  = canon_bitmap_bits_for_len(T);
    const int n_words = W_bmap >> 6;
    u64 exp_nd[MAX_CANON_WORDS] = {};
    u64 exp_nc[MAX_CANON_WORDS] = {};
    auto set_b = [&](u64* arr, int bit1) {
        if (bit1 >= 1 && bit1 <= W_bmap)
            arr[(bit1 - 1) >> 6] |= (1ULL << (63 - ((bit1 - 1) & 63)));
    };
    for (int d = 1; d <= T; ++d) {
        if (!seen[d]) continue;
        set_b(exp_nd, d);
        for (int c = 0; c < next_d; ++c) {
            int r = placed_marks[c] + d - mark;
            if (r >= 1) set_b(exp_nc, r);
        }
    }
    const int check_hi = std::min(W_bmap, T - mark);
    for (int w = 0; w < n_words; ++w) {
        u64 active_m = ~mask_ones_above_in_word(check_hi, w);
        if (((nd[w] ^ exp_nd[w]) & active_m) != 0ULL) return StubStatus::InvalidStateContract;
        if (((nc[w] ^ exp_nc[w]) & active_m) != 0ULL) return StubStatus::InvalidStateContract;
    }
    if (fb_nc != firstblank_W(nc, n_words)) return StubStatus::InvalidStateContract;
    return StubStatus::Ok;
}

// ============================================================================
// 5. Canonical Per-Node Child-Limit & Pruning Specification (CPU == GPU!)
// ============================================================================

static inline int compute_canonical_child_limit(
    const CanonicalSpecTables& spec,
    int nMarks,
    int next_d,         // child depth in 2 .. M (after placing `mark` at `depth = next_d - 1`)
    int mark,           // m_{next_d - 1}
    int half_mark,      // m_p (valid once next_d > half_depth)
    int half2_mark,     // m_q (valid once next_d > half_depth2)
    const u64* nd,      // child DIST[0..n_words-1] (`n_words = canon_bitmap_bits_for_len(L_max) / 64`)
    const u64* nc,      // child COMP[0..n_words-1] = (parent COMP << s) | child DIST
    int fb_nc)          // firstblank_W(nc, n_words)
{
    const int M = nMarks - 1;
    if (!spec.initialized || nMarks < 4 || nMarks > 30 || spec.pchoose_u16[nMarks].empty()) return 0;
    const int max_len = spec.target_len[nMarks];
    if (next_d < 2 || next_d > M || mark <= 0 || mark >= max_len || fb_nc < 1) return 0;

    const int W_bmap      = canon_bitmap_bits_for_len(max_len);
    const int n_words     = W_bmap >> 6;
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    const int cur_d       = next_d - 1;
    const int rem_segs    = M - next_d;       // 0 .. M - 2
    const int k           = rem_segs + 1;     // remaining marks to place: 1 .. M - 1
    const int r_max       = max_len - mark;

    // Rule (a): PostMark self-tightening on newly updated `nd[0]`!
    if (cur_d >= 1 && mark > spec.limit_at(nMarks, nd[0], cur_d)) return 0;

    // Base `pchoose` limit + midpoint tie-breaker for `next_d`:
    int next_limit = (rem_segs == 0) ? max_len : spec.limit_at(nMarks, nd[0], next_d);
    if (next_d > half_depth && next_d <= half_depth2) {
        int temp = (max_len - 1) - half_mark;
        if (next_d < half_depth2) temp -= firstblank32_top(nd[0]); // Exact 1..33 sentinel (CPU == GPU!)
        if (temp < next_limit) next_limit = temp;
    }

    // Rule (b): ExactRem1 when `rem_segs == 1` (`k == 2`):
    const int d1_fb = firstblank_W(nd, n_words);
    if (rem_segs == 1) {
        int ex1 = max_len - d1_fb;
        if (ex1 < next_limit) next_limit = ex1;
    }

    // Rule (c): Lookahead1 gate BEFORE touching multi-word COMP/WT!
    if (mark + fb_nc > next_limit) return 0;

    // Rule (d): Active-Span (`r_max <= W_bmap`) `hk`, Canonical Mirror Floor, `hk` Tail-Trim & `K-th Zero-Slot`!
    int hk = r_max;
    const bool post_mid = (next_d > half_depth2);
    if (r_max >= 1 && r_max <= W_bmap) {
        hk = prev_avail_W(nc, r_max, W_bmap);
        int L_k = (k == 1) ? fb_nc : std::max(d1_fb, spec.minlen(nd[0], k));
        int min_hk = post_mid ? std::max(L_k, half_mark + half2_mark + 1 - mark) : L_k;
        if (hk < min_hk) return 0;

        int eff_max = mark + hk;
        if (k == 1) {
            if (eff_max < next_limit) next_limit = eff_max;
        } else {
            // Note: At k == 2, replacing `spec.minlen(nd[0], 1)` with exact `d1_fb` is tighter
            // whenever `d1_fb > choose_bits + 1` and `hk < r_max`, and is recorded as a v3.2
            // candidate (kept unchanged in v3.1.x to preserve bit-exact node consensus).
            int trim_outer = eff_max - spec.minlen(nd[0], k - 1);
            if (trim_outer < next_limit) next_limit = trim_outer;
            if (next_d > half_depth && next_d <= half_depth2) {
                int tmp = eff_max - 1 - half_mark - ((next_d < half_depth2) ? d1_fb : 0);
                if (tmp < next_limit) next_limit = tmp;
            } else if (next_d <= half_depth) {
                int tmp = (eff_max - 1
                         - spec.minlen(nd[0], half_depth - next_d)
                         - spec.minlen(nd[0], half_depth2 - next_d)) / 2;
                if (tmp < next_limit) next_limit = tmp;
            }
        }
        if (mark + fb_nc > next_limit) return 0;

        // K-th Zero-Slot from `hk` downwards across `[1 .. hk]`:
        int rem_q = k;
        int w_top = (hk - 1) >> 6;
        int r_kth = 0;
        for (int w = w_top; w >= 0; --w) {
            u64 zw = (~nc[w]) & (~mask_ones_above_in_word(hk, w));
            int pc = popcnt64(zw);
            if (rem_q <= pc) {
                int bit = nth_set_bit_lsb64(zw, rem_q);
                r_kth = (w << 6) + (64 - bit);
                rem_q = 0;
                break;
            }
            rem_q -= pc;
        }
        if (rem_q > 0) return 0;
        if (mark + r_kth < next_limit) {
            next_limit = mark + r_kth;
            if (mark + fb_nc > next_limit) return 0;
        }
    }

    // Rule (e): Joint `(COMP, DIST)` WT Bound (`W = 65, 97, 129, 161`) for `k >= 7`!
    // (Note: Optional runtime variants such as `reserve_one` on floating `k-1` or
    //  two-anchor lifts are deliberately NOT part of the canonical per-node rule.)
    if (k >= CANON_MIN_WT_K) {
        const int eff_hk = (r_max <= W_bmap) ? hk : W_bmap;
        const int interior = (k * (k - 1)) >> 1;
        auto cap_c = [](u32 raw, u32 cnt, int mp) -> u32 {
            if ((int)cnt <= mp) return raw;
            u32 drop = cnt - (u32)mp;
            u32 md = (drop * (drop + 1u)) >> 1;
            return (raw > md) ? (raw - md) : 0u;
        };
        auto wt_lookup = [&](int wi, int m, u32 C) -> int {
            return (C < spec.wt_cut[wi][m]) ? (int)spec.wt_minlen[wi][m][C] : spec.lb_segs[m];
        };

        u64 d0 = nd[0] | mask_ones_above_in_word(eff_hk, 0);
        u32 p0 = spec.et_pack16[d0 >> 48], p1 = spec.et_pack16[(d0 >> 32) & 0xFFFFu];
        u32 p2 = spec.et_pack16[(d0 >> 16) & 0xFFFFu], p3 = spec.et_pack16[d0 & 0xFFFFu];
        u32 c0 = p0 >> 16, c1 = p1 >> 16, c2 = p2 >> 16, c3 = p3 >> 16;
        u32 cnt4 = c0 + c1 + c2 + c3;
        u32 raw65 = ((p0 + p1 + p2 + p3) & 0xFFFFu) + 16u * (3u * c0 + 2u * c1 + c2);

        int z64 = (r_max <= W_bmap) ? popcnt64((~nc[0]) & (~mask_ones_above_in_word(eff_hk, 0))) : 64;
        int et_k   = wt_lookup(0, k,     cap_c(raw65, cnt4, interior + std::min(k, z64)));
        if (et_k > hk) return 0;
        int et_km1 = wt_lookup(0, k - 1, cap_c(raw65, cnt4, interior));
        if (mark + hk - et_km1 < next_limit) {
            next_limit = mark + hk - et_km1;
            if (mark + fb_nc > next_limit) return 0;
        }

        if (eff_hk >= 65) {
            u64 d1 = nd[1] | mask_ones_above_in_word(eff_hk, 1);
            u32 p4 = spec.et_pack16[d1 >> 48], p5 = spec.et_pack16[(d1 >> 32) & 0xFFFFu];
            u32 c4 = p4 >> 16, c5 = p5 >> 16;
            u32 cnt6 = cnt4 + c4 + c5;
            u32 raw97 = raw65 + 32u * cnt4 + ((p4 + p5) & 0xFFFFu) + 16u * c4;
            int z96 = (r_max <= W_bmap)
                    ? (z64 + popcnt64((~nc[1]) & 0xFFFFFFFF00000000ULL & (~mask_ones_above_in_word(eff_hk, 1))))
                    : 96;
            int rk1 = wt_lookup(1, k, cap_c(raw97, cnt6, interior + std::min(k, z96)));
            if (rk1 > hk) return 0;
            int rm1 = wt_lookup(1, k - 1, cap_c(raw97, cnt6, interior));
            if (rm1 > et_km1) {
                et_km1 = rm1;
                if (mark + hk - et_km1 < next_limit) {
                    next_limit = mark + hk - et_km1;
                    if (mark + fb_nc > next_limit) return 0;
                }
            }

            if (k >= 8 && eff_hk >= 97) {
                u32 p6 = spec.et_pack16[(d1 >> 16) & 0xFFFFu], p7 = spec.et_pack16[d1 & 0xFFFFu];
                u32 c6 = p6 >> 16, c7 = p7 >> 16;
                u32 cnt8 = cnt6 + c6 + c7;
                u32 raw129 = raw97 + 32u * cnt6 + ((p6 + p7) & 0xFFFFu) + 16u * c6;
                int z128 = (r_max <= W_bmap)
                         ? (z64 + popcnt64((~nc[1]) & (~mask_ones_above_in_word(eff_hk, 1))))
                         : 128;
                int rk2 = wt_lookup(2, k, cap_c(raw129, cnt8, interior + std::min(k, z128)));
                if (rk2 > hk) return 0;
                int rm2 = wt_lookup(2, k - 1, cap_c(raw129, cnt8, interior));
                if (rm2 > et_km1) {
                    et_km1 = rm2;
                    if (mark + hk - et_km1 < next_limit) {
                        next_limit = mark + hk - et_km1;
                        if (mark + fb_nc > next_limit) return 0;
                    }
                }

                if (k >= 10 && eff_hk >= 129) {
                    u64 d2 = nd[2] | mask_ones_above_in_word(eff_hk, 2);
                    u32 p8 = spec.et_pack16[d2 >> 48], p9 = spec.et_pack16[(d2 >> 32) & 0xFFFFu];
                    u32 c8 = p8 >> 16, c9 = p9 >> 16;
                    u32 cnt10 = cnt8 + c8 + c9;
                    u32 raw161 = raw129 + 32u * cnt8 + ((p8 + p9) & 0xFFFFu) + 16u * c8;
                    int z160 = (r_max <= W_bmap)
                             ? (z128 + popcnt64((~nc[2]) & 0xFFFFFFFF00000000ULL & (~mask_ones_above_in_word(eff_hk, 2))))
                             : 160;
                    int rk3 = wt_lookup(3, k, cap_c(raw161, cnt10, interior + std::min(k, z160)));
                    if (rk3 > hk) return 0;
                    int rm3 = wt_lookup(3, k - 1, cap_c(raw161, cnt10, interior));
                    if (rm3 > et_km1) {
                        et_km1 = rm3;
                        if (mark + hk - et_km1 < next_limit) {
                            next_limit = mark + hk - et_km1;
                            if (mark + fb_nc > next_limit) return 0;
                        }
                    }
                }
            }
        }
    }

    return next_limit;
}

// ============================================================================
// 6. Optional Stage-1/2 Frontier Pre-Filter (Once-at-Split Server/Dispatcher)
// ============================================================================

static inline bool passes_optional_frontier_filter(
    const CanonicalSpecTables& spec,
    int nMarks, int next_d, int mark, int half_mark, int half2_mark,
    const u64* nd, const u64* nc, int& inout_limit)
{
    (void)half_mark; (void)half2_mark;
    if (!spec.initialized || nMarks < 4 || nMarks > 30 || spec.pchoose_u16[nMarks].empty()) return false;
    const int M = nMarks - 1;
    const int max_len = spec.target_len[nMarks];
    const int W_bmap  = canon_bitmap_bits_for_len(max_len);
    const int n_words = W_bmap >> 6;
    const int k = M - next_d + 1;
    const int r_max = max_len - mark;
    if (r_max <= 0 || r_max > W_bmap || k < 3) return true;

    const int fb = firstblank_W(nc, n_words);
    const int hk = prev_avail_W(nc, r_max, W_bmap);
    if (hk == 0 || fb > hk) return false;

    const int flt_cap = std::max(0, hk - fb);
    u64 d_anc[MAX_CANON_WORDS] = {};
    for (int w = 0; w < n_words; ++w)
        d_anc[w] = (nd[w] | (mask_ones_above_in_word(flt_cap, w) & nc[w])) | mask_ones_above_in_word(hk, w);

    // 1. Ma & Yi Joint (COMP, DIST) Mod-2 Parity Obstruction:
    constexpr u64 EVEN_M = 0x5555555555555555ULL, ODD_M = 0xAAAAAAAAAAAAAAAAULL;
    int z_ev = 0, z_od = 0, f_ev = 0, f_od = 0;
    int nw = (hk + 63) >> 6;
    for (int w = 0; w < nw; ++w) {
        u64 valid = ~mask_ones_above_in_word(hk, w);
        z_ev += popcnt64((~nc[w]) & valid & EVEN_M);
        z_od += popcnt64((~nc[w]) & valid & ODD_M);
        f_ev += popcnt64((~d_anc[w]) & valid & EVEN_M);
        f_od += popcnt64((~d_anc[w]) & valid & ODD_M);
    }
    int n = k + 1, tot_req = (n * (n - 1)) >> 1;
    if (f_ev + f_od < tot_req) return false;
    int e_lo = std::max(1, n - z_od), e_hi = std::min(n, 1 + z_ev);
    if (e_lo > e_hi) return false;
    bool par_ok = false;
    for (int e = e_lo; e <= e_hi; ++e) {
        int o = n - e;
        if (((e * (e - 1)) >> 1) + ((o * (o - 1)) >> 1) <= f_ev && e * o <= f_od) { par_ok = true; break; }
    }
    if (!par_ok) return false;

    // 2. Ma & Yi Localized q-Step Small-Difference Sum (q = 2, 3, 4):
    const int d1 = firstblank_W(nd, n_words);
    if (k >= 5) {
        int max_q = std::min(4, k - 1), q_cur = 2, mq_cur = 2 * k - 1;
        int cum_cnt = 0, cum_dsum = 0;
        for (int w = 0; w < nw && q_cur <= max_q; ++w) {
            u64 dw = d_anc[w];
            for (int sub = 0; sub < 4 && q_cur <= max_q; ++sub) {
                int j = w * 4 + sub;
                u32 m16 = (u32)((dw >> ((3 - sub) * 16)) & 0xFFFFu);
                u32 pk = spec.et_pack16[m16];
                int cj = (int)(pk >> 16), sj = (int)(pk & 0xFFFFu);
                while (q_cur <= max_q && cum_cnt + cj >= mq_cur) {
                    int rem = mq_cur - cum_cnt;
                    int sub_dsum = 0;
                    if (rem == cj) sub_dsum = cj * (16 * j + 17) - sj;
                    else if (rem > 0) {
                        u32 z16 = (~m16) & 0xFFFFu;
                        int drop = cj - rem;
                        u32 z_trim = z16;
                        for (int dd = 0; dd < drop; ++dd) z_trim &= (z_trim - 1u);
                        u32 p_keep = spec.et_pack16[(~z_trim) & 0xFFFFu];
                        sub_dsum = rem * (16 * j + 17) - (int)(p_keep & 0xFFFFu);
                    }
                    int rhs = ((q_cur * (q_cur + 1)) >> 1) * hk - 2 * ((q_cur + 1) * q_cur * (q_cur - 1) / 6) * d1;
                    if (cum_dsum + sub_dsum > rhs) return false;
                    ++q_cur;
                    mq_cur = q_cur * k - ((q_cur * (q_cur - 1)) >> 1);
                }
                cum_cnt += cj;
                cum_dsum += cj * (16 * j + 17) - sj;
            }
        }
        if (q_cur <= max_q && cum_cnt < mq_cur) return false;
    }

    // 3. Multi-Mark Backward Availability Envelope (`h_k .. h_1`):
    int midseg_sz = 2 - (M & 1);
    int half_depth = (M - midseg_sz) / 2;
    int half_depth2 = half_depth + midseg_sz;
    if (next_d > half_depth2) {
        int h[30]; h[k] = hk;
        int L2 = (k >= 3) ? std::max(2 * d1, spec.minlen(nd[0], 2)) : 0;
        for (int r = k - 1; r >= 1; --r) {
            int u = std::min(h[r + 1] - d1, hk - spec.minlen(nd[0], k - r));
            if (r + 2 <= k) u = std::min(u, h[r + 2] - L2);
            int hr = prev_avail_W(nc, u, W_bmap);
            int L_r = (r == 1) ? d1 : spec.minlen(nd[0], r);
            if (hr < L_r) return false;
            h[r] = hr;
        }
        if (mark + h[1] < inout_limit) inout_limit = mark + h[1];
        if (mark + fb > inout_limit) return false;
    }
    return true;
}

// ============================================================================
// 7. Frozen Checksums (`v3.1` Default + Superseded `v3.0` Reference) & Golden Vectors
// ============================================================================

static constexpr u32 EXPECTED_FLETCHER16_CHOOSE_DAT = 0x4328E149u;

// --- Superseded v3.0 Checksums (Retained for Legacy Reproducibility) ---
static constexpr u32 SUPERSEDED_V30_CRC32_WT_MINLEN      = 0x7F56390Au;
static constexpr u32 SUPERSEDED_V30_CRC32_B16_MINLEN     = 0x825C81F6u;
static constexpr u32 SUPERSEDED_V30_CRC32_B18_MINLEN     = 0x6E33EC75u;
static constexpr u32 RAW_OVERLAY_V30_CRC32_WT_2_28       = 0xCF3DE1E8u; // Overlay on v3.0 before fixing m=28 LB

// --- Frozen Canonical `v3.1` Checksums (Active Default Profile) ---
static constexpr u32 EXPECTED_V31_CRC32_WT_MINLEN_2_27   = 0x1AC43875u; // Active OGR-20..29 rows (matches 0xCF3DE1E8 on m=2..27!)
static constexpr u32 EXPECTED_V31_CRC32_WT_MINLEN        = 0x6D7F8764u; // Active OGR-20..30 rows (m=2..28, sound LB[28]=586)
static constexpr u32 EXPECTED_V31_CRC32_B16_MINLEN       = 0xE70CEC54u;
static constexpr u32 EXPECTED_V31_CRC32_B16_PCHOOSE_28   = 0x40C1C1A0u; // Unchanged from v3.0!
static constexpr u32 EXPECTED_V31_CRC32_B16_PCHOOSE_29   = 0x470D8BC1u; // Unchanged from v3.0!
static constexpr u32 EXPECTED_V31_CRC32_B16_U8_29        = 0xE12CC338u; // Unchanged from v3.0!
static constexpr u32 EXPECTED_V31_CRC32_B16_PCHOOSE_30   = 0xEFCA3A85u;
static constexpr u32 EXPECTED_V31_CRC32_B16_U8_30        = 0xFB2BB282u;

static constexpr u32 EXPECTED_V31_CRC32_B18_MINLEN       = 0xEF97BFB0u;
static constexpr u32 EXPECTED_V31_CRC32_B18_PCHOOSE_28   = 0xE8DC1F0Eu; // Unchanged from v3.0!
static constexpr u32 EXPECTED_V31_CRC32_B18_PCHOOSE_29   = 0x507C9DBDu; // Unchanged from v3.0!
static constexpr u32 EXPECTED_V31_CRC32_B18_U8_29        = 0xEC2A4F70u; // Unchanged from v3.0!
static constexpr u32 EXPECTED_V31_CRC32_B18_PCHOOSE_30   = 0xAB7B3002u;
static constexpr u32 EXPECTED_V31_CRC32_B18_U8_30        = 0x275BD4C2u;

// Combined Protocol Fingerprints (`crc32_bytes` over 6 little-endian u32 words
// `{version, choose_bits, wt, minlen, u8_29, u8_30}`):
static constexpr u32 EXPECTED_V31_B16_SPEC_CRC32         = 0x5700AEB3u;
static constexpr u32 EXPECTED_V31_B18_SPEC_CRC32         = 0x5981FC5Fu;

// --- Frozen CRC-32 of the remaining runtime tables (added with the table cache; they do not enter the protocol fingerprints) ---
// Taken from the output of init() (from the Fletcher-verified choose16 seed) and checked against a fresh rebuild by `ogr_tables verify`.
// They are what table_cache.h compares on every load: choose16 (section CRC-32), dts_sum (same for both profiles) and the pchoose tables of the
// orders that have no constant above (u16: orders 20..27, u8: orders 20..28), crc32_bytes over the little-endian table bytes.
static constexpr u32 EXPECTED_V31_CRC32_CHOOSE16         = 0xE9CBBE14u;
static constexpr u32 EXPECTED_V31_CRC32_DTS_SUM          = 0x8A7348D7u;
static constexpr u32 EXPECTED_V31_B16_PCHOOSE_U16_20_27[8] = {0x65D5FEC0u, 0x4C40DDF8u, 0x96F4FE56u, 0xBBA17BD5u, 0x7862D8A1u, 0x3E546DADu, 0xD3D9FF54u, 0x4AA75CA6u};
static constexpr u32 EXPECTED_V31_B16_PCHOOSE_U8_20_28[9]  = {0x1CE0E4E7u, 0xF881C218u, 0x84F7FAA6u, 0x6DF52E82u, 0xCAF98F38u, 0xDDC345B9u, 0xD6C8F7ADu, 0x67C0BDBAu, 0x3035D2DDu};
static constexpr u32 EXPECTED_V31_B18_PCHOOSE_U16_20_27[8] = {0x79007BF3u, 0x9A8B45A7u, 0x8A903B48u, 0x45D3F6ADu, 0x54D638CDu, 0x93BC1EA4u, 0x120F773Du, 0xC45416CFu};
static constexpr u32 EXPECTED_V31_B18_PCHOOSE_U8_20_28[9]  = {0xEF131B70u, 0x26A77716u, 0x7CDD6F82u, 0x7B52CA1Cu, 0x06FC23F0u, 0xB2322588u, 0x164F083Fu, 0x22AEC96Bu, 0x92416938u};

static inline u32 calc_protocol_spec_crc32(const CanonicalSpecTables& s) {
    u32 words[6] = {
        (u32)s.version,
        (u32)s.choose_bits,
        s.crc32_wt_minlen,
        s.crc32_minlen_tbl,
        s.crc32_u8_29,
        s.crc32_u8_30
    };
    u8 le_bytes[24];
    for (int i = 0; i < 6; ++i) {
        u32 v = words[i];
        le_bytes[4 * i + 0] = (u8)(v & 0xFFu);
        le_bytes[4 * i + 1] = (u8)((v >> 8) & 0xFFu);
        le_bytes[4 * i + 2] = (u8)((v >> 16) & 0xFFu);
        le_bytes[4 * i + 3] = (u8)((v >> 24) & 0xFFu);
    }
    return crc32_bytes(le_bytes, sizeof(le_bytes));
}

inline u32 CanonicalSpecTables::protocol_spec_crc32() const {
    return calc_protocol_spec_crc32(*this);
}

inline bool CanonicalSpecTables::verify_frozen_crcs() const {
    if (!initialized || choose16.size() != 65536u * 16u) return false;
    if (choose_bits != 16 && choose_bits != 18) return false;
    if (fletcher16_u16(choose16.data(), choose16.size()) != EXPECTED_FLETCHER16_CHOOSE_DAT) return false;

    // Verify derived metadata (`lb_segs`, `target_len`, `base_limit`, and `wt_cut`) in addition to CRCs (v3.1.2 guard):
    for (int s = 0; s < 32; ++s) {
        int exp_lb = (version == SpecVersion::V3_0) ? DEFAULT_TARGET_LEN[s] : PROVEN_OGR_LB[s];
        if (lb_segs[s] != exp_lb) return false;
    }

    const size_t N_rows = 1ULL << choose_bits;
    if (minlen_tbl.size() != N_rows * 30u) return false;

    const int max_m = max_supported_marks();
    for (int m = MIN_CANON_MARKS; m <= max_m; ++m) {
        if (target_len[m] != DEFAULT_TARGET_LEN[m - 1]) return false;
        if (pchoose_u16[m].size() != N_rows * 32u || pchoose_u8_16[m].size() != N_rows * 16u) return false;
        if (base_limit[m][0] != 0) return false;
        for (int d = 1; d <= m - 1; ++d)
            if (base_limit[m][d] != pchoose_u16[m][d]) return false;
        for (int d = m; d < 32; ++d)
            if (base_limit[m][d] != 0) return false;
    }

    for (int wi = 0; wi < 4; ++wi) {
        for (int r = 2; r <= 28; ++r) {
            if (wt_minlen[wi][r].size() != (size_t)WT_MAXC[wi] + 1u) return false;
            u32 exp_cut = (u32)WT_MAXC[wi] + 1u;
            for (int c = 0; c <= WT_MAXC[wi]; ++c) {
                if (wt_minlen[wi][r][c] <= lb_segs[r]) { exp_cut = (u32)c; break; }
            }
            if (wt_cut[wi][r] != exp_cut) return false;
        }
    }

    u32 wt27 = 0, wt28 = 0;
    for (int wi = 0; wi < 4; ++wi) {
        for (int m = 2; m <= 27; ++m)
            wt27 = crc32_u16_le(wt_minlen[wi][m].data(), wt_minlen[wi][m].size(), wt27);
        for (int m = 2; m <= 28; ++m)
            wt28 = crc32_u16_le(wt_minlen[wi][m].data(), wt_minlen[wi][m].size(), wt28);
    }
    u32 ml_crc = crc32_u16_le(minlen_tbl.data(), minlen_tbl.size());
    u32 p28    = crc32_u16_le(pchoose_u16[28].data(), pchoose_u16[28].size());
    u32 p29    = crc32_u16_le(pchoose_u16[29].data(), pchoose_u16[29].size());
    u32 u29    = crc32_bytes(pchoose_u8_16[29].data(), pchoose_u8_16[29].size());

    if (wt27 != crc32_wt_minlen_2_27 || wt28 != crc32_wt_minlen ||
        ml_crc != crc32_minlen_tbl || p28 != crc32_pchoose_28 ||
        p29 != crc32_pchoose_29 || u29 != crc32_u8_29)
        return false;

    if (version == SpecVersion::V3_0) {
        if (wt28 != SUPERSEDED_V30_CRC32_WT_MINLEN) return false;
        if (choose_bits == 16) {
            return ml_crc == SUPERSEDED_V30_CRC32_B16_MINLEN
                && p28    == EXPECTED_V31_CRC32_B16_PCHOOSE_28
                && p29    == EXPECTED_V31_CRC32_B16_PCHOOSE_29
                && u29    == EXPECTED_V31_CRC32_B16_U8_29;
        } else if (choose_bits == 18) {
            return ml_crc == SUPERSEDED_V30_CRC32_B18_MINLEN
                && p28    == EXPECTED_V31_CRC32_B18_PCHOOSE_28
                && p29    == EXPECTED_V31_CRC32_B18_PCHOOSE_29
                && u29    == EXPECTED_V31_CRC32_B18_U8_29;
        }
        return false;
    }

    if (version == SpecVersion::V3_1) {
        if (pchoose_u16[30].empty() || pchoose_u8_16[30].empty()) return false;
        u32 p30 = crc32_u16_le(pchoose_u16[30].data(), pchoose_u16[30].size());
        u32 u30 = crc32_bytes(pchoose_u8_16[30].data(), pchoose_u8_16[30].size());
        if (p30 != crc32_pchoose_30 || u30 != crc32_u8_30) return false;
        if (wt27 != EXPECTED_V31_CRC32_WT_MINLEN_2_27 || wt28 != EXPECTED_V31_CRC32_WT_MINLEN)
            return false;
        if (choose_bits == 16) {
            return ml_crc == EXPECTED_V31_CRC32_B16_MINLEN
                && p28    == EXPECTED_V31_CRC32_B16_PCHOOSE_28
                && p29    == EXPECTED_V31_CRC32_B16_PCHOOSE_29
                && u29    == EXPECTED_V31_CRC32_B16_U8_29
                && p30    == EXPECTED_V31_CRC32_B16_PCHOOSE_30
                && u30    == EXPECTED_V31_CRC32_B16_U8_30
                && protocol_spec_crc32() == EXPECTED_V31_B16_SPEC_CRC32;
        } else if (choose_bits == 18) {
            return ml_crc == EXPECTED_V31_CRC32_B18_MINLEN
                && p28    == EXPECTED_V31_CRC32_B18_PCHOOSE_28
                && p29    == EXPECTED_V31_CRC32_B18_PCHOOSE_29
                && u29    == EXPECTED_V31_CRC32_B18_U8_29
                && p30    == EXPECTED_V31_CRC32_B18_PCHOOSE_30
                && u30    == EXPECTED_V31_CRC32_B18_U8_30
                && protocol_spec_crc32() == EXPECTED_V31_B18_SPEC_CRC32;
        }
    }
    return false;
}

struct GoldenConsensusVector {
    int id;
    const char* name;
    int marks;
    int length;
    int diffs[20];
    u64 flege_nodes;
    u64 v30_b16_nodes;
    u64 v31_b16_nodes;
    u64 v31_b18_nodes;
    u64 expected_found;
    int expected_first_len;
};

// Core 20 Golden Consensus Vectors (OGR-25, OGR-27, OGR-28, OGR-29):
static constexpr GoldenConsensusVector GOLDEN_VECTORS_20[20] = {
    { 1, "OGR25-Opt480   (25/12-17-10-33-19-55-11)",          25,  7, {12,17,10,33,19,55,11},            2187466ULL,   735451ULL,   733423ULL,   726263ULL, 1ULL, 480},
    { 2, "OGR25-Compact7 (25/1-2-4-5-8-10-14)",               25,  7, {1,2,4,5,8,10,14},                39511128ULL,        0ULL,        0ULL,        0ULL, 0ULL,   0},
    { 3, "OGR25-MidNeg   (25/2-7-22-5-14-4-64-37)",           25,  8, {2,7,22,5,14,4,64,37},             3115098ULL,   838790ULL,   833797ULL,   828334ULL, 0ULL,   0},
    { 4, "OGR27-Opt553   (27/3-12-26-25-29-2-9-36)",          27,  8, {3,12,26,25,29,2,9,36},           29438829ULL,  7067538ULL,  7016790ULL,  6990713ULL, 1ULL, 553},
    { 5, "OGR27-Sparse   (27/8-47-19-11-2-4-1-9)",            27,  8, {8,47,19,11,2,4,1,9},              1536788ULL,    68204ULL,    65049ULL,    43835ULL, 0ULL,   0},
    { 6, "OGR27-Compact8 (27/1-2-4-5-8-10-14-21)",            27,  8, {1,2,4,5,8,10,14,21},             41563410ULL,        0ULL,        0ULL,        0ULL, 0ULL,   0},
    { 7, "OGR27-MidNeg   (27/5-12-11-8-16-10-44-30)",         27,  8, {5,12,11,8,16,10,44,30},         304508173ULL, 29209751ULL, 28806454ULL, 28784592ULL, 0ULL,   0},
    { 8, "OGR28-Opt585   (28/3-12-26-25-29-2-9-36-10)",       28,  9, {3,12,26,25,29,2,9,36,10},         8809792ULL,  1249471ULL,  1234455ULL,  1230823ULL, 1ULL, 585},
    { 9, "OGR28-Near585  (28/3-12-26-25-29-2-9-36-13)",       28,  9, {3,12,26,25,29,2,9,36,13},         4338500ULL,   695040ULL,   687775ULL,   686267ULL, 0ULL,   0},
    {10, "OGR28-Compact9 (28/1-2-4-5-8-10-14-21-28)",         28,  9, {1,2,4,5,8,10,14,21,28},           5020701ULL,        0ULL,        0ULL,        0ULL, 0ULL,   0},
    {11, "OGR28-MidNeg   (28/4-9-15-22-7-31-18-12-40)",       28,  9, {4,9,15,22,7,31,18,12,40},        34273430ULL,  3125991ULL,  3078831ULL,  3075871ULL, 0ULL,   0},
    {12, "OGR28-RootKill (28/1-2-4-5-8-10-14-21-28-33)",      28, 10, {1,2,4,5,8,10,14,21,28,33},         318807ULL,        0ULL,        0ULL,        0ULL, 0ULL,   0},
    {13, "OGR29-Sing623A (29/7-4-20-12-10-47-21-23-6-52)",    29, 10, {7,4,20,12,10,47,21,23,6,52},       697142ULL,    73607ULL,    72272ULL,    72271ULL, 1ULL, 623},
    {14, "OGR29-Sing623B (29/7-4-20-12-10-47-21-23-6-52-18)", 29, 11, {7,4,20,12,10,47,21,23,6,52,18},     29000ULL,     3005ULL,     2946ULL,     2946ULL, 1ULL, 623},
    {15, "OGR29-NearSingA(29/7-4-20-12-10-47-21-23-6-55)",    29, 10, {7,4,20,12,10,47,21,23,6,55},       602762ULL,    62393ULL,    61017ULL,    61017ULL, 0ULL,   0},
    {16, "OGR29-NearSingB(29/7-4-20-12-10-47-21-23-6-56)",    29, 10, {7,4,20,12,10,47,21,23,6,56},       376540ULL,    39019ULL,    38387ULL,    38386ULL, 0ULL,   0},
    {17, "OGR29-SmallD9  (29/1-2-4-5-8-10-14-21-28)",         29,  9, {1,2,4,5,8,10,14,21,28},          15513205ULL,        0ULL,        0ULL,        0ULL, 0ULL,   0},
    {18, "OGR29-RootKill (29/1-2-4-5-8-10-14-21-28-33)",      29, 10, {1,2,4,5,8,10,14,21,28,33},         955787ULL,        0ULL,        0ULL,        0ULL, 0ULL,   0},
    {19, "OGR29-MidSpread(29/3-12-26-25-29-2-9-36-10-18)",    29, 10, {3,12,26,25,29,2,9,36,10,18},      1325243ULL,    98176ULL,    97176ULL,    97102ULL, 0ULL,   0},
    {20, "OGR29-DeepHeavy(29/4-9-15-22-7-31-18-12-40-25)",    29, 10, {4,9,15,22,7,31,18,12,40,25},      4814806ULL,   315042ULL,   310168ULL,   310151ULL, 0ULL,   0}
};

// OGR-30 (`L_max = 680`, `W_bmap = 384` bits == `512b` SubWarp-16!) Boundary & Consensus Vectors
// (Includes the exact reproducers that diverged `1313 vs 1312` and `3 vs 2` at width 320!):
static constexpr GoldenConsensusVector GOLDEN_VECTORS_OGR30[4] = {
    {21, "OGR30-Audit13  (30/12-20-7-10-33-3-15-47-19-40-1-4-75)",               30, 13, {12,20,7,10,33,3,15,47,19,40,1,4,75},                  20517ULL, 0ULL,     1302ULL,     1302ULL, 1ULL, 680},
    {22, "OGR30-Audit19  (30/12-20-7-10-33-3-15-47-19-40-1-4-75-24-34-55-57-30-8)",30,19,{12,20,7,10,33,3,15,47,19,40,1,4,75,24,34,55,57,30,8},     4ULL, 0ULL,        2ULL,        2ULL, 0ULL,   0},
    {23, "OGR30-Sing680  (30/12-20-7-10-33-3-15-47-19-40)",                      30, 10, {12,20,7,10,33,3,15,47,19,40},                      12815947ULL, 0ULL,   486199ULL,   486141ULL, 1ULL, 680},
    {24, "OGR30-MidNeg   (30/4-9-15-22-7-31-18-12-40-25)",                       30, 10, {4,9,15,22,7,31,18,12,40,25},                       78047931ULL, 0ULL,  3040048ULL,  3039910ULL, 0ULL,   0}
};

// Exhaustive Multi-Solution XOR-Digest Consensus Fixture (`v3.1.2` Addition):
// Custom order `nMarks = 8, T = 46`, gaps `[1, 2, 4, 5, 8, 10]` (marks `{0,1,3,7,12,20,30}`):
// Discovers 3 canonical solutions ending at `44, 45, 46` with order-independent XOR digest `0xD6E2C65E78A8CD01`.
struct MultiSolutionConsensusFixture {
    int nMarks;
    int target_len;
    int length;
    int diffs[10];
    u64 expected_found;
    int expected_first_len;
    u64 expected_xor_digest;
};

static constexpr MultiSolutionConsensusFixture GOLDEN_MULTISOL_FIXTURE_V312 = {
    8, 46, 6, {1, 2, 4, 5, 8, 10}, 3ULL, 44, 0xD6E2C65E78A8CD01ULL
};

struct NegativeTestVector {
    int id;
    const char* name;
    int marks;
    int length;
    int diffs[30];
    StubStatus expected_status;
};

// Negative / Malformed Regression Vectors (MUST be rejected identically by CPU and GPU!):
static constexpr NegativeTestVector NEGATIVE_REGRESSION_VECTORS[6] = {
    {101, "Reject-ZeroFinalGap-620 (Singer29 with last gap=0)",   29, 28, {7,4,20,12,10,47,21,23,6,52,18,9,39,16,1,71,15,19,26,14,35,2,61,54,8,5,25,0},  StubStatus::NonPositiveGap},
    {102, "Reject-NegFinalGap-619  (Singer29 with last gap=-1)",  29, 28, {7,4,20,12,10,47,21,23,6,52,18,9,39,16,1,71,15,19,26,14,35,2,61,54,8,5,25,-1}, StubStatus::NonPositiveGap},
    {103, "Reject-TrailingGap      (Singer29 + extra gap 1)",     29, 29, {7,4,20,12,10,47,21,23,6,52,18,9,39,16,1,71,15,19,26,14,35,2,61,54,8,5,25,3,1},StubStatus::StubTooLong},
    {104, "Reject-NegZeroDiscrep   (20/[-650,321,321,0*16])",     20, 19, {-650,321,321,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},                               StubStatus::NonPositiveGap},
    {105, "Reject-SpanOverflow     (29/[300,324] > 623)",         29,  2, {300,324},                                                                     StubStatus::SpanOverflow},
    {106, "Reject-UnsupportedOrd31 (31/[7,4,20,12,10])",          31,  5, {7,4,20,12,10},                                                                StubStatus::InvalidOrder}
};

} // namespace ogr29_spec
