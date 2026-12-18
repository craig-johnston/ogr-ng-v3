// v3.2 reference engines WITH the round-3 group-1 hooks (experimental, xgrp = 0 is node-for-node the frozen v3.2 reference). Derived from tools/ogr_verify/ref_engines.h (frozen v3.1, not edited) by
// _internal/work/v32/tools/derive_ref.js: the CPU dynamic-width leaf-batch solver with the v3.2 per-node limit
// (ogr32_spec::compute_canonical_child_limit_v32, scalar late rule). It is the node-for-node reference for the v3.2 CPU and GPU engines.
#pragma once
#include "ref_engines.h"
#include "../../src/spec/ogr32_spec.h"
#include "../../src/spec/ogr32x_rules.h"
#include "../../src/spec/ogr32x_spec.h"
#include "../../src/spec/ogr32x_count.h"

struct X32Stats { unsigned long long n_d1 = 0, rej_d1 = 0, n_mate = 0, rej_mate = 0, oracle_checks = 0, oracle_violations = 0, oracle_feasible_pass = 0, oracle_infeasible_pass = 0, oracle_samples = 0; };
static X32Stats g_x32_stats;
static int g_x32_oracle = 0;   // 1: audit every rejection against the exhaustive oracle, plus a 1/16 sample of the kept nodes

// Exhaustive oracle: with marks x[0..d] placed (P = x[d]), do two more marks P+u < P+v exist that keep all distances distinct, with the canonical
// midpoint bound (even type: v <= B; odd type: u + v <= B) and ceiling T? If u_fixed > 0 only that first position is examined.
static bool x32_oracle_pair(const int* x, int d, int T, bool even_type, int u_fixed) {
    const int P = x[d], B = T - 2 * P - 1;
    auto golomb_ok = [&](int m1, int m2) {
        int mk[40]; int c = 0;
        for (int i = 0; i <= d; ++i) mk[c++] = x[i];
        mk[c++] = m1; mk[c++] = m2;
        static thread_local unsigned char seen[1600];
        std::memset(seen, 0, sizeof(seen));
        for (int j = 0; j < c; ++j) for (int i = 0; i < j; ++i) { const int df = mk[j] - mk[i]; if (seen[df]) return false; seen[df] = 1; }
        return true;
    };
    for (int u = (u_fixed ? u_fixed : 1); u <= (u_fixed ? u_fixed : B); ++u) {
        if (P + u > T) break;
        const int vmax = even_type ? B : B - u;
        for (int v = u + 1; v <= vmax && P + v <= T; ++v) if (golomb_ok(P + u, P + v)) return true;
    }
    return false;
}

static ConsensusResult solve_cpu_leafbatch_v32x(
    const CanonicalSpecTables& spec,
    int nMarks,
    const std::vector<int>& stub_diffs,
    bool stop_on_first = false,
    bool allow_custom_order = false,
    int xgrp = 0,
    int xfl = 0)
{
    ConsensusResult res{};
    const ogr32_spec::LateBank* bank = ogr32_spec::bank_for_order(nMarks);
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
    const int xdstar      = ogr32x::dstar(M);
    if (ogr32x::g_xc2 && stopdepth < 6) { res.status = StubStatus::InvalidTables; return res; }   // C2 is applied by the stub replay only (suffixes of 24..28 marks lie at depths <= 6)
    const bool xeven      = ogr32x::is_even_type(M);
    if (xgrp && stopdepth >= xdstar) { res.status = StubStatus::InvalidTables; return res; }   // the replay does not apply the group-1 tests

    struct Frame { u64 list[6], comp[6]; int mark, limit; };
    Frame L[32]{};
    int placed_marks[32]{};
    ogr32x::g_xpm = placed_marks;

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
    if (ogr32x::g_xcap) L[1].limit = std::min(L[1].limit, ogr32x::g_xcap[1]);
    if (ogr32x::g_xbox & 1) L[1].limit = std::min(L[1].limit, ogr32x::g_boxhi[0][1]);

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
        if (ogr32x::g_xc2 && ogr32x::c2_violated(M, depth, mark, max_len)) { res.ms = 0; return res; }
        if ((ogr32x::g_xbox & 2) && depth <= ogr32x::BOX_DMAX && ogr32x::box_lo_violated(depth, mark, placed_marks)) { res.ms = 0; return res; }   // replay lo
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
        int nlim = ogr32x::compute_child_limit_x(xfl, spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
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

            bool xrj = false;
            if (xgrp) {
                if (depth == xdstar) {
                    ++g_x32_stats.n_d1;
                    if (ogr32x::g1_mode(xgrp)) {
                        const u64 gnd0 = d0 | l0, gnc0 = c0 | gnd0;
                        xrj = ogr32x::g1_node_reject(xgrp, xeven, max_len, mark, gnd0, gnc0, l0);
                        if (g_x32_oracle) {
                            const bool smp = xrj || ((++g_x32_stats.oracle_samples & 15) == 0 && max_len - 2 * mark - 1 <= 150);
                            if (smp) {
                            const bool feas = x32_oracle_pair(placed_marks, depth, max_len, xeven, 0);
                            ++g_x32_stats.oracle_checks;
                            if (xrj && feas) { ++g_x32_stats.oracle_violations; fprintf(stderr, "G1 VIOLATION: rejected a feasible node (grp %d, depth %d, mark %d)\n", xgrp, depth, mark); }
                            if (!xrj && !feas) ++g_x32_stats.oracle_infeasible_pass;
                            if (!xrj && feas) ++g_x32_stats.oracle_feasible_pass;
                            }
                        }
                        if (xrj) ++g_x32_stats.rej_d1;
                        if (xrj && !ogr32x::g1_post(xgrp)) continue;
                    }
                } else if (depth == xdstar + 1 && ogr32x::g1_mate(xgrp)) {
                    const int P = placed_marks[depth - 1], u = mark - P;
                    ++g_x32_stats.n_mate;
                    const u64 pd = d0, pc = L[depth - 1].comp[0] | d0, pl = L[depth - 1].list[0];
                    if (ogr32x::g1_mate_reject(xeven, max_len - 2 * P - 1, u, ~pc, pd, pl)) {
                        ++g_x32_stats.rej_mate;
                        if (g_x32_oracle) {
                            ++g_x32_stats.oracle_checks;
                            if (x32_oracle_pair(placed_marks, depth - 1, max_len, xeven, u)) { ++g_x32_stats.oracle_violations; fprintf(stderr, "G1 VIOLATION: mate filter rejected a feasible mark (depth %d, mark %d)\n", depth, mark); }
                        }
                        continue;
                    }
                }
            }
            if ((ogr32x::g_xbox & 2) && depth <= ogr32x::BOX_DMAX && ogr32x::box_lo_violated(depth, mark, placed_marks)) continue;
            X3_HOOK(depth);
            ++res.nodes;
            if (xrj && ogr32x::g1_post(xgrp)) continue;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, d3 | l3, d4 | l4, d5 | l5};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], c3 | nd[3], c4 | nd[4], c5 | nd[5]};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, 6);
            int next_lim = ogr32x::compute_child_limit_x(xfl, spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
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

            bool xrj = false;
            if (xgrp) {
                if (depth == xdstar) {
                    ++g_x32_stats.n_d1;
                    if (ogr32x::g1_mode(xgrp)) {
                        const u64 gnd0 = d0 | l0, gnc0 = c0 | gnd0;
                        xrj = ogr32x::g1_node_reject(xgrp, xeven, max_len, mark, gnd0, gnc0, l0);
                        if (g_x32_oracle) {
                            const bool smp = xrj || ((++g_x32_stats.oracle_samples & 15) == 0 && max_len - 2 * mark - 1 <= 150);
                            if (smp) {
                            const bool feas = x32_oracle_pair(placed_marks, depth, max_len, xeven, 0);
                            ++g_x32_stats.oracle_checks;
                            if (xrj && feas) { ++g_x32_stats.oracle_violations; fprintf(stderr, "G1 VIOLATION: rejected a feasible node (grp %d, depth %d, mark %d)\n", xgrp, depth, mark); }
                            if (!xrj && !feas) ++g_x32_stats.oracle_infeasible_pass;
                            if (!xrj && feas) ++g_x32_stats.oracle_feasible_pass;
                            }
                        }
                        if (xrj) ++g_x32_stats.rej_d1;
                        if (xrj && !ogr32x::g1_post(xgrp)) continue;
                    }
                } else if (depth == xdstar + 1 && ogr32x::g1_mate(xgrp)) {
                    const int P = placed_marks[depth - 1], u = mark - P;
                    ++g_x32_stats.n_mate;
                    const u64 pd = d0, pc = L[depth - 1].comp[0] | d0, pl = L[depth - 1].list[0];
                    if (ogr32x::g1_mate_reject(xeven, max_len - 2 * P - 1, u, ~pc, pd, pl)) {
                        ++g_x32_stats.rej_mate;
                        if (g_x32_oracle) {
                            ++g_x32_stats.oracle_checks;
                            if (x32_oracle_pair(placed_marks, depth - 1, max_len, xeven, u)) { ++g_x32_stats.oracle_violations; fprintf(stderr, "G1 VIOLATION: mate filter rejected a feasible mark (depth %d, mark %d)\n", depth, mark); }
                        }
                        continue;
                    }
                }
            }
            if ((ogr32x::g_xbox & 2) && depth <= ogr32x::BOX_DMAX && ogr32x::box_lo_violated(depth, mark, placed_marks)) continue;
            X3_HOOK(depth);
            ++res.nodes;
            if (xrj && ogr32x::g1_post(xgrp)) continue;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, d3 | l3, d4 | l4, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], c3 | nd[3], c4 | nd[4], ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = ogr32x::compute_child_limit_x(xfl, spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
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
            if ((ogr32x::g_xbox & 2) && depth <= ogr32x::BOX_DMAX && ogr32x::box_lo_violated(depth, mark, placed_marks)) continue;
            X3_HOOK(depth);
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, d2 | l2, ~0ULL, ~0ULL, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], c2 | nd[2], ~0ULL, ~0ULL, ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = ogr32x::compute_child_limit_x(xfl, spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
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
            if ((ogr32x::g_xbox & 2) && depth <= ogr32x::BOX_DMAX && ogr32x::box_lo_violated(depth, mark, placed_marks)) continue;
            X3_HOOK(depth);
            ++res.nodes;

            u64 nd0 = d0 | l0, nc0 = c0 | nd0;
            int next_d = depth + 1;
            if (mark > spec.limit_at(nMarks, nd0, depth)) continue;
            u64 nd[6] = {nd0, d1 | l1, ~0ULL, ~0ULL, ~0ULL, ~0ULL};
            u64 nc[6] = {nc0, c1 | nd[1], ~0ULL, ~0ULL, ~0ULL, ~0ULL};
            int fb = (nc0 != ~0ULL) ? firstblank64(nc0) : firstblank_W(nc, n_words);
            int next_lim = ogr32x::compute_child_limit_x(xfl, spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb, mark - placed_marks[depth - 1]);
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
