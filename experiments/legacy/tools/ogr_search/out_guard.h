// Shared by ogr_search and ogr_search_asm: strict parsing of stub prefixes in --out files and the coverage check of --merge.
#pragma once
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace outguard {

// strict "<order>/<d1>-<d2>-..." or "<order>/empty" (positive diffs, order 4..30, at most order-1 diffs); false on anything else
inline bool parse_prefix_strict(const std::string& s, int& order, std::vector<int>& d) {
    d.clear();
    const size_t sl = s.find('/');
    if (sl == std::string::npos || sl == 0 || sl > 2) return false;
    for (size_t i = 0; i < sl; ++i) if (s[i] < '0' || s[i] > '9') return false;
    order = std::atoi(s.substr(0, sl).c_str());
    if (order < 4 || order > 30) return false;
    const std::string rest = s.substr(sl + 1);
    if (rest == "empty") return true;
    long cur = -1;
    for (char ch : rest) {
        if (ch >= '0' && ch <= '9') { cur = (cur < 0 ? 0 : cur) * 10 + (ch - '0'); if (cur > 100000) return false; }
        else if (ch == '-' && cur > 0) { d.push_back((int)cur); cur = -1; }
        else return false;
    }
    if (cur <= 0) return false;
    d.push_back((int)cur);
    return (int)d.size() <= order - 1;
}

// True if two stub prefixes are identical or one is an ancestor of the other (sorts `pfx`; in lexicographic order every descendant of a
// prefix directly follows it, so adjacent pairs are enough). `what` receives the first offending pair.
inline bool overlaps(std::vector<std::vector<int>>& pfx, std::string& what) {
    std::sort(pfx.begin(), pfx.end());
    for (size_t i = 1; i < pfx.size(); ++i) {
        const auto& a = pfx[i - 1];
        const auto& b = pfx[i];
        if (a.size() <= b.size() && std::equal(a.begin(), a.end(), b.begin())) {
            what.clear();
            for (size_t k = 0; k < a.size(); ++k) what += (k ? "-" : "") + std::to_string(a[k]);
            if (a.empty()) what = "empty";
            what += a == b ? " (identical prefix in two stubs)" : " (ancestor of another stub)";
            return true;
        }
    }
    return false;
}

} // namespace outguard
