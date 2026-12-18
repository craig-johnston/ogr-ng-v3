// Scalar reference engines (the node-for-node oracle for the CPU and GPU engines).
//   solve_flege_unpruned_nodes     FLEGE 2.0 node counts, no pruning beyond FLEGE's own (the comparison baseline)
//   solve_cpu_leafbatch_window        the profile (window-energy tables): an independent oracle for solution sets
//   solve_cpu_leafbatch_window        the profile (window-energy tables): an independent oracle for solution sets
//   solve_cpu_leafbatch_baseline   tables + the late price rule, no G1 (the profile): OGR-NG v3 must visit a subset of its nodes
//   solve_cpu_leafbatch            the final profile: baseline + the central pair test G1 (+ C2 when built with OGR_C2_OPTION=1)
#pragma once
#define NOMINMAX
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "../../src/spec/canonical_spec.h"
#include "../../src/spec/late_rule.h"
#include "../../src/spec/profile.h"

using namespace ogr_spec;

struct ConsensusResult {
    StubStatus status          = StubStatus::Ok;
    u64        nodes           = 0;
    u64        found           = 0;
    int        first_len       = 0;
    u64        solution_digest = 0;
    int        first_marks[32] = {};
    double     ms              = 0.0;

    bool valid() const { return status == StubStatus::Ok; }
};

// Exact W_bmap-bit Unpruned FLEGE-2.0 Reference (320b for L_max<=640, 384b for L_max<=768):
static u64 solve_flege_unpruned_nodes(const CanonicalSpecTables& spec16, int nMarks, const std::vector<int>& stub_diffs) {
    if (validate_stub(spec16, nMarks, stub_diffs) != StubStatus::Ok) return 0;
    const int M = nMarks - 1;
    const int max_len = spec16.target_len[nMarks];
    const int n_words = canon_bitmap_bits_for_len(max_len) >> 6;
    const int midseg_sz = 2 - (M & 1);
    const int half_depth = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;

    auto flege_ml = [&](u32 d16, int ns) -> int {
        if (ns <= 0) return 0;
        if (ns < 16) return spec16.choose16[d16 * 16 + ns];
        int len = spec16.choose16[d16 * 16 + 15] + spec16.choose16[d16 * 16 + (ns - 15)];
        if (len < PROVEN_OGR_LB[ns]) len = PROVEN_OGR_LB[ns];
        int min_l = 0, d = 1, rem = ns;
        u32 msk = 1u << 15, ds = d16;
        while (rem > 0) { if ((ds & msk) == 0) { min_l += d; --rem; } ds <<= 1; ++d; }
        return (min_l > len) ? min_l : len;
    };
    auto flege_lim = [&](u64 d0, int d) -> int {
        u32 d16 = (u32)(d0 >> 48);
        int lim = max_len - flege_ml(d16, M - d);
        if (d <= half_depth) {
            int tmp = (max_len - 1 - flege_ml(d16, midseg_sz)) / 2 - flege_ml(d16, half_depth - d);
            if (tmp < lim) lim = tmp;
        }
        return std::max(0, lim);
    };

    struct LState { u64 list[6], dist[6], comp[6]; int mark, limit; } levs[32]{};
    LState* lev = &levs[1];
    int mark = 0, depth = 1;
    u64 c[6] = {}, l[6] = {}, d[6] = {};
    u64 nb = (depth < M) ? 1ULL : 0ULL;
    lev->limit = flege_lim(0ULL, 1);

    auto sh_w = [&]() {
        for (int w = 0; w + 1 < n_words; ++w) c[w] = c[w + 1];
        c[n_words - 1] = 0ULL;
        for (int w = n_words - 1; w > 0; --w) l[w] = l[w - 1];
        l[0] = nb; nb = 0ULL;
    };
    auto sh_b = [&](int s) {
        int ss = 64 - s;
        for (int w = n_words - 1; w > 0; --w) l[w] = (l[w] >> s) | (l[w - 1] << ss);
        l[0] = (l[0] >> s) | (nb << ss);
        for (int w = 0; w + 1 < n_words; ++w) c[w] = (c[w] << s) | (c[w + 1] >> ss);
        c[n_words - 1] <<= s;
        nb = 0ULL;
    };

    int n = (int)stub_diffs.size();
    for (; depth <= n; ) {
        int s = stub_diffs[depth - 1];
        if ((mark += s) > lev->limit) return 0;
        while (s >= 64) { if (s == 64 && (c[0] & 1ULL)) return 0; sh_w(); s -= 64; }
        if (s > 0) { if (c[0] & (1ULL << (64 - s))) return 0; sh_b(s); }
        lev->mark = mark;
        for (int w = 0; w < n_words; ++w) { lev->list[w] = l[w]; lev->comp[w] = c[w]; d[w] |= l[w]; c[w] |= d[w]; }
        nb = 1ULL; ++lev; ++depth;
        int lim = flege_lim(d[0], depth);
        if (depth > half_depth && depth <= half_depth2) {
            int tmp = (max_len - 1) - levs[half_depth].mark;
            if (depth < half_depth2) tmp -= firstblank32_top(d[0]);
            if (tmp < lim) lim = tmp;
        }
        lev->limit = lim; lev->mark = mark;
    }
    if (depth > M) return 0;
    nb = (depth < M) ? 1ULL : 0ULL;
    u64 nodes = 0;
    do {
        int limit = lev->limit; mark = lev->mark;
        for (;;) {
            if (c[0] < ~1ULL) { int s = firstblank64(c[0]); if ((mark += s) > limit) break; sh_b(s); }
            else { if ((mark += 64) > limit) break; bool a1 = (c[0] == ~0ULL); sh_w(); if (a1) continue; }
            lev->mark = mark;
            if (depth == M) continue;
            ++nodes;
            for (int w = 0; w < n_words; ++w) { lev->list[w] = l[w]; lev->comp[w] = c[w]; d[w] |= l[w]; c[w] |= d[w]; }
            ++lev; ++depth; nb = (depth < M) ? 1ULL : 0ULL;
            int lim = flege_lim(d[0], depth);
            if (depth > half_depth && depth <= half_depth2) {
                int tmp = (max_len - 1) - levs[half_depth].mark;
                if (depth < half_depth2) tmp -= firstblank32_top(d[0]);
                if (tmp < lim) lim = tmp;
            }
            lev->limit = limit = lim; lev->mark = mark;
        }
        --lev; --depth;
        if (depth > n) {
            for (int w = 0; w < n_words; ++w) { l[w] = lev->list[w]; d[w] &= ~l[w]; c[w] = lev->comp[w]; }
            nb = 0ULL;
        }
    } while (depth > n);
    return nodes;
}

static bool same_consensus(const ConsensusResult& a, const ConsensusResult& b) {
    return a.status == b.status
        && a.nodes == b.nodes
        && a.found == b.found
        && a.first_len == b.first_len
        && a.solution_digest == b.solution_digest;
}

static void must_hold(bool cond, const char* msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        std::exit(1);
    }
}



// ============================================================================
// Architecture 1: CPU Dynamic-GPR (`384b -> 320b -> 192b -> 128b`) + `M-1` Leaf Batching
//   - For `L_max <= 640` (`W_bmap = 320`, orders 20..29): starts directly in `s1_320`
//     (5 x u64 GPRs, zero overhead from 6th word!).
//   - For `641 <= L_max <= 768` (`W_bmap = 384`, e.g. OGR-30 `L_max = 680`): starts in
//     `s0_384` (6 x u64 GPRs) and shrinks losslessly `384b -> 320b -> 192b -> 128b -> leaf_m1`!
// ============================================================================

static ConsensusResult solve_cpu_leafbatch_window(
    const CanonicalSpecTables& spec,
    int nMarks,
    const std::vector<int>& stub_diffs,
    bool stop_on_first = false,
    bool allow_custom_order = false)
{
    ConsensusResult res{};
    auto t0 = std::chrono::steady_clock::now();

    res.status = validate_stub(spec, nMarks, stub_diffs, allow_custom_order);
    if (!res.valid()) return res;

    const int M           = nMarks - 1;
    const int max_len     = spec.target_len[nMarks];
    const int W_bmap      = canon_bitmap_bits_for_len(max_len); // 320 or 384
    const int n_words     = W_bmap >> 6;                        // 5 or 6
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    const int stopdepth   = (int)stub_diffs.size();

    struct Frame { u64 list[6], comp[6]; int mark, limit; };
    Frame L[32]{};
    int placed_marks[32]{};

    auto record_solution = [&](int final_mark, int penult_mark_override = -1) {
        int sol[32]{};
        sol[0] = 0;
        for (int i = 1; i < M; ++i) sol[i] = placed_marks[i];
        if (penult_mark_override >= 0) sol[M - 1] = penult_mark_override;
        sol[M] = final_mark;
        if (!verify_canonical_golomb_marks(sol, nMarks, max_len)) {
            fprintf(stderr, "FATAL: CPU solver emitted invalid Golomb witness at nMarks=%d len=%d!\n", nMarks, final_mark);
            std::abort();
        }
        res.solution_digest ^= hash_ruler_marks(0ULL, sol, nMarks);
        if (res.found == 0) {
            res.first_len = final_mark;
            std::memcpy(res.first_marks, sol, sizeof(int) * nMarks);
        }
        ++res.found;
    };

    u64 l0 = 0, l1 = 0, l2 = 0, l3 = 0, l4 = 0, l5 = 0;
    u64 d0 = 0, d1 = 0, d2 = 0, d3 = 0, d4 = 0, d5 = 0;
    u64 c0 = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 0, c5 = 0;
    int mark = 0, depth = 1;
    int half_mark = 0, half2_mark = 0;
    u64 nb = (depth < M) ? 1ULL : 0ULL;

    L[1].limit = spec.limit_at(nMarks, 0ULL, 1);

    // Replay validated positive stub diffs:
    for (; depth <= stopdepth; ) {
        int s = stub_diffs[depth - 1];
        if ((mark += s) > L[depth].limit) {
            res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }
        while (s >= 64) {
            if (s == 64 && (c0 & 1ULL)) {
                res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                return res;
            }
            c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = (n_words == 6) ? c5 : 0ULL; c5 = 0ULL;
            if (n_words == 6) l5 = l4;
            l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb;
            nb = 0ULL; s -= 64;
        }
        if (s > 0) {
            if (c0 & (1ULL << (64 - s))) {
                res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                return res;
            }
            int ss = 64 - s;
            if (n_words == 6) l5 = (l5 >> s) | (l4 << ss);
            l4 = (l4 >> s) | (l3 << ss); l3 = (l3 >> s) | (l2 << ss);
            l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss);
            l0 = (l0 >> s) | (nb << ss);
            c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss);
            c2 = (c2 << s) | (c3 >> ss); c3 = (c3 << s) | (c4 >> ss);
            if (n_words == 6) { c4 = (c4 << s) | (c5 >> ss); c5 <<= s; }
            else              { c4 <<= s; }
            nb = 0ULL;
        }
        placed_marks[depth] = mark;
        L[depth].mark = mark;
        if (depth == half_depth)  half_mark  = mark;
        if (depth == half_depth2) half2_mark = mark;
        L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2;
        L[depth].list[3] = l3; L[depth].list[4] = l4; L[depth].list[5] = l5;
        L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2;
        L[depth].comp[3] = c3; L[depth].comp[4] = c4; L[depth].comp[5] = c5;

        if (depth == M) {
            if (mark >= half_mark + half2_mark + 1) record_solution(mark);
            res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }

        d0 |= l0; d1 |= l1; d2 |= l2; d3 |= l3; d4 |= l4; if (n_words == 6) d5 |= l5;
        c0 |= d0; c1 |= d1; c2 |= d2; c3 |= d3; c4 |= d4; if (n_words == 6) c5 |= d5;
        int next_d = depth + 1;
        u64 nd[6] = {d0, d1, d2, d3, d4, d5};
        u64 nc[6] = {c0, c1, c2, c3, c4, c5};
        int fb = (c0 != ~0ULL) ? firstblank64(c0) : firstblank_W(nc, n_words);
        int nlim = compute_canonical_child_limit(spec, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb);
        if (mark + fb > nlim) {
            res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }
        nb = (next_d < M) ? 1ULL : 0ULL;
        depth = next_d;
        L[depth].limit = nlim;
        L[depth].mark  = mark;
    }

    const int thresh320 = max_len - 320;
    const int thresh192 = max_len - 192;
    const int thresh128 = max_len - 128;
    int ent320 = 99, ent192 = 99, ent128 = 99;
    int sym_sum_p1 = half_mark + half2_mark + 1;

    if (n_words == 6) {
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

s0_384:
    {
        int limit = L[depth].limit;
        mark = L[depth].mark;
        for (;;) {
            if (c0 < ~1ULL) {
                int s = firstblank64(c0);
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
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            if (depth == half_depth)  half_mark = mark;
            if (depth == half_depth2) { half2_mark = mark; sym_sum_p1 = half_mark + half2_mark + 1; }

            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, d3 | l3, d4 | l4, d5 | l5};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], c3 | nd[3], c4 | nd[4], c5 | nd[5]};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, 6);
            int next_lim = compute_canonical_child_limit(spec, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb);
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
                int s = firstblank64(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l4 = (l4 >> s) | (l3 << ss); l3 = (l3 >> s) | (l2 << ss);
                l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss);
                l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss);
                c2 = (c2 << s) | (c3 >> ss); c3 = (c3 << s) | (c4 >> ss);
                c4 <<= s; nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = 0ULL;
                l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb; nb = 0ULL;
                if (a1) continue;
            }
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            if (depth == half_depth)  half_mark = mark;
            if (depth == half_depth2) { half2_mark = mark; sym_sum_p1 = half_mark + half2_mark + 1; }

            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, d3 | l3, d4 | l4, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], c3 | nd[3], c4 | nd[4], ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = compute_canonical_child_limit(spec, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb);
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
                int s = firstblank64(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss); l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss); c2 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = c2; c2 = 0ULL;
                l2 = l1; l1 = l0; l0 = nb; nb = 0ULL;
                if (a1) continue;
            }
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, ~0ULL, ~0ULL, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], ~0ULL, ~0ULL, ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = compute_canonical_child_limit(spec, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb);
            if (mark + fb > next_lim) continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2;

            d0 = nd[0]; d1 = nd[1]; d2 = nd[2];
            c0 = nc[0]; c1 = nc[1]; c2 = nc[2];
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
            if (mark >= thresh128) { ent128 = depth; goto s2_128; }
        }
        --depth;
        if (depth <= stopdepth) goto done;
        if (depth < ent192) {
            ent192 = 99;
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
                int s = firstblank64(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l1 = (l1 >> s) | (l0 << ss); l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool all1 = (c0 == ~0ULL);
                c0 = c1; c1 = 0ULL; l1 = l0; l0 = nb; nb = 0ULL;
                if (all1) continue;
            }
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, ~0ULL, ~0ULL, ~0ULL, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], ~0ULL, ~0ULL, ~0ULL, ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = compute_canonical_child_limit(spec, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb);
            if (mark + fb > next_lim) continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1;

            d0 = nd[0]; d1 = nd[1];
            c0 = nc[0]; c1 = nc[1];
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
        }
        --depth;
        if (depth <= stopdepth) goto done;
        if (depth < ent128) {
            ent128 = 99;
            if (depth < ent192) {
                ent192 = 99;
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
        if (dmax > 0) {
            u64 inv_c0   = ~c0;
            u64 valid_d1 = inv_c0 & (~0ULL << (64 - dmax));
            if (valid_d1 != 0) {
                u64 valid_tau = inv_c0 & (~0ULL << (64 - r_max));
                if ((valid_tau & (valid_tau - 1ULL)) == 0ULL) {
                    res.nodes += popcnt64(valid_d1);
                } else {
                    u64 tmp = valid_d1;
                    while (tmp) {
                        int delta = clz64(tmp) + 1;
                        ++res.nodes;
                        int m_m1 = base_mk + delta;
                        int rem  = max_len - m_m1;
                        u64 after_mask = (delta < 64) ? ((1ULL << (64 - delta)) - 1ULL) : 0ULL;
                        if (rem > 0 && (valid_tau & after_mask)) {
                            u64 l0_M  = (l0 >> delta) | (1ULL << (64 - delta));
                            u64 nd0_M = d0 | l0_M;
                            if (m_m1 <= spec.limit_at(nMarks, nd0_M, M - 1)) {
                                u64 c0_M = (c0 << delta) | nd0_M;
                                int min_s = std::max(1, sym_sum_p1 - m_m1);
                                if (min_s <= rem) {
                                    u64 hi_m = (min_s == 1) ? ~0ULL : ((1ULL << (65 - min_s)) - 1ULL);
                                    u64 lo_m = ~0ULL << (64 - rem);
                                    u64 win_M = (~c0_M) & hi_m & lo_m;
                                    while (win_M) {
                                        int s_fin = clz64(win_M) + 1;
                                        record_solution(m_m1 + s_fin, m_m1);
                                        if (stop_on_first) goto done;
                                        win_M &= ~(1ULL << (64 - s_fin));
                                    }
                                }
                            }
                        } else {
                            res.nodes += popcnt64(tmp & after_mask);
                            break;
                        }
                        tmp &= after_mask;
                    }
                }
            }
        }

        --depth;
        if (depth <= stopdepth) goto done;
        if (depth < ent128) {
            ent128 = 99;
            if (depth < ent192) {
                ent192 = 99;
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
    res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return res;
}

// ============================================================================
// Architecture 2: GPU `SubWarp-16` (`16 x u32` = 512-bit Host SIMT Emulator)
// ============================================================================


static ConsensusResult solve_cpu_leafbatch_baseline(
    const CanonicalSpecTables& spec,
    int nMarks,
    const std::vector<int>& stub_diffs,
    bool stop_on_first = false,
    bool allow_custom_order = false)
{
    ConsensusResult res{};
    const ogr_late::LateBank* bank = ogr_late::bank_for_order(nMarks);
    auto t0 = std::chrono::steady_clock::now();

    res.status = validate_stub(spec, nMarks, stub_diffs, allow_custom_order);
    if (!res.valid()) return res;

    const int M           = nMarks - 1;
    const int max_len     = spec.target_len[nMarks];
    const int W_bmap      = canon_bitmap_bits_for_len(max_len); // 320 or 384
    const int n_words     = W_bmap >> 6;                        // 5 or 6
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    const int stopdepth   = (int)stub_diffs.size();

    struct Frame { u64 list[6], comp[6]; int mark, limit; };
    Frame L[32]{};
    int placed_marks[32]{};

    auto record_solution = [&](int final_mark, int penult_mark_override = -1) {
        int sol[32]{};
        sol[0] = 0;
        for (int i = 1; i < M; ++i) sol[i] = placed_marks[i];
        if (penult_mark_override >= 0) sol[M - 1] = penult_mark_override;
        sol[M] = final_mark;
        if (!verify_canonical_golomb_marks(sol, nMarks, max_len)) {
            fprintf(stderr, "FATAL: CPU solver emitted invalid Golomb witness at nMarks=%d len=%d!\n", nMarks, final_mark);
            std::abort();
        }
        res.solution_digest ^= hash_ruler_marks(0ULL, sol, nMarks);
        if (res.found == 0) {
            res.first_len = final_mark;
            std::memcpy(res.first_marks, sol, sizeof(int) * nMarks);
        }
        ++res.found;
    };

    u64 l0 = 0, l1 = 0, l2 = 0, l3 = 0, l4 = 0, l5 = 0;
    u64 d0 = 0, d1 = 0, d2 = 0, d3 = 0, d4 = 0, d5 = 0;
    u64 c0 = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 0, c5 = 0;
    int mark = 0, depth = 1;
    int half_mark = 0, half2_mark = 0;
    u64 nb = (depth < M) ? 1ULL : 0ULL;

    L[1].limit = spec.limit_at(nMarks, 0ULL, 1);

    // Replay validated positive stub diffs:
    for (; depth <= stopdepth; ) {
        int s = stub_diffs[depth - 1];
        if ((mark += s) > L[depth].limit) {
            res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }
        while (s >= 64) {
            if (s == 64 && (c0 & 1ULL)) {
                res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                return res;
            }
            c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = (n_words == 6) ? c5 : 0ULL; c5 = 0ULL;
            if (n_words == 6) l5 = l4;
            l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb;
            nb = 0ULL; s -= 64;
        }
        if (s > 0) {
            if (c0 & (1ULL << (64 - s))) {
                res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                return res;
            }
            int ss = 64 - s;
            if (n_words == 6) l5 = (l5 >> s) | (l4 << ss);
            l4 = (l4 >> s) | (l3 << ss); l3 = (l3 >> s) | (l2 << ss);
            l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss);
            l0 = (l0 >> s) | (nb << ss);
            c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss);
            c2 = (c2 << s) | (c3 >> ss); c3 = (c3 << s) | (c4 >> ss);
            if (n_words == 6) { c4 = (c4 << s) | (c5 >> ss); c5 <<= s; }
            else              { c4 <<= s; }
            nb = 0ULL;
        }
        placed_marks[depth] = mark;
        L[depth].mark = mark;
        if (depth == half_depth)  half_mark  = mark;
        if (depth == half_depth2) half2_mark = mark;
        L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2;
        L[depth].list[3] = l3; L[depth].list[4] = l4; L[depth].list[5] = l5;
        L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2;
        L[depth].comp[3] = c3; L[depth].comp[4] = c4; L[depth].comp[5] = c5;

        if (depth == M) {
            if (mark >= half_mark + half2_mark + 1) record_solution(mark);
            res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }

        d0 |= l0; d1 |= l1; d2 |= l2; d3 |= l3; d4 |= l4; if (n_words == 6) d5 |= l5;
        c0 |= d0; c1 |= d1; c2 |= d2; c3 |= d3; c4 |= d4; if (n_words == 6) c5 |= d5;
        int next_d = depth + 1;
        u64 nd[6] = {d0, d1, d2, d3, d4, d5};
        u64 nc[6] = {c0, c1, c2, c3, c4, c5};
        int fb = (c0 != ~0ULL) ? firstblank64(c0) : firstblank_W(nc, n_words);
        int nlim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
        if (mark + fb > nlim) {
            res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }
        nb = (next_d < M) ? 1ULL : 0ULL;
        depth = next_d;
        L[depth].limit = nlim;
        L[depth].mark  = mark;
    }

    const int thresh320 = max_len - 320;
    const int thresh192 = max_len - 192;
    const int thresh128 = max_len - 128;
    int ent320 = 99, ent192 = 99, ent128 = 99;
    int sym_sum_p1 = half_mark + half2_mark + 1;

    if (n_words == 6) {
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

s0_384:
    {
        int limit = L[depth].limit;
        mark = L[depth].mark;
        for (;;) {
            if (c0 < ~1ULL) {
                int s = firstblank64(c0);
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
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            if (depth == half_depth)  half_mark = mark;
            if (depth == half_depth2) { half2_mark = mark; sym_sum_p1 = half_mark + half2_mark + 1; }

            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, d3 | l3, d4 | l4, d5 | l5};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], c3 | nd[3], c4 | nd[4], c5 | nd[5]};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, 6);
            int next_lim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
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
                int s = firstblank64(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l4 = (l4 >> s) | (l3 << ss); l3 = (l3 >> s) | (l2 << ss);
                l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss);
                l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss);
                c2 = (c2 << s) | (c3 >> ss); c3 = (c3 << s) | (c4 >> ss);
                c4 <<= s; nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = 0ULL;
                l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb; nb = 0ULL;
                if (a1) continue;
            }
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            if (depth == half_depth)  half_mark = mark;
            if (depth == half_depth2) { half2_mark = mark; sym_sum_p1 = half_mark + half2_mark + 1; }

            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, d3 | l3, d4 | l4, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], c3 | nd[3], c4 | nd[4], ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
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
                int s = firstblank64(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss); l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss); c2 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = c2; c2 = 0ULL;
                l2 = l1; l1 = l0; l0 = nb; nb = 0ULL;
                if (a1) continue;
            }
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, ~0ULL, ~0ULL, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], ~0ULL, ~0ULL, ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
            if (mark + fb > next_lim) continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2;

            d0 = nd[0]; d1 = nd[1]; d2 = nd[2];
            c0 = nc[0]; c1 = nc[1]; c2 = nc[2];
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
            if (mark >= thresh128) { ent128 = depth; goto s2_128; }
        }
        --depth;
        if (depth <= stopdepth) goto done;
        if (depth < ent192) {
            ent192 = 99;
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
                int s = firstblank64(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l1 = (l1 >> s) | (l0 << ss); l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool all1 = (c0 == ~0ULL);
                c0 = c1; c1 = 0ULL; l1 = l0; l0 = nb; nb = 0ULL;
                if (all1) continue;
            }
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, ~0ULL, ~0ULL, ~0ULL, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], ~0ULL, ~0ULL, ~0ULL, ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
            if (mark + fb > next_lim) continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1;

            d0 = nd[0]; d1 = nd[1];
            c0 = nc[0]; c1 = nc[1];
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
        }
        --depth;
        if (depth <= stopdepth) goto done;
        if (depth < ent128) {
            ent128 = 99;
            if (depth < ent192) {
                ent192 = 99;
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
        if (dmax > 0) {
            u64 inv_c0   = ~c0;
            u64 valid_d1 = inv_c0 & (~0ULL << (64 - dmax));
            if (valid_d1 != 0) {
                u64 valid_tau = inv_c0 & (~0ULL << (64 - r_max));
                if ((valid_tau & (valid_tau - 1ULL)) == 0ULL) {
                    res.nodes += popcnt64(valid_d1);
                } else {
                    u64 tmp = valid_d1;
                    while (tmp) {
                        int delta = clz64(tmp) + 1;
                        ++res.nodes;
                        int m_m1 = base_mk + delta;
                        int rem  = max_len - m_m1;
                        u64 after_mask = (delta < 64) ? ((1ULL << (64 - delta)) - 1ULL) : 0ULL;
                        if (rem > 0 && (valid_tau & after_mask)) {
                            u64 l0_M  = (l0 >> delta) | (1ULL << (64 - delta));
                            u64 nd0_M = d0 | l0_M;
                            if (m_m1 <= spec.limit_at(nMarks, nd0_M, M - 1)) {
                                u64 c0_M = (c0 << delta) | nd0_M;
                                int min_s = std::max(1, sym_sum_p1 - m_m1);
                                if (min_s <= rem) {
                                    u64 hi_m = (min_s == 1) ? ~0ULL : ((1ULL << (65 - min_s)) - 1ULL);
                                    u64 lo_m = ~0ULL << (64 - rem);
                                    u64 win_M = (~c0_M) & hi_m & lo_m;
                                    while (win_M) {
                                        int s_fin = clz64(win_M) + 1;
                                        record_solution(m_m1 + s_fin, m_m1);
                                        if (stop_on_first) goto done;
                                        win_M &= ~(1ULL << (64 - s_fin));
                                    }
                                }
                            }
                        } else {
                            res.nodes += popcnt64(tmp & after_mask);
                            break;
                        }
                        tmp &= after_mask;
                    }
                }
            }
        }

        --depth;
        if (depth <= stopdepth) goto done;
        if (depth < ent128) {
            ent128 = 99;
            if (depth < ent192) {
                ent192 = 99;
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
    res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return res;
}


static ConsensusResult solve_cpu_leafbatch(
    const CanonicalSpecTables& spec,
    int nMarks,
    const std::vector<int>& stub_diffs,
    bool stop_on_first = false,
    bool allow_custom_order = false)
{
    ConsensusResult res{};
    const ogr_late::LateBank* bank = ogr_late::bank_for_order(nMarks);
    auto t0 = std::chrono::steady_clock::now();

    res.status = validate_stub(spec, nMarks, stub_diffs, allow_custom_order);
    if (!res.valid()) return res;

    const int M           = nMarks - 1;
    const int max_len     = spec.target_len[nMarks];
    const int W_bmap      = canon_bitmap_bits_for_len(max_len); // 320 or 384
    const int n_words     = W_bmap >> 6;                        // 5 or 6
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    const int stopdepth   = (int)stub_diffs.size();
    const ogr_profile::CoreConfig xcfg = ogr_profile::core_config(nMarks);
    const int  xdstar     = xcfg.dstar;
    const bool xeven      = ogr_rules::is_even_type(M);

    struct Frame { u64 list[6], comp[6]; int mark, limit; };
    Frame L[32]{};
    int placed_marks[32]{};

    auto record_solution = [&](int final_mark, int penult_mark_override = -1) {
        int sol[32]{};
        sol[0] = 0;
        for (int i = 1; i < M; ++i) sol[i] = placed_marks[i];
        if (penult_mark_override >= 0) sol[M - 1] = penult_mark_override;
        sol[M] = final_mark;
        if (!verify_canonical_golomb_marks(sol, nMarks, max_len)) {
            fprintf(stderr, "FATAL: CPU solver emitted invalid Golomb witness at nMarks=%d len=%d!\n", nMarks, final_mark);
            std::abort();
        }
        res.solution_digest ^= hash_ruler_marks(0ULL, sol, nMarks);
        if (res.found == 0) {
            res.first_len = final_mark;
            std::memcpy(res.first_marks, sol, sizeof(int) * nMarks);
        }
        ++res.found;
    };

    u64 l0 = 0, l1 = 0, l2 = 0, l3 = 0, l4 = 0, l5 = 0;
    u64 d0 = 0, d1 = 0, d2 = 0, d3 = 0, d4 = 0, d5 = 0;
    u64 c0 = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 0, c5 = 0;
    int mark = 0, depth = 1;
    int half_mark = 0, half2_mark = 0;
    u64 nb = (depth < M) ? 1ULL : 0ULL;

    L[1].limit = spec.limit_at(nMarks, 0ULL, 1);

    // Replay validated positive stub diffs:
    for (; depth <= stopdepth; ) {
        int s = stub_diffs[depth - 1];
        if ((mark += s) > L[depth].limit) {
            res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }
        while (s >= 64) {
            if (s == 64 && (c0 & 1ULL)) {
                res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                return res;
            }
            c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = (n_words == 6) ? c5 : 0ULL; c5 = 0ULL;
            if (n_words == 6) l5 = l4;
            l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb;
            nb = 0ULL; s -= 64;
        }
        if (s > 0) {
            if (c0 & (1ULL << (64 - s))) {
                res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                return res;
            }
            int ss = 64 - s;
            if (n_words == 6) l5 = (l5 >> s) | (l4 << ss);
            l4 = (l4 >> s) | (l3 << ss); l3 = (l3 >> s) | (l2 << ss);
            l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss);
            l0 = (l0 >> s) | (nb << ss);
            c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss);
            c2 = (c2 << s) | (c3 >> ss); c3 = (c3 << s) | (c4 >> ss);
            if (n_words == 6) { c4 = (c4 << s) | (c5 >> ss); c5 <<= s; }
            else              { c4 <<= s; }
            nb = 0ULL;
        }
        placed_marks[depth] = mark;
        L[depth].mark = mark;
        if (depth == half_depth)  half_mark  = mark;
        if (depth == half_depth2) half2_mark = mark;
        L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2;
        L[depth].list[3] = l3; L[depth].list[4] = l4; L[depth].list[5] = l5;
        L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2;
        L[depth].comp[3] = c3; L[depth].comp[4] = c4; L[depth].comp[5] = c5;

        if (depth == M) {
            if (mark >= half_mark + half2_mark + 1) record_solution(mark);
            res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }

        d0 |= l0; d1 |= l1; d2 |= l2; d3 |= l3; d4 |= l4; if (n_words == 6) d5 |= l5;
        c0 |= d0; c1 |= d1; c2 |= d2; c3 |= d3; c4 |= d4; if (n_words == 6) c5 |= d5;
        if (xcfg.c2 && depth <= xcfg.c2_dmax && ogr_rules::c2_violated(M, depth, mark, max_len)) { res.ms = 0; return res; }
        if (depth == xdstar && ogr_rules::g1_node_reject(xeven, max_len, mark, d0, c0, l0)) { res.ms = 0; return res; }
        int next_d = depth + 1;
        u64 nd[6] = {d0, d1, d2, d3, d4, d5};
        u64 nc[6] = {c0, c1, c2, c3, c4, c5};
        int fb = (c0 != ~0ULL) ? firstblank64(c0) : firstblank_W(nc, n_words);
        int nlim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
        if (mark + fb > nlim) {
            res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }
        nb = (next_d < M) ? 1ULL : 0ULL;
        depth = next_d;
        L[depth].limit = nlim;
        L[depth].mark  = mark;
    }

    const int thresh320 = max_len - 320;
    const int thresh192 = max_len - 192;
    const int thresh128 = max_len - 128;
    int ent320 = 99, ent192 = 99, ent128 = 99;
    int sym_sum_p1 = half_mark + half2_mark + 1;

    if (n_words == 6) {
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

s0_384:
    {
        int limit = L[depth].limit;
        mark = L[depth].mark;
        for (;;) {
            if (c0 < ~1ULL) {
                int s = firstblank64(c0);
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
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            if (depth == half_depth)  half_mark = mark;
            if (depth == half_depth2) { half2_mark = mark; sym_sum_p1 = half_mark + half2_mark + 1; }

            if (depth == xdstar) { const u64 gnd0 = d0 | l0, gnc0 = c0 | gnd0; if (ogr_rules::g1_node_reject(xeven, max_len, mark, gnd0, gnc0, l0)) continue; }
            if (xcfg.c2 && depth <= xcfg.c2_dmax && ogr_rules::c2_violated(M, depth, mark, max_len)) continue;
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, d3 | l3, d4 | l4, d5 | l5};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], c3 | nd[3], c4 | nd[4], c5 | nd[5]};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, 6);
            int next_lim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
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
                int s = firstblank64(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l4 = (l4 >> s) | (l3 << ss); l3 = (l3 >> s) | (l2 << ss);
                l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss);
                l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss);
                c2 = (c2 << s) | (c3 >> ss); c3 = (c3 << s) | (c4 >> ss);
                c4 <<= s; nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = c2; c2 = c3; c3 = c4; c4 = 0ULL;
                l4 = l3; l3 = l2; l2 = l1; l1 = l0; l0 = nb; nb = 0ULL;
                if (a1) continue;
            }
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            if (depth == half_depth)  half_mark = mark;
            if (depth == half_depth2) { half2_mark = mark; sym_sum_p1 = half_mark + half2_mark + 1; }

            if (depth == xdstar) { const u64 gnd0 = d0 | l0, gnc0 = c0 | gnd0; if (ogr_rules::g1_node_reject(xeven, max_len, mark, gnd0, gnc0, l0)) continue; }
            if (xcfg.c2 && depth <= xcfg.c2_dmax && ogr_rules::c2_violated(M, depth, mark, max_len)) continue;
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, d3 | l3, d4 | l4, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], c3 | nd[3], c4 | nd[4], ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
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
                int s = firstblank64(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l2 = (l2 >> s) | (l1 << ss); l1 = (l1 >> s) | (l0 << ss); l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 = (c1 << s) | (c2 >> ss); c2 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool a1 = (c0 == ~0ULL);
                c0 = c1; c1 = c2; c2 = 0ULL;
                l2 = l1; l1 = l0; l0 = nb; nb = 0ULL;
                if (a1) continue;
            }
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, ~0ULL, ~0ULL, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], ~0ULL, ~0ULL, ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
            if (mark + fb > next_lim) continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1; L[depth].list[2] = l2;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1; L[depth].comp[2] = c2;

            d0 = nd[0]; d1 = nd[1]; d2 = nd[2];
            c0 = nc[0]; c1 = nc[1]; c2 = nc[2];
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
            if (mark >= thresh128) { ent128 = depth; goto s2_128; }
        }
        --depth;
        if (depth <= stopdepth) goto done;
        if (depth < ent192) {
            ent192 = 99;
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
                int s = firstblank64(c0);
                if ((mark += s) > limit) break;
                int ss = 64 - s;
                l1 = (l1 >> s) | (l0 << ss); l0 = (l0 >> s) | (nb << ss);
                c0 = (c0 << s) | (c1 >> ss); c1 <<= s;
                nb = 0ULL;
            } else {
                if ((mark += 64) > limit) break;
                bool all1 = (c0 == ~0ULL);
                c0 = c1; c1 = 0ULL; l1 = l0; l0 = nb; nb = 0ULL;
                if (all1) continue;
            }
            placed_marks[depth] = mark;
            if (depth == M) {
                if (mark >= sym_sum_p1) {
                    record_solution(mark);
                    if (stop_on_first) goto done;
                }
                continue;
            }
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, ~0ULL, ~0ULL, ~0ULL, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], ~0ULL, ~0ULL, ~0ULL, ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = ogr_late::compute_child_limit(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
            if (mark + fb > next_lim) continue;

            L[depth].mark = mark;
            L[depth].list[0] = l0; L[depth].list[1] = l1;
            L[depth].comp[0] = c0; L[depth].comp[1] = c1;

            d0 = nd[0]; d1 = nd[1];
            c0 = nc[0]; c1 = nc[1];
            nb = (next_d < M) ? 1ULL : 0ULL;
            depth = next_d;
            L[depth].limit = limit = next_lim;
            L[depth].mark  = mark;

            if (depth == M - 1 && max_len - mark <= 64) goto leaf_m1;
        }
        --depth;
        if (depth <= stopdepth) goto done;
        if (depth < ent128) {
            ent128 = 99;
            if (depth < ent192) {
                ent192 = 99;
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
        if (dmax > 0) {
            u64 inv_c0   = ~c0;
            u64 valid_d1 = inv_c0 & (~0ULL << (64 - dmax));
            if (valid_d1 != 0) {
                u64 valid_tau = inv_c0 & (~0ULL << (64 - r_max));
                if ((valid_tau & (valid_tau - 1ULL)) == 0ULL) {
                    res.nodes += popcnt64(valid_d1);
                } else {
                    u64 tmp = valid_d1;
                    while (tmp) {
                        int delta = clz64(tmp) + 1;
                        ++res.nodes;
                        int m_m1 = base_mk + delta;
                        int rem  = max_len - m_m1;
                        u64 after_mask = (delta < 64) ? ((1ULL << (64 - delta)) - 1ULL) : 0ULL;
                        if (rem > 0 && (valid_tau & after_mask)) {
                            u64 l0_M  = (l0 >> delta) | (1ULL << (64 - delta));
                            u64 nd0_M = d0 | l0_M;
                            if (m_m1 <= spec.limit_at(nMarks, nd0_M, M - 1)) {
                                u64 c0_M = (c0 << delta) | nd0_M;
                                int min_s = std::max(1, sym_sum_p1 - m_m1);
                                if (min_s <= rem) {
                                    u64 hi_m = (min_s == 1) ? ~0ULL : ((1ULL << (65 - min_s)) - 1ULL);
                                    u64 lo_m = ~0ULL << (64 - rem);
                                    u64 win_M = (~c0_M) & hi_m & lo_m;
                                    while (win_M) {
                                        int s_fin = clz64(win_M) + 1;
                                        record_solution(m_m1 + s_fin, m_m1);
                                        if (stop_on_first) goto done;
                                        win_M &= ~(1ULL << (64 - s_fin));
                                    }
                                }
                            }
                        } else {
                            res.nodes += popcnt64(tmp & after_mask);
                            break;
                        }
                        tmp &= after_mask;
                    }
                }
            }
        }

        --depth;
        if (depth <= stopdepth) goto done;
        if (depth < ent128) {
            ent128 = 99;
            if (depth < ent192) {
                ent192 = 99;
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
    res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return res;
}
