// Round-3 candidate rules (experimental, NOT part of any frozen profile; v3.1 0x5700AEB3 and v3.2 0xD6D3B319 are untouched).
// A build that enables any of them counts nodes differently from v3.2 (group 1) or must count exactly like v3.2 (K-th shortcut), and
// carries the experimental profile id below instead of a protocol fingerprint.
//
// Group 1: support of the two marks around the canonical midpoint ("central pair"). Notation (docs round 2, MATH.md section 2):
//   n marks, M = n - 1, p = floor((n - 2) / 2), q = M - p, d* = q - 2, T = ceiling (inclusive), P = x[d*], x[0] = 0.
//   The canonical reflection condition is x[p] + x[q] + 1 <= L <= T. The next two marks are x[d*+1] = P + u and x[d*+2] = P + v, u < v:
//     M even (29 marks, p = d*):      x[p] = P, x[q] = P + v       =>  v <= B,        B = T - 2P - 1
//     M odd  (30 marks, p = d* + 1):  x[p] = P + u, x[q] = P + v   =>  u + v <= B
//   (using T instead of the final length L only loosens the condition, so a rejection is valid for every completion within T).
//   Bit convention of the engines: offset t (1..64) of a word is bit 64 - t (offset 1 = most significant bit).
//   A  = free landings relative to P = ~COMP (COMP = child comp = shifted parent comp | child DIST), D = child DIST, G = LIST of P.
//
// Lemma G1 (exact pair test). Offsets 0 < u < v are the next two marks iff (all of): u and v are in A; w = v - u is not in D;
//   w != u + a for every old offset a in G (a = 0 included, i.e. v != 2u); and the canonical bound above holds.
// Proof. New distances are {u + a} U {u} (first mark to the old marks and to P), {v + a} U {v} (second mark), and w = v - u. A Golomb
//   ruler needs all of them pairwise different and different from D. u, v in A says exactly that u + a and v + a avoid D and are
//   distinct among themselves for each mark separately. v + a = u + a' would give v - u = a' - a, a difference of two old marks, in D
//   (a != a'), which w not in D excludes; with a = a' it is impossible since u < v. w against v + a and v is impossible (w < v);
//   w = u + a is the stated condition (a = 0 gives w = u); w in D is the stated condition. No other pair of new distances can coincide
//   (u + a against v + a' was covered, u against v + a' likewise since v > u). QED.
// Lemma G1w (word window). Everything above is evaluated on the first 64 offsets only. A test that would need an offset beyond 64
//   (or a bit that is not available) abstains (keeps the node). Positions or partners outside the word are never assumed blocked.
#pragma once
#include <cstdint>
#include <cstddef>
#include <immintrin.h>
#if defined(__CUDACC__)
#define OGR32X_HD __host__ __device__
#else
#define OGR32X_HD
#endif

namespace ogr32x {
using u64 = uint64_t;

static constexpr uint32_t PROFILE_ID_EXPERIMENTAL = 0x58330000u;   // 'X3' + variant (GRP) in the low 16 bits; never a protocol fingerprint

// GRP bit layout: bits 0-1 = test at depth d* (0 none, 1 positions only, 2 pair test with two first-position trials),
// bit 2 = test after the node is counted (post-admission) instead of before, bit 3 = mate filter of mark d*+1 (before it is counted).
enum : int { G1_OFF = 0, G1_POS = 1, G1_PAIR = 2, G1_POST = 4, G1_MATE = 8, G1_NOOP = 16 };   // NOOP: evaluate the tests, never act on them (cost-only control)
OGR32X_HD static constexpr bool g1_noop(int grp) { return (grp & G1_NOOP) != 0; }
OGR32X_HD static constexpr int g1_mode(int grp) { return grp & 3; }
OGR32X_HD static constexpr bool g1_post(int grp) { return (grp & G1_POST) != 0; }
OGR32X_HD static constexpr bool g1_mate(int grp) { return (grp & G1_MATE) != 0; }

OGR32X_HD static inline int dstar(int M) { const int n = M + 1, p = (n - 2) / 2, q = M - p; return q - 2; }
OGR32X_HD static inline bool is_even_type(int M) { return (M & 1) == 0; }   // 29 marks: x[p] = P

OGR32X_HD static inline int lz64(u64 x) {
#if defined(__CUDA_ARCH__)
    return __clzll((long long)x);
#else
    return (int)_lzcnt_u64(x);
#endif
}
OGR32X_HD static inline u64 top_bits(int k) { return k <= 0 ? 0ULL : (k >= 64 ? ~0ULL : (~0ULL << (64 - k))); }   // offsets 1..k

// Partner mask of a first position u (1..64): bit 64 - w set <=> w is a possible gap v - u. `complete` tells whether every w up to the
// bound is inside the word (otherwise an empty mask proves nothing).
OGR32X_HD static inline u64 g1_partners(int u, int rp /* largest allowed w */, u64 freeA, u64 D, u64 G, bool& complete) {
    complete = true;
    if (rp < 1) return 0;
    const int room = 64 - u;                 // w + u must stay in the word
    int wmax = rp < room ? rp : room;
    if (rp > room) complete = false;
    if (wmax < 1) return 0;
    const u64 prog = (u < 64 ? (G >> u) : 0ULL) | (1ULL << (64 - u));      // w = u + a for a in G, and w = u (a = 0)
    return (freeA << u) & ~D & ~prog & top_bits(wmax);
}

// Positions only: true = reject the node (no two admissible first positions).
OGR32X_HD static inline bool g1_pos_reject(bool even_type, int B, u64 freeA) {
    const int bw = B < 64 ? B : 64;
    const u64 cand = freeA & top_bits(bw);
    if (cand && (cand & (cand - 1))) {
        const int u = 1 + lz64(cand);
        const u64 rest = cand ^ (1ULL << (64 - u));
        const int v = 1 + lz64(rest);
        return even_type ? false : (u + v > B);
    }
    return B <= 64;                          // fewer than two free offsets in a complete window
}

// Pair test: examine at most two first positions against all partners; reject only if every possible first position was examined, the
// windows were complete and no partner exists.
OGR32X_HD static inline bool g1_pair_reject(bool even_type, int B, u64 freeA, u64 D, u64 G) {
    const int umax = even_type ? B - 1 : (B - 1) / 2;
    if (umax < 1) return true;
    const int known = umax < 64 ? umax : 64;
    u64 cand = freeA & top_bits(known);
    for (int tried = 0; tried < 2; ++tried) {
        if (!cand) break;
        const int u = 1 + lz64(cand);
        cand ^= 1ULL << (64 - u);
        const int rp = even_type ? B - u : B - 2 * u;
        bool complete;
        if (g1_partners(u, rp, freeA, D, G, complete)) return false;
        if (!complete) return false;
    }
    if (cand) return false;                  // a third first position exists: budget exhausted, keep the node
    return umax <= 64;                       // positions beyond the word were never examined
}

// Mate filter for the candidate mark x[d*+1] = P + u (before it is counted): reject if no second mark can exist.
OGR32X_HD static inline bool g1_mate_reject(bool even_type, int B, int u, u64 freeA, u64 D, u64 G) {
    if (u < 1 || u > 63 || B > (even_type ? 64 : 128)) return false;
    const int rp = even_type ? B - u : B - 2 * u;
    bool complete;
    if (g1_partners(u, rp, freeA, D, G, complete)) return false;
    return complete;
}

// Test at depth d* (the node for mark P): true = reject. grp selects the variant.
OGR32X_HD static inline bool g1_node_reject(int grp, bool even_type, int T, int P, u64 nd0, u64 nc0, u64 l0) {
    const int B = T - 2 * P - 1;
    if (B > (even_type ? 65 : 129)) return false;   // every window is incomplete: both tests abstain (proof: see g1_partners / g1_pos_reject)
    const u64 freeA = ~nc0;
    return g1_mode(grp) == G1_POS ? g1_pos_reject(even_type, B, freeA) : g1_pair_reject(even_type, B, freeA, nd0, l0);
}

}  // namespace ogr32x
