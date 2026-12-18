// ogr_survey: tree-size survey for the OGR-NG v3 pruning profile and the FLEGE-limit reference model.
//
//   ogr_survey --order N [--split S] [--walks W] [--seed X] [--threads T] [--tsv FILE]   stratified random survey (estimate)
//   ogr_survey --order N --exact [--split S] [--walks W]                                    exact node counts (small orders only)
//   ogr_survey --order N --census S                                                        exact shallow frontier census
//   ogr_survey --selfcheck [--quick]                                                       validate the FLEGE-limit counter
//
// Node counts come from two independent models evaluated on the SAME random walks:
//   FLEGE-limit model : build_flege_helper() builds the FLEGE 2.0 child-limit table; solve_flege_with_pch() counts the
//                       nodes of an exact subtree under it; the walk's upper tree uses the same table (lim_fl).
//   OGR-NG v3 limits  : compute_canonical_child_limit()/limit_at() (src/spec) bound the walk's upper tree (lim_v3);
//                       solve_cpu_leafbatch() (tools/ogr_verify/ref_engine.h) counts the exact subtree under the OGR-NG v3 limits.
// All counts are raw node counts; 1 Exa-node = 1e18 nodes, 1 Tera-node = 1e12 nodes.
#define _CRT_SECURE_NO_WARNINGS
#include <atomic>
#include <array>
#include <cmath>
#include <numeric>
#include <string>
#include <thread>
#include "../ogr_verify/ref_engine.h"
#include "../ogr_verify/spec_tables.h"
#include "../../src/spec/late_rule.h"
#include "../../src/spec/profile.h"
#include "../../src/spec/rules.h"

static inline int child_limit(const ogr_spec::CanonicalSpecTables& spec, int nMarks, int next_d, int mark, int hm, int hm2, const uint64_t* nd, const uint64_t* nc, int fb, int last_gap) {
    return ogr_late::compute_child_limit(spec, ogr_late::bank_for_order(nMarks), nMarks, next_d, mark, hm, hm2, nd, nc, fb, last_gap);
}

static std::string fmt_nodes(double x) {
    static const struct { double v; const char* name; } units[] = {
        {1e18, "Exa"}, {1e15, "Peta"}, {1e12, "Tera"}, {1e9, "Giga"}, {1e6, "Mega"}, {1e3, "Kilo"}};
    char b[96];
    for (const auto& u : units)
        if (x >= u.v) { snprintf(b, sizeof b, "%.4e nodes (%.3f %s-nodes)", x, x / u.v, u.name); return b; }
    snprintf(b, sizeof b, "%.4e nodes", x);
    return b;
}

static void build_flege_helper(
    const CanonicalSpecTables& spec16, int nMarks, std::vector<u16>& flege_pch)
{
    const int M = nMarks - 1, max_len = spec16.target_len[nMarks];
    const int mid_sz = 2 - (M & 1), half_d = (M - mid_sz) / 2;
    flege_pch.assign(65536 * 32, 0);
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
    for (u32 d16 = 0; d16 < 65536u; ++d16) {
        for (int d = 1; d <= M; ++d) {
            int lim = max_len - flege_ml(d16, M - d);
            if (d <= half_d) {
                int tmp = (max_len - 1 - flege_ml(d16, mid_sz)) / 2 - flege_ml(d16, half_d - d);
                if (tmp < lim) lim = tmp;
            }
            flege_pch[d16 * 32 + d] = (u16)std::max(0, lim);
        }
    }
}

static u64 solve_flege_with_pch(
    const CanonicalSpecTables& spec16, const std::vector<u16>& fp,
    int nMarks, const std::vector<int>& stub_diffs)
{
    const int M = nMarks - 1, max_len = spec16.target_len[nMarks];
    const int n_words = canon_bitmap_bits_for_len(max_len) >> 6;
    const int mid_sz = 2 - (M & 1), half_d = (M - mid_sz) / 2, half_d2 = half_d + mid_sz;

    struct LState { u64 list[6], dist[6], comp[6]; int mark, limit; } levs[32]{};
    LState* lev = &levs[1];
    int mark = 0, depth = 1;
    u64 c[6]{}, l[6]{}, d[6]{};
    u64 nb = (depth < M) ? 1ULL : 0ULL;
    lev->limit = fp[0 * 32 + 1];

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
        int lim = fp[(u32)(d[0] >> 48) * 32 + depth];
        if (depth > half_d && depth <= half_d2) {
            int tmp = (max_len - 1) - levs[half_d].mark - ((depth < half_d2) ? firstblank32_top(d[0]) : 0);
            if (tmp < lim) lim = tmp;
        }
        lev->limit = lim; lev->mark = mark;
    }
    if (depth >= M) return 0;
    nb = (depth < M) ? 1ULL : 0ULL;
    u64 nodes = 0;
    do {
        int limit = lev->limit; mark = lev->mark;
        for (;;) {
            if (c[0] < ~1ULL) { int s = firstblank64(c[0]); if ((mark += s) > limit) break; sh_b(s); }
            else { if ((mark += 64) > limit) break; bool a1 = (c[0] == ~0ULL); sh_w(); if (a1) continue; }
            lev->mark = mark;
            ++nodes;
            if (depth == M - 1) continue;
            for (int w = 0; w < n_words; ++w) { lev->list[w] = l[w]; lev->comp[w] = c[w]; d[w] |= l[w]; c[w] |= d[w]; }
            ++lev; ++depth; nb = (depth < M) ? 1ULL : 0ULL;
            int lim = fp[(u32)(d[0] >> 48) * 32 + depth];
            if (depth > half_d && depth <= half_d2) {
                int tmp = (max_len - 1) - levs[half_d].mark - ((depth < half_d2) ? firstblank32_top(d[0]) : 0);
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

// Exact enumeration of the tree down to depth `s_cens`, per level, for FLEGE and OGR-NG v3. With `solve_below` the
// exact subtree below every depth-`s_cens` prefix is also counted (exact total node counts; small orders only).
struct ExactResult { u64 fl_lvl[32]{}, v3_lvl[32]{}; u64 sub_fl = 0, sub_v3 = 0; };

static ExactResult run_exact(const CanonicalSpecTables& spec16, int nMarks, int s_cens, bool solve_below, bool custom, unsigned nT) {
    const int M = nMarks - 1, max_len = spec16.target_len[nMarks];
    const int W_bmap = canon_bitmap_bits_for_len(max_len), n_words = W_bmap >> 6;
    const int mid_sz = 2 - (M & 1), half_d = (M - mid_sz) / 2, half_d2 = half_d + mid_sz;
    std::vector<u16> fp;
    build_flege_helper(spec16, nMarks, fp);

    int lim1_fl = fp[0 * 32 + 1];
    int lim1_v3 = spec16.limit_at(nMarks, 0ULL, 1);
    std::atomic<int> next_s1{1};
    std::atomic<u64> fl_lvl[32]{}, v3_lvl[32]{}, sub_fl_t{0}, sub_v3_t{0};
    std::vector<std::thread> pool;

    for (unsigned t = 0; t < nT; ++t) {
        pool.emplace_back([&]() {
            u64 lfl[32]{}, lv3[32]{}, sfl = 0, sv3 = 0;
            int path[32]{};
            for (;;) {
                int s1 = next_s1.fetch_add(1);
                if (s1 > lim1_fl) break;
                lfl[1] += 1;
                bool v3_ok = (s1 <= lim1_v3);
                if (v3_ok) lv3[1] += 1;
                if (s_cens <= 1) continue;
                path[0] = s1;

                std::array<u64,6> l0{}, d0{}, c0{};
                l0[(s1 - 1) >> 6] = 1ULL << (63 - ((s1 - 1) & 63));
                d0 = l0; c0 = l0;
                int v3_lim2 = 0;
                if (v3_ok) {
                    int fb = firstblank_W(c0.data(), n_words);
                    v3_lim2 = child_limit(spec16, nMarks, 2, s1, (2 > half_d) ? s1 : 0, 0, d0.data(), c0.data(), fb, s1);
                    if (s1 + fb > v3_lim2) v3_ok = false;
                }

                auto dfs = [&](auto& self, int d, int mark, int hm, int hm2, bool va, int vlim,
                               const std::array<u64,6>& l, const std::array<u64,6>& dist, const std::array<u64,6>& c) -> void {
                    int flim = fp[(u32)(dist[0] >> 48) * 32 + d];
                    if (d > half_d && d <= half_d2) {
                        int tmp = (max_len - 1) - hm - ((d < half_d2) ? firstblank32_top(dist[0]) : 0);
                        if (tmp < flim) flim = tmp;
                    }
                    int max_s = flim - mark;
                    if (max_s <= 0) return;
                    if (d == s_cens && !solve_below) {
                        for (int w = 0; w < n_words && w * 64 < max_s; ++w)
                            lfl[d] += popcnt64((~c[w]) & (~mask_ones_above_in_word(max_s, w)));
                        if (va && vlim > mark) {
                            int vmax_s = std::min(max_s, vlim - mark);
                            for (int w = 0; w < n_words && w * 64 < vmax_s; ++w)
                                lv3[d] += popcnt64((~c[w]) & (~mask_ones_above_in_word(vmax_s, w)));
                        }
                        return;
                    }
                    for (int s = 1; s <= max_s; ++s) {
                        if ((c[(s - 1) >> 6] >> (63 - ((s - 1) & 63))) & 1ULL) continue;
                        lfl[d] += 1;
                        bool nva = va && (mark + s <= vlim);
                        if (nva) lv3[d] += 1;
                        path[d - 1] = s;
                        if (d == s_cens) {
                            std::vector<int> stub(path, path + d);
                            sfl += solve_flege_with_pch(spec16, fp, nMarks, stub);
                            sv3 += solve_cpu_leafbatch(spec16, nMarks, stub, false, custom).nodes;
                            continue;
                        }

                        std::array<u64,6> nl = l, nc = c, nd = dist;
                        u64 nb = 1ULL; int rs = s;
                        while (rs >= 64) {
                            for (int i = 0; i + 1 < n_words; ++i) nc[i] = nc[i + 1];
                            nc[n_words - 1] = 0ULL;
                            for (int i = n_words - 1; i > 0; --i) nl[i] = nl[i - 1];
                            nl[0] = nb; nb = 0ULL; rs -= 64;
                        }
                        if (rs > 0) {
                            int ss = 64 - rs;
                            for (int i = n_words - 1; i > 0; --i) nl[i] = (nl[i] >> rs) | (nl[i - 1] << ss);
                            nl[0] = (nl[0] >> rs) | (nb << ss);
                            for (int i = 0; i + 1 < n_words; ++i) nc[i] = (nc[i] << rs) | (nc[i + 1] >> ss);
                            nc[n_words - 1] <<= rs;
                        }
                        for (int i = 0; i < n_words; ++i) { nd[i] |= nl[i]; nc[i] |= nd[i]; }
                        int nmk = mark + s;
                        int nhm = (d == half_d) ? nmk : hm;
                        int nhm2 = (d == half_d2) ? nmk : hm2;
                        int nvlim = 0;
                        if (nva) {
                            int fb = firstblank_W(nc.data(), n_words);
                            nvlim = child_limit(spec16, nMarks, d + 1, nmk, nhm, nhm2, nd.data(), nc.data(), fb, s);
                            if (nmk + fb > nvlim) nva = false;
                        }
                        self(self, d + 1, nmk, nhm, nhm2, nva, nvlim, nl, nd, nc);
                    }
                };
                dfs(dfs, 2, s1, (half_d == 1) ? s1 : 0, 0, v3_ok, v3_lim2, l0, d0, c0);
            }
            for (int d = 1; d <= s_cens; ++d) { fl_lvl[d].fetch_add(lfl[d]); v3_lvl[d].fetch_add(lv3[d]); }
            sub_fl_t.fetch_add(sfl); sub_v3_t.fetch_add(sv3);
        });
    }
    for (auto& th : pool) th.join();
    ExactResult r;
    for (int d = 1; d <= s_cens; ++d) { r.fl_lvl[d] = fl_lvl[d].load(); r.v3_lvl[d] = v3_lvl[d].load(); }
    r.sub_fl = sub_fl_t.load(); r.sub_v3 = sub_v3_t.load();
    return r;
}


// Estimator internals below follow the fixed-size stratified balance-heuristic design (see README).
struct WalkRecord {
    int walk_id = 0;
    int tilt_id = 0;
    int depth_reached = 0;
    bool alive_at_split = false;
    int stratum = -1; // 0..5 for alive walks, -1 for dead walks
    int P = 0;
    int d32 = 0;
    double q_mix = 1.0;        // mixture proposal probability at split (if alive)
    double upper_fl_est = 0.0; // unbiased single-walk contribution to FLEGE depths 1..split_s
    double upper_v3_est = 0.0; // unbiased single-walk contribution to OGR-NG v3  depths 1..split_s
    u64 sub_fl = 0;            // exact FLEGE subtree nodes strictly below split_s
    u64 sub_v3 = 0;            // exact OGR-NG v3  subtree nodes strictly below split_s
    double eval_us = 0.0;      // worker CPU microseconds for paired evaluation
    std::vector<int> diffs;
};

static const char* STRATA_NAMES[6] = {
    "Compact+LowD32  ", "Compact+HighD32 ",
    "Moderate+LowD32 ", "Moderate+HighD32",
    "Stretched+LowD32", "Stretched+HighD32"
};

static std::pair<double, double> run_fixed_survey_order(
    const CanonicalSpecTables& spec16,
    int nMarks, int split_s, int N_walks, u64 seed_in,
    FILE* tsv_out, bool write_tsv, unsigned nT, bool custom)
{
    const int M = nMarks - 1, max_len = spec16.target_len[nMarks];
    const int W_bmap = canon_bitmap_bits_for_len(max_len), n_words = W_bmap >> 6;
    const int mid_sz = 2 - (M & 1), half_d = (M - mid_sz) / 2, half_d2 = half_d + mid_sz;

    std::vector<u16> fp;
    build_flege_helper(spec16, nMarks, fp);

    // Deterministic balance-heuristic mixture across 4 gap-tilt exponents:
    const double alphas[4] = {0.0, 0.75, 1.50, 2.25};
    double q_raw[4][769]{};
    for (int m = 0; m < 4; ++m)
        for (int s = 1; s <= 768; ++s)
            q_raw[m][s] = std::pow((double)(s + 6), -alphas[m]);

    u64 rng = seed_in;
    auto next_r = [&]() { rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27; return rng * 0x2545F4914F6CDD1DULL; };
    auto next_u01 = [&]() -> double { return ((next_r() >> 11) + 0.5) * (1.0 / 9007199254740992.0); };

    std::vector<WalkRecord> walks(N_walks);
    size_t alive_cnt = 0;

    for (int wk = 0; wk < N_walks; ++wk) {
        WalkRecord& rec = walks[wk];
        rec.walk_id = wk;
        rec.tilt_id = wk & 3;
        const int tilt_m = rec.tilt_id;

        u64 l[6]{}, d[6]{}, c[6]{};
        int mark = 0, hm = 0, hm2 = 0;
        double p_mode[4] = {1.0, 1.0, 1.0, 1.0};
        int lim_fl = fp[0 * 32 + 1];
        int lim_v3 = spec16.limit_at(nMarks, 0ULL, 1);
        bool v3_alive = true;
        int diffs[24]{};
        bool reached = true;
        int last_d = 0;

        for (int depth = 1; depth <= split_s; ++depth) {
            int max_s = lim_fl - mark;
            if (max_s <= 0) { reached = false; break; }
            int choices[768], nc_ch = 0, v3_ch = 0;
            double wsum[4]{};
            for (int s = 1; s <= max_s; ++s) {
                bool blocked = (s <= W_bmap) && ((c[(s - 1) >> 6] >> (63 - ((s - 1) & 63))) & 1ULL);
                if (!blocked) {
                    choices[nc_ch++] = s;
                    if (v3_alive && mark + s <= lim_v3) ++v3_ch;
                    for (int m = 0; m < 4; ++m) wsum[m] += q_raw[m][s];
                }
            }
            if (nc_ch == 0) { reached = false; break; }
            double mix_prev = 0.25 * (p_mode[0] + p_mode[1] + p_mode[2] + p_mode[3]);
            rec.upper_fl_est += (double)nc_ch / mix_prev;
            if (v3_alive) rec.upper_v3_est += (double)v3_ch / mix_prev;

            double target_u = next_u01() * wsum[tilt_m];
            int chosen_idx = nc_ch - 1;
            double acc = 0.0;
            for (int ci = 0; ci < nc_ch; ++ci) {
                acc += q_raw[tilt_m][choices[ci]];
                if (target_u <= acc) { chosen_idx = ci; break; }
            }
            int s = choices[chosen_idx];
            for (int m = 0; m < 4; ++m) p_mode[m] *= (q_raw[m][s] / wsum[m]);

            if (v3_alive && mark + s > lim_v3) v3_alive = false;
            diffs[depth - 1] = s;
            mark += s;
            last_d = depth;

            u64 nb = 1ULL; int rs = s;
            while (rs >= 64) {
                for (int i = 0; i + 1 < n_words; ++i) c[i] = c[i + 1];
                c[n_words - 1] = 0ULL;
                for (int i = n_words - 1; i > 0; --i) l[i] = l[i - 1];
                l[0] = nb; nb = 0ULL; rs -= 64;
            }
            if (rs > 0) {
                int ss = 64 - rs;
                for (int i = n_words - 1; i > 0; --i) l[i] = (l[i] >> rs) | (l[i - 1] << ss);
                l[0] = (l[0] >> rs) | (nb << ss);
                for (int i = 0; i + 1 < n_words; ++i) c[i] = (c[i] << rs) | (c[i + 1] >> ss);
                c[n_words - 1] <<= rs;
            }
            if (depth == half_d)  hm  = mark;
            if (depth == half_d2) hm2 = mark;
            for (int i = 0; i < n_words; ++i) { d[i] |= l[i]; c[i] |= d[i]; }
            int next_d = depth + 1;
            lim_fl = fp[(u32)(d[0] >> 48) * 32 + next_d];
            if (next_d > half_d && next_d <= half_d2) {
                int tmp = (max_len - 1) - hm - ((next_d < half_d2) ? firstblank32_top(d[0]) : 0);
                if (tmp < lim_fl) lim_fl = tmp;
            }
            if (v3_alive && next_d <= M) {
                int fb = firstblank_W(c, n_words);
                lim_v3 = child_limit(spec16, nMarks, next_d, mark, hm, hm2, d, c, fb, s);
                if (mark + fb > lim_v3) v3_alive = false;
            }
        }
        rec.depth_reached = last_d;
        rec.P   = mark;
        rec.d32 = popcnt32((u32)(d[0] >> 32));
        rec.q_mix = 0.25 * (p_mode[0] + p_mode[1] + p_mode[2] + p_mode[3]);
        if (reached) {
            rec.alive_at_split = true;
            rec.diffs.assign(diffs, diffs + split_s);
            ++alive_cnt;
        }
    }

    // Assign post-strata (`Compact/Moderate/Stretched` x `Low/High-D32`) among alive walks:
    std::vector<int> ps, ds;
    ps.reserve(alive_cnt); ds.reserve(alive_cnt);
    for (const auto& r : walks) if (r.alive_at_split) { ps.push_back(r.P); ds.push_back(r.d32); }
    std::sort(ps.begin(), ps.end());
    std::sort(ds.begin(), ds.end());
    int p_q33 = ps.empty() ? 0 : ps[ps.size() / 3];
    int p_q67 = ps.empty() ? 0 : ps[(2 * ps.size()) / 3];
    int d32_med = ds.empty() ? 0 : ds[ds.size() / 2];
    for (auto& r : walks) {
        if (!r.alive_at_split) continue;
        int sc = (r.P <= p_q33) ? 0 : ((r.P <= p_q67) ? 1 : 2);
        int dc = (r.d32 < d32_med) ? 0 : 1;
        r.stratum = sc * 2 + dc;
    }

    // Solve 100% of ALL surviving walks to exact completion (ZERO wall-clock deadline!):
    auto t_start = std::chrono::steady_clock::now();
    std::atomic<int> next_wk{0};
    std::vector<std::thread> workers;
    for (unsigned t = 0; t < nT; ++t) {
        workers.emplace_back([&]() {
            for (;;) {
                int idx = next_wk.fetch_add(1);
                if (idx >= N_walks) break;
                WalkRecord& r = walks[idx];
                if (!r.alive_at_split) continue;
                auto w0 = std::chrono::steady_clock::now();
                r.sub_fl = solve_flege_with_pch(spec16, fp, nMarks, r.diffs);
                r.sub_v3 = solve_cpu_leafbatch(spec16, nMarks, r.diffs, false, custom).nodes;
                r.eval_us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - w0).count();
            }
        });
    }
    for (auto& th : workers) th.join();
    double wall_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_start).count();

    if (write_tsv && tsv_out) {
        for (const auto& r : walks) {
            fprintf(tsv_out, "%d\t%d\t0x%016llX\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%.12e\t%.6e\t%.6e\t%llu\t%llu\t%.1f\n",
                    nMarks, split_s, (unsigned long long)seed_in, r.walk_id, r.tilt_id,
                    r.depth_reached, (int)r.alive_at_split, r.stratum, r.P, r.d32,
                    r.q_mix, r.upper_fl_est, r.upper_v3_est,
                    (unsigned long long)r.sub_fl, (unsigned long long)r.sub_v3, r.eval_us);
        }
        fflush(tsv_out);
    }

    // Exact complete-sample unbiased point estimates:
    double sum_up_fl = 0.0, sum_up_v3 = 0.0, sum_sub_fl = 0.0, sum_sub_v3 = 0.0;
    struct TailItem { double w_fl; double w_v3; int stratum; double log10_q; };
    std::vector<TailItem> alive_items;
    alive_items.reserve(alive_cnt);

    size_t h_cnt[6]{}, h_kill[6]{};
    u64 h_unw_fl[6]{}, h_unw_v3[6]{};
    double h_wt_fl[6]{}, h_wt_v3[6]{};

    for (const auto& r : walks) {
        sum_up_fl += r.upper_fl_est / (double)N_walks;
        sum_up_v3 += r.upper_v3_est / (double)N_walks;
        if (r.alive_at_split) {
            double wf = ((double)r.sub_fl / r.q_mix) / (double)N_walks;
            double wv = ((double)r.sub_v3 / r.q_mix) / (double)N_walks;
            sum_sub_fl += wf;
            sum_sub_v3 += wv;
            alive_items.push_back({wf, wv, r.stratum, std::log10(std::max(1e-300, r.q_mix))});

            int h = r.stratum;
            ++h_cnt[h];
            if (r.sub_v3 == 0) ++h_kill[h];
            h_unw_fl[h] += r.sub_fl;
            h_unw_v3[h] += r.sub_v3;
            h_wt_fl[h]  += wf;
            h_wt_v3[h]  += wv;
        }
    }
    const double est_fl  = sum_up_fl + sum_sub_fl;
    const double est_v3  = sum_up_v3 + sum_sub_v3;
    const double est_rat = est_fl / std::max(1.0, est_v3);

    // Complete-design tilt-stratified paired bootstrap (`B = 1,000` resamples of all `N_walks`,
    // resampling `M_tilt = N_walks / 4` walks with replacement inside each tilt `m = 0..3`):
    const int M_tilt = N_walks / 4;
    std::vector<double> b_fl(1000), b_v3(1000), b_rat(1000);
    for (int b = 0; b < 1000; ++b) {
        double bf = 0.0, bv = 0.0;
        for (int m = 0; m < 4; ++m) {
            for (int k = 0; k < M_tilt; ++k) {
                int pick = (int)(next_r() % (u64)M_tilt) * 4 + m;
                const auto& r = walks[pick];
                bf += r.upper_fl_est;
                bv += r.upper_v3_est;
                if (r.alive_at_split) {
                    bf += (double)r.sub_fl / r.q_mix;
                    bv += (double)r.sub_v3 / r.q_mix;
                }
            }
        }
        bf /= (double)N_walks;
        bv /= (double)N_walks;
        b_fl[b]  = bf;
        b_v3[b]  = bv;
        b_rat[b] = bf / std::max(1.0, bv);
    }
    std::sort(b_fl.begin(), b_fl.end());
    std::sort(b_v3.begin(), b_v3.end());
    std::sort(b_rat.begin(), b_rat.end());

    // Contribution ESS, top-1% / top-10% stratum breakdown, and leave-top-1-out influence:
    std::sort(alive_items.begin(), alive_items.end(), [](const TailItem& a, const TailItem& b) {
        return a.w_fl > b.w_fl;
    });
    double s1_fl = 0.0, s2_fl = 0.0, s1_v3 = 0.0, s2_v3 = 0.0;
    for (const auto& it : alive_items) {
        s1_fl += it.w_fl; s2_fl += it.w_fl * it.w_fl;
        s1_v3 += it.w_v3; s2_v3 += it.w_v3 * it.w_v3;
    }
    double ess_fl = (s2_fl > 0.0) ? ((s1_fl * s1_fl) / s2_fl) : 0.0;
    double ess_v3 = (s2_v3 > 0.0) ? ((s1_v3 * s1_v3) / s2_v3) : 0.0;
    size_t n_top1  = std::max<size_t>(1, alive_items.size() / 100);
    size_t n_top10 = std::max<size_t>(1, alive_items.size() / 10);
    double top1_sum = 0.0, top10_sum = 0.0, top1_by_h[6]{};
    for (size_t i = 0; i < alive_items.size(); ++i) {
        if (i < n_top1)  { top1_sum  += alive_items[i].w_fl; top1_by_h[alive_items[i].stratum] += alive_items[i].w_fl; }
        if (i < n_top10) { top10_sum += alive_items[i].w_fl; }
    }
    double max1_pct  = (s1_fl > 0.0 && !alive_items.empty()) ? (100.0 * alive_items[0].w_fl / s1_fl) : 0.0;
    double top1_pct  = (s1_fl > 0.0) ? (100.0 * top1_sum  / s1_fl) : 0.0;
    double top10_pct = (s1_fl > 0.0) ? (100.0 * top10_sum / s1_fl) : 0.0;
    double top1_outside_ch = (top1_sum > 0.0) ? (100.0 * (top1_sum - top1_by_h[1]) / top1_sum) : 0.0;

    // Leave-top-1-FLEGE-walk-out influence:
    double loo_fl  = alive_items.empty() ? est_fl : (est_fl - alive_items[0].w_fl);
    double loo_v3  = alive_items.empty() ? est_v3 : (est_v3 - alive_items[0].w_v3);
    double loo_rat = loo_fl / std::max(1.0, loo_v3);


    printf("--------------------------------------------------------------------------------------------------------------\n");
    printf("OGR-%d (L_max = %d, split s = %d, seed 0x%016llX, fixed N = %d walks, alive = %zu, %.1f s on %u threads)\n",
           nMarks, max_len, split_s, (unsigned long long)seed_in, N_walks, alive_cnt, wall_s, nT);
    printf("  Upper-tree terms (depths 1..%d): FLEGE = %.4e | OGR-NG v3 = %.4e | difference = %.4e nodes\n",
           split_s, sum_up_fl, sum_up_v3, sum_up_fl - sum_up_v3);
    printf("  Post-strata cutoffs: P tertiles <= %d / %d..%d / > %d | D32 median = %d\n",
           p_q33, p_q33 + 1, p_q67, p_q67, d32_med);
    printf("  Stratum           | Alive | RootKill | Sum FLEGE    | Sum OGR-NG v3     | Unw Ratio | HT FLEGE nodes | HT Ratio | Share of Top-1%%\n");
    printf("  ------------------+-------+----------+--------------+--------------+-----------+----------------+----------+----------------\n");
    for (int h = 0; h < 6; ++h) {
        double unw_r = (h_unw_v3[h] > 0) ? ((double)h_unw_fl[h] / (double)h_unw_v3[h]) : 0.0;
        double ht_r  = (h_wt_v3[h]  > 0) ? (h_wt_fl[h] / h_wt_v3[h]) : 0.0;
        double sh_t1 = (top1_sum > 0.0) ? (100.0 * top1_by_h[h] / top1_sum) : 0.0;
        printf("  %s | %5zu |  %5.1f%%  | %12llu | %12llu |   %6.2fx |   %.4e   |  %6.2fx |     %5.1f%%\n",
               STRATA_NAMES[h], h_cnt[h],
               h_cnt[h] ? (100.0 * (double)h_kill[h] / (double)h_cnt[h]) : 0.0,
               (unsigned long long)h_unw_fl[h], (unsigned long long)h_unw_v3[h],
               unw_r, h_wt_fl[h], ht_r, sh_t1);
    }
    printf("  ------------------+-------+----------+--------------+--------------+-----------+----------------+----------+----------------\n");
    printf("  FLEGE-limit total nodes, one pass : %s\n", fmt_nodes(est_fl).c_str());
    printf("      design bootstrap [2.5%%, 97.5%%] : [%.4e, %.4e] nodes\n", b_fl[25], b_fl[975]);
    printf("  OGR-NG v3 total nodes, one pass        : %s\n", fmt_nodes(est_v3).c_str());
    printf("      design bootstrap [2.5%%, 97.5%%] : [%.4e, %.4e] nodes\n", b_v3[25], b_v3[975]);
    printf("  Full-tree ratio FLEGE / OGR-NG v3      : %.2fx  (design bootstrap [2.5%%, 97.5%%]: [%.2fx, %.2fx])\n",
           est_rat, b_rat[25], b_rat[975]);
    printf("  Tail & influence diagnostics      : ESS_fl = %.1f, ESS_v3 = %.1f | max1 = %.2f%%, top-1%% = %.1f%%, top-10%% = %.1f%%\n",
           ess_fl, ess_v3, max1_pct, top1_pct, top10_pct);
    printf("                                      Top-1%% FLEGE mass outside Compact+HighD32 = %.1f%% | leave-top-1-out: FLEGE = %.4e, OGR-NG v3 = %.4e, ratio = %.2fx\n",
           top1_outside_ch, loo_fl, loo_v3, loo_rat);
    printf("RESULT order=%d split=%d walks=%d seed=0x%016llX flege_nodes=%.6e v3_nodes=%.6e ratio=%.4f flege_lo=%.6e flege_hi=%.6e v3_lo=%.6e v3_hi=%.6e\n\n",
           nMarks, split_s, N_walks, (unsigned long long)seed_in, est_fl, est_v3, est_rat, b_fl[25], b_fl[975], b_v3[25], b_v3[975]);
    return {est_fl, est_v3};
}

static void usage() {
    fprintf(stderr,
        "usage:\n"
        "  ogr_survey --order N [--split S] [--walks W] [--seed X] [--threads T] [--tsv FILE] [--target-len L]\n"
        "      Stratified random survey: estimate total nodes of the full tree for FLEGE and OGR-NG v3.\n"
        "      Defaults for orders 26..30 are the published survey parameters (split/walks/seed).\n"
        "  ogr_survey --order N --exact [--split S] [--walks W]     exact node counts (small orders); with --walks also\n"
        "      runs the survey at the same split and prints estimate/exact\n"
        "  ogr_survey --order N --census S [--threads T]            exact frontier census through depth S\n"
        "  ogr_survey --selfcheck [--quick] [--threads T]           FLEGE-limit counter vs the frozen golden FLEGE counts\n"
        "  common: [--cache-dir DIR] [--choose16 FILE] [--no-cache]   table cache (default: $OGR_CACHE_DIR, else `cache` next to the executable; built from the seed when missing)\n"
        "Exit code: 0 ok, 1 check failed, 2 usage or table error.\n");
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    vtab::take_args(argc, argv);
    int order = 0, split = 0, walks = 0, census = 0, target = 0;
    u64 seed = 0;
    bool have_seed = false, exact = false, selfcheck = false, quick = false;
    unsigned threads = std::max(1u, std::min(4u, std::thread::hardware_concurrency()));
    std::string tsv_path;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto val = [&]() -> const char* { if (i + 1 >= argc) { usage(); std::exit(2); } return argv[++i]; };
        if (a == "--order") order = atoi(val());
        else if (a == "--split") split = atoi(val());
        else if (a == "--walks") walks = atoi(val());
        else if (a == "--seed") { seed = strtoull(val(), nullptr, 0); have_seed = true; }
        else if (a == "--threads") threads = (unsigned)std::max(1, atoi(val()));
        else if (a == "--tsv") tsv_path = val();
        else if (a == "--census") census = atoi(val());
        else if (a == "--target-len") target = atoi(val());
        else if (a == "--exact") exact = true;
        else if (a == "--selfcheck") selfcheck = true;
        else if (a == "--quick") quick = true;
        else { usage(); return 2; }
    }
    if (!selfcheck && (order < 4 || order > 30)) { usage(); return 2; }

    CanonicalSpecTables spec16;
    {
        const auto t0 = std::chrono::steady_clock::now();
        bool cached = false;
        if (!vtab::load_tables(spec16, 16, nullptr, &cached)) return 2;
        printf("[tables] B16 %s in %.2f s\n", cached ? "loaded from the verified cache" : "derived from the seed", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    }

    if (selfcheck) {
        int bad = 0, n = 0;
        auto check = [&](int marks, const int* diffs, int len, u64 expect, int id) {
            if (quick && expect > 3000000) return;
            std::vector<u16> fp;
            build_flege_helper(spec16, marks, fp);
            std::vector<int> d(diffs, diffs + len);
            u64 got = solve_flege_with_pch(spec16, fp, marks, d);
            u64 ref = solve_flege_unpruned_nodes(spec16, marks, d);
            bool ok = got == expect && ref == expect;
            printf("  vector %2d (OGR-%d): FLEGE nodes survey=%llu verifier=%llu golden=%llu  %s\n", id, marks,
                   (unsigned long long)got, (unsigned long long)ref, (unsigned long long)expect, ok ? "ok" : "MISMATCH");
            ++n; bad += !ok;
        };
        for (const auto& gv : GOLDEN_VECTORS_20) check(gv.marks, gv.diffs, gv.length, gv.flege_nodes, gv.id);
        for (const auto& gv : GOLDEN_VECTORS_OGR30) check(gv.marks, gv.diffs, gv.length, gv.flege_nodes, gv.id);
        printf("SELFCHECK: %s (%d vectors)\n", bad ? "FAIL" : "PASS", n);
        return bad ? 1 : 0;
    }

    // G1 (the central pair test) acts at node depth d* = q - 2 of the order. The walk above the split depth, and the census, do not apply it, so they
    // must stay above d* (the exact subtree below the split does apply it).
    const int dstar = ogr_rules::dstar(order - 1);
    auto above_dstar = [&](int depth, const char* what) {
        if (depth < dstar) return true;
        fprintf(stderr, "ERROR: %s %d is not above d* = %d, the depth of the central pair test G1 of order %d\n", what, depth, dstar, order);
        return false;
    };
    const int def_target = DEFAULT_TARGET_LEN[order - 1];
    const int T = target ? target : def_target;
    const bool custom = (order < 20) || (T != def_target);
    if (order < 26 || T != def_target) spec16.build_order_pchoose(order, T, 1);

    if (census > 0) {
        if (!above_dstar(census, "census depth")) return 2;
        ExactResult r = run_exact(spec16, order, census, false, custom, threads);
        u64 sf = 0, sv = 0;
        for (int d = 1; d <= census; ++d) { sf += r.fl_lvl[d]; sv += r.v3_lvl[d]; }
        printf("OGR-%d (L=%d) exact shallow census (depths 1..%d): depth-%d prefixes FLEGE=%llu / OGR-NG v3=%llu | sum[1..%d] FLEGE=%llu / OGR-NG v3=%llu\n",
               order, T, census, census, (unsigned long long)r.fl_lvl[census], (unsigned long long)r.v3_lvl[census],
               census, (unsigned long long)sf, (unsigned long long)sv);
        return 0;
    }

    double exact_fl = 0, exact_v3 = 0;
    if (exact) {
        if (split < 2) split = 4;
        if (!above_dstar(split, "split depth")) return 2;
        ExactResult r = run_exact(spec16, order, split, true, custom, threads);
        u64 up_fl = 0, up_v3 = 0;
        for (int d = 1; d <= split; ++d) { up_fl += r.fl_lvl[d]; up_v3 += r.v3_lvl[d]; }
        u64 tot_fl = up_fl + r.sub_fl, tot_v3 = up_v3 + r.sub_v3;
        printf("OGR-%d (L=%d) EXACT: FLEGE nodes = %llu (%.4e) | OGR-NG v3 nodes = %llu (%.4e) | ratio %.3fx\n", order, T,
               (unsigned long long)tot_fl, (double)tot_fl, (unsigned long long)tot_v3, (double)tot_v3,
               (double)tot_fl / std::max<u64>(1, tot_v3));
        printf("EXACT order=%d flege_nodes=%llu v3_nodes=%llu\n", order, (unsigned long long)tot_fl, (unsigned long long)tot_v3);
        if (walks <= 0) return 0;
        exact_fl = (double)tot_fl; exact_v3 = (double)tot_v3;
    }

    struct Preset { int s, n; };
    static const Preset presets[31] = {{}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {},
                                       {8, 6000}, {9, 8000}, {9, 4000}, {10, 24000}, {11, 24000}};
    if (split <= 0) split = presets[order].s ? presets[order].s : std::max(2, order / 3);
    if (walks <= 0) walks = presets[order].n ? presets[order].n : 2000;
    walks = (walks + 3) / 4 * 4;
    if (!have_seed) seed = (order >= 26 && order <= 30) ? (0x202612060000ULL + (u64)(order / 10) * 16 + (u64)(order % 10)) : (0x202612070000ULL + (u64)order);
    if (!above_dstar(split, "split depth")) return 2;
    if (split >= order - 3) { fprintf(stderr, "error: split %d too deep for order %d\n", split, order); return 2; }

    FILE* tsv = nullptr;
    if (!tsv_path.empty()) {
        tsv = fopen(tsv_path.c_str(), "wb");
        if (!tsv) { fprintf(stderr, "error: cannot write %s\n", tsv_path.c_str()); return 2; }
        fprintf(tsv, "order\tsplit_s\tseed\twalk_id\ttilt_id\tdepth_reached\talive\tstratum\tP\td32\tproposal_q\tupper_fl\tupper_v3\tsub_fl\tsub_v3\teval_us\n");
    }
    auto est = run_fixed_survey_order(spec16, order, split, walks, seed, tsv, tsv != nullptr, threads, custom);
    if (exact_fl > 0)
        printf("COMPARE order=%d estimate/exact: FLEGE %.4f, OGR-NG v3 %.4f\n", order, est.first / exact_fl, est.second / std::max(1.0, exact_v3));
    if (tsv) fclose(tsv);
    return 0;
}
