#pragma once
// ============================================================================
// OGR-NG v3.2 profile: late price replacement ("swap") on top of the v3.1 canonical spec.
// File: src/spec/ogr32_spec.h
//
// Derived from src/spec/ogr29_canonical_spec.h (read-only, frozen v3.1). Everything that is not named here is the v3.1 rule set,
// byte for byte (the per-node limit function below is the v3.1 function with one block replaced; see docs/SPEC_V32.md).
//
// Profile definition (v3.2-B16):
//   * Table content: the v3.1-B16 tables (choose16, minlen_tbl, wt_minlen, pchoose_*; stage 4 of the v3.2 effort may raise cells,
//     which changes the table CRCs below and nothing else).
//   * Rule (e) of SPEC.md section 6 (window-energy lookup, W = 65, 97, 129, 161) is REPLACED, for every child with
//         next_d > half_depth2   (past the canonical midpoint)   and   LATE_KMIN <= k <= LATE_KMAX   (k = marks still to place),
//     by the late price rule: eight integer inequalities (one bank row = one inequality), evaluated on the exact DIST bits 1..128,
//     the horizon hk, and the last gap g = min(mark - previous mark, 129). All other children use rule (e) unchanged.
//   * The bank is a certificate: a list of subsets of pairs, hinge widths and integer multipliers. The loader recomputes every
//     coefficient in integers and checks ranges; no coefficient is trusted. The text is embedded and pinned by CRC-32.
//   * Arithmetic: gap limit = floor(z * ceil(2^20 / b) / 2^20), z = clamp(right, 0, 769 b); b = 0 gives a sign test.
//     The rounded-up reciprocal can only weaken a limit (proof: docs/SPEC_V32.md section 3).
//   * Protocol fingerprint: CRC-32 of 8 little-endian u32 words {32, choose_bits, wt, minlen, u8_29, u8_30, bank_text_crc, rules_word}.
// ============================================================================

#include "ogr29_canonical_spec.h"
#include <climits>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace ogr32_spec {

using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
using ogr29_spec::CanonicalSpecTables;

// Profile constant (an override makes the build experimental): window-energy lookups (WT) are applied only for k >= OGR32_WT_KMIN. The v3.2 profile uses
// none (99): with the late rule past the midpoint, WT removes 6.8% (order 29) and 0.5% (order 30) of the remaining placements at a higher cost per
// placement (DECISIONS.md D04b). 7 would restore the v3.1 rule for every child the late rule does not cover.
#ifndef OGR32_WT_KMIN
#define OGR32_WT_KMIN 99   // 99: the v3.2 profile has no window-energy lookup at all (7 would restore the v3.1 WT rule where the late rule does not apply)
#endif

static constexpr u32 PROFILE_VERSION = 32;
static constexpr int LATE_KMIN = 7;              // first level with a late rule: the same level where WT starts (CANON_MIN_WT_K)
static constexpr int LATE_KMAX = 14;             // last level of the bank
// Levels at which the profile applies the late rule (experiment hooks; the defaults ARE the profile; a change changes the node counts and the fingerprint).
#ifndef OGR32_LATE_KMIN
#define OGR32_LATE_KMIN 7
#endif
#ifndef OGR32_LATE_KMAX
#define OGR32_LATE_KMAX 14
#endif
static constexpr int LATE_USE_KMIN = OGR32_LATE_KMIN, LATE_USE_KMAX = OGR32_LATE_KMAX;
// True when a build overrides the profile ranges above: such a build is a research instrument, its fingerprint is not pinned and it must never write results.
static constexpr bool EXPERIMENTAL_PROFILE = OGR32_WT_KMIN != 99 || OGR32_LATE_KMIN != 7 || OGR32_LATE_KMAX != 14;
static_assert(LATE_USE_KMIN >= LATE_KMIN && LATE_USE_KMAX <= LATE_KMAX && LATE_USE_KMIN <= LATE_USE_KMAX, "late range must lie inside the bank");
static constexpr int LATE_LANES = 8;             // cuts per (order, k)
static constexpr int LATE_WIDTHS = 8;            // hinge widths 17, 33, ..., 129
static constexpr int LATE_SCALE_BITS = 20;
static constexpr int LATE_STEP_CAP = 769;        // larger than any legal gap at L_max <= 768
static constexpr int LATE_G_CAP = 129;           // a missing or farther old mark counts as 129 (no positive hinge value)
// Arithmetic id (1 = floor(z*ceil(2^20/b)/2^20) with z clamped to [0, 769 b]; b = 0: sign test), post-midpoint-only flag.
static constexpr u32 LATE_RULES_WORD = (u32)LATE_USE_KMIN | ((u32)LATE_USE_KMAX << 8) | (1u << 16) | ((OGR32_WT_KMIN == 99 ? 2u : OGR32_WT_KMIN == 7 ? 1u : (u32)OGR32_WT_KMIN) << 24);

// Pinned CRC-32 of the canonical bank text (set from tools/gen_bank.js output; re-verified at load).
static constexpr u32 EXPECTED_V32_LATE_BANK_0_TEXT_CRC32 = 0x578EF464u;

// Provisional v3.2-B16 protocol fingerprint for the table set of stage 2 (v3.1-B16 table CRCs) and bank 0. It changes if the tables or the bank change.
static constexpr u32 EXPECTED_V32_B16_SPEC_CRC32 = 0xD6D3B319u;

#include "ogr32_late_bank_0.inc"

// ---------------------------------------------------------------------------------------------------------------------
// Bank: exact (unpacked) integer rows
// ---------------------------------------------------------------------------------------------------------------------
struct LateCut {
    int v = 0;              // max load over the k future gaps
    int b = 0;              // v - load on the first gap
    int a = 0;              // multiplier mass on pairs that use the last old mark (history 1)
    int profit = 0;         // R' = R + sum over gaps 2..k of (v - load)
    int c[LATE_WIDTHS] = {};   // total multiplier per hinge width W = 17 + 16 j
};

struct LateBank {
    bool loaded = false;
    u32  text_crc32 = 0;
    LateCut cut[LATE_KMAX + 1][LATE_LANES];
};

static inline u32 late_bank_text_crc32(const char* const* lines, int n) {
    u32 crc = 0;
    for (int i = 0; i < n; ++i) {
        crc = ogr29_spec::crc32_bytes(lines[i], std::strlen(lines[i]), crc);
        crc = ogr29_spec::crc32_bytes("\n", 1, crc);
    }
    return crc;
}

// Parses and validates a bank (format of intervals/cuts.cert, see docs/SPEC_V32.md). Mirrors the research loader's checks and adds
// the bounds that make the 32-bit SIMD / GPU evaluation exact. Returns false with a message instead of trusting anything.
static inline bool parse_late_bank(const char* const* lines, int n, LateBank& out, std::string* err) {
    auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
    out = LateBank{};
    if (n != (LATE_KMAX - LATE_KMIN + 1) * LATE_LANES) return fail("late bank: wrong line count");
    for (int li = 0; li < n; ++li) {
        const int k = LATE_KMIN + li / LATE_LANES, lane = li % LATE_LANES;
        std::istringstream in(lines[li]);
        auto rd = [&](int lo, int hi, int& v) { return (bool)(in >> v) && v >= lo && v <= hi; };
        int kk = 0, history = 0, count = 0;
        if (!rd(k, k, kk) || !rd(0, 1, history) || !rd(1, 64, count)) return fail("late bank: bad row header at line " + std::to_string(li));
        const int npairs = k * (k + 1) / 2 + k * history;
        std::vector<std::pair<int, int>> pairs;
        for (int j = 1; j <= k; ++j) for (int i = -history; i < j; ++i) pairs.emplace_back(i, j);
        LateCut c{};
        int load[LATE_KMAX + 1] = {};
        long long profit = 0;
        for (int t = 0; t < count; ++t) {
            int mult = 0, w = 0, size = 0;
            if (!rd(1, 270, mult) || !rd(17, 129, w) || !rd(1, npairs, size) || (w - 1) % 16 != 0) return fail("late bank: bad subset header at line " + std::to_string(li));
            c.c[(w - 17) / 16] += mult;
            profit += (long long)mult * w * size;
            std::vector<char> seen(npairs, 0);
            for (int q = 0; q < size; ++q) {
                int id = 0;
                if (!rd(0, npairs - 1, id) || seen[id]) return fail("late bank: bad or repeated pair id at line " + std::to_string(li));
                seen[id] = 1;
                const int i = pairs[id].first, j = pairs[id].second;
                if (i == -1) c.a += mult;
                for (int b = std::max(0, i); b < j; ++b) load[b] += mult;
            }
        }
        std::string extra;
        if (in >> extra) return fail("late bank: trailing data at line " + std::to_string(li));
        int v = 0;
        for (int i = 0; i < k; ++i) v = std::max(v, load[i]);
        c.v = v; c.b = v - load[0];
        for (int i = 1; i < k; ++i) profit += v - load[i];
        if (!(c.v > 0 && c.v <= 3000 && c.a <= 3000 && profit <= 10000000)) return fail("late bank: coefficient out of range at line " + std::to_string(li));
        c.profit = (int)profit;
        for (int i = 0; i < LATE_WIDTHS; ++i) {
            int weight = 0, pop = 0;
            for (int j = i; j < LATE_WIDTHS; ++j) { weight += c.c[j]; pop += 16 * (j - i) * c.c[j]; }
            if (weight > 270 || pop >= 32768) return fail("late bank: packed chunk coefficient out of range at line " + std::to_string(li));
        }
        if (c.b > 0 && (long long)LATE_STEP_CAP * c.b * (((1 << LATE_SCALE_BITS) + c.b - 1) / c.b) >= INT_MAX) return fail("late bank: reciprocal product overflows 32 bits");
        out.cut[k][lane] = c;
    }
    out.loaded = true;
    out.text_crc32 = late_bank_text_crc32(lines, n);
    return true;
}

// Process-wide embedded bank 0 (parsed and CRC-checked once, thread-safe). A failure is fatal: a wrong bank would silently change the
// protocol.
static inline const LateBank& late_bank_0() {
    static const LateBank bank = [] {
        LateBank b; std::string err;
        const u32 crc = late_bank_text_crc32(LATE_BANK_0_LINES, LATE_BANK_0_NLINES);
        if (crc != EXPECTED_V32_LATE_BANK_0_TEXT_CRC32 || crc != LATE_BANK_0_TEXT_CRC32 || !parse_late_bank(LATE_BANK_0_LINES, LATE_BANK_0_NLINES, b, &err)) {
            std::fprintf(stderr, "FATAL: v3.2 late bank 0 failed verification (crc 0x%08X, expected 0x%08X): %s\n", crc, EXPECTED_V32_LATE_BANK_0_TEXT_CRC32, err.c_str());
            std::abort();
        }
        return b;
    }();
    return bank;
}

// Bank used by an order (nMarks). All orders share bank 0 in this profile revision; per-order banks would extend this table
// (and the fingerprint) without touching the kernels.
static inline const LateBank* bank_for_order(int /*nMarks*/) { return &late_bank_0(); }
static inline u32 bank_text_crc32_for_order(int nMarks) { return bank_for_order(nMarks)->text_crc32; }

// ---------------------------------------------------------------------------------------------------------------------
// Scalar (reference) evaluation. The AVX2 and CUDA implementations must return exactly these values.
// ---------------------------------------------------------------------------------------------------------------------

// C[j] = sum over offsets t in [1, W_j - 1] that are NOT in DIST of (W_j - t), W_j = 17 + 16 j.
// d0 holds offsets 1..64 (offset 1 = most significant bit), d1 offsets 65..128; they must be the true DIST bits (no horizon mask).
static inline void late_capacities(u64 d0, u64 d1, int C[LATE_WIDTHS]) {
    for (int j = 0; j < LATE_WIDTHS; ++j) {
        const int W = 17 + 16 * j;
        int s = 0;
        for (int t = 1; t < W; ++t) {
            const bool used = (t <= 64) ? ((d0 >> (64 - t)) & 1u) : ((d1 >> (128 - t)) & 1u);
            if (!used) s += W - t;
        }
        C[j] = s;
    }
}

static inline int late_cut_steps(const LateCut& c, int H, int g, const int C[LATE_WIDTHS]) {
    long long right = (long long)c.v * H + (long long)c.a * g - c.profit + (c.b == 0 ? 1 : 0);
    for (int j = 0; j < LATE_WIDTHS; ++j) right += (long long)c.c[j] * C[j];
    if (c.b == 0) return right >= 1 ? LATE_STEP_CAP : 0;
    const long long cap = (long long)LATE_STEP_CAP * c.b;
    const long long z = right < 0 ? 0 : (right > cap ? cap : right);
    const long long inv = ((1LL << LATE_SCALE_BITS) + c.b - 1) / c.b;
    return (int)((z * inv) >> LATE_SCALE_BITS);
}

// Tightest of the eight cuts: limit <- min(limit, mark + steps); returns false if the child must be rejected (steps < fb).
static inline bool late_gate(const LateBank& bank, int k, int H, int mark, int fb, int& limit, u64 d0, u64 d1, int g) {
    int C[LATE_WIDTHS];
    late_capacities(d0, d1, C);
    int m = INT_MAX;
    for (int lane = 0; lane < LATE_LANES; ++lane) m = std::min(m, late_cut_steps(bank.cut[k][lane], H, g, C));
    if (mark + m < limit) limit = mark + m;
    return m >= fb;
}

// CRC-32 over the late banks used by the profile (one bank in this revision); it enters the protocol fingerprint.
static inline u32 bank_set_crc32() { return late_bank_0().text_crc32; }

static inline bool late_applies(int next_d, int half_depth2, int k) {
    return next_d > half_depth2 && k >= LATE_USE_KMIN && k <= LATE_USE_KMAX;
}

// Protocol fingerprint of a v3.2 table set + bank.
static inline u32 compute_protocol_v32_from_crcs(u32 choose_bits, u32 wt_minlen, u32 minlen_tbl, u32 u8_29, u32 u8_30, u32 bank_text_crc32) {
    const u32 words[8] = { PROFILE_VERSION, choose_bits, wt_minlen, minlen_tbl, u8_29, u8_30, bank_text_crc32, LATE_RULES_WORD };
    u8 le[32];
    for (int i = 0; i < 8; ++i) for (int b = 0; b < 4; ++b) le[4 * i + b] = (u8)((words[i] >> (8 * b)) & 0xFFu);
    return ogr29_spec::crc32_bytes(le, sizeof(le));
}
static inline u32 compute_protocol_spec_crc32_v32(const CanonicalSpecTables& s, u32 bank_text_crc32) {
    return compute_protocol_v32_from_crcs((u32)s.choose_bits, s.crc32_wt_minlen, s.crc32_minlen_tbl, s.crc32_u8_29, s.crc32_u8_30, bank_text_crc32);
}

// Per-node child limit: the v3.1 function (src/spec/ogr29_canonical_spec.h, section 5) with the late rule in place of rule (e).
// Generated from the frozen text by _internal/work/v32/tools/derive_spec.js (edit the template there, not this block).
static inline int compute_canonical_child_limit_v32(
    const CanonicalSpecTables& spec,
    const LateBank* bank, // late bank of this order (nullptr: v3.1 behaviour, used only by tests)
    int nMarks,
    int next_d,         // child depth in 2 .. M (after placing `mark` at `depth = next_d - 1`)
    int mark,           // m_{next_d - 1}
    int half_mark,      // m_p (valid once next_d > half_depth)
    int half2_mark,     // m_q (valid once next_d > half_depth2)
    const u64* nd,      // child DIST[0..n_words-1] (`n_words = canon_bitmap_bits_for_len(L_max) / 64`)
    const u64* nc,      // child COMP[0..n_words-1] = (parent COMP << s) | child DIST
    int fb_nc,          // firstblank_W(nc, n_words)
    int last_gap)       // mark - previous mark (1 for the first mark after 0 is never queried: the late rule needs next_d > half_depth2)
{
    using namespace ogr29_spec;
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

    // Rule (e) (v3.1 text, kept for every child that the late rule does not cover): Joint `(COMP, DIST)` WT Bound (`W = 65, 97, 129, 161`) for `k >= 7`!
    // (Note: Optional runtime variants such as `reserve_one` on floating `k-1` or
    //  two-anchor lifts are deliberately NOT part of the canonical per-node rule.)
    if (k >= CANON_MIN_WT_K) {
        // v3.2: late price replacement (docs/SPEC_V32.md). Replaces the WT block below for these children; hk, fb_nc and next_limit are
        // exactly the v3.1 values at this point (rules (a) to (d) are unchanged).
        if (bank && late_applies(next_d, half_depth2, k)) {
            const int g = last_gap < LATE_G_CAP ? last_gap : LATE_G_CAP;
            return late_gate(*bank, k, hk, mark, fb_nc, next_limit, nd[0], nd[1], g) ? next_limit : 0;
        }
        if (k < OGR32_WT_KMIN) return next_limit;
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

} // namespace ogr32_spec
