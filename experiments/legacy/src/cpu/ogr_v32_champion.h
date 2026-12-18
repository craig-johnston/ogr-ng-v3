#pragma once
// ============================================================================
// OGR-NG v3.2 profile: CPU Champion Worker & Checkpoint API (late price replacement)
// File: src/cpu/ogr_v32_champion.h
//
// Derived from src/cpu/ogr_v31_champion.h (frozen, read-only) by _internal/work/v32/tools/derive_cpu.js; v3.1 is not edited.
// Differences from the v3.1 worker:
//   1. Rule (e) (window-energy lookup) is replaced, for children past the canonical midpoint with 7 <= k <= 14 marks left, by the
//      late price rule of src/spec/ogr32_spec.h (eight integer inequalities, one AVX2 evaluation). Everything else is v3.1 text.
//   2. Protocol fingerprint, stub results, snapshots and the cache magic are v3.2's: a v3.2 result or snapshot is never accepted
//      by a v3.1 engine or the other way round (distinct types, magic numbers and fingerprint).
//   3. The stub replay uses the v3.2 per-node limit (ogr32_spec::compute_canonical_child_limit_v32), so node counts stay a function
//      of the prefix state alone and partition independence (NODE_COUNTING.md) is unchanged.
// ============================================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <immintrin.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <algorithm>
#include <type_traits>
#include <memory>
#include <atomic>
#include <unordered_map>
#include <unordered_set>

#include "../spec/ogr29_canonical_spec.h"
#include "../spec/ogr32_spec.h"
#include "../spec/table_cache_v32.h"

namespace ogr_v32_cpu {

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s32 = int32_t;
using s64 = int64_t;

using ogr29_spec::SpecVersion;
using ogr29_spec::StubStatus;
using ogr29_spec::stub_status_name;
using ogr29_spec::CanonicalSpecTables;

// v3.2 protocol fingerprint: CRC-32 of 8 little-endian u32 words {32, choose_bits, crc32_wt_minlen, crc32_minlen_tbl, crc32_u8_29,
// crc32_u8_30, crc32 of the canonical late-bank text, rules word} (ogr32_spec::compute_protocol_spec_crc32_v32).
static inline u32 compute_protocol_spec_crc32(const CanonicalSpecTables& s) {
    return ogr32_spec::compute_protocol_spec_crc32_v32(s, ogr32_spec::bank_set_crc32());
}

// Cooperative control of a running stub (in-flight state capture). `stop` makes the stub suspend and
// write its state to `suspend_out`; changing `snap_gen` makes it hand a copy of its state to `publish`
// and keep running. Polled once per `poll_every` backtracks.
struct V32StubControl {
    std::atomic<bool> stop{false};
    std::atomic<u64>  snap_gen{0};
    int               poll_every = 4096; // backtracks between polls
};

// Serialized DFS state of one stub (opaque, CRC-protected, little-endian host layout).
struct V32StubSnapshot {
    std::vector<u8> bytes;
};

struct V32StubWorkunit {
    u64              stub_id            = 0;
    int              nMarks             = 0;
    std::vector<int> diffs;
    bool             stop_on_first      = false;
    bool             allow_custom_order = false;
    // Optional extensions (all inert by default):
    V32StubControl*        ctl            = nullptr;  // enables suspension / periodic state publication
    const V32StubSnapshot* resume         = nullptr;  // continue from a state produced by this engine
    V32StubSnapshot*       suspend_out    = nullptr;  // receives the state when `ctl->stop` interrupts the stub
    void (*publish)(void* user, const V32StubSnapshot& snap) = nullptr;
    void*                  publish_user   = nullptr;
    bool                   want_root_counted = false; // fill V32StubResultRecord::root_counted
};

struct V32StubResultRecord {
    u64        stub_id         = 0;
    StubStatus status          = StubStatus::InvalidTables;
    u64        nodes           = 0;
    u64        found           = 0;
    int        first_len       = 0;
    u64        solution_digest = 0;
    int        first_marks[32] = {};
    u32        spec_crc32      = 0;
    u32        wt_crc32        = 0;
    u32        minlen_crc32    = 0;
    u32        order_u8_crc32  = 0;
    double     elapsed_ms      = 0.0;
    bool       suspended       = false; // stopped by V32StubControl; `nodes` etc. are partial
    int        root_counted    = -1;    // 1 if the parent search counts this stub's root placement, 0 if not, -1 unknown

    bool valid() const { return status == StubStatus::Ok; }
};

struct V32KernelState {
    static constexpr u32 MAGIC = 0x32534B4Fu; // "OKS2"
    struct Fr { s32 mark, limit; u64 list[6], comp[6]; };
    u32 magic;
    s32 nMarks, words, ndiffs, depth;
    s32 ent320, ent192, ent128, half_mark, half2_mark, sym_sum_p1, first_len, pad0;
    u64 nodes, found, digest;
    s32 diffs[32];
    s32 first_marks[32];
    u64 l[6], d[6], c[6];
    Fr  fr[32];
};
static_assert(std::is_trivially_copyable<V32KernelState>::value, "snapshot must be POD");

static inline void v32_snapshot_encode(const V32KernelState& st, V32StubSnapshot& out) {
    out.bytes.resize(sizeof(st) + 4);
    std::memcpy(out.bytes.data(), &st, sizeof(st));
    u32 crc = ogr29_spec::crc32_bytes(out.bytes.data(), sizeof(st));
    std::memcpy(out.bytes.data() + sizeof(st), &crc, 4);
}

static inline bool v32_snapshot_decode(const V32StubSnapshot& in, V32KernelState& st) {
    if (in.bytes.size() != sizeof(st) + 4) return false;
    u32 crc = 0;
    std::memcpy(&crc, in.bytes.data() + sizeof(st), 4);
    if (crc != ogr29_spec::crc32_bytes(in.bytes.data(), sizeof(st))) return false;
    std::memcpy(&st, in.bytes.data(), sizeof(st));
    return st.magic == V32KernelState::MAGIC;
}

// Fast hardware intrinsics on x86-64 AVX2+BMI1+BMI2+LZCNT (Raptor Lake / Zen)
static __forceinline int fb64_any(u64 x) {
    return (int)_lzcnt_u64(~x) + 1; // 1..65
}

static __forceinline int fb64_not_all1(u64 x) {
    return (int)_lzcnt_u64(~x) + 1; // Precondition: x != ~0ULL -> 1..64
}

static __forceinline int fb32_top_hw(u64 x) {
    int fb = (int)_lzcnt_u64(~x) + 1;
    return (fb > 33) ? 33 : fb;     // Exact v3.1 1..33 midpoint sentinel
}

static __forceinline int ctz64_hw(u64 x) {
    return (int)_tzcnt_u64(x);
}

static __forceinline int clz64_hw(u64 x) {
    return (int)_lzcnt_u64(x);
}

static __forceinline int popcnt64_hw(u64 x) {
    return (int)__popcnt64(x);
}

static __forceinline int prev_avail_128_hw(u64 c0, u64 c1, int u) {
    if (u <= 64) {
        u64 z0 = (~c0) & (~0ULL << (64 - u));
        return z0 ? (64 - ctz64_hw(z0)) : 0;
    }
    u64 z1 = (~c1) & (~0ULL << (128 - u));
    if (z1) return 128 - ctz64_hw(z1);
    u64 z0 = ~c0;
    return z0 ? (64 - ctz64_hw(z0)) : 0;
}

static __forceinline int prev_avail_192_hw(u64 c0, u64 c1, u64 c2, int u) {
    if (u <= 128) return prev_avail_128_hw(c0, c1, u);
    u64 z2 = (~c2) & (~0ULL << (192 - u));
    if (z2) return 192 - ctz64_hw(z2);
    u64 z1 = ~c1;
    if (z1) return 128 - ctz64_hw(z1);
    u64 z0 = ~c0;
    return z0 ? (64 - ctz64_hw(z0)) : 0;
}

// Late bank packed for AVX2: eight cuts per level k, one cut per 32-bit lane.
//   chunk[i]: (weight_i, pop_i) as two 16-bit halves: weight_i = sum_{j>=i} c[j], pop_i = sum_{j>=i} 16 (j-i) c[j]  (c[j] = multiplier at W = 17+16j)
//   hg: (v, a), neg: -profit + (b == 0), cap: 769 b (1 if b == 0), inv: ceil(2^20 / b) (769 << 20 if b == 0).
struct alignas(32) LateBundle { __m256i chunk[8], hg, neg, cap, inv; };
static constexpr int LATE_NBANKS = 1;
// All orders use bank 0 in this profile revision. The bank index is a compile-time constant on purpose: an index loaded from the context
// (ctx->late[ctx->bank_of[nMarks]]) cost 2.5% of the search time in the replay lab (measured); per-order banks would make it a kernel template parameter.
static constexpr int LATE_BANK_INDEX = 0;

static inline void pack_late_bank(const ogr32_spec::LateBank& bank, LateBundle* out /* [LATE_KMAX + 1] */) {
    for (int k = ogr32_spec::LATE_KMIN; k <= ogr32_spec::LATE_KMAX; ++k) {
        alignas(32) int data[12][8] = {};
        for (int lane = 0; lane < ogr32_spec::LATE_LANES; ++lane) {
            const ogr32_spec::LateCut& c = bank.cut[k][lane];
            for (int i = 0; i < 8; ++i) {
                int weight = 0, pop = 0;
                for (int j = i; j < 8; ++j) { weight += c.c[j]; pop += 16 * (j - i) * c.c[j]; }
                data[i][lane] = weight + (pop << 16);
            }
            data[8][lane]  = c.v + (c.a << 16);
            data[9][lane]  = -c.profit + (c.b == 0 ? 1 : 0);
            data[10][lane] = c.b ? ogr32_spec::LATE_STEP_CAP * c.b : 1;
            data[11][lane] = c.b ? ((1 << ogr32_spec::LATE_SCALE_BITS) + c.b - 1) / c.b : (ogr32_spec::LATE_STEP_CAP << ogr32_spec::LATE_SCALE_BITS);
        }
        static_assert(sizeof(LateBundle) == sizeof(int) * 12 * 8, "bundle layout");
        std::memcpy(&out[k], data, sizeof(LateBundle));
    }
}

// Flattened L2-friendly read-only context for hot solver kernels:
struct alignas(64) V32HotContext {
    u32 et_pack16[65536];         // 256 KiB
    u16 choose16[65536 * 16];     // 2.00 MiB (exact B=16 minlen for ns = 0..15)
    u32 wt_cut[4][32];
    u32 wt_off[4][32];
    int lb_segs[32];
    std::vector<u16> minlen32;    // (1 << B) * 32 u16 (power-of-2 stride minlen_tbl for B=16 or B=18)
    std::vector<u16> wt_flat;     // 994.8 KiB contiguous truncated WT inverse table
    const ogr32_spec::LateBank* late_exact[32];                 // exact (unpacked) bank per mark count, used by the stub replay
    LateBundle       late[LATE_NBANKS][ogr32_spec::LATE_KMAX + 1]; // packed late banks: [bank][k] (k = 7..14 used), 12 x 32 B per level
};

// Late price gate (AVX2): the tightest of the eight cuts limits the next gap; false = child rejected. Exact integer arithmetic,
// identical to ogr32_spec::late_gate (checked by tests: random states, all k). d0/d1 are the true DIST words (offsets 1..128),
// l0/l1 the LIST words of the new mark (its first set bit is the last gap g, 129 if beyond 128), h the horizon hk.
static __declspec(noinline) bool late_gate_avx2(const V32HotContext* __restrict ctx, const LateBundle& q, int h, int mark, int fb,
                                               int& lim, u64 d0, u64 d1, u64 l0, u64 l1)
{
    const u32* pk = ctx->et_pack16;
    const int g = l0 ? fb64_not_all1(~l0) : 65 + (int)_lzcnt_u64(l1);
    const __m256i hg = _mm256_madd_epi16(q.hg, _mm256_set1_epi32(h + (g << 16)));
    auto term = [&](int i, u64 m) { return _mm256_madd_epi16(q.chunk[i], _mm256_set1_epi32((int)pk[m & 65535])); };
    const __m256i a = _mm256_add_epi32(term(0, d0 >> 48), term(1, d0 >> 32));
    const __m256i b = _mm256_add_epi32(term(2, d0 >> 16), term(3, d0));
    const __m256i c = _mm256_add_epi32(term(4, d1 >> 48), term(5, d1 >> 32));
    const __m256i d = _mm256_add_epi32(term(6, d1 >> 16), term(7, d1));
    const __m256i right = _mm256_add_epi32(_mm256_add_epi32(q.neg, hg), _mm256_add_epi32(_mm256_add_epi32(a, b), _mm256_add_epi32(c, d)));
    const __m256i z = _mm256_max_epi32(_mm256_setzero_si256(), _mm256_min_epi32(q.cap, right));
    const __m256i steps = _mm256_srli_epi32(_mm256_mullo_epi32(z, q.inv), ogr32_spec::LATE_SCALE_BITS);
    const __m128i shortsteps = _mm_packus_epi32(_mm256_castsi256_si128(steps), _mm256_extracti128_si256(steps, 1));
    const int m = _mm_extract_epi16(_mm_minpos_epu16(shortsteps), 0);
    if (mark + m < lim) lim = mark + m;
    return m >= fb;
}

// Cold out-of-line WT evaluator for Stage 2 (`r_max <= 192 <= W_bmap`, `k >= 7`).
// Keeping this `__declspec(noinline)` prevents register spills in `s2_192` / `s2_128`!
static __declspec(noinline) bool eval_wt_v32_stage2_cold(
    const V32HotContext* __restrict ctx,
    int k, int hk, int fb, int mark, int& next_limit,
    u64 nd0, u64 nd1, u64 nd2,
    u64 nc0, u64 nc1, u64 nc2)
{
    const int interior = (k * (k - 1)) >> 1;
    const u16* __restrict wt_base = ctx->wt_flat.data();
    const u32* __restrict pack16  = ctx->et_pack16;

    auto cap_c = [](u32 raw, u32 cnt, int mp) -> u32 {
        if ((int)cnt <= mp) return raw;
        u32 drop = cnt - (u32)mp;
        u32 md = (drop * (drop + 1u)) >> 1;
        return (raw > md) ? (raw - md) : 0u;
    };
    auto wt_lookup = [&](int wi, int m, u32 C) -> int {
        u32 cut = ctx->wt_cut[wi][m];
        return (C < cut) ? (int)wt_base[ctx->wt_off[wi][m] + C] : ctx->lb_segs[m];
    };

    const u64 m0 = (hk < 64) ? (~0ULL >> hk) : 0ULL;
    const u64 d0 = nd0 | m0;
    const u32 p0 = pack16[d0 >> 48], p1 = pack16[(d0 >> 32) & 0xFFFFu];
    const u32 p2 = pack16[(d0 >> 16) & 0xFFFFu], p3 = pack16[d0 & 0xFFFFu];
    const u32 c0 = p0 >> 16, c1 = p1 >> 16, c2 = p2 >> 16, c3 = p3 >> 16;
    const u32 cnt4  = c0 + c1 + c2 + c3;
    const u32 raw65 = ((p0 + p1 + p2 + p3) & 0xFFFFu) + 16u * (3u * c0 + 2u * c1 + c2);

    const int z64 = popcnt64_hw((~nc0) & (~m0));
    const int et_k = wt_lookup(0, k, cap_c(raw65, cnt4, interior + ((k < z64) ? k : z64)));
    if (et_k > hk) return false;
    int et_km1 = wt_lookup(0, k - 1, cap_c(raw65, cnt4, interior));
    if (mark + hk - et_km1 < next_limit) {
        next_limit = mark + hk - et_km1;
        if (mark + fb > next_limit) return false;
    }

    if (hk >= 65) {
        const u64 m1 = (hk < 128) ? (~0ULL >> (hk - 64)) : 0ULL;
        const u64 d1 = nd1 | m1;
        const u32 p4 = pack16[d1 >> 48], p5 = pack16[(d1 >> 32) & 0xFFFFu];
        const u32 c4 = p4 >> 16, c5 = p5 >> 16;
        const u32 cnt6  = cnt4 + c4 + c5;
        const u32 raw97 = raw65 + 32u * cnt4 + ((p4 + p5) & 0xFFFFu) + 16u * c4;

        const int z96 = z64 + popcnt64_hw((~nc1) & 0xFFFFFFFF00000000ULL & (~m1));
        const int rk1 = wt_lookup(1, k, cap_c(raw97, cnt6, interior + ((k < z96) ? k : z96)));
        if (rk1 > hk) return false;
        const int rm1 = wt_lookup(1, k - 1, cap_c(raw97, cnt6, interior));
        if (rm1 > et_km1) {
            et_km1 = rm1;
            if (mark + hk - et_km1 < next_limit) {
                next_limit = mark + hk - et_km1;
                if (mark + fb > next_limit) return false;
            }
        }

        if (k >= 8 && hk >= 97) {
            const u32 p6 = pack16[(d1 >> 16) & 0xFFFFu], p7 = pack16[d1 & 0xFFFFu];
            const u32 c6 = p6 >> 16, c7 = p7 >> 16;
            const u32 cnt8   = cnt6 + c6 + c7;
            const u32 raw129 = raw97 + 32u * cnt6 + ((p6 + p7) & 0xFFFFu) + 16u * c6;

            const int z128 = z64 + popcnt64_hw((~nc1) & (~m1));
            const int rk2 = wt_lookup(2, k, cap_c(raw129, cnt8, interior + ((k < z128) ? k : z128)));
            if (rk2 > hk) return false;
            const int rm2 = wt_lookup(2, k - 1, cap_c(raw129, cnt8, interior));
            if (rm2 > et_km1) {
                et_km1 = rm2;
                if (mark + hk - et_km1 < next_limit) {
                    next_limit = mark + hk - et_km1;
                    if (mark + fb > next_limit) return false;
                }
            }

            if (k >= 10 && hk >= 129) {
                const u64 m2 = (hk < 192) ? (~0ULL >> (hk - 128)) : 0ULL;
                const u64 d2 = nd2 | m2;
                const u32 p8 = pack16[d2 >> 48], p9 = pack16[(d2 >> 32) & 0xFFFFu];
                const u32 c8 = p8 >> 16, c9 = p9 >> 16;
                const u32 cnt10  = cnt8 + c8 + c9;
                const u32 raw161 = raw129 + 32u * cnt8 + ((p8 + p9) & 0xFFFFu) + 16u * c8;

                const int z160 = z128 + popcnt64_hw((~nc2) & 0xFFFFFFFF00000000ULL & (~m2));
                const int rk3 = wt_lookup(3, k, cap_c(raw161, cnt10, interior + ((k < z160) ? k : z160)));
                if (rk3 > hk) return false;
                const int rm3 = wt_lookup(3, k - 1, cap_c(raw161, cnt10, interior));
                if (rm3 > et_km1) {
                    et_km1 = rm3;
                    if (mark + hk - et_km1 < next_limit) {
                        next_limit = mark + hk - et_km1;
                        if (mark + fb > next_limit) return false;
                    }
                }
            }
        }
    }
    return true;
}

// Cold out-of-line WT evaluator for Outer Zone (`s0_384` / `s1_320`, `k >= 7` ONLY):
template <int W_BMAP>
static __declspec(noinline) bool eval_wt_v32_outer_cold(
    const V32HotContext* __restrict ctx,
    int k, int r_max, int hk, int fb_nc, int mark, int& next_limit,
    const u64* __restrict nd, const u64* __restrict nc)
{
    const int eff_hk   = (r_max <= W_BMAP) ? hk : W_BMAP;
    const int interior = (k * (k - 1)) >> 1;
    const u16* __restrict wt_base = ctx->wt_flat.data();
    const u32* __restrict pack16  = ctx->et_pack16;

    auto cap_c = [](u32 raw, u32 cnt, int mp) -> u32 {
        if ((int)cnt <= mp) return raw;
        u32 drop = cnt - (u32)mp;
        u32 md = (drop * (drop + 1u)) >> 1;
        return (raw > md) ? (raw - md) : 0u;
    };
    auto wt_lookup = [&](int wi, int m, u32 C) -> int {
        u32 cut = ctx->wt_cut[wi][m];
        return (C < cut) ? (int)wt_base[ctx->wt_off[wi][m] + C] : ctx->lb_segs[m];
    };

    u64 m0 = ogr29_spec::mask_ones_above_in_word(eff_hk, 0);
    u64 d0 = nd[0] | m0;
    u32 p0 = pack16[d0 >> 48], p1 = pack16[(d0 >> 32) & 0xFFFFu];
    u32 p2 = pack16[(d0 >> 16) & 0xFFFFu], p3 = pack16[d0 & 0xFFFFu];
    u32 c0 = p0 >> 16, c1 = p1 >> 16, c2 = p2 >> 16, c3 = p3 >> 16;
    u32 cnt4  = c0 + c1 + c2 + c3;
    u32 raw65 = ((p0 + p1 + p2 + p3) & 0xFFFFu) + 16u * (3u * c0 + 2u * c1 + c2);

    int z64 = (r_max <= W_BMAP) ? popcnt64_hw((~nc[0]) & (~m0)) : 64;
    int et_k = wt_lookup(0, k, cap_c(raw65, cnt4, interior + std::min(k, z64)));
    if (et_k > hk) return false;
    int et_km1 = wt_lookup(0, k - 1, cap_c(raw65, cnt4, interior));
    if (mark + hk - et_km1 < next_limit) {
        next_limit = mark + hk - et_km1;
        if (mark + fb_nc > next_limit) return false;
    }

    if (eff_hk >= 65) {
        u64 m1 = ogr29_spec::mask_ones_above_in_word(eff_hk, 1);
        u64 d1 = nd[1] | m1;
        u32 p4 = pack16[d1 >> 48], p5 = pack16[(d1 >> 32) & 0xFFFFu];
        u32 c4 = p4 >> 16, c5 = p5 >> 16;
        u32 cnt6  = cnt4 + c4 + c5;
        u32 raw97 = raw65 + 32u * cnt4 + ((p4 + p5) & 0xFFFFu) + 16u * c4;
        int z96 = (r_max <= W_BMAP)
                ? (z64 + popcnt64_hw((~nc[1]) & 0xFFFFFFFF00000000ULL & (~m1)))
                : 96;
        int rk1 = wt_lookup(1, k, cap_c(raw97, cnt6, interior + std::min(k, z96)));
        if (rk1 > hk) return false;
        int rm1 = wt_lookup(1, k - 1, cap_c(raw97, cnt6, interior));
        if (rm1 > et_km1) {
            et_km1 = rm1;
            if (mark + hk - et_km1 < next_limit) {
                next_limit = mark + hk - et_km1;
                if (mark + fb_nc > next_limit) return false;
            }
        }

        if (k >= 8 && eff_hk >= 97) {
            u32 p6 = pack16[(d1 >> 16) & 0xFFFFu], p7 = pack16[d1 & 0xFFFFu];
            u32 c6 = p6 >> 16, c7 = p7 >> 16;
            u32 cnt8   = cnt6 + c6 + c7;
            u32 raw129 = raw97 + 32u * cnt6 + ((p6 + p7) & 0xFFFFu) + 16u * c6;
            int z128 = (r_max <= W_BMAP) ? (z64 + popcnt64_hw((~nc[1]) & (~m1))) : 128;
            int rk2 = wt_lookup(2, k, cap_c(raw129, cnt8, interior + std::min(k, z128)));
            if (rk2 > hk) return false;
            int rm2 = wt_lookup(2, k - 1, cap_c(raw129, cnt8, interior));
            if (rm2 > et_km1) {
                et_km1 = rm2;
                if (mark + hk - et_km1 < next_limit) {
                    next_limit = mark + hk - et_km1;
                    if (mark + fb_nc > next_limit) return false;
                }
            }

            if (k >= 10 && eff_hk >= 129) {
                u64 m2 = ogr29_spec::mask_ones_above_in_word(eff_hk, 2);
                u64 d2 = nd[2] | m2;
                u32 p8 = pack16[d2 >> 48], p9 = pack16[(d2 >> 32) & 0xFFFFu];
                u32 c8 = p8 >> 16, c9 = p9 >> 16;
                u32 cnt10  = cnt8 + c8 + c9;
                u32 raw161 = raw129 + 32u * cnt8 + ((p8 + p9) & 0xFFFFu) + 16u * c8;
                int z160 = (r_max <= W_BMAP)
                         ? (z128 + popcnt64_hw((~nc[2]) & 0xFFFFFFFF00000000ULL & (~m2)))
                         : 160;
                int rk3 = wt_lookup(3, k, cap_c(raw161, cnt10, interior + std::min(k, z160)));
                if (rk3 > hk) return false;
                int rm3 = wt_lookup(3, k - 1, cap_c(raw161, cnt10, interior));
                if (rm3 > et_km1) {
                    et_km1 = rm3;
                    if (mark + hk - et_km1 < next_limit) {
                        next_limit = mark + hk - et_km1;
                        if (mark + fb_nc > next_limit) return false;
                    }
                }
            }
        }
    }
    return true;
}

// Inline outer-zone child refiner (zero function-call spill for k <= 6!):
template <int OUTER_WORDS, int CHOOSE_BITS = 16>
static __forceinline int eval_outer_child_v32_cold(
    u64 l0, u64 l1,
    const CanonicalSpecTables& spec,
    const V32HotContext* __restrict ctx,
    int nMarks, int next_d, int mark, int half_mark, int half2_mark,
    int next_limit, int fb_nc,
    const u64* __restrict nd, const u64* __restrict nc)
{
    static_assert(OUTER_WORDS == 5 || OUTER_WORDS == 6, "OUTER_WORDS must be 5 (320b) or 6 (384b)");
    static_assert(CHOOSE_BITS == 16 || CHOOSE_BITS == 18, "CHOOSE_BITS must be 16 or 18");
    constexpr int W_BMAP  = OUTER_WORDS * 64;
    constexpr int SHIFT_B = 64 - CHOOSE_BITS;
    const int M           = nMarks - 1;
    const int max_len     = spec.target_len[nMarks];
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    const int rem_segs    = M - next_d;
    const int k           = rem_segs + 1;
    const int r_max       = max_len - mark;

    int d1_fb = W_BMAP + 1;
    for (int w = 0; w < OUTER_WORDS; ++w) {
        if (nd[w] != ~0ULL) { d1_fb = (w << 6) + fb64_not_all1(nd[w]); break; }
    }
    if (rem_segs == 1) {
        int ex1 = max_len - d1_fb;
        if (ex1 < next_limit) next_limit = ex1;
        if (mark + fb_nc > next_limit) return 0;
    }

    int hk = r_max;
    if (r_max >= 1 && r_max <= W_BMAP) {
        hk = ogr29_spec::prev_avail_W(nc, r_max, W_BMAP);
        const u16* __restrict ml_row = &ctx->minlen32[(size_t)(nd[0] >> SHIFT_B) << 5];
        int L_k = (k == 1) ? fb_nc : std::max(d1_fb, (int)ml_row[k]);
        int min_hk = (next_d > half_depth2) ? std::max(L_k, half_mark + half2_mark + 1 - mark) : L_k;
        if (hk < min_hk) return 0;

        int eff_max = mark + hk;
        if (k == 1) {
            if (eff_max < next_limit) next_limit = eff_max;
        } else {
            int trim_outer = eff_max - (int)ml_row[k - 1];
            if (trim_outer < next_limit) next_limit = trim_outer;
            if (next_d > half_depth && next_d <= half_depth2) {
                int tmp = eff_max - 1 - half_mark - ((next_d < half_depth2) ? d1_fb : 0);
                if (tmp < next_limit) next_limit = tmp;
            } else if (next_d <= half_depth) {
                int tmp = (eff_max - 1 - (int)ml_row[half_depth - next_d] - (int)ml_row[half_depth2 - next_d]) / 2;
                if (tmp < next_limit) next_limit = tmp;
            }
        }
        if (mark + fb_nc > next_limit) return 0;

        int rem_q = k;
        int w_top = (hk - 1) >> 6;
        int r_kth = 0;
        for (int w = w_top; w >= 0; --w) {
            u64 zw = (~nc[w]) & (~ogr29_spec::mask_ones_above_in_word(hk, w));
            int pc = popcnt64_hw(zw);
            if (rem_q <= pc) {
                u64 bit_m = _pdep_u64(1ULL << (rem_q - 1), zw);
                r_kth = (w << 6) + (64 - ctz64_hw(bit_m));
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

    if (k >= ogr29_spec::CANON_MIN_WT_K) {
        if (ogr32_spec::late_applies(next_d, half_depth2, k))
            return late_gate_avx2(ctx, ctx->late[LATE_BANK_INDEX][k], hk, mark, fb_nc, next_limit, nd[0], nd[1], l0, l1) ? next_limit : 0;
        if (k >= OGR32_WT_KMIN && !eval_wt_v32_outer_cold<W_BMAP>(ctx, k, r_max, hk, fb_nc, mark, next_limit, nd, nc))
            return 0;
    }
    return next_limit;
}

// Inline Stage-2 register child refiner (`s2_192` & `s2_128`, `1 <= r_max <= 192 <= W_BMAP`, `next_d > half_depth2`).
// Standalone `__forceinline` function (zero `[&]` lambda captures so hot loop bitmaps stay 100% in GPRs!).
template <bool IS_128, int CHOOSE_BITS = 16>
static __forceinline bool refine_stage2_reg_v32(
    u64 l0, u64 l1,
    const V32HotContext* __restrict ctx,
    const u16* __restrict ml_s2,
    int M, int max_len, int sym_sum_p1,
    int& next_lim, int fb, int d1_fb, int next_d, int cur_mark,
    u64 nd0, u64 nd1, u64 nd2, u64 nc0, u64 nc1, u64 nc2)
{
    const int k     = M - next_d + 1;
    const int r_max = max_len - cur_mark;

    const u16* __restrict c16 = (CHOOSE_BITS == 16)
        ? &ml_s2[(size_t)(nd0 >> 48) << 4]
        : &ml_s2[(size_t)(nd0 >> (64 - CHOOSE_BITS)) << 5];
    const int L_k    = (k == 1) ? fb : std::max(d1_fb, (int)c16[k]);
    const int sym_lb = sym_sum_p1 - cur_mark;
    const int min_hk = (sym_lb > L_k) ? sym_lb : L_k;
    if (r_max < min_hk) return false;

    // Single-pass fused `hk = prev_avail` + `hk` Tail-Trim + Hardware BMI2 `PDEP` K-th Zero-Slot:
    int hk = 0;
    int max_pos = 0;
    if (r_max <= 64) {
        u64 z0 = (~nc0) & (~0ULL << (64 - r_max));
        if (!z0) return false;
        hk = 64 - ctz64_hw(z0);
        if (hk < min_hk) return false;
        if (k == 1) {
            int eff_max = cur_mark + hk;
            if (eff_max < next_lim) next_lim = eff_max;
            return (cur_mark + fb <= next_lim);
        }
        int trim_outer = cur_mark + hk - (int)c16[k - 1];
        if (trim_outer < next_lim) {
            next_lim = trim_outer;
            if (cur_mark + fb > next_lim) return false;
        }
        u64 b0 = _pdep_u64(1ULL << (k - 1), z0);
        if (!b0) return false;
        max_pos = cur_mark + 64 - ctz64_hw(b0);
    } else if constexpr (IS_128) {
        u64 z1 = (~nc1) & (~0ULL << (128 - r_max));
        u64 z0 = ~nc0;
        if (z1) {
            hk = 128 - ctz64_hw(z1);
            if (hk < min_hk) return false;
            if (k == 1) {
                int eff_max = cur_mark + hk;
                if (eff_max < next_lim) next_lim = eff_max;
                return (cur_mark + fb <= next_lim);
            }
            int trim_outer = cur_mark + hk - (int)c16[k - 1];
            if (trim_outer < next_lim) {
                next_lim = trim_outer;
                if (cur_mark + fb > next_lim) return false;
            }
            int pc1 = popcnt64_hw(z1);
            if (k <= pc1) {
                max_pos = cur_mark + 128 - ctz64_hw(_pdep_u64(1ULL << (k - 1), z1));
            } else {
                u64 b0 = _pdep_u64(1ULL << (k - pc1 - 1), z0);
                if (!b0) return false;
                max_pos = cur_mark + 64 - ctz64_hw(b0);
            }
        } else {
            if (!z0) return false;
            hk = 64 - ctz64_hw(z0);
            if (hk < min_hk) return false;
            if (k == 1) {
                int eff_max = cur_mark + hk;
                if (eff_max < next_lim) next_lim = eff_max;
                return (cur_mark + fb <= next_lim);
            }
            int trim_outer = cur_mark + hk - (int)c16[k - 1];
            if (trim_outer < next_lim) {
                next_lim = trim_outer;
                if (cur_mark + fb > next_lim) return false;
            }
            u64 b0 = _pdep_u64(1ULL << (k - 1), z0);
            if (!b0) return false;
            max_pos = cur_mark + 64 - ctz64_hw(b0);
        }
    } else {
        if (r_max <= 128) {
            u64 z1 = (~nc1) & (~0ULL << (128 - r_max));
            u64 z0 = ~nc0;
            if (z1) {
                hk = 128 - ctz64_hw(z1);
                if (hk < min_hk) return false;
                if (k == 1) {
                    int eff_max = cur_mark + hk;
                    if (eff_max < next_lim) next_lim = eff_max;
                    return (cur_mark + fb <= next_lim);
                }
                int trim_outer = cur_mark + hk - (int)c16[k - 1];
                if (trim_outer < next_lim) {
                    next_lim = trim_outer;
                    if (cur_mark + fb > next_lim) return false;
                }
                int pc1 = popcnt64_hw(z1);
                if (k <= pc1) {
                    max_pos = cur_mark + 128 - ctz64_hw(_pdep_u64(1ULL << (k - 1), z1));
                } else {
                    u64 b0 = _pdep_u64(1ULL << (k - pc1 - 1), z0);
                    if (!b0) return false;
                    max_pos = cur_mark + 64 - ctz64_hw(b0);
                }
            } else {
                if (!z0) return false;
                hk = 64 - ctz64_hw(z0);
                if (hk < min_hk) return false;
                if (k == 1) {
                    int eff_max = cur_mark + hk;
                    if (eff_max < next_lim) next_lim = eff_max;
                    return (cur_mark + fb <= next_lim);
                }
                int trim_outer = cur_mark + hk - (int)c16[k - 1];
                if (trim_outer < next_lim) {
                    next_lim = trim_outer;
                    if (cur_mark + fb > next_lim) return false;
                }
                u64 b0 = _pdep_u64(1ULL << (k - 1), z0);
                if (!b0) return false;
                max_pos = cur_mark + 64 - ctz64_hw(b0);
            }
        } else {
            u64 z2 = (~nc2) & (~0ULL << (192 - r_max));
            u64 z1 = ~nc1;
            u64 z0 = ~nc0;
            int pc2 = 0;
            if (z2) {
                hk = 192 - ctz64_hw(z2);
                pc2 = popcnt64_hw(z2);
            } else if (z1) {
                hk = 128 - ctz64_hw(z1);
            } else if (z0) {
                hk = 64 - ctz64_hw(z0);
            } else {
                return false;
            }
            if (hk < min_hk) return false;
            if (k == 1) {
                int eff_max = cur_mark + hk;
                if (eff_max < next_lim) next_lim = eff_max;
                return (cur_mark + fb <= next_lim);
            }
            int trim_outer = cur_mark + hk - (int)c16[k - 1];
            if (trim_outer < next_lim) {
                next_lim = trim_outer;
                if (cur_mark + fb > next_lim) return false;
            }
            if (k <= pc2) {
                max_pos = cur_mark + 192 - ctz64_hw(_pdep_u64(1ULL << (k - 1), z2));
            } else {
                int rem = k - pc2;
                int pc1 = popcnt64_hw(z1);
                if (rem <= pc1) {
                    max_pos = cur_mark + 128 - ctz64_hw(_pdep_u64(1ULL << (rem - 1), z1));
                } else {
                    u64 b0 = _pdep_u64(1ULL << (rem - pc1 - 1), z0);
                    if (!b0) return false;
                    max_pos = cur_mark + 64 - ctz64_hw(b0);
                }
            }
        }
    }

    if (max_pos < next_lim) {
        next_lim = max_pos;
        if (cur_mark + fb > next_lim) return false;
    }

    if (k >= ogr29_spec::CANON_MIN_WT_K) {
        // Stage 2 is only entered past the canonical midpoint (next_d > half_depth2), so the late rule applies for every k <= LATE_KMAX.
        if (k >= ogr32_spec::LATE_USE_KMIN && k <= ogr32_spec::LATE_USE_KMAX)
            return late_gate_avx2(ctx, ctx->late[LATE_BANK_INDEX][k], hk, cur_mark, fb, next_lim, nd0, nd1, l0, l1);
        if (k >= OGR32_WT_KMIN && !eval_wt_v32_stage2_cold(ctx, k, hk, fb, cur_mark, next_lim, nd0, nd1, nd2, nc0, nc1, nc2))
            return false;
    }
    return true;
}

// ============================================================================
// Compile-Time Width-Specialized Champion Worker (`OUTER_WORDS = 5` vs `6`):
//   - `OUTER_WORDS == 5` (`W_bmap = 320`, `L_max <= 640`, orders 20..29):
//     Zero `l5/d5/c5`, zero `s0_384`, zero `ent320` pop branches!
//   - `OUTER_WORDS == 6` (`W_bmap = 384`, `641 <= L_max <= 768`, OGR-30):
//     Full `384b -> 320b -> 192b -> 128b -> leaf_m1` lossless GPR cascade!
// ============================================================================
#define V32_FILL_STATE(ks) do { \
    std::memset(&(ks), 0, sizeof(ks)); \
    (ks).magic = V32KernelState::MAGIC; (ks).nMarks = nMarks; (ks).words = OUTER_WORDS; \
    (ks).ndiffs = stopdepth; (ks).depth = depth; \
    (ks).ent320 = ent320; (ks).ent192 = ent192; (ks).ent128 = ent128; \
    (ks).half_mark = half_mark; (ks).half2_mark = half2_mark; (ks).sym_sum_p1 = sym_sum_p1; \
    (ks).first_len = res.first_len; \
    (ks).nodes = nodes; (ks).found = res.found; (ks).digest = res.solution_digest; \
    for (int i_ = 0; i_ < stopdepth; ++i_) (ks).diffs[i_] = wu.diffs[i_]; \
    std::memcpy((ks).first_marks, res.first_marks, sizeof(res.first_marks)); \
    (ks).l[0] = l0; (ks).l[1] = l1; (ks).l[2] = l2; (ks).l[3] = l3; (ks).l[4] = l4; (ks).l[5] = l5; \
    (ks).d[0] = d0; (ks).d[1] = d1; (ks).d[2] = d2; (ks).d[3] = d3; (ks).d[4] = d4; (ks).d[5] = d5; \
    (ks).c[0] = c0; (ks).c[1] = c1; (ks).c[2] = c2; (ks).c[3] = c3; (ks).c[4] = c4; (ks).c[5] = c5; \
    for (int i_ = 0; i_ < 32; ++i_) { \
        (ks).fr[i_].mark = L[i_].mark; (ks).fr[i_].limit = L[i_].limit; \
        for (int w_ = 0; w_ < OUTER_WORDS; ++w_) { (ks).fr[i_].list[w_] = L[i_].list[w_]; (ks).fr[i_].comp[w_] = L[i_].comp[w_]; } \
    } \
} while (0)

#define V32_POLL() do { if constexpr (MODE == 1) { if (--poll_budget < 0) { \
    poll_budget = ctl->poll_every; \
    if (bad_resume) { res.status = StubStatus::InvalidStateContract; goto done; } \
    const bool stop_ = ctl->stop.load(std::memory_order_relaxed); \
    const u64 gen_ = ctl->snap_gen.load(std::memory_order_relaxed); \
    if (stop_ || gen_ != last_gen) { \
        last_gen = gen_; \
        V32KernelState ks_; V32_FILL_STATE(ks_); \
        if (stop_) { if (wu.suspend_out) v32_snapshot_encode(ks_, *wu.suspend_out); res.suspended = true; goto done; } \
        if (wu.publish) { V32StubSnapshot sn_; v32_snapshot_encode(ks_, sn_); wu.publish(wu.publish_user, sn_); } \
    } } } } while (0)

// MODE 0: plain search. MODE 1: suspendable / resumable (polls V32StubControl at backtracks).
// MODE 2: probe -- marks[] receives every placement at depth `diffs.size()+1` that MODE 0 would count as a
// node (the per-node accounting site), without searching below it.
template <int OUTER_WORDS, int CHOOSE_BITS = 16, int MODE = 0>
static __declspec(noinline) void execute_champion_v32_kernel(
    const CanonicalSpecTables& spec,
    const V32HotContext* __restrict ctx,
    const V32StubWorkunit& wu,
    V32StubResultRecord& res,
    const V32KernelState* rs = nullptr,
    u8* probe_marks = nullptr)
{
    static_assert(OUTER_WORDS == 5 || OUTER_WORDS == 6, "OUTER_WORDS must be 5 or 6");
    static_assert(MODE >= 0 && MODE <= 2, "MODE must be 0, 1 or 2");
    static_assert(CHOOSE_BITS == 16 || CHOOSE_BITS == 18, "CHOOSE_BITS must be 16 or 18");
    constexpr int W_BMAP  = OUTER_WORDS * 64;
    constexpr int SHIFT_B = 64 - CHOOSE_BITS;

    const int nMarks       = wu.nMarks;
    if (!ctx->late_exact[nMarks]) { res.status = StubStatus::InvalidTables; return; }
    const int M            = nMarks - 1;
    const int max_len      = spec.target_len[nMarks];
    const int midseg_sz    = 2 - (M & 1);
    const int half_depth   = (M - midseg_sz) / 2;
    const int half_depth2  = half_depth + midseg_sz;
    const int stopdepth    = (int)wu.diffs.size();
    const bool stop_first  = wu.stop_on_first;
    const int d_start      = M - 15;
    const int d_u8_min     = (d_start > 1) ? d_start : 1;

    const u16* __restrict base_lim = spec.base_limit[nMarks];
    const u8*  __restrict pch_u8   = spec.pchoose_u8_16[nMarks].data();
    const u16* __restrict pch_u16  = spec.pchoose_u16[nMarks].data();
    const u16* __restrict ml_s2    = (CHOOSE_BITS == 16) ? ctx->choose16 : ctx->minlen32.data();

    auto limit_any = [=](u64 d0_in, int d_in) -> int {
        size_t idx = (size_t)(d0_in >> SHIFT_B);
        if (d_in >= d_u8_min) return (int)base_lim[d_in] - (int)pch_u8[(idx << 4) + (d_in - d_start)];
        return (int)pch_u16[(idx << 5) + d_in];
    };

    // Unconditional Stage-2 limit lookup (`d > half_depth2` ALWAYS satisfies `d >= max(1, M - 15)` for M <= 31!):
    auto limit_s2 = [=](u64 d0_in, int d_in) -> int {
        size_t idx = (size_t)(d0_in >> SHIFT_B);
        return (int)base_lim[d_in] - (int)pch_u8[(idx << 4) + (d_in - d_start)];
    };

    struct Frame {
        u64 list[OUTER_WORDS];
        u64 comp[OUTER_WORDS];
        int mark;
        int limit;
    };
    Frame L[32]{};

    bool bad_resume = false;   // a resumed state (checkpoint with valid CRCs but inconsistent contents) produced an invalid ruler: the stub is rejected, not the process killed
    auto record_solution = [&](int final_mark, int penult_mark_override = -1) {
        int sol[32]{};
        sol[0] = 0;
        for (int i = 1; i < M; ++i) sol[i] = L[i].mark;
        if (penult_mark_override >= 0) sol[M - 1] = penult_mark_override;
        sol[M] = final_mark;
        if (!ogr29_spec::verify_canonical_golomb_marks(sol, nMarks, max_len)) {
            if constexpr (MODE == 1) if (rs) { bad_resume = true; return; }
            fprintf(stderr, "FATAL: V32 Champion emitted invalid Golomb witness at nMarks=%d len=%d!\n",
                    nMarks, final_mark);
            std::abort();
        }
        res.solution_digest ^= ogr29_spec::hash_ruler_marks(0ULL, sol, nMarks);
        if (res.found == 0) {
            res.first_len = final_mark;
            std::memcpy(res.first_marks, sol, sizeof(int) * nMarks);
        }
        ++res.found;
    };

    u64 l0 = 0, l1 = 0, l2 = 0, l3 = 0, l4 = 0, l5 = 0;
    u64 d0 = 0, d1 = 0, d2 = 0, d3 = 0, d4 = 0, d5 = 0;
    u64 c0 = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 0, c5 = 0;
    (void)l5; (void)d5; (void)c5;

    int mark = 0, depth = 1;
    int half_mark = 0, half2_mark = 0;
    u64 nb = (depth < M) ? 1ULL : 0ULL;

    L[1].limit = limit_any(0ULL, 1);

    int poll_budget = wu.ctl ? wu.ctl->poll_every : 0;
    V32StubControl* const ctl = wu.ctl;
    u64 last_gen = 0;   // 0: a stub started after a snapshot request (snap_gen != 0) publishes its state at the first poll

    // Replay validated positive stub diffs (skipped when resuming a captured state):
    if (!rs) for (; depth <= stopdepth; ) {
        int s = wu.diffs[depth - 1];
        const int gap_s = s;
        if ((mark += s) > L[depth].limit) return;
        while (s >= 64) {
            if (s == 64 && (c0 & 1ULL)) return;
            if constexpr (OUTER_WORDS == 6) {
                c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = c5; c5 = 0ULL;
                l5 = l4; l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb;
            } else {
                c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = 0ULL;
                l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb;
            }
            nb = 0ULL; s -= 64;
        }
        if (s > 0) {
            if (c0 & (1ULL << (64 - s))) return;
            int ss = 64 - s;
            if constexpr (OUTER_WORDS == 6) l5 = (l5 >> s) | (l4 << ss);
            l4 = (l4 >> s) | (l3 << ss); l3 = (l3 >> s) | (l2 << ss);
            l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss);
            l0 = (l0 >> s) | (nb << ss);
            c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss);
            c2 = (c2 << s) | (c3 >> ss); c3 = (c3 << s) | (c4 >> ss);
            if constexpr (OUTER_WORDS == 6) { c4 = (c4 << s) | (c5 >> ss); c5 <<= s; }
            else                            { c4 <<= s; }
            nb = 0ULL;
        }
        L[depth].mark = mark;
        if (depth == half_depth)  half_mark  = mark;
        if (depth == half_depth2) half2_mark = mark;
        L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2; L[depth].list[3] = l3; L[depth].list[4] = l4;
        L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2; L[depth].comp[3] = c3; L[depth].comp[4] = c4;
        if constexpr (OUTER_WORDS == 6) { L[depth].list[5] = l5; L[depth].comp[5] = c5; }

        if (depth == M) {
            if (mark >= half_mark + half2_mark + 1) record_solution(mark);
            return;
        }

        d0 |= l0; d1 |= l1; d2 |= l2; d3 |= l3; d4 |= l4;
        c0 |= d0; c1 |= d1; c2 |= d2; c3 |= d3; c4 |= d4;
        if constexpr (OUTER_WORDS == 6) { d5 |= l5; c5 |= d5; }

        int next_d = depth + 1;
        u64 nd[OUTER_WORDS], nc[OUTER_WORDS];
        nd[0] = d0; nd[1] = d1; nd[2] = d2; nd[3] = d3; nd[4] = d4;
        nc[0] = c0; nc[1] = c1; nc[2] = c2; nc[3] = c3; nc[4] = c4;
        if constexpr (OUTER_WORDS == 6) { nd[5] = d5; nc[5] = c5; }

        int fb = (c0 != ~0ULL) ? fb64_not_all1(c0) : ogr29_spec::firstblank_W(nc, OUTER_WORDS);
        int nlim = ogr32_spec::compute_canonical_child_limit_v32(spec, ctx->late_exact[nMarks], nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, gap_s);
        if (mark + fb > nlim) return;

        nb = (next_d < M) ? 1ULL : 0ULL;
        depth = next_d;
        L[depth].limit = nlim;
        L[depth].mark  = mark;
    }

    u64 nodes = 0;
    [[maybe_unused]] const int thresh320 = max_len - 320;
    const int thresh192 = max_len - 192;
    const int thresh128 = max_len - 128;
    [[maybe_unused]] int ent320 = 99;
    int ent192 = 99, ent128 = 99;
    int sym_sum_p1 = half_mark + half2_mark + 1;

    if constexpr (MODE == 1) {
        if (rs) {
            depth = rs->depth; ent320 = rs->ent320; ent192 = rs->ent192; ent128 = rs->ent128;
            half_mark = rs->half_mark; half2_mark = rs->half2_mark; sym_sum_p1 = rs->sym_sum_p1;
            nodes = rs->nodes; res.found = rs->found; res.solution_digest = rs->digest; res.first_len = rs->first_len;
            std::memcpy(res.first_marks, rs->first_marks, sizeof(res.first_marks));
            for (int i = 0; i < 32; ++i) {
                L[i].mark = rs->fr[i].mark; L[i].limit = rs->fr[i].limit;
                for (int w = 0; w < OUTER_WORDS; ++w) { L[i].list[w] = rs->fr[i].list[w]; L[i].comp[w] = rs->fr[i].comp[w]; }
            }
            l0 = rs->l[0]; l1 = rs->l[1]; l2 = rs->l[2]; l3 = rs->l[3]; l4 = rs->l[4]; l5 = rs->l[5];
            d0 = rs->d[0]; d1 = rs->d[1]; d2 = rs->d[2]; d3 = rs->d[3]; d4 = rs->d[4]; d5 = rs->d[5];
            c0 = rs->c[0]; c1 = rs->c[1]; c2 = rs->c[2]; c3 = rs->c[3]; c4 = rs->c[4]; c5 = rs->c[5];
            nb = 0ULL;
            goto bt_resume;
        }
    }

    if constexpr (OUTER_WORDS == 6) {
        if (depth > half_depth2 && mark >= thresh320) {
            ent320 = depth;
            if (mark >= thresh192) {
                ent192 = depth;
                if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
                if (mark >= thresh128) { ent128 = depth; goto s2_128; }
                goto s2_192;
            }
            goto s1_320;
        }
        goto s0_384;
    } else {
        if (depth > half_depth2 && mark >= thresh192) {
            ent192 = depth;
            if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
            if (mark >= thresh128) { ent128 = depth; goto s2_128; }
            goto s2_192;
        }
        goto s1_320;
    }

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4102) // unreferenced label s0_384 in OUTER_WORDS==5 specialization
#endif
s0_384:
    if constexpr (OUTER_WORDS == 6) {
        int limit = L[depth].limit;
        mark = L[depth].mark;
        for (;;) {
            if (c0 < ~1ULL) {
                int s = fb64_not_all1(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l5 = (l5 >> s) | (l4 << ss); l4 = (l4 >> s) | (l3 << ss);
                l3 = (l3 >> s) | (l2 << ss); l2 = (l2 >> s) | (l1 << ss);
                l1 = (l1 >> s) | (l0 << ss); l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss);
                c2 = (c2 << s) | (c3 >> ss); c3 = (c3 << s) | (c4 >> ss);
                c4 = (c4 << s) | (c5 >> ss); c5 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = c5; c5 = 0ULL;
                l5 = l4; l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb;
                nb = 0ULL;
                if (a1) continue;
            }
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_first) goto done;
                }
                continue;
            }
            if (depth == half_depth)  half_mark = mark;
            if (depth == half_depth2) { half2_mark = mark; sym_sum_p1 = half_mark + half2_mark + 1; }

            ++nodes;
            if constexpr (MODE == 2) { probe_marks[mark] = 1; continue; }

            u64 nd0 = d0 | l0;
            if (mark > limit_any(nd0, depth)) continue;

            int next_d = depth + 1;
            int next_lim = (next_d == M) ? max_len : limit_any(nd0, next_d);
            if (next_d > half_depth && next_d <= half_depth2) {
                int temp = (max_len - 1) - half_mark;
                if (next_d < half_depth2) temp -= fb32_top_hw(nd0);
                if (temp < next_lim) next_lim = temp;
            }

            u64 nc0 = c0 | nd0;
            u64 nd[6], nc[6];
            int fb;
            if (next_d != M - 1 && nc0 < ~1ULL) {
                fb = fb64_not_all1(nc0);
                if (mark + fb > next_lim) continue;
                nd[0] = nd0; nd[1] = d1 | l1; nd[2] = d2 | l2; nd[3] = d3 | l3; nd[4] = d4 | l4; nd[5] = d5 | l5;
                nc[0] = nc0; nc[1] = c1 | nd[1]; nc[2] = c2 | nd[2]; nc[3] = c3 | nd[3]; nc[4] = c4 | nd[4]; nc[5] = c5 | nd[5];
            } else {
                nd[0] = nd0; nd[1] = d1 | l1; nd[2] = d2 | l2; nd[3] = d3 | l3; nd[4] = d4 | l4; nd[5] = d5 | l5;
                nc[0] = nc0; nc[1] = c1 | nd[1]; nc[2] = c2 | nd[2]; nc[3] = c3 | nd[3]; nc[4] = c4 | nd[4]; nc[5] = c5 | nd[5];
                fb = (nc0 != ~0ULL) ? fb64_not_all1(nc0) : ogr29_spec::firstblank_W(nc, 6);
                if (next_d != M - 1 && mark + fb > next_lim) continue;
            }
            next_lim = eval_outer_child_v32_cold<6, CHOOSE_BITS>(l0, l1, spec, ctx, nMarks, next_d, mark, half_mark, half2_mark, next_lim, fb, nd, nc);
            if (mark + fb > next_lim) continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2;
            L[depth].list[3] = l3; L[depth].list[4] = l4; L[depth].list[5] = l5;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2;
            L[depth].comp[3] = c3; L[depth].comp[4] = c4; L[depth].comp[5] = c5;

            d0 = nd[0]; d1 = nd[1]; d2 = nd[2]; d3 = nd[3]; d4 = nd[4]; d5 = nd[5];
            c0 = nc[0]; c1 = nc[1]; c2 = nc[2]; c3 = nc[3]; c4 = nc[4]; c5 = nc[5];
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth > half_depth2 && mark >= thresh320) {
                ent320 = depth;
                if (mark >= thresh192) {
                    ent192 = depth;
                    if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
                    if (mark >= thresh128) { ent128 = depth; goto s2_128; }
                    goto s2_192;
                }
                goto s1_320;
            }
        }
        --depth;
        if (depth <= stopdepth) goto done;
        V32_POLL();
        l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2];
        l3 = L[depth].list[3]; l4 = L[depth].list[4]; l5 = L[depth].list[5];
        d0 &= ~l0; d1 &= ~l1; d2 &= ~l2; d3 &= ~l3; d4 &= ~l4; d5 &= ~l5;
        c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2];
        c3 = L[depth].comp[3]; c4 = L[depth].comp[4]; c5 = L[depth].comp[5];
        nb = 0ULL;
        goto s0_384;
    }

s1_320:
    {
        int limit = L[depth].limit;
        mark = L[depth].mark;
        for (;;) {
            if (c0 < ~1ULL) {
                int s = fb64_not_all1(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l4 = (l4 >> s) | (l3 << ss); l3 = (l3 >> s) | (l2 << ss);
                l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss);
                l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss);
                c2 = (c2 << s) | (c3 >> ss); c3 = (c3 << s) | (c4 >> ss);
                c4 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = 0ULL;
                l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb;
                nb = 0ULL;
                if (a1) continue;
            }
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_first) goto done;
                }
                continue;
            }
            if (depth == half_depth)  half_mark = mark;
            if (depth == half_depth2) { half2_mark = mark; sym_sum_p1 = half_mark + half2_mark + 1; }

            ++nodes;
            if constexpr (MODE == 2) { probe_marks[mark] = 1; continue; }

            u64 nd0 = d0 | l0;
            if (mark > limit_any(nd0, depth)) continue;

            int next_d = depth + 1;
            int next_lim = (next_d == M) ? max_len : limit_any(nd0, next_d);
            if (next_d > half_depth && next_d <= half_depth2) {
                int temp = (max_len - 1) - half_mark;
                if (next_d < half_depth2) temp -= fb32_top_hw(nd0);
                if (temp < next_lim) next_lim = temp;
            }

            u64 nc0 = c0 | nd0;
            u64 nd[OUTER_WORDS], nc[OUTER_WORDS];
            int fb;
            if (next_d != M - 1 && nc0 < ~1ULL) {
                fb = fb64_not_all1(nc0);
                if (mark + fb > next_lim) continue;
                nd[0] = nd0; nd[1] = d1 | l1; nd[2] = d2 | l2; nd[3] = d3 | l3; nd[4] = d4 | l4;
                nc[0] = nc0; nc[1] = c1 | nd[1]; nc[2] = c2 | nd[2]; nc[3] = c3 | nd[3]; nc[4] = c4 | nd[4];
                if constexpr (OUTER_WORDS == 6) { nd[5] = ~0ULL; nc[5] = ~0ULL; }
            } else {
                nd[0] = nd0; nd[1] = d1 | l1; nd[2] = d2 | l2; nd[3] = d3 | l3; nd[4] = d4 | l4;
                nc[0] = nc0; nc[1] = c1 | nd[1]; nc[2] = c2 | nd[2]; nc[3] = c3 | nd[3]; nc[4] = c4 | nd[4];
                if constexpr (OUTER_WORDS == 6) { nd[5] = ~0ULL; nc[5] = ~0ULL; }
                fb = (nc0 != ~0ULL) ? fb64_not_all1(nc0) : ogr29_spec::firstblank_W(nc, OUTER_WORDS);
                if (next_d != M - 1 && mark + fb > next_lim) continue;
            }
            next_lim = eval_outer_child_v32_cold<OUTER_WORDS, CHOOSE_BITS>(l0, l1, spec, ctx, nMarks, next_d, mark, half_mark, half2_mark, next_lim, fb, nd, nc);
            if (mark + fb > next_lim) continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2; L[depth].list[3] = l3; L[depth].list[4] = l4;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2; L[depth].comp[3] = c3; L[depth].comp[4] = c4;

            d0 = nd[0]; d1 = nd[1]; d2 = nd[2]; d3 = nd[3]; d4 = nd[4];
            c0 = nc[0]; c1 = nc[1]; c2 = nc[2]; c3 = nc[3]; c4 = nc[4];
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth > half_depth2 && mark >= thresh192) {
                ent192 = depth;
                if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
                if (mark >= thresh128) { ent128 = depth; goto s2_128; }
                goto s2_192;
            }
        }
        --depth;
        if (depth <= stopdepth) goto done;
        V32_POLL();
        if constexpr (OUTER_WORDS == 6) {
            if (depth < ent320) {
                ent320 = 99;
                l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2];
                l3 = L[depth].list[3]; l4 = L[depth].list[4]; l5 = L[depth].list[5];
                d0 &= ~l0; d1 &= ~l1; d2 &= ~l2; d3 &= ~l3; d4 &= ~l4; d5 &= ~l5;
                c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2];
                c3 = L[depth].comp[3]; c4 = L[depth].comp[4]; c5 = L[depth].comp[5];
                nb = 0ULL;
                goto s0_384;
            }
        }
        l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2]; l3 = L[depth].list[3]; l4 = L[depth].list[4];
        d0 &= ~l0; d1 &= ~l1; d2 &= ~l2; d3 &= ~l3; d4 &= ~l4;
        c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2]; c3 = L[depth].comp[3]; c4 = L[depth].comp[4];
        nb = 0ULL;
        goto s1_320;
    }

s2_192:
    {
        int limit = L[depth].limit;
        mark = L[depth].mark;
        for (;;) {
            if (c0 < ~1ULL) {
                int s = fb64_not_all1(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss); l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss); c2 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = c2; c2 = 0ULL;
                l2 = l1; l1 = l0; l0 = nb;
                nb = 0ULL;
                if (a1) continue;
            }
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_first) goto done;
                }
                continue;
            }
            ++nodes;
            if constexpr (MODE == 2) { probe_marks[mark] = 1; continue; }

            u64 nd0 = d0 | l0;
            if (mark > limit_s2(nd0, depth)) continue;

            int next_d = depth + 1;
            int next_lim = (next_d == M) ? max_len : limit_s2(nd0, next_d);
            u64 nc0 = c0 | nd0;
            u64 nd1, nd2, nc1, nc2;
            int fb, d1_fb;

            if (next_d != M - 1 && nc0 < ~1ULL) {
                fb = fb64_not_all1(nc0);
                if (mark + fb > next_lim) continue;
                nd1 = d1 | l1; nd2 = d2 | l2;
                nc1 = c1 | nd1; nc2 = c2 | nd2;
                d1_fb = fb64_not_all1(nd0);
            } else {
                nd1 = d1 | l1; nd2 = d2 | l2;
                nc1 = c1 | nd1; nc2 = c2 | nd2;
                d1_fb = (nd0 != ~0ULL) ? fb64_not_all1(nd0)
                      : ((nd1 != ~0ULL) ? (64 + fb64_not_all1(nd1))
                      : ((nd2 != ~0ULL) ? (128 + fb64_not_all1(nd2)) : (W_BMAP + 1)));
                if (next_d == M - 1) {
                    int ex1 = max_len - d1_fb;
                    if (ex1 < next_lim) next_lim = ex1;
                }
                fb = (nc0 != ~0ULL) ? fb64_not_all1(nc0)
                   : ((nc1 != ~0ULL) ? (64 + fb64_not_all1(nc1))
                   : ((nc2 != ~0ULL) ? (128 + fb64_not_all1(nc2)) : (W_BMAP + 1)));
                if (mark + fb > next_lim) continue;
            }

            if (!refine_stage2_reg_v32<false, CHOOSE_BITS>(l0, l1, ctx, ml_s2, M, max_len, sym_sum_p1, next_lim, fb, d1_fb, next_d, mark, nd0, nd1, nd2, nc0, nc1, nc2))
                continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2;

            d0 = nd0; d1 = nd1; d2 = nd2;
            c0 = nc0; c1 = nc1; c2 = nc2;
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
            if (mark >= thresh128) { ent128 = depth; goto s2_128; }
        }
        --depth;
        if (depth <= stopdepth) goto done;
        V32_POLL();
        if (depth < ent192) {
            ent192 = 99;
            if constexpr (OUTER_WORDS == 6) {
                if (depth < ent320) {
                    ent320 = 99;
                    l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2];
                    l3 = L[depth].list[3]; l4 = L[depth].list[4]; l5 = L[depth].list[5];
                    d0 &= ~l0; d1 &= ~l1; d2 &= ~l2; d3 &= ~l3; d4 &= ~l4; d5 &= ~l5;
                    c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2];
                    c3 = L[depth].comp[3]; c4 = L[depth].comp[4]; c5 = L[depth].comp[5];
                    nb = 0ULL;
                    goto s0_384;
                }
            }
            l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2]; l3 = L[depth].list[3]; l4 = L[depth].list[4];
            d0 &= ~l0; d1 &= ~l1; d2 &= ~l2; d3 &= ~l3; d4 &= ~l4;
            c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2]; c3 = L[depth].comp[3]; c4 = L[depth].comp[4];
            nb = 0ULL;
            goto s1_320;
        }
        l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2];
        d0 &= ~l0; d1 &= ~l1; d2 &= ~l2;
        c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2];
        nb = 0ULL;
        goto s2_192;
    }

s2_128:
    {
        int limit = L[depth].limit;
        mark = L[depth].mark;
        for (;;) {
            if (c0 < ~1ULL) {
                int s = fb64_not_all1(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l1 = (l1 >> s) | (l0 << ss); l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = 0ULL; l1 = l0; l0 = nb; nb = 0ULL;
                if (a1) continue;
            }
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_first) goto done;
                }
                continue;
            }
            ++nodes;
            if constexpr (MODE == 2) { probe_marks[mark] = 1; continue; }

            u64 nd0 = d0 | l0;
            if (mark > limit_s2(nd0, depth)) continue;

            int next_d = depth + 1;
            int next_lim = (next_d == M) ? max_len : limit_s2(nd0, next_d);
            u64 nc0 = c0 | nd0;
            u64 nd1, nc1;
            int fb, d1_fb;

            if (next_d != M - 1 && nc0 < ~1ULL) {
                fb = fb64_not_all1(nc0);
                if (mark + fb > next_lim) continue;
                nd1 = d1 | l1;
                nc1 = c1 | nd1;
                d1_fb = fb64_not_all1(nd0);
            } else {
                nd1 = d1 | l1;
                nc1 = c1 | nd1;
                d1_fb = (nd0 != ~0ULL) ? fb64_not_all1(nd0)
                      : ((nd1 != ~0ULL) ? (64 + fb64_not_all1(nd1)) : (W_BMAP + 1));
                if (next_d == M - 1) {
                    int ex1 = max_len - d1_fb;
                    if (ex1 < next_lim) next_lim = ex1;
                }
                fb = (nc0 != ~0ULL) ? fb64_not_all1(nc0)
                   : ((nc1 != ~0ULL) ? (64 + fb64_not_all1(nc1)) : (W_BMAP + 1));
                if (mark + fb > next_lim) continue;
            }

            if (!refine_stage2_reg_v32<true, CHOOSE_BITS>(l0, l1, ctx, ml_s2, M, max_len, sym_sum_p1, next_lim, fb, d1_fb, next_d, mark, nd0, nd1, 0ULL, nc0, nc1, 0ULL))
                continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1;

            d0 = nd0; d1 = nd1;
            c0 = nc0; c1 = nc1;
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
        }
        --depth;
        if (depth <= stopdepth) goto done;
        V32_POLL();
        if (depth < ent128) {
            ent128 = 99;
            if (depth < ent192) {
                ent192 = 99;
                if constexpr (OUTER_WORDS == 6) {
                    if (depth < ent320) {
                        ent320 = 99;
                        l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2];
                        l3 = L[depth].list[3]; l4 = L[depth].list[4]; l5 = L[depth].list[5];
                        d0 &= ~l0; d1 &= ~l1; d2 &= ~l2; d3 &= ~l3; d4 &= ~l4; d5 &= ~l5;
                        c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2];
                        c3 = L[depth].comp[3]; c4 = L[depth].comp[4]; c5 = L[depth].comp[5];
                        nb = 0ULL;
                        goto s0_384;
                    }
                }
                l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2]; l3 = L[depth].list[3]; l4 = L[depth].list[4];
                d0 &= ~l0; d1 &= ~l1; d2 &= ~l2; d3 &= ~l3; d4 &= ~l4;
                c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2]; c3 = L[depth].comp[3]; c4 = L[depth].comp[4];
                nb = 0ULL;
                goto s1_320;
            }
            l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2];
            d0 &= ~l0; d1 &= ~l1; d2 &= ~l2;
            c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2];
            nb = 0ULL;
            goto s2_192;
        }
        l0 = L[depth].list[0]; l1 = L[depth].list[1];
        d0 &= ~l0; d1 &= ~l1;
        c0 = L[depth].comp[0]; c1 = L[depth].comp[1];
        nb = 0ULL;
        goto s2_128;
    }

leaf_m1:
    {
        int base_mk = L[depth].mark;
        int lim     = L[depth].limit;
        int r_max   = max_len - base_mk; // 1 .. 64
        int dmax    = lim - base_mk;
        if (dmax > 64) dmax = 64;
        if (dmax > 0) {
            u64 inv_c0   = ~c0;
            u64 valid_d1 = inv_c0 & (~0ULL << (64 - dmax));
            if constexpr (MODE == 2) {
                for (u64 t_ = valid_d1; t_; t_ &= t_ - 1) probe_marks[base_mk + clz64_hw(t_) + 1] = 1;
            } else
            if (valid_d1 != 0) {
                u64 valid_tau = inv_c0 & (~0ULL << (64 - r_max));
                if (_blsr_u64(valid_tau) == 0ULL) {
                    nodes += popcnt64_hw(valid_d1);
                } else {
                    u64 tmp = valid_d1;
                    while (tmp) {
                        int delta = clz64_hw(tmp) + 1;
                        ++nodes;
                        int m_m1 = base_mk + delta;
                        int rem  = max_len - m_m1;
                        u64 after_mask = (delta < 64) ? ((1ULL << (64 - delta)) - 1ULL) : 0ULL;
                        if (rem > 0 && (valid_tau & after_mask)) {
                            u64 l0_M  = (l0 >> delta) | (1ULL << (64 - delta));
                            u64 nd0_M = d0 | l0_M;
                            if (m_m1 <= limit_s2(nd0_M, M - 1)) {
                                u64 c0_M = (c0 << delta) | nd0_M;
                                int min_s = std::max(1, sym_sum_p1 - m_m1);
                                if (min_s <= rem) {
                                    u64 hi_m  = (min_s == 1) ? ~0ULL : ((1ULL << (65 - min_s)) - 1ULL);
                                    u64 lo_m  = ~0ULL << (64 - rem);
                                    u64 win_M = (~c0_M) & hi_m & lo_m;
                                    while (win_M) {
                                        int s_fin = clz64_hw(win_M) + 1;
                                        record_solution(m_m1 + s_fin, m_m1);
                                        if (stop_first) goto done;
                                        win_M &= ~(1ULL << (64 - s_fin));
                                    }
                                }
                            }
                        } else {
                            nodes += popcnt64_hw(tmp & after_mask);
                            break;
                        }
                        tmp &= after_mask;
                    }
                }
            }
        }
    }

    --depth;
    if (depth <= stopdepth) goto done;
    V32_POLL();
bt_resume:
    {
        if (depth < ent128) {
            ent128 = 99;
            if (depth < ent192) {
                ent192 = 99;
                if constexpr (OUTER_WORDS == 6) {
                    if (depth < ent320) {
                        ent320 = 99;
                        l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2];
                        l3 = L[depth].list[3]; l4 = L[depth].list[4]; l5 = L[depth].list[5];
                        d0 &= ~l0; d1 &= ~l1; d2 &= ~l2; d3 &= ~l3; d4 &= ~l4; d5 &= ~l5;
                        c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2];
                        c3 = L[depth].comp[3]; c4 = L[depth].comp[4]; c5 = L[depth].comp[5];
                        nb = 0ULL;
                        goto s0_384;
                    }
                }
                l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2]; l3 = L[depth].list[3]; l4 = L[depth].list[4];
                d0 &= ~l0; d1 &= ~l1; d2 &= ~l2; d3 &= ~l3; d4 &= ~l4;
                c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2]; c3 = L[depth].comp[3]; c4 = L[depth].comp[4];
                nb = 0ULL;
                goto s1_320;
            }
            l0 = L[depth].list[0]; l1 = L[depth].list[1]; l2 = L[depth].list[2];
            d0 &= ~l0; d1 &= ~l1; d2 &= ~l2;
            c0 = L[depth].comp[0]; c1 = L[depth].comp[1]; c2 = L[depth].comp[2];
            nb = 0ULL;
            goto s2_192;
        }
        l0 = L[depth].list[0]; l1 = L[depth].list[1];
        d0 &= ~l0; d1 &= ~l1;
        c0 = L[depth].comp[0]; c1 = L[depth].comp[1];
        nb = 0ULL;
        goto s2_128;
    }

done:
    res.nodes = nodes;
    if (bad_resume) res.status = StubStatus::InvalidStateContract;
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
}

// ============================================================================
// V32ChampionEngine: Verified Table Lifecycle & Stateless Worker Entry Point
// ============================================================================
class V32ChampionEngine {
public:
    // Hardened v3.1.1 cache format ("OV32"):
    //   - Stores ONLY primary tables (`dts_sum`, `choose16`, `minlen_tbl`, `wt_minlen[0..3][2..28]`)
    //     authenticated by a trailing IEEE CRC-32 over the complete serialized byte payload.
    //   - Rebuilds ALL derived fields (`lb_segs`, `target_len`, `et_pack8`, `et_pack16`, `wt_cut`,
    //     `base_limit`, `pchoose_u16`, `pchoose_u8_16`, `minlen32`, `wt_off`, `wt_flat`) from
    //     trusted specification constants and verified primary tables on every load!
    static constexpr u32 CACHE_MAGIC = 0x3233574Fu; // "OW32" (distinct from the v3.1.1 "OV32" engine-local cache)

    bool init(const char* cache_path = "obj/v32_b16_tables.cache",
              bool force_cold_rebuild = false,
              std::string* err_out = nullptr,
              int choose_bits = 16,
              const V32ChampionEngine* share_wt_from = nullptr)
    {
        verified_ = false;
        protocol_crc32_ = 0;
        std::memset(order_u8_crc32_, 0, sizeof(order_u8_crc32_));
        std::memset(custom_order_target_, 0, sizeof(custom_order_target_));

        if (choose_bits != 16) {
            if (err_out) *err_out = "Unsupported choose_bits (the v3.2 profile is defined for B16 only)";
            return false;
        }

        bool loaded = false;
        if (!force_cold_rebuild && cache_path && cache_path[0] != '\0') {
            loaded = try_load_cache(cache_path, choose_bits, nullptr);
        }
        if (!loaded) {
            const CanonicalSpecTables* share_ptr =
                (share_wt_from && share_wt_from->is_verified()) ? &share_wt_from->spec_ : nullptr;
            spec_.init(choose_bits, share_ptr, SpecVersion::V3_1);
            if (cache_path && cache_path[0] != '\0') {
                save_cache(cache_path);
            }
        }

        rebuild_hot_context_from_spec();
        return verify_frozen_crcs(err_out);
    }

    // Cached startup without any table recomputation: loads <cache_dir>/ogr_v32_b{16,18}.tables (src/spec/table_cache_v32.h;
    // default dir: $OGR_CACHE_DIR or ./cache next to the executable). The file is created on first use if missing (needs
    // choose16.bin from `ogr_tables build`). Every load re-verifies all section CRCs, the frozen v3.1 CRCs and the protocol
    // CRC. Table construction and this call are startup cost and must stay outside any timed region.
    bool init_cached(int choose_bits = 16, std::string* err_out = nullptr, const std::string& cache_dir = std::string(), const std::string& choose16_file = std::string()) {
        verified_ = false;
        protocol_crc32_ = 0;
        std::memset(order_u8_crc32_, 0, sizeof(order_u8_crc32_));
        std::memset(custom_order_target_, 0, sizeof(custom_order_target_));
        if (choose_bits != 16) {
            if (err_out) *err_out = "Unsupported choose_bits (the v3.2 profile is defined for B16 only)";
            return false;
        }
        std::string err;
        if (!ogr_cache32::load_or_build(spec_, choose_bits, [](const uint16_t* p) { ogr29_spec::set_choose_seed(p); }, &err, nullptr, cache_dir, 4, choose16_file)) {
            if (err_out) *err_out = err;
            return false;
        }
        rebuild_hot_context_from_spec();
        for (int nM = ogr29_spec::MIN_CANON_MARKS; nM <= ogr29_spec::MAX_CANON_MARKS_V31; ++nM)
            order_u8_crc32_[nM] = ogr_cache32::crc32(spec_.pchoose_u8_16[nM].data(), spec_.pchoose_u8_16[nM].size());
        protocol_crc32_ = compute_protocol_spec_crc32(spec_);
        if (!ogr32_spec::EXPERIMENTAL_PROFILE && protocol_crc32_ != ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32) {
            if (err_out) *err_out = "v3.2 protocol_spec_crc32 mismatch after cached load";
            return false;
        }
        verified_ = true;
        return true;
    }

    // Strict cache-only loader (does NOT silently fall back to cold rebuild; used for cache tamper testing!):
    bool init_from_cache_strict(const char* cache_path, int choose_bits = 16, std::string* err_out = nullptr) {
        verified_ = false;
        protocol_crc32_ = 0;
        std::memset(order_u8_crc32_, 0, sizeof(order_u8_crc32_));
        std::memset(custom_order_target_, 0, sizeof(custom_order_target_));
        if (!cache_path || !try_load_cache(cache_path, choose_bits, err_out)) {
            return false;
        }
        rebuild_hot_context_from_spec();
        return verify_frozen_crcs(err_out);
    }

    // Explicitly register & build a custom order `< 20` (e.g., the 3-solution fixture `n=8, T=46`):
    bool build_custom_order(int nMarks, int T_ceiling, std::string* err_out = nullptr) {
        if (!verified_ || nMarks < 4 || nMarks >= ogr29_spec::MIN_CANON_MARKS ||
            T_ceiling < ogr29_spec::PROVEN_OGR_LB[nMarks - 1] || T_ceiling > ogr29_spec::MAX_SUPPORTED_TARGET_LEN)
        {
            if (err_out) *err_out = "Invalid custom order parameters or unverified engine";
            return false;
        }
        spec_.build_order_pchoose(nMarks, T_ceiling, 1);
        custom_order_target_[nMarks] = T_ceiling;
        return verify_frozen_crcs(err_out);
    }

    // Recompute ALL frozen v3.1 checksums AND derived-field relationships (`base_limit`, `u8` vs `u16`,
    // `wt_cut`, `wt_off`, `target_len`, `lb_segs`, `et_pack8/16`, `minlen32`) from live memory!
    bool verify_frozen_crcs(std::string* err_out = nullptr) {
        verified_ = false;
        auto fail = [&](const char* msg, u32 got, u32 exp) -> bool {
            char buf[256];
            std::snprintf(buf, sizeof(buf), "%s (got 0x%08X, expected 0x%08X)", msg, got, exp);
            if (err_out) *err_out = buf;
            return false;
        };

        const int B = spec_.choose_bits;
        if (!spec_.initialized || spec_.version != SpecVersion::V3_1 || B != 16 || !hot_ctx_) {
            if (err_out) *err_out = "Spec tables not initialized to V3_1 (B=16 or B=18)";
            return false;
        }
        const size_t N_rows = 1ULL << B;
        if (spec_.choose16.size() != 65536u * 16u || spec_.minlen_tbl.size() != N_rows * 30u ||
            spec_.et_pack16.size() != 65536u || hot_ctx_->minlen32.size() != N_rows * 32u)
        {
            if (err_out) *err_out = "Invalid primary/hot table dimensions";
            return false;
        }

        // 0. Verify lb_segs and canonical target_len against trusted constants:
        for (int s = 0; s < 32; ++s) {
            if (spec_.lb_segs[s] != ogr29_spec::PROVEN_OGR_LB[s] ||
                hot_ctx_->lb_segs[s] != ogr29_spec::PROVEN_OGR_LB[s])
            {
                if (err_out) *err_out = "lb_segs diverged from PROVEN_OGR_LB";
                return false;
            }
        }
        for (int nM = 1; nM <= 31; ++nM) {
            int exp_T = (nM < ogr29_spec::MIN_CANON_MARKS && custom_order_target_[nM] > 0)
                      ? custom_order_target_[nM]
                      : ogr29_spec::DEFAULT_TARGET_LEN[nM - 1];
            if (spec_.target_len[nM] != exp_T) {
                if (err_out) *err_out = "target_len diverged from expected ceiling";
                return false;
            }
        }

        // 1. Verify ogrng_choose_datas Fletcher-16 AND et_pack8 / et_pack16 definitions:
        u32 fl_spec = ogr29_spec::fletcher16_u16(spec_.choose16.data(), spec_.choose16.size());
        u32 fl_hot  = ogr29_spec::fletcher16_u16(hot_ctx_->choose16, 65536u * 16u);
        if (fl_spec != ogr29_spec::EXPECTED_FLETCHER16_CHOOSE_DAT)
            return fail("choose16 Fletcher-16 mismatch", fl_spec, ogr29_spec::EXPECTED_FLETCHER16_CHOOSE_DAT);
        if (fl_hot != ogr29_spec::EXPECTED_FLETCHER16_CHOOSE_DAT)
            return fail("hot_ctx.choose16 Fletcher-16 mismatch", fl_hot, ogr29_spec::EXPECTED_FLETCHER16_CHOOSE_DAT);

        for (int i = 0; i < 256; ++i) {
            u32 s = 0, c = 0;
            for (int d = 1; d <= 8; ++d) if ((i & (1 << (8 - d))) == 0) { s += (9 - d); ++c; }
            if (spec_.et_pack8[i] != (u16)((c << 8) | s)) {
                if (err_out) *err_out = "et_pack8 diverged from exact definition";
                return false;
            }
        }
        for (int i = 0; i < 65536; ++i) {
            u32 s = 0, c = 0;
            for (int d = 1; d <= 16; ++d) if ((i & (1 << (16 - d))) == 0) { s += (17 - d); ++c; }
            u32 exp_pk = (c << 16) | s;
            if (spec_.et_pack16[i] != exp_pk || hot_ctx_->et_pack16[i] != exp_pk) {
                if (err_out) *err_out = "et_pack16 diverged from exact definition";
                return false;
            }
        }

        // 2. Verify wt_minlen CRCs (0x1AC43875, 0x6D7F8764) AND exact wt_cut / wt_off / wt_flat relationships:
        u32 wt27 = 0, wt28 = 0;
        for (int wi = 0; wi < 4; ++wi) {
            const int maxC = ogr29_spec::WT_MAXC[wi];
            for (int m = 2; m <= 28; ++m) {
                if (spec_.wt_minlen[wi][m].size() != (size_t)maxC + 1u) {
                    if (err_out) *err_out = "Invalid wt_minlen row size";
                    return false;
                }
                u32 exp_cut = 0;
                for (int c = 0; c <= maxC; ++c) {
                    if (spec_.wt_minlen[wi][m][c] > (u16)spec_.lb_segs[m]) exp_cut = (u32)(c + 1);
                }
                // Note: canonical init sets wt_cut to first C where R_cur <= lb_segs[m] (monotone non-increasing),
                // and upgrade_wt_v32_ranks_7_to_14 sets max(C + 1) where v > PROVEN_OGR_LB[m]: both equal exp_cut!
                u32 c_cut = spec_.wt_cut[wi][m];
                u32 off   = hot_ctx_->wt_off[wi][m];
                if (c_cut != exp_cut || c_cut != hot_ctx_->wt_cut[wi][m] || off + c_cut > hot_ctx_->wt_flat.size()) {
                    if (err_out) *err_out = "wt_cut or hot_ctx.wt_off failed relationship check";
                    return false;
                }
                for (u32 c = 0; c < c_cut; ++c) {
                    if (hot_ctx_->wt_flat[off + c] != spec_.wt_minlen[wi][m][c]) {
                        if (err_out) *err_out = "hot_ctx.wt_flat diverged from spec.wt_minlen";
                        return false;
                    }
                }
                if (m <= 27) wt27 = ogr29_spec::crc32_u16_le(spec_.wt_minlen[wi][m].data(), spec_.wt_minlen[wi][m].size(), wt27);
                wt28 = ogr29_spec::crc32_u16_le(spec_.wt_minlen[wi][m].data(), spec_.wt_minlen[wi][m].size(), wt28);
            }
        }
        if (wt27 != ogr29_spec::EXPECTED_V31_CRC32_WT_MINLEN_2_27)
            return fail("wt_minlen (m=2..27) CRC32 mismatch", wt27, ogr29_spec::EXPECTED_V31_CRC32_WT_MINLEN_2_27);
        if (wt28 != ogr29_spec::EXPECTED_V31_CRC32_WT_MINLEN)
            return fail("wt_minlen (m=2..28) CRC32 mismatch", wt28, ogr29_spec::EXPECTED_V31_CRC32_WT_MINLEN);

        // 3. Verify minlen_tbl CRC32 (B16: 0xE70CEC54, B18: 0xEF97BFB0) and hot_ctx->minlen32 consistency:
        u32 ml_crc  = ogr29_spec::crc32_u16_le(spec_.minlen_tbl.data(), spec_.minlen_tbl.size());
        u32 exp_ml  = (B == 16) ? ogr29_spec::EXPECTED_V31_CRC32_B16_MINLEN : ogr29_spec::EXPECTED_V31_CRC32_B18_MINLEN;
        if (ml_crc != exp_ml)
            return fail("minlen_tbl CRC32 mismatch", ml_crc, exp_ml);
        for (size_t dist = 0; dist < N_rows; ++dist) {
            for (int ns = 0; ns < 30; ++ns) {
                if (hot_ctx_->minlen32[(dist << 5) + ns] != spec_.minlen_tbl[dist * 30 + ns]) {
                    if (err_out) *err_out = "hot_ctx.minlen32 diverged from spec.minlen_tbl";
                    return false;
                }
            }
        }

        // 4. Verify all canonical orders 20..30 (+ any registered custom orders), including EVERY
        //    `base_limit[nM][d]` entry AND full `base_limit - pchoose_u8_16 == pchoose_u16` decoding!
        for (int nM = 4; nM <= ogr29_spec::MAX_CANON_MARKS_V31; ++nM) {
            const bool is_canon  = (nM >= ogr29_spec::MIN_CANON_MARKS);
            const bool is_custom = (!is_canon && custom_order_target_[nM] > 0);
            if (!is_canon && !is_custom) continue;

            if (spec_.pchoose_u16[nM].size() != N_rows * 32u || spec_.pchoose_u8_16[nM].size() != N_rows * 16u) {
                if (err_out) *err_out = "Missing or malformed pchoose arrays for active order";
                return false;
            }

            const int nsegs   = nM - 1;
            const int mid_sz  = 2 - (nsegs & 1);
            const int p       = (nsegs - mid_sz) / 2;
            const int q       = p + mid_sz;
            const int d_start = nsegs - 15;
            const int d_min   = std::max(1, d_start);
            const int T_ceil  = spec_.target_len[nM];

            if (spec_.base_limit[nM][0] != 0) {
                if (err_out) *err_out = "Non-zero base_limit[nM][0]";
                return false;
            }
            for (int d = 1; d <= nsegs; ++d) {
                int lim0 = T_ceil - (int)spec_.minlen_tbl[nsegs - d];
                if (d <= p) {
                    int t0 = (T_ceil - 1 - (int)spec_.minlen_tbl[p - d] - (int)spec_.minlen_tbl[q - d]) / 2;
                    if (t0 < lim0) lim0 = t0;
                }
                u16 exp_bl = (u16)std::max(0, lim0);
                if (spec_.base_limit[nM][d] != exp_bl || spec_.pchoose_u16[nM][d] != exp_bl) {
                    if (err_out) *err_out = "base_limit[nM][d] failed exact relationship check";
                    return false;
                }
            }
            for (int d = nsegs + 1; d < 32; ++d) {
                if (spec_.base_limit[nM][d] != 0) {
                    if (err_out) *err_out = "Non-zero trailing base_limit[nM][d]";
                    return false;
                }
            }

            // Decode every packed u8 column on orders 28..30 and custom orders against pchoose_u16:
            if (is_custom || nM >= 28) {
                const u16* u16_p = spec_.pchoose_u16[nM].data();
                const u8*  u8_p  = spec_.pchoose_u8_16[nM].data();
                for (size_t idx = 0; idx < N_rows; ++idx) {
                    const u16* r16 = &u16_p[idx << 5];
                    const u8*  r8  = &u8_p[idx << 4];
                    for (int d = d_min; d <= nsegs; ++d) {
                        int decoded = (int)spec_.base_limit[nM][d] - (int)r8[d - d_start];
                        if (decoded != (int)r16[d]) {
                            if (err_out) *err_out = "Packed pchoose_u8_16 failed exact decode check against pchoose_u16";
                            return false;
                        }
                    }
                }
            }

            order_u8_crc32_[nM] = ogr29_spec::crc32_bytes(spec_.pchoose_u8_16[nM].data(), spec_.pchoose_u8_16[nM].size());
        }

        u32 pch28 = ogr29_spec::crc32_u16_le(spec_.pchoose_u16[28].data(), spec_.pchoose_u16[28].size());
        u32 pch29 = ogr29_spec::crc32_u16_le(spec_.pchoose_u16[29].data(), spec_.pchoose_u16[29].size());
        u32 pch30 = ogr29_spec::crc32_u16_le(spec_.pchoose_u16[30].data(), spec_.pchoose_u16[30].size());
        u32 u8_29 = order_u8_crc32_[29];
        u32 u8_30 = order_u8_crc32_[30];

        if (B == 16) {
            if (pch28 != ogr29_spec::EXPECTED_V31_CRC32_B16_PCHOOSE_28)
                return fail("pchoose_u16[28] CRC32 mismatch", pch28, ogr29_spec::EXPECTED_V31_CRC32_B16_PCHOOSE_28);
            if (pch29 != ogr29_spec::EXPECTED_V31_CRC32_B16_PCHOOSE_29)
                return fail("pchoose_u16[29] CRC32 mismatch", pch29, ogr29_spec::EXPECTED_V31_CRC32_B16_PCHOOSE_29);
            if (u8_29 != ogr29_spec::EXPECTED_V31_CRC32_B16_U8_29)
                return fail("pchoose_u8_16[29] CRC32 mismatch", u8_29, ogr29_spec::EXPECTED_V31_CRC32_B16_U8_29);
            if (pch30 != ogr29_spec::EXPECTED_V31_CRC32_B16_PCHOOSE_30)
                return fail("pchoose_u16[30] CRC32 mismatch", pch30, ogr29_spec::EXPECTED_V31_CRC32_B16_PCHOOSE_30);
            if (u8_30 != ogr29_spec::EXPECTED_V31_CRC32_B16_U8_30)
                return fail("pchoose_u8_16[30] CRC32 mismatch", u8_30, ogr29_spec::EXPECTED_V31_CRC32_B16_U8_30);
        } else {
            if (pch28 != ogr29_spec::EXPECTED_V31_CRC32_B18_PCHOOSE_28)
                return fail("B18 pchoose_u16[28] CRC32 mismatch", pch28, ogr29_spec::EXPECTED_V31_CRC32_B18_PCHOOSE_28);
            if (pch29 != ogr29_spec::EXPECTED_V31_CRC32_B18_PCHOOSE_29)
                return fail("B18 pchoose_u16[29] CRC32 mismatch", pch29, ogr29_spec::EXPECTED_V31_CRC32_B18_PCHOOSE_29);
            if (u8_29 != ogr29_spec::EXPECTED_V31_CRC32_B18_U8_29)
                return fail("B18 pchoose_u8_16[29] CRC32 mismatch", u8_29, ogr29_spec::EXPECTED_V31_CRC32_B18_U8_29);
            if (pch30 != ogr29_spec::EXPECTED_V31_CRC32_B18_PCHOOSE_30)
                return fail("B18 pchoose_u16[30] CRC32 mismatch", pch30, ogr29_spec::EXPECTED_V31_CRC32_B18_PCHOOSE_30);
            if (u8_30 != ogr29_spec::EXPECTED_V31_CRC32_B18_U8_30)
                return fail("B18 pchoose_u8_16[30] CRC32 mismatch", u8_30, ogr29_spec::EXPECTED_V31_CRC32_B18_U8_30);
        }

        spec_.crc32_wt_minlen_2_27 = wt27;
        spec_.crc32_wt_minlen      = wt28;
        spec_.crc32_minlen_tbl     = ml_crc;
        spec_.crc32_pchoose_28     = pch28;
        spec_.crc32_pchoose_29     = pch29;
        spec_.crc32_pchoose_30     = pch30;
        spec_.crc32_u8_29          = u8_29;
        spec_.crc32_u8_30          = u8_30;

        if (!spec_.verify_frozen_crcs()) {
            if (err_out) *err_out = "CanonicalSpecTables::verify_frozen_crcs() failed";
            return false;
        }

        protocol_crc32_ = compute_protocol_spec_crc32(spec_);
        if (!ogr32_spec::EXPERIMENTAL_PROFILE && protocol_crc32_ != ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32)
            return fail("v3.2 protocol_spec_crc32_le mismatch", protocol_crc32_, ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32);

        verified_ = true;
        return true;
    }

    // Run one workunit stub to completion (100% thread-safe across concurrent worker threads).
    V32StubResultRecord run_stub(const V32StubWorkunit& wu) const {
        auto t0 = std::chrono::steady_clock::now();
        V32StubResultRecord rec{};
        rec.stub_id      = wu.stub_id;
        rec.spec_crc32   = protocol_crc32_;
        rec.wt_crc32     = spec_.crc32_wt_minlen;
        rec.minlen_crc32 = spec_.crc32_minlen_tbl;

        if (!verified_) {
            rec.status = StubStatus::InvalidTables;
            rec.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return rec;
        }

        rec.status = ogr29_spec::validate_stub(spec_, wu.nMarks, wu.diffs, wu.allow_custom_order);
        if (rec.status != StubStatus::Ok) {
            rec.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return rec;
        }

        rec.order_u8_crc32 = (wu.nMarks >= 0 && wu.nMarks < 32) ? order_u8_crc32_[wu.nMarks] : 0u;

        if (wu.resume || wu.ctl) {
            V32KernelState rs{};
            if (wu.resume) {
                if (!v32_snapshot_decode(*wu.resume, rs) || !snapshot_matches(wu, rs)) {
                    rec.status = StubStatus::InvalidStateContract;
                    rec.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    return rec;
                }
            }
            V32StubControl idle;
            V32StubWorkunit w = wu;
            if (!w.ctl) w.ctl = &idle;
            dispatch<1>(w, rec, wu.resume ? &rs : nullptr, nullptr);
        } else {
            dispatch<0>(wu, rec, nullptr, nullptr);
        }

        if (wu.want_root_counted && rec.status == StubStatus::Ok && !rec.suspended)
            rec.root_counted = prefix_counted(wu.nMarks, wu.diffs, wu.allow_custom_order) ? 1 : 0;

        rec.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return rec;
    }

    // Placements at depth `parent_diffs.size()+1` that a search of the parent prefix counts as nodes
    // (the root accounting of a child stub). `counted[m]` is 1 for absolute mark position m.
    // Cost: one level of the parent, never its subtree.
    bool counted_children(int nMarks, const std::vector<int>& parent_diffs, std::vector<u8>& counted,
                          bool allow_custom_order = true) const
    {
        counted.assign(1024, 0);
        if (!verified_) return false;
        if (ogr29_spec::validate_stub(spec_, nMarks, parent_diffs, allow_custom_order) != StubStatus::Ok) return false;
        V32StubWorkunit w{};
        w.nMarks = nMarks; w.diffs = parent_diffs; w.allow_custom_order = allow_custom_order;
        V32StubResultRecord rec{};
        dispatch<2>(w, rec, nullptr, counted.data());
        return true;
    }

    // True iff a search of the parent prefix (diffs minus last) counts the placement that completes `diffs`
    // as a node. Depth-1 placements have no parent and are never counted (stub totals start below depth 1).
    bool prefix_counted(int nMarks, const std::vector<int>& diffs, bool allow_custom_order = true) const {
        if (diffs.size() < 2) return false;
        std::vector<int> parent(diffs.begin(), diffs.end() - 1);
        long long mark = 0;
        for (int d : diffs) mark += d;
        if (mark < 0 || mark >= 1024) return false;
        std::vector<u8> counted;
        if (!counted_children(nMarks, parent, counted, allow_custom_order)) return false;
        return counted[(size_t)mark] != 0;
    }

    // Partition-independent node total for any set of disjoint stubs: the number of counted placements at
    // and above the stub roots (prefix depths 2..k) that the stubs themselves do not count, each distinct
    // prefix once. canonical_total = sum(stub nodes) + this value, for every cut of the same space.
    // `root_flags` (optional) receives 1/0 per stub: whether the parent counts the stub's own root.
    // `counted_out` (optional) receives the distinct counted prefixes themselves (stub roots and their ancestors), so that
    // results of disjoint ranges can be merged exactly: canonical_total = sum(stub nodes) + |union of the counted prefixes|.
    // `probe_failures` (optional) receives the number of distinct ancestor prefixes whose probe was rejected (validate_stub):
    // the result is then undercounted and must not be used as a canonical total (callers treat it as an error).
    u64 canonical_extra_nodes(int nMarks, const std::vector<std::vector<int>>& stub_prefixes,
                              std::vector<u8>* root_flags = nullptr, bool allow_custom_order = true,
                              std::vector<std::vector<int>>* counted_out = nullptr, size_t* probe_failures = nullptr) const
    {
        if (probe_failures) *probe_failures = 0;
        std::unordered_map<std::string, std::vector<u8>> probes;
        std::unordered_set<std::string> seen;
        u64 extra = 0;
        if (root_flags) root_flags->assign(stub_prefixes.size(), 0);
        auto key = [](const std::vector<int>& v, size_t n) {
            std::string k;
            for (size_t i = 0; i < n; ++i) { k += std::to_string(v[i]); k += '-'; }
            return k;
        };
        for (size_t si = 0; si < stub_prefixes.size(); ++si) {
            const auto& p = stub_prefixes[si];
            std::vector<long long> ps(p.size() + 1, 0);
            for (size_t i = 0; i < p.size(); ++i) ps[i + 1] = ps[i] + p[i];
            for (size_t len = p.size(); len >= 2; --len) {
                const std::string par = key(p, len - 1);
                auto it = probes.find(par);
                if (it == probes.end()) {
                    std::vector<int> pd(p.begin(), p.begin() + (len - 1));
                    std::vector<u8> c;
                    if (!counted_children(nMarks, pd, c, allow_custom_order) && probe_failures) ++*probe_failures;
                    it = probes.emplace(par, std::move(c)).first;
                }
                const long long m = ps[len];
                const bool hit = m >= 0 && m < 1024 && it->second[(size_t)m] != 0;
                if (len == p.size() && root_flags) (*root_flags)[si] = hit ? 1 : 0;
                if (!seen.insert(key(p, len)).second) break;
                if (hit) { ++extra; if (counted_out) counted_out->emplace_back(p.begin(), p.begin() + len); }
            }
        }
        return extra;
    }

    bool is_verified() const { return verified_; }
    u32 protocol_crc32() const { return protocol_crc32_; }
    const CanonicalSpecTables& spec() const { return spec_; }
    CanonicalSpecTables& mutable_spec_for_testing() { return spec_; }
    V32HotContext& mutable_hot_ctx_for_testing() { return *hot_ctx_; }

    void rebuild_hot_context_from_spec() {
        if (!hot_ctx_) hot_ctx_ = std::make_unique<V32HotContext>();
        if (spec_.et_pack16.size() == 65536u)
            std::memcpy(hot_ctx_->et_pack16, spec_.et_pack16.data(), 65536u * sizeof(u32));
        if (spec_.choose16.size() == 65536u * 16u)
            std::memcpy(hot_ctx_->choose16, spec_.choose16.data(), 65536u * 16u * sizeof(u16));

        const size_t N_rows = 1ULL << spec_.choose_bits;
        hot_ctx_->minlen32.assign(N_rows * 32u, 0);
        if (spec_.minlen_tbl.size() == N_rows * 30u) {
            for (size_t dist = 0; dist < N_rows; ++dist)
                std::memcpy(&hot_ctx_->minlen32[dist << 5], &spec_.minlen_tbl[dist * 30u], 30u * sizeof(u16));
        }
        std::memcpy(hot_ctx_->lb_segs, spec_.lb_segs, sizeof(hot_ctx_->lb_segs));
        pack_late_bank(ogr32_spec::late_bank_0(), hot_ctx_->late[LATE_BANK_INDEX]);
        for (int nM = 0; nM < 32; ++nM) hot_ctx_->late_exact[nM] = ogr32_spec::bank_for_order(nM);

        hot_ctx_->wt_flat.clear();
        hot_ctx_->wt_flat.reserve(520000);
        std::memset(hot_ctx_->wt_cut, 0, sizeof(hot_ctx_->wt_cut));
        std::memset(hot_ctx_->wt_off, 0, sizeof(hot_ctx_->wt_off));
        for (int wi = 0; wi < 4; ++wi) {
            for (int m = 2; m <= 28; ++m) {
                u32 cut = spec_.wt_cut[wi][m];
                hot_ctx_->wt_cut[wi][m] = cut;
                hot_ctx_->wt_off[wi][m] = (u32)hot_ctx_->wt_flat.size();
                for (u32 c = 0; c < cut; ++c) {
                    hot_ctx_->wt_flat.push_back(spec_.wt_minlen[wi][m][c]);
                }
            }
        }
    }

private:
    template <int MODE>
    void dispatch(const V32StubWorkunit& wu, V32StubResultRecord& rec, const V32KernelState* rs, u8* probe) const {
        const int max_len = spec_.target_len[wu.nMarks];
        const int W_bmap  = ogr29_spec::canon_bitmap_bits_for_len(max_len);
        if (spec_.choose_bits == 16) {
            if (W_bmap == 320)      execute_champion_v32_kernel<5, 16, MODE>(spec_, hot_ctx_.get(), wu, rec, rs, probe);
            else if (W_bmap == 384) execute_champion_v32_kernel<6, 16, MODE>(spec_, hot_ctx_.get(), wu, rec, rs, probe);
            else                    rec.status = StubStatus::InvalidTargetLength;
        } else {
            rec.status = StubStatus::InvalidTables; // the v3.2 profile is defined for B16 only
        }
    }

    bool snapshot_matches(const V32StubWorkunit& wu, const V32KernelState& st) const {
        const int M = wu.nMarks - 1;
        const int W_bmap = ogr29_spec::canon_bitmap_bits_for_len(spec_.target_len[wu.nMarks]);
        if (st.nMarks != wu.nMarks || st.words != W_bmap / 64 || st.ndiffs != (int)wu.diffs.size()) return false;
        if (st.depth <= st.ndiffs || st.depth > M || st.depth < 1) return false;
        for (int i = 0; i < st.ndiffs; ++i) if (st.diffs[i] != wu.diffs[i]) return false;
        for (int i = 0; i < 32; ++i) {
            if (st.fr[i].mark < 0 || st.fr[i].mark > 1024 || st.fr[i].limit < -1024 || st.fr[i].limit > 1024) return false;
        }
        return st.ent320 >= 0 && st.ent320 <= 99 && st.ent192 >= 0 && st.ent192 <= 99 && st.ent128 >= 0 && st.ent128 <= 99;
    }

    static void append_bytes(std::vector<u8>& buf, const void* src, size_t n) {
        const u8* p = static_cast<const u8*>(src);
        buf.insert(buf.end(), p, p + n);
    }

    static void append_u32_le(std::vector<u8>& buf, u32 v) {
        u8 b[4] = {(u8)(v & 0xFFu), (u8)((v >> 8) & 0xFFu), (u8)((v >> 16) & 0xFFu), (u8)((v >> 24) & 0xFFu)};
        buf.insert(buf.end(), b, b + 4);
    }

    static u32 read_u32_le(const u8* p) {
        return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
    }

    bool save_cache(const char* path) const {
        const size_t N_rows = 1ULL << spec_.choose_bits;
        std::vector<u8> payload;
        payload.reserve(4u * 1024u * 1024u);

        append_u32_le(payload, CACHE_MAGIC);
        append_u32_le(payload, (u32)spec_.version);
        append_u32_le(payload, (u32)spec_.choose_bits);
        append_bytes(payload, spec_.dts_sum, sizeof(spec_.dts_sum));
        append_bytes(payload, spec_.choose16.data(), 65536u * 16u * sizeof(u16));
        append_bytes(payload, spec_.minlen_tbl.data(), N_rows * 30u * sizeof(u16));
        for (int wi = 0; wi < 4; ++wi) {
            for (int m = 2; m <= 28; ++m) {
                append_bytes(payload, spec_.wt_minlen[wi][m].data(), ((size_t)ogr29_spec::WT_MAXC[wi] + 1u) * sizeof(u16));
            }
        }

        const u32 full_crc = ogr29_spec::crc32_bytes(payload.data(), payload.size());
        append_u32_le(payload, full_crc);

        std::string tmp_path = std::string(path) + ".tmp";
        FILE* f = std::fopen(tmp_path.c_str(), "wb");
        if (!f) return false;
        if (std::fwrite(payload.data(), 1, payload.size(), f) != payload.size()) {
            std::fclose(f);
            return false;
        }
        std::fclose(f);
        return MoveFileExA(tmp_path.c_str(), path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    }

    bool try_load_cache(const char* path, int expected_bits, std::string* err_out) {
        FILE* f = std::fopen(path, "rb");
        if (!f) {
            if (err_out) *err_out = "Cannot open cache file";
            return false;
        }
        std::fseek(f, 0, SEEK_END);
        long flen = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (flen <= 16) {
            std::fclose(f);
            if (err_out) *err_out = "Cache file truncated or empty";
            return false;
        }

        std::vector<u8> buf((size_t)flen);
        if (std::fread(buf.data(), 1, buf.size(), f) != buf.size()) {
            std::fclose(f);
            if (err_out) *err_out = "Short read on cache file";
            return false;
        }
        std::fclose(f);

        // 1. Authenticate complete serialized payload via trailing IEEE CRC-32 BEFORE parsing!
        const size_t body_bytes = buf.size() - 4u;
        const u32 stored_crc = read_u32_le(buf.data() + body_bytes);
        const u32 actual_crc = ogr29_spec::crc32_bytes(buf.data(), body_bytes);
        if (actual_crc != stored_crc) {
            if (err_out) *err_out = "Cache payload CRC-32 mismatch (corrupted or tampered cache)";
            return false;
        }

        const u32 magic = read_u32_le(buf.data() + 0);
        const u32 ver   = read_u32_le(buf.data() + 4);
        const u32 bits  = read_u32_le(buf.data() + 8);
        if (magic != CACHE_MAGIC || ver != (u32)SpecVersion::V3_1 || bits != (u32)expected_bits) {
            if (err_out) *err_out = "Cache header magic/version/bits mismatch";
            return false;
        }

        const size_t N_rows = 1ULL << expected_bits;
        size_t expected_body = 12u
                             + sizeof(spec_.dts_sum)
                             + 65536u * 16u * sizeof(u16)
                             + N_rows * 30u * sizeof(u16);
        for (int wi = 0; wi < 4; ++wi)
            expected_body += 27u * ((size_t)ogr29_spec::WT_MAXC[wi] + 1u) * sizeof(u16);
        if (body_bytes != expected_body) {
            if (err_out) *err_out = "Cache payload byte length mismatch";
            return false;
        }

        spec_ = CanonicalSpecTables{};
        spec_.version     = SpecVersion::V3_1;
        spec_.choose_bits = expected_bits;

        size_t pos = 12u;
        auto take = [&](void* dst, size_t n) {
            std::memcpy(dst, buf.data() + pos, n);
            pos += n;
        };

        take(spec_.dts_sum, sizeof(spec_.dts_sum));
        spec_.choose16.resize(65536u * 16u);
        take(spec_.choose16.data(), 65536u * 16u * sizeof(u16));
        spec_.minlen_tbl.resize(N_rows * 30u);
        take(spec_.minlen_tbl.data(), N_rows * 30u * sizeof(u16));
        if (ogr_cache32::crc32(spec_.dts_sum, sizeof(spec_.dts_sum)) != ogr_cache32::frozen(expected_bits).dts_sum ||
            ogr_cache32::crc32(spec_.choose16.data(), spec_.choose16.size() * sizeof(u16)) != ogr_cache32::frozen(expected_bits).choose16) {
            if (err_out) *err_out = "Cache primary tables (dts_sum/choose16) != frozen CRC";
            spec_ = CanonicalSpecTables{};
            return false;
        }

        // 2. Rebuild ALL derived fields from trusted constants & verified primary data!
        for (int s = 0; s < 32; ++s) {
            spec_.lb_segs[s]    = ogr29_spec::PROVEN_OGR_LB[s];
            spec_.target_len[s] = 0;
        }
        for (int nM = 1; nM <= 31; ++nM) {
            spec_.target_len[nM] = ogr29_spec::DEFAULT_TARGET_LEN[nM - 1];
        }

        for (int i = 0; i < 256; ++i) {
            u32 s = 0, c = 0;
            for (int d = 1; d <= 8; ++d) if ((i & (1 << (8 - d))) == 0) { s += (9 - d); ++c; }
            spec_.et_pack8[i] = (u16)((c << 8) | s);
        }
        spec_.et_pack16.resize(65536u);
        for (int i = 0; i < 65536; ++i) {
            u32 s = 0, c = 0;
            for (int d = 1; d <= 16; ++d) if ((i & (1 << (16 - d))) == 0) { s += (17 - d); ++c; }
            spec_.et_pack16[i] = (c << 16) | s;
        }

        for (int wi = 0; wi < 4; ++wi) {
            const int maxC = ogr29_spec::WT_MAXC[wi];
            for (int m = 0; m < 32; ++m) {
                spec_.wt_minlen[wi][m].assign((size_t)maxC + 1u, 0);
                spec_.wt_cut[wi][m] = 0;
            }
            for (int m = 2; m <= 28; ++m) {
                take(spec_.wt_minlen[wi][m].data(), ((size_t)maxC + 1u) * sizeof(u16));
                u32 cut = 0;
                for (int c = 0; c <= maxC; ++c) {
                    if (spec_.wt_minlen[wi][m][c] > (u16)spec_.lb_segs[m]) cut = (u32)(c + 1);
                }
                spec_.wt_cut[wi][m] = cut;
            }
        }

        std::memset(spec_.base_limit, 0, sizeof(spec_.base_limit));
        unsigned rebuild_threads = std::max(1u, std::min(4u, std::thread::hardware_concurrency()));
        for (int nM = ogr29_spec::MIN_CANON_MARKS; nM <= ogr29_spec::MAX_CANON_MARKS_V31; ++nM) {
            spec_.build_order_pchoose(nM, ogr29_spec::DEFAULT_TARGET_LEN[nM - 1], rebuild_threads);
        }

        spec_.initialized = true;
        return true;
    }

    CanonicalSpecTables            spec_;
    std::unique_ptr<V32HotContext> hot_ctx_;
    u32                            order_u8_crc32_[32]{};
    int                            custom_order_target_[32]{};
    u32                            protocol_crc32_ = 0;
    bool                           verified_       = false;
};

} // namespace ogr_v32_cpu

