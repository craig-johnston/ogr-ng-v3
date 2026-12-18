#include "work_select.h"
#include "dist_common.h"

namespace wsel {

namespace {

struct Bound { bool has = false; Pfx p; };
struct Rng { Str id; Bound lo, hi; };

bool parse_bound(const Str& s, int order, int& file_order, Bound& b, Str& err) {
    b = Bound{};
    if (s.empty() || s == "-") return true;
    if (s.find('/') == Str::npos) {
        for (auto& t : split(s, '-')) { int v = atoi(t.c_str()); if (v <= 0) { err = "bad prefix: " + s; return false; } b.p.push_back(v); }
        b.has = true;
        return true;
    }
    int n = 0;
    if (!parse_pfx(s, n, b.p)) { err = "bad prefix: " + s; return false; }
    if (order && n != order) { err = "prefix " + s + " is of order " + std::to_string(n) + ", expected " + std::to_string(order); return false; }
    file_order = n;
    b.has = true;
    return true;
}

bool read_ranges(const Str& path, int& order, int& depth, std::vector<Rng>& out, Str& err) {
    Str c;
    if (!read_all(path, c)) { err = "cannot read ranges file " + path; return false; }
    std::istringstream is(c);
    Str line;
    while (std::getline(is, line)) {
        size_t h = line.find('#');
        if (h != Str::npos) line.resize(h);
        auto tk = split(line);
        if (tk.empty()) continue;
        if (tk[0] == "order" && tk.size() > 1) order = atoi(tk[1].c_str());
        else if (tk[0] == "space_depth" && tk.size() > 1) depth = atoi(tk[1].c_str());
        else if (tk[0] == "range" && tk.size() > 1) {
            Rng r; r.id = tk[1];
            Str s, e;
            for (size_t i = 2; i < tk.size(); ++i) {
                if (tk[i].rfind("start=", 0) == 0) s = tk[i].substr(6);
                else if (tk[i].rfind("end=", 0) == 0) e = tk[i].substr(4);
            }
            if (s.rfind("idx:", 0) == 0 || e.rfind("idx:", 0) == 0) { err = "range " + r.id + ": idx: bounds need ogr_dist; use prefix bounds"; return false; }
            int fo = 0;
            if (!parse_bound(s, order, fo, r.lo, err) || !parse_bound(e, order, fo, r.hi, err)) return false;
            out.push_back(r);
        }
    }
    return true;
}

// lexicographic compare of the first n elements of a and b (both at least n long)
int cmp_n(const Pfx& a, const Pfx& b, size_t n) {
    for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}
bool lt(const Pfx& a, const Pfx& b) { return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()); }

void walk(Walk& w, int K, Pfx& cur, const Rng& r, std::vector<Pfx>& out, bool& past) {
    if (past) return;
    const size_t n = cur.size();
    if (r.hi.has && n > 0) {
        // every stub below `cur` starts with `cur`; all of them are >= hi when cur > hi on the common length,
        // or when cur is equal on the common length and at least as long as hi (hi is then a prefix of cur)
        const size_t m = std::min(n, r.hi.p.size());
        const int c = cmp_n(cur, r.hi.p, m);
        if (c > 0 || (c == 0 && n >= r.hi.p.size())) { past = true; return; }
    }
    if (r.lo.has && n > 0 && cmp_n(cur, r.lo.p, std::min(n, r.lo.p.size())) < 0) return;   // whole subtree below lo
    if ((int)n == K) {
        if (!r.lo.has || !lt(cur, r.lo.p)) out.push_back(cur);
        return;
    }
    int m = w.maxd();
    for (int d = 1; d <= m && !past; ++d)
        if (w.push(d)) { cur.push_back(d); walk(w, K, cur, r, out, past); cur.pop_back(); w.pop(); }
}

} // namespace

bool select(Request req, Selection& out, std::string& err) {
    out = Selection{};
    std::vector<Rng> rngs;
    int file_order = 0, file_depth = 0;
    if (!req.ranges_file.empty()) {
        if (req.range_ids.empty()) { err = "--ranges needs --range ID[,ID...]"; return false; }
        if (!read_ranges(req.ranges_file, file_order, file_depth, rngs, err)) return false;
        if (file_order && req.order && file_order != req.order) { err = "ranges file is for order " + std::to_string(file_order); return false; }
        if (!req.order) req.order = file_order;
        if (file_depth && req.depth && file_depth != req.depth) { err = "--depth " + std::to_string(req.depth) + " differs from the ranges file space_depth " + std::to_string(file_depth); return false; }
        if (!req.depth) req.depth = file_depth;
        std::vector<Rng> sel;
        for (auto& id : split(req.range_ids, ',')) {
            bool found = false;
            for (auto& r : rngs) if (r.id == id) { sel.push_back(r); found = true; }
            if (!found) { err = "range " + id + " not found in " + req.ranges_file; return false; }
        }
        rngs = sel;
        out.description = "ranges " + req.ranges_file + " [" + req.range_ids + "]";
    } else if (!req.from.empty() || !req.to.empty()) {
        Rng r; r.id = "from-to";
        int fo = 0;
        if (!parse_bound(req.from, req.order, fo, r.lo, err) || !parse_bound(req.to, req.order, fo, r.hi, err)) return false;
        if (fo && !req.order) req.order = fo;
        if (!req.depth) req.depth = r.lo.has ? (int)r.lo.p.size() : r.hi.has ? (int)r.hi.p.size() : 3;
        rngs.push_back(r);
        out.description = "from " + (req.from.empty() ? Str("-") : req.from) + " to " + (req.to.empty() ? Str("-") : req.to);
    } else {
        rngs.push_back(Rng{});
        if (!req.depth) { err = "give --depth K, --manifest, --ranges or --from/--to"; return false; }
        out.description = "all depth-" + std::to_string(req.depth) + " stubs";
    }
    if (!req.depth) req.depth = 3;
    if (req.order < 4 || req.order > 28) { err = "selection by depth/ranges supports orders 4..28 (use --manifest otherwise)"; return false; }
    if (req.depth < 1 || req.depth > req.order - 3) { err = "invalid depth"; return false; }
    if (rngs.empty()) { err = "no ranges selected"; return false; }
    std::sort(rngs.begin(), rngs.end(), [](const Rng& a, const Rng& b) { return lt(a.lo.p, b.lo.p); });
    for (const Rng& r : rngs) {
        Walk w; w.init(req.order);
        Pfx cur;
        bool past = false;
        walk(w, req.depth, cur, r, out.stubs, past);
    }
    out.order = req.order;
    out.depth = req.depth;
    return true;
}

} // namespace wsel
