// ogr_bench: shared types, built-in stub set, JSON output helpers. Host-only, no engine headers.
#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace obench {

typedef uint64_t u64;
typedef std::vector<int> Pfx;
using Clock = std::chrono::steady_clock;

inline double secs(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

// Proven optimal lengths: PROVEN_LB[k] = optimal length of a ruler with k segments (k + 1 marks).
static const int PROVEN_LB[32] = {0, 1, 3, 6, 11, 17, 25, 34, 44, 55, 72, 85, 106, 127, 151, 177, 199, 216, 246, 283,
                                  333, 356, 372, 425, 480, 492, 553, 585, 586, 587, 588, 589};

// ---------------------------------------------------------------- built-in stubs
// Legal-prefix walker (the rule of the stub spaces everywhere in this repository): all differences distinct and
// mark + OGR(remaining segments) <= L, with L the optimal length of the order.
struct Walk {
    int N = 0, L = 0, depth = 0, marks[40]; unsigned char used[1200];
    void init(int n) { N = n; L = PROVEN_LB[n - 1]; depth = 0; marks[0] = 0; std::memset(used, 0, sizeof used); }
    int maxd() const { const int rem = N - 2 - depth; return rem < 0 ? 0 : L - PROVEN_LB[rem] - marks[depth]; }
    bool push(int d) {
        if (d < 1 || d > maxd()) return false;
        const int nm = marks[depth] + d;
        for (int i = 0; i <= depth; ++i) if (used[nm - marks[i]]) return false;
        for (int i = 0; i <= depth; ++i) used[nm - marks[i]] = 1;
        marks[++depth] = nm;
        return true;
    }
    void pop() { const int nm = marks[depth]; for (int i = 0; i < depth; ++i) used[nm - marks[i]] = 0; --depth; }
};

inline void enumerate_rec(Walk& w, int K, Pfx& cur, std::vector<Pfx>& out) {
    if ((int)cur.size() == K) { out.push_back(cur); return; }
    const int m = w.maxd();
    for (int d = 1; d <= m; ++d)
        if (w.push(d)) { cur.push_back(d); enumerate_rec(w, K, cur, out); cur.pop_back(); w.pop(); }
}

// All legal depth-K stubs of an order in DFS order (the same list as `ogr_search --order N --depth K`).
inline std::vector<Pfx> all_stubs(int order, int K) {
    std::vector<Pfx> v;
    Walk w; w.init(order);
    Pfx cur;
    enumerate_rec(w, K, cur, v);
    return v;
}

// Built-in benchmark work: order BENCH_ORDER, depth-3 stubs whose three gaps sum to at most BENCH_MAX_GAPSUM, heaviest first
// (ascending gap sum, DFS order within equal sums). Early-region stubs of the order-21 space are the heaviest ones (hundreds of
// billions of v3.1 nodes each); the node count of a stub falls smoothly as its gaps grow. The window never finishes any of them.
static const int BENCH_ORDER = 21, BENCH_DEPTH = 3, BENCH_MAX_GAPSUM = 15;

inline std::vector<Pfx> builtin_stubs(int order = BENCH_ORDER, int depth = BENCH_DEPTH, int max_gapsum = BENCH_MAX_GAPSUM) {
    std::vector<Pfx> all = all_stubs(order, depth), sel;
    std::vector<std::pair<int, size_t>> key;
    for (size_t i = 0; i < all.size(); ++i) {
        int s = 0;
        for (int d : all[i]) s += d;
        if (s <= max_gapsum) key.push_back({s, i});
    }
    std::stable_sort(key.begin(), key.end(), [](const std::pair<int, size_t>& a, const std::pair<int, size_t>& b) { return a.first < b.first; });
    for (auto& k : key) sel.push_back(all[k.second]);
    return sel;
}

inline std::string fmt_stub(int order, const Pfx& p) {
    std::string s = std::to_string(order) + "/";
    for (size_t i = 0; i < p.size(); ++i) s += (i ? "-" : "") + std::to_string(p[i]);
    return s;
}

// Manifest: "<id> <marks>/<d1>-<d2>-... [stop_on_first]" per line, '#' comments (same text format as ogr_search).
inline bool read_manifest(const std::string& path, int& order, std::vector<Pfx>& out, std::string& err) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { err = "cannot open " + path; return false; }
    char line[4096];
    order = 0;
    while (std::fgets(line, sizeof line, f)) {
        unsigned long long id; char spec[3900];
        if (line[0] == '#' || std::sscanf(line, "%llu %3899s", &id, spec) != 2) continue;
        const char* sl = std::strchr(spec, '/');
        if (!sl) { err = std::string("malformed manifest line: ") + line; std::fclose(f); return false; }
        const int o = std::atoi(spec);
        if (order && o != order) { err = "manifest mixes orders"; std::fclose(f); return false; }
        order = o;
        Pfx p;
        for (const char* q = sl + 1; *q;) { const int v = std::atoi(q); if (v > 0) p.push_back(v); const char* d = std::strchr(q, '-'); if (!d) break; q = d + 1; }
        out.push_back(p);
    }
    std::fclose(f);
    if (out.empty()) { err = "empty manifest"; return false; }
    return true;
}

// ---------------------------------------------------------------- results
struct Verify {
    bool ran = false, pass = false;
    std::string detail;
    double sec = 0;
};

struct EngineResult {
    std::string id, label;                    // v31-cpu | v31-gpu | flege-asm
    std::string status = "not_run";           // ok | verify_failed | interrupted | error | unavailable | not_run
    std::string message;
    int threads = 0, workers = 0;
    std::string core;                         // asm core
    double tables_sec = 0, setup_sec = 0;     // startup (table cache / upload / core timing): never part of the window
    double warmup_sec = 0, window_sec = 0;
    u64 nodes = 0;                            // counted inside the window
    double rate = 0;                          // nodes / window_sec
    double thr_min = 0, thr_med = 0, thr_max = 0;   // per worker thread (CPU engines)
    double int_min = 0, int_max = 0;          // rate over 1 s sub-intervals of the window
    int intervals = 0;
    size_t stubs_total = 0, stubs_started = 0;
    int stubs_completed = 0;                  // stubs that finished inside warm-up + window (0 is the intended outcome)
    std::string pruning;                      // which pruning rule produced the nodes: "v3.1-pruned nodes" | "FLEGE-pruned nodes"
    bool sampling_incomplete = false;         // a count sample hit its deadline (stale counts): the rate is invalid
    Verify verify;
    std::vector<std::pair<std::string, std::string>> info;   // device facts etc., printed and written to JSON as strings
};

// Fixed-work golden run (engine-independent definition: golden-20 = 20 stubs of orders 25..29; OGR-30 = 4 stubs of order 30).
struct GoldenRun {
    bool done = false, ok = false;
    u64 nodes20 = 0, found20 = 0, dig20 = 0, nodes30 = 0, found30 = 0, dig30 = 0;
    double sec = 0;
    std::string detail;
};

// ---------------------------------------------------------------- JSON
struct Json {
    std::string s;
    bool first = true;
    static std::string esc(const std::string& v) {
        std::string o = "\"";
        for (unsigned char c : v) {
            if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
            else if (c == '\n') o += "\\n";
            else if (c == '\t') o += "\\t";
            else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o += (char)c;
        }
        return o + "\"";
    }
    void key(const char* k) { if (!first) s += ","; first = false; s += esc(k) + ":"; }
    void open_obj(const char* k = nullptr) { if (k) key(k); else if (!first) s += ","; s += "{"; first = true; }
    void close_obj() { s += "}"; first = false; }
    void open_arr(const char* k) { key(k); s += "["; first = true; }
    void close_arr() { s += "]"; first = false; }
    void str(const char* k, const std::string& v) { key(k); s += esc(v); }
    void item_str(const std::string& v) { if (!first) s += ","; first = false; s += esc(v); }   // array element
    void num(const char* k, double v) { key(k); char b[64]; std::snprintf(b, sizeof b, "%.10g", v); s += b; }
    void i64(const char* k, u64 v) { key(k); s += std::to_string(v); }
    void boolean(const char* k, bool v) { key(k); s += v ? "true" : "false"; }
    void null(const char* k) { key(k); s += "null"; }
};

inline std::string with_commas(u64 v) {
    std::string d = std::to_string(v), o;
    for (size_t i = 0; i < d.size(); ++i) { if (i && (d.size() - i) % 3 == 0) o += ','; o += d[i]; }
    return o;
}

inline std::string si_rate(double r) {
    char b[64];
    if (r >= 1e9) std::snprintf(b, sizeof b, "%.3f Gnodes/s", r / 1e9);
    else std::snprintf(b, sizeof b, "%.2f Mnodes/s", r / 1e6);
    return b;
}

}  // namespace obench

namespace obench {

// Fixed-work sample of the benchmark region: descendants of the heaviest built-in stubs at depth `depth`, `per_stub` of them per parent,
// evenly spaced in DFS order. Both pruning rules can run these to completion in seconds, which gives a node ratio on the same kind of
// stubs that the timed window searches.
inline std::vector<Pfx> region_sample(int order, const std::vector<Pfx>& parents, size_t n_parents, int depth, size_t per_stub) {
    std::vector<Pfx> out;
    for (size_t i = 0; i < parents.size() && i < n_parents; ++i) {
        Walk w;
        w.init(order);
        bool ok = true;
        for (int d : parents[i]) if (!w.push(d)) { ok = false; break; }
        if (!ok) continue;
        std::vector<Pfx> sub;
        Pfx cur = parents[i];
        const int rel = depth - (int)cur.size();
        std::function<void(int)> rec = [&](int left) {
            if (left == 0) { sub.push_back(cur); return; }
            const int m = w.maxd();
            for (int d = 1; d <= m; ++d)
                if (w.push(d)) { cur.push_back(d); rec(left - 1); cur.pop_back(); w.pop(); }
        };
        rec(rel);
        if (sub.empty()) continue;
        const size_t step = std::max<size_t>(1, sub.size() / per_stub);
        for (size_t k = step / 2; k < sub.size() && k / step < per_stub; k += step) out.push_back(sub[k]);
    }
    return out;
}

}  // namespace obench
