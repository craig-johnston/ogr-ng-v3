// (the replay uses the per-node limit incl. the late rule and applies the OGR-NG v3 node rules G1 and C2 before a node is counted).
#pragma once
// Host-side (no device, no CPU engine) node accounting helpers for the CUDA path.
//
// The engines count a node when a mark is placed (before pruning of the child). A stub does not search the placements above its root, so each stub
// carries a share of them (prefix_nodes) and the node counts of any set of stubs add up. These helpers replay a parent prefix with the canonical spec rules
// and report which child placements a search of that parent counts; they match the CPU engine (ChampionEngine::counted_children).

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../spec/canonical_spec.h"
#include "../spec/stub_count.h"
#include "../spec/late_rule.h"
#include "../spec/profile.h"

namespace host_count {

using u8  = uint8_t;
using u64 = uint64_t;

// counted[m] = 1 for every absolute mark m placed at depth parent_diffs.size()+1 that a search of the parent
// prefix counts as a node. Returns false if the parent itself is not searchable (counted stays all zero).
static inline bool counted_children(const ogr_spec::CanonicalSpecTables& sp, int nMarks,
                                    const std::vector<int>& parent_diffs, std::vector<u8>& counted,
                                    bool allow_custom_order = true)
{
    using namespace ogr_spec;
    counted.assign(1024, 0);
    if (validate_stub(sp, nMarks, parent_diffs, allow_custom_order) != StubStatus::Ok) return false;
    const int M           = nMarks - 1;
    const int max_len     = sp.target_len[nMarks];
    const int n_words     = canon_bitmap_bits_for_len(max_len) >> 6;
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    const int stopdepth   = (int)parent_diffs.size();
    const ogr_profile::CoreConfig cfg = ogr_profile::core_config(nMarks);
    const bool xeven      = ogr_rules::is_even_type(M);

    struct Frame6 { u64 list[6], dist[6], comp[6]; int mark, limit; };
    std::vector<Frame6> L(33);
    std::memset(L.data(), 0, L.size() * sizeof(Frame6));
    int placed[33] = {};
    u64 c0 = 0, nb = (1 < M) ? 1ULL : 0ULL;
    int mark = 0, depth = 1;
    L[1].limit = sp.limit_at(nMarks, 0ULL, 1);

    auto sh_word = [&](Frame6& f) {
        for (int w = 0; w + 1 < n_words; ++w) f.comp[w] = f.comp[w + 1];
        f.comp[n_words - 1] = 0ULL;
        c0 = f.comp[0];
        for (int w = n_words - 1; w > 0; --w) f.list[w] = f.list[w - 1];
        f.list[0] = nb;
        nb = 0ULL;
    };
    auto sh_bits = [&](Frame6& f, int s) {
        int ss = 64 - s;
        for (int w = n_words - 1; w > 0; --w) f.list[w] = (f.list[w] >> s) | (f.list[w - 1] << ss);
        f.list[0] = (f.list[0] >> s) | (nb << ss);
        for (int w = 0; w + 1 < n_words; ++w) f.comp[w] = (f.comp[w] << s) | (f.comp[w + 1] >> ss);
        f.comp[n_words - 1] <<= s;
        c0 = f.comp[0];
        nb = 0ULL;
    };

    for (; depth <= stopdepth; ) {
        int s = parent_diffs[depth - 1];
        if ((mark += s) > L[depth].limit) return true;
        while (s >= 64) {
            if (s == 64 && (c0 & 1ULL)) return true;
            sh_word(L[depth]);
            s -= 64;
        }
        if (s > 0) {
            if (c0 & (1ULL << (64 - s))) return true;
            sh_bits(L[depth], s);
        }
        placed[depth] = mark;
        L[depth].mark = mark;
        if (depth == M) return true;

        Frame6& nxt = L[depth + 1];
        for (int w = 0; w < n_words; ++w) {
            nxt.list[w] = L[depth].list[w];
            nxt.dist[w] = L[depth].dist[w] | L[depth].list[w];
            nxt.comp[w] = L[depth].comp[w] | nxt.dist[w];
        }
        if (cfg.c2 && depth <= cfg.c2_dmax && ogr_rules::c2_violated(M, depth, mark, max_len)) return true;
        if (depth == cfg.dstar && ogr_rules::g1_node_reject(xeven, max_len, mark, nxt.dist[0], nxt.comp[0], L[depth].list[0])) return true;
        const int next_d = depth + 1;
        const int hm  = (next_d > half_depth)  ? placed[half_depth]  : 0;
        const int hm2 = (next_d > half_depth2) ? placed[half_depth2] : 0;
        int fb = (nxt.comp[0] != ~0ULL) ? firstblank64(nxt.comp[0]) : firstblank_W(nxt.comp, n_words);
        int nlim = ogr_late::compute_child_limit(sp, ogr_late::bank_for_order(nMarks), nMarks, next_d, mark, hm, hm2, nxt.dist, nxt.comp, fb, mark - placed[depth - 1]);
        if (mark + fb > nlim) return true;
        depth     = next_d;
        nxt.mark  = mark;
        nxt.limit = nlim;
        c0        = nxt.comp[0];
        nb        = (depth < M) ? 1ULL : 0ULL;
    }

    Frame6& cur = L[depth];
    const int limit = cur.limit;
    mark = cur.mark;
    for (;;) {
        if (c0 < ~1ULL) {
            int s = firstblank64(c0);
            if ((mark += s) > limit) break;
            sh_bits(cur, s);
        } else {
            if ((mark += 64) > limit) break;
            bool a1 = (c0 == ~0ULL);
            sh_word(cur);
            if (a1) continue;
        }
        if (depth == M) continue;
        if (depth == cfg.dstar) { const u64 gnd0 = cur.dist[0] | cur.list[0], gnc0 = cur.comp[0] | gnd0; if (ogr_rules::g1_node_reject(xeven, max_len, mark, gnd0, gnc0, cur.list[0])) continue; }
        if (cfg.c2 && depth <= cfg.c2_dmax && ogr_rules::c2_violated(M, depth, mark, max_len)) continue;
        if (mark >= 0 && mark < 1024) counted[(size_t)mark] = 1;
    }
    return true;
}

// Placements above the stub root that this stub carries (same definition as ogr_cpu_engine::ChampionEngine::prefix_nodes, docs/SPEC.md section 9):
// its own root if the search of its parent counts it, plus every ancestor placement (levels 2 .. k-1) that its own parent counts and for which the stub lies on the
// chain of lowest free children (ogr_spec::lowest_free_gap). Returns false if a probe was rejected by validation.
static inline bool prefix_nodes(const ogr_spec::CanonicalSpecTables& sp, int nMarks, const std::vector<int>& diffs, bool allow_custom_order, u64& out)
{
    out = 0;
    const int k = (int)diffs.size();
    if (k < 2) return true;
    std::vector<long long> m((size_t)k + 1, 0);
    for (int i = 0; i < k; ++i) m[(size_t)i + 1] = m[(size_t)i] + diffs[(size_t)i];
    std::vector<char> hit((size_t)k + 1, 0), lowest((size_t)k + 1, 0);
    for (int len = 2; len <= k; ++len) {
        std::vector<int> parent(diffs.begin(), diffs.begin() + (len - 1));
        std::vector<u8> c;
        if (!counted_children(sp, nMarks, parent, c, allow_custom_order)) return false;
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

// As prefix_nodes, for a stub that has just been completed: a rejected probe cannot happen for a validated stub and is fatal.
static inline u64 prefix_nodes_checked(const ogr_spec::CanonicalSpecTables& sp, int nMarks, const std::vector<int>& diffs, bool allow_custom_order)
{
    u64 n = 0;
    if (!prefix_nodes(sp, nMarks, diffs, allow_custom_order, n)) { fprintf(stderr, "FATAL: host replay rejected a prefix probe of a completed stub\n"); std::exit(3); }
    return n;
}

} // namespace host_count
