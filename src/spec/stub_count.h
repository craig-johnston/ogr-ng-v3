#pragma once
// Which stub carries which placement above the stub roots (docs/SPEC.md, section 9).
#include <vector>

namespace ogr_spec {

// The lowest free child of a prefix: the smallest gap d >= 1 such that a mark placed d after the last mark repeats no distance of the
// marks already placed. Returns 0 if there is none below 1024. Pure Golomb freeness; no search limit is involved, so the answer does not depend on
// which rules the engine applies or how the work was enumerated.
static inline int lowest_free_gap(const std::vector<int>& diffs)
{
    int marks[64]; marks[0] = 0;
    const int k = (int)diffs.size();
    if (k >= 63) return 0;
    for (int i = 0; i < k; ++i) marks[i + 1] = marks[i] + diffs[(size_t)i];
    if (marks[k] >= 1024) return 0;
    bool used[1024] = {};
    for (int i = 1; i <= k; ++i) for (int j = 0; j < i; ++j) used[marks[i] - marks[j]] = true;
    for (int d = 1; marks[k] + d < 1024; ++d) {
        bool ok = true;
        for (int i = 0; i <= k && ok; ++i) if (used[marks[k] + d - marks[i]]) ok = false;
        if (ok) return d;
    }
    return 0;
}

} // namespace ogr_spec
