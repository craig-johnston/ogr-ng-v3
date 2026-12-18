// Work selection for ogr_search: all depth-K stubs, or a prefix-keyed range of them. Separate translation unit
// (it uses the walker of tools/ogr_dist/dist_common.h, which must not meet the engine headers).
#pragma once
#include <string>
#include <vector>

namespace wsel {

struct Request {
    int order = 0;
    int depth = 0;                       // 0: from the ranges file, else the length of --from/--to, else 3
    std::string ranges_file, range_ids;  // --ranges FILE --range ID[,ID...]
    std::string from, to;                // --from PREFIX [--to PREFIX): "N/1-2-3" or "1-2-3"
};

struct Selection {
    int order = 0, depth = 0;
    std::vector<std::vector<int>> stubs; // DFS order, all legal depth-`depth` prefixes in the range(s)
    std::string description;
};

bool select(Request req, Selection& out, std::string& err);

} // namespace wsel
