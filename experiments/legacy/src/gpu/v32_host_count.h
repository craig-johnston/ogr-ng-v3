// Derived from src/gpu/v31_host_count.h (frozen) by _internal/work/v32/tools/derive_tests.js: v3.2 host-side node accounting
// (the replay uses the v3.2 per-node limit incl. the late rule).
#pragma once
// Host-side (no device, no CPU engine) node accounting helpers for the CUDA path.
//
// The engines count a node when a mark is placed (before pruning of the child). A stub does not count its own
// root placement, so partitions differ unless the placements at/above the stub roots are added. These helpers
// replay a parent prefix with the canonical spec rules and report which child placements a search of that
// parent counts; they match the CPU engine (V32ChampionEngine::counted_children).
//   canonical_total = sum(stub nodes) + v32_host_canonical_extra(...)

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../spec/ogr29_canonical_spec.h"
#include "../spec/ogr32_spec.h"

namespace v32_host {

using u8  = uint8_t;
using u64 = uint64_t;

// counted[m] = 1 for every absolute mark m placed at depth parent_diffs.size()+1 that a search of the parent
// prefix counts as a node. Returns false if the parent itself is not searchable (counted stays all zero).
static inline bool counted_children(const ogr29_spec::CanonicalSpecTables& sp, int nMarks,
                                    const std::vector<int>& parent_diffs, std::vector<u8>& counted,
                                    bool allow_custom_order = true)
{
    using namespace ogr29_spec;
    counted.assign(1024, 0);
    if (validate_stub(sp, nMarks, parent_diffs, allow_custom_order) != StubStatus::Ok) return false;
    const int M           = nMarks - 1;
    const int max_len     = sp.target_len[nMarks];
    const int n_words     = canon_bitmap_bits_for_len(max_len) >> 6;
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    const int stopdepth   = (int)parent_diffs.size();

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
        const int next_d = depth + 1;
        const int hm  = (next_d > half_depth)  ? placed[half_depth]  : 0;
        const int hm2 = (next_d > half_depth2) ? placed[half_depth2] : 0;
        int fb = (nxt.comp[0] != ~0ULL) ? firstblank64(nxt.comp[0]) : firstblank_W(nxt.comp, n_words);
        int nlim = ogr32_spec::compute_canonical_child_limit_v32(sp, ogr32_spec::bank_for_order(nMarks), nMarks, next_d, mark, hm, hm2, nxt.dist, nxt.comp, fb, mark - placed[depth - 1]);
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
        if (mark >= 0 && mark < 1024) counted[(size_t)mark] = 1;
    }
    return true;
}

static inline bool prefix_counted(const ogr29_spec::CanonicalSpecTables& sp, int nMarks,
                                  const std::vector<int>& diffs, bool allow_custom_order = true)
{
    if (diffs.size() < 2) return false;
    std::vector<int> parent(diffs.begin(), diffs.end() - 1);
    long long mark = 0;
    for (int d : diffs) mark += d;
    if (mark < 0 || mark >= 1024) return false;
    std::vector<u8> c;
    if (!counted_children(sp, nMarks, parent, c, allow_custom_order)) return false;
    return c[(size_t)mark] != 0;
}

// Number of counted placements at and above the stub roots (prefix depths 2..k, each distinct prefix once)
// that the stubs themselves do not count. `root_flags` receives 1/0 per stub (own root counted by its parent).
static inline u64 canonical_extra(const ogr29_spec::CanonicalSpecTables& sp, int nMarks,
                                  const std::vector<std::vector<int>>& stub_prefixes,
                                  std::vector<u8>* root_flags = nullptr, bool allow_custom_order = true,
                                  std::vector<std::vector<int>>* counted_out = nullptr, size_t* probe_failures = nullptr)
{
    if (probe_failures) *probe_failures = 0;   // distinct ancestor probes rejected by validate_stub: the result is then undercounted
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
                if (!counted_children(sp, nMarks, pd, c, allow_custom_order) && probe_failures) ++*probe_failures;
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

} // namespace v31_host
