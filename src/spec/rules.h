// OGR-NG v3: the two node rules added to the late price rule (docs/SPEC.md). Both are exact for every ruler of length <= T (the ceiling) and both are
// evaluated BEFORE the node is counted, wherever the placement is made (stub replay, search loops, probes, GPU kernels, host accounting).
//   G1  (every order, node depth d* = q - 2): the central pair test below.            Premise: none (proved here, tested against the oracle).
//   C2  (order 29 only, optional and off in the final cores; depths 1..5): span screen on the suffix of 24..28 marks.  Premises: see experiments/EXPERIMENTS.md.
//
// G1. Notation: n marks, M = n - 1, p = floor((n - 2) / 2), q = M - p, d* = q - 2, T = ceiling (inclusive), P = x[d*], x[0] = 0.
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
// Lemma G1b (budget). The test examines at most two first positions; with a third candidate present it keeps the node.
//
// C2. A ruler of n = 29 marks and length <= T that contains a placed mark x[d] (d >= 1) leaves k = M - d + 1 marks x[d..M] (k = 24..28 for d = 1..5)
//   whose span is T - x[d] at most. By A1 (exact optima for up to 28 marks) their span is >= G(k), the optimal length. It equals G(k) only if the
//   subset is itself an optimal k-mark ruler; by A2 (uniqueness of the known optimal rulers of 24..28 marks) that ruler is the known one, and the
//   signed6 analysis (computer-assisted, not Lean-checked: the signed6 working study (not part of this repository), "not extendable") shows that the known ruler cannot
//   occur as such a subset of a 29-mark ruler within the ceiling. Hence the span is >= G(k) + 1 = C2_SPAN[k - 24]. A placement with
//   T - x[d] < C2_SPAN[k - 24] is therefore rejected. Not applied at order 30 (measured: removes nothing there).
//   Premises: A1, A2 and the signed6 non-extendability statement (docs/ASSUMPTIONS.md).
#pragma once
#include <cstdint>
#include <cstddef>
#include <immintrin.h>
#if defined(__CUDACC__)
#define OGR_HD __host__ __device__
#else
#define OGR_HD
#endif

namespace ogr_rules {
using u64 = uint64_t;

static constexpr int C2_SPAN[5] = { 426, 481, 493, 554, 586 };   // G(24..28) + 1 (A1, A2)
OGR_HD static inline int c2_span(int i) { return i == 0 ? 426 : i == 1 ? 481 : i == 2 ? 493 : i == 3 ? 554 : 586; }   // device-callable copy of C2_SPAN
#ifndef OGR_C2_OPTION
#define OGR_C2_OPTION 0   // C2 is an optional rule that was evaluated and not adopted (docs/SPEC.md, experiments/EXPERIMENTS.md); -DOGR_C2_OPTION=1 builds the order-29 core with it
#endif
static constexpr int C2_ORDER = OGR_C2_OPTION ? 29 : 0;         // the order whose core carries C2 (0 = no core carries it)
static constexpr int C2_KMIN = 24, C2_KMAX = 28;

OGR_HD static inline int dstar(int M) { const int n = M + 1, p = (n - 2) / 2, q = M - p; return q - 2; }
OGR_HD static inline bool is_even_type(int M) { return (M & 1) == 0; }   // 29 marks: x[p] = P

// C2: the placed mark x[d] leaves a suffix of M - d + 1 marks (24..28) that is shorter than allowed. Depth bound of the screen: M - 23.
OGR_HD static inline bool c2_violated(int M, int d, int mark, int T) {
    const int km = M - d + 1;
    return km >= C2_KMIN && km <= C2_KMAX && T - mark < c2_span(km - C2_KMIN);
}
OGR_HD static inline int c2_dmax(int M) { return M - C2_KMIN + 1; }

OGR_HD static inline int lz64(u64 x) {
#if defined(__CUDA_ARCH__)
    return __clzll((long long)x);
#elif defined(_MSC_VER)
    return (int)_lzcnt_u64(x);
#else
    return x ? __builtin_clzll(x) : 64;
#endif
}
OGR_HD static inline u64 top_bits(int k) { return k <= 0 ? 0ULL : (k >= 64 ? ~0ULL : (~0ULL << (64 - k))); }   // offsets 1..k

// Partner mask of a first position u (1..64): bit 64 - w set <=> w is a possible gap v - u. `complete` tells whether every w up to the
// bound is inside the word (otherwise an empty mask proves nothing).
OGR_HD static inline u64 g1_partners(int u, int rp /* largest allowed w */, u64 freeA, u64 D, u64 G, bool& complete) {
    complete = true;
    if (rp < 1) return 0;
    const int room = 64 - u;                 // w + u must stay in the word
    int wmax = rp < room ? rp : room;
    if (rp > room) complete = false;
    if (wmax < 1) return 0;
    const u64 prog = (u < 64 ? (G >> u) : 0ULL) | (1ULL << (64 - u));      // w = u + a for a in G, and w = u (a = 0)
    return (freeA << u) & ~D & ~prog & top_bits(wmax);
}

// Pair test: examine at most two first positions against all partners; reject only if every possible first position was examined, the
// windows were complete and no partner exists.
OGR_HD static inline bool g1_pair_reject(bool even_type, int B, u64 freeA, u64 D, u64 G) {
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

// Test at depth d* (the node for mark P): true = reject. nd0 = child DIST word 0, nc0 = child COMP word 0, l0 = LIST word 0 of P.
OGR_HD static inline bool g1_node_reject(bool even_type, int T, int P, u64 nd0, u64 nc0, u64 l0) {
    const int B = T - 2 * P - 1;
    if (B > (even_type ? 65 : 129)) return false;   // every window is incomplete: the test abstains (proof: see g1_partners / g1_pair_reject)
    return g1_pair_reject(even_type, B, ~nc0, nd0, l0);
}

}  // namespace ogr_rules
