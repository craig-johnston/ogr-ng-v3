// OGR-NG v3 CPU core. The kernel is the core kernel (kernel.h) plus two pre-count node rules (src/spec/rules.h, docs/SPEC.md): G1 at node depth d* (every order) and, with C2 = 1
// (order 29), the suffix span screen at node depths 1..M-23. Both rules are applied wherever a mark is placed: in the stub replay (a violating prefix gives an
// empty stub), in the search loops and in the probe mode (MODE 2), so that node totals do not depend on the cut.
#pragma once
#include "kernel.h"
#include "../spec/profile.h"
#include "../spec/stub_count.h"

namespace ogr_cpu {   // the kernel lives next to the kernel helpers it uses (unambiguous lookup even in translation units that also import the namespace)

template <int OUTER_WORDS, int CHOOSE_BITS = 16, int MODE = 0, int C2 = 0>
static OGR_NOINLINE void execute_kernel(
    const CanonicalSpecTables& spec,
    const HotContext* __restrict ctx,
    const StubWorkunit& wu,
    StubResultRecord& res,
    const KernelState* rs = nullptr,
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
    const int xdstar       = ogr_rules::dstar(M);
    const bool xeven       = ogr_rules::is_even_type(M);
    [[maybe_unused]] const int c2dmax = C2 ? ogr_rules::c2_dmax(M) : 0;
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
        if (!ogr_spec::verify_canonical_golomb_marks(sol, nMarks, max_len)) {
            if constexpr (MODE == 1) if (rs) { bad_resume = true; return; }
            fprintf(stderr, "FATAL: Engine emitted invalid Golomb witness at nMarks=%d len=%d!\n",
                    nMarks, final_mark);
            std::abort();
        }
        res.solution_digest ^= ogr_spec::hash_ruler_marks(0ULL, sol, nMarks);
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
    StubControl* const ctl = wu.ctl;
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
        if constexpr (C2) if (depth <= c2dmax && ogr_rules::c2_violated(M, depth, mark, max_len)) return;
        if (depth == xdstar && ogr_rules::g1_node_reject(xeven, max_len, mark, d0, c0, l0)) return;

        int next_d = depth + 1;
        u64 nd[OUTER_WORDS], nc[OUTER_WORDS];
        nd[0] = d0; nd[1] = d1; nd[2] = d2; nd[3] = d3; nd[4] = d4;
        nc[0] = c0; nc[1] = c1; nc[2] = c2; nc[3] = c3; nc[4] = c4;
        if constexpr (OUTER_WORDS == 6) { nd[5] = d5; nc[5] = c5; }

        int fb = (c0 != ~0ULL) ? fb64_not_all1(c0) : ogr_spec::firstblank_W(nc, OUTER_WORDS);
        int nlim = ogr_late::compute_child_limit(spec, ctx->late_exact[nMarks], nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, gap_s);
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

            if (depth == xdstar) { const u64 gnd0 = d0 | l0, gnc0 = c0 | gnd0; if (ogr_rules::g1_node_reject(xeven, max_len, mark, gnd0, gnc0, l0)) continue; }
            if constexpr (C2) if (depth <= c2dmax && ogr_rules::c2_violated(M, depth, mark, max_len)) continue;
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
                fb = (nc0 != ~0ULL) ? fb64_not_all1(nc0) : ogr_spec::firstblank_W(nc, 6);
                if (next_d != M - 1 && mark + fb > next_lim) continue;
            }
            next_lim = eval_outer_child_cold<6, CHOOSE_BITS>(l0, l1, spec, ctx, nMarks, next_d, mark, half_mark, half2_mark, next_lim, fb, nd, nc);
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
        OGR_POLL();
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

            if (depth == xdstar) { const u64 gnd0 = d0 | l0, gnc0 = c0 | gnd0; if (ogr_rules::g1_node_reject(xeven, max_len, mark, gnd0, gnc0, l0)) continue; }
            if constexpr (C2) if (depth <= c2dmax && ogr_rules::c2_violated(M, depth, mark, max_len)) continue;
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
                fb = (nc0 != ~0ULL) ? fb64_not_all1(nc0) : ogr_spec::firstblank_W(nc, OUTER_WORDS);
                if (next_d != M - 1 && mark + fb > next_lim) continue;
            }
            next_lim = eval_outer_child_cold<OUTER_WORDS, CHOOSE_BITS>(l0, l1, spec, ctx, nMarks, next_d, mark, half_mark, half2_mark, next_lim, fb, nd, nc);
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
        OGR_POLL();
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

            if (!refine_stage2_reg<false, CHOOSE_BITS>(l0, l1, ctx, ml_s2, M, max_len, sym_sum_p1, next_lim, fb, d1_fb, next_d, mark, nd0, nd1, nd2, nc0, nc1, nc2))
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
        OGR_POLL();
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

            if (!refine_stage2_reg<true, CHOOSE_BITS>(l0, l1, ctx, ml_s2, M, max_len, sym_sum_p1, next_lim, fb, d1_fb, next_d, mark, nd0, nd1, 0ULL, nc0, nc1, 0ULL))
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
        OGR_POLL();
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
    OGR_POLL();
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


}  // namespace ogr_cpu

namespace ogr_cpu_engine {

using namespace ogr_cpu;

// ============================================================================
// ChampionEngine: the table lifecycle of CoreEngine (same tables, same verification) plus the OGR-NG v3 per-order fingerprint and kernel dispatch.
// ============================================================================
class ChampionEngine {
public:
    // Loads and verifies the tables (B16) and checks the fingerprint; then derives the OGR-NG v3 fingerprints. The order of the current campaign is
    // chosen with set_order() (the fingerprint written to results and checkpoints, and the one a checkpoint must carry, is that order's).
    bool init_cached(int choose_bits = 16, std::string* err_out = nullptr, const std::string& cache_dir = std::string(), const std::string& choose16_file = std::string()) {
        verified_ = false;
        if (!base_.init_cached(choose_bits, err_out, cache_dir, choose16_file)) return false;
        return finish_init(err_out);
    }
    bool init(const char* cache_path = "obj/b16_tables.cache", bool force_cold_rebuild = false, std::string* err_out = nullptr, int choose_bits = 16) {
        verified_ = false;
        if (!base_.init(cache_path, force_cold_rebuild, err_out, choose_bits, nullptr)) return false;
        return finish_init(err_out);
    }
    bool build_custom_order(int nMarks, int T_ceiling, std::string* err_out = nullptr) {
        if (!base_.build_custom_order(nMarks, T_ceiling, err_out)) return false;
        return finish_init(err_out);
    }

    void set_order(int nMarks) { order_ = nMarks; }
    int  order() const { return order_; }
    bool is_verified() const { return verified_; }
    // fingerprint of the core of the current order (0 before set_order or if unverified); the fingerprint of the shared tables is base_crc32()
    u32 protocol_crc32() const { return (verified_ && order_ >= 1 && order_ <= 31) ? crc_[order_] : 0u; }
    u32 protocol_crc32_for(int nMarks) const { return (verified_ && nMarks >= 1 && nMarks <= 31) ? crc_[nMarks] : 0u; }
    u32 base_crc32() const { return base_.protocol_crc32(); }
    const CanonicalSpecTables& spec() const { return base_.spec(); }
    CanonicalSpecTables& mutable_spec_for_testing() { return base_.mutable_spec_for_testing(); }
    HotContext& mutable_hot_ctx_for_testing() { return base_.mutable_hot_ctx_for_testing(); }
    CoreEngine& base_engine() { return base_; }

    StubResultRecord run_stub(const StubWorkunit& wu) const {
        auto t0 = std::chrono::steady_clock::now();
        StubResultRecord rec{};
        rec.stub_id      = wu.stub_id;
        rec.spec_crc32   = protocol_crc32_for(wu.nMarks);
        rec.wt_crc32     = base_.spec().crc32_wt_minlen;
        rec.minlen_crc32 = base_.spec().crc32_minlen_tbl;
        auto done = [&]() { rec.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); return rec; };

        if (!verified_) { rec.status = StubStatus::InvalidTables; return done(); }
        rec.status = ogr_spec::validate_stub(base_.spec(), wu.nMarks, wu.diffs, wu.allow_custom_order);
        if (rec.status != StubStatus::Ok) return done();
        rec.order_u8_crc32 = (wu.nMarks >= 0 && wu.nMarks < 32) ? order_u8_crc32_[wu.nMarks] : 0u;

        if (wu.resume || wu.ctl) {
            KernelState rs{};
            if (wu.resume) {
                if (!snapshot_decode(*wu.resume, rs) || !snapshot_matches(wu, rs)) { rec.status = StubStatus::InvalidStateContract; return done(); }
            }
            StubControl idle;
            StubWorkunit w = wu;
            if (!w.ctl) w.ctl = &idle;
            dispatch<1>(w, rec, wu.resume ? &rs : nullptr, nullptr);
        } else {
            dispatch<0>(wu, rec, nullptr, nullptr);
        }
        if (rec.status == StubStatus::Ok && !rec.suspended) {
            u64 pn = 0;
            if (!prefix_nodes(wu.nMarks, wu.diffs, wu.allow_custom_order, pn)) rec.status = StubStatus::InvalidStateContract;
            else { rec.prefix_nodes = pn; if (wu.count_prefix) rec.nodes += pn; }
        }
        return done();
    }

    // Placements at depth parent_diffs.size()+1 that a search of the parent prefix counts as nodes (the OGR-NG v3 rules included).
    bool counted_children(int nMarks, const std::vector<int>& parent_diffs, std::vector<u8>& counted, bool allow_custom_order = true) const {
        counted.assign(1024, 0);
        if (!verified_) return false;
        if (ogr_spec::validate_stub(base_.spec(), nMarks, parent_diffs, allow_custom_order) != StubStatus::Ok) return false;
        StubWorkunit w{};
        w.nMarks = nMarks; w.diffs = parent_diffs; w.allow_custom_order = allow_custom_order;
        StubResultRecord rec{};
        dispatch<2>(w, rec, nullptr, counted.data());
        return true;
    }
    // Placements above the stub root that this stub carries, so that the `nodes` of any set of stubs add up to the count of one uninterrupted search of the same work
    // (docs/SPEC.md, section 9): the stub's own root, if the search of its parent counts it, and every ancestor placement A (levels 2 .. k-1) that is counted by its own parent
    // and for which this stub lies on the chain of lowest free children below A (ogr_spec::lowest_free_gap). Depth-1 placements are never counted. Cost: one probe (one level of the parent) per prefix level.
    // Returns false if a probe was rejected by validation.
    bool prefix_nodes(int nMarks, const std::vector<int>& diffs, bool allow_custom_order, u64& out) const {
        out = 0;
        const int k = (int)diffs.size();
        if (k < 2) return true;
        std::vector<long long> m((size_t)k + 1, 0);
        for (int i = 0; i < k; ++i) m[(size_t)i + 1] = m[(size_t)i] + diffs[(size_t)i];
        std::vector<char> hit((size_t)k + 1, 0), lowest((size_t)k + 1, 0);
        for (int len = 2; len <= k; ++len) {
            std::vector<int> parent(diffs.begin(), diffs.begin() + (len - 1));
            std::vector<u8> c;
            if (!counted_children(nMarks, parent, c, allow_custom_order)) return false;
            const long long mk = m[(size_t)len];
            hit[(size_t)len] = (mk >= 0 && mk < 1024 && c[(size_t)mk]) ? 1 : 0;
            lowest[(size_t)len] = (diffs[(size_t)len - 1] == ogr_spec::lowest_free_gap(parent)) ? 1 : 0;
        }
        out = (u64)hit[(size_t)k];
        bool chain = true;
        for (int len = k - 1; len >= 2; --len) {
            chain = chain && lowest[(size_t)len + 1];
            if (!chain) break;
            out += (u64)hit[(size_t)len];
        }
        return true;
    }

private:
    bool finish_init(std::string* err_out) {
        const CanonicalSpecTables& sp = base_.spec();
        if (base_.protocol_crc32() != ogr_late::EXPECTED_BASE_CRC32) {
            if (err_out) *err_out = "OGR-NG v3: the shared tables do not give the pinned fingerprint";
            return false;
        }
        for (int nM = 0; nM < 32; ++nM) order_u8_crc32_[nM] = 0;
        for (int nM = ogr_spec::MIN_CANON_MARKS; nM <= ogr_spec::MAX_CANON_MARKS; ++nM)
            order_u8_crc32_[nM] = ogr_spec::crc32_bytes(sp.pchoose_u8_16[nM].data(), sp.pchoose_u8_16[nM].size());
        const u32 bank = ogr_late::bank_set_crc32();
        for (int nM = 1; nM <= 31; ++nM) crc_[nM] = ogr_profile::compute_protocol_spec_crc32(nM, sp, bank);
        crc_[0] = 0;
        // pinned fingerprints of the final cores
        if ((ogr_profile::EXPECTED_N29_SPEC_CRC32 && crc_[29] != ogr_profile::EXPECTED_N29_SPEC_CRC32) ||
            (ogr_profile::EXPECTED_N30_SPEC_CRC32 && crc_[30] != ogr_profile::EXPECTED_N30_SPEC_CRC32)) {
            if (err_out) *err_out = "OGR-NG v3 fingerprint differs from the pinned value";
            return false;
        }
        verified_ = base_.is_verified();
        return verified_;
    }

    template <int MODE>
    void dispatch(const StubWorkunit& wu, StubResultRecord& rec, const KernelState* rs, u8* probe) const {
        const CanonicalSpecTables& sp = base_.spec();
        const HotContext* ctx = &const_cast<CoreEngine&>(base_).mutable_hot_ctx_for_testing();
        const int max_len = sp.target_len[wu.nMarks];
        const int W_bmap  = ogr_spec::canon_bitmap_bits_for_len(max_len);
        const bool c2     = ogr_profile::core_config(wu.nMarks).c2;
        if (sp.choose_bits != 16) { rec.status = StubStatus::InvalidTables; return; }
        if (W_bmap == 320) {
            if (c2) ogr_cpu::execute_kernel<5, 16, MODE, 1>(sp, ctx, wu, rec, rs, probe);
            else    ogr_cpu::execute_kernel<5, 16, MODE, 0>(sp, ctx, wu, rec, rs, probe);
        } else if (W_bmap == 384) {
            if (c2) ogr_cpu::execute_kernel<6, 16, MODE, 1>(sp, ctx, wu, rec, rs, probe);
            else    ogr_cpu::execute_kernel<6, 16, MODE, 0>(sp, ctx, wu, rec, rs, probe);
        } else rec.status = StubStatus::InvalidTargetLength;
    }

    bool snapshot_matches(const StubWorkunit& wu, const KernelState& st) const {
        const int M = wu.nMarks - 1;
        const int W_bmap = ogr_spec::canon_bitmap_bits_for_len(base_.spec().target_len[wu.nMarks]);
        if (st.nMarks != wu.nMarks || st.words != W_bmap / 64 || st.ndiffs != (int)wu.diffs.size()) return false;
        if (st.depth <= st.ndiffs || st.depth > M || st.depth < 1) return false;
        for (int i = 0; i < st.ndiffs; ++i) if (st.diffs[i] != wu.diffs[i]) return false;
        for (int i = 0; i < 32; ++i) {
            if (st.fr[i].mark < 0 || st.fr[i].mark > 1024 || st.fr[i].limit < -1024 || st.fr[i].limit > 1024) return false;
        }
        return st.ent320 >= 0 && st.ent320 <= 99 && st.ent192 >= 0 && st.ent192 <= 99 && st.ent128 >= 0 && st.ent128 <= 99;
    }

    CoreEngine base_;
    bool verified_ = false;
    int  order_ = 0;
    u32  crc_[32]{};
    u32  order_u8_crc32_[32]{};
};

}  // namespace ogr_cpu_engine
