// FORK tool: for each parent stub prefix, run the instrumented champion with the search capped at the child level and report which
// child placements the parent's search COUNTS as nodes ("visited").  Output per parent: "<prefix> <parent_mark> <hits> <mark1,mark2,...>"
// (a child with difference d is visited iff parent_mark+d is listed).  No subtree is searched, so this is cheap even for heavy parents.
#include "ogr_v31_champion_probe.h"
#include "../../../../src/spec/table_cache.h"
#include <fstream>
#include <sstream>
using namespace ogr_v31_cpu;
int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "usage: probe_children parents_manifest out cache [choose16_seed_file]\n  cache: OV32 table cache file (read; written when missing, which needs the seed file or $OGR_CHOOSE16)\n"); return 1; }
    { const char* sd = argc > 4 ? argv[4] : getenv("OGR_CHOOSE16"); if (sd && *sd) { std::string e; const uint16_t* s = ogr_cache::seed_static(sd, &e); if (!s) { fprintf(stderr, "%s\n", e.c_str()); return 2; } ogr29_spec::set_choose_seed(s); } }
    V31ChampionEngine eng; std::string err; if (!eng.init(argv[3], false, &err)) { fprintf(stderr, "init: %s\n", err.c_str()); return 2; }
    std::ifstream mf(argv[1]); std::string line; FILE* o = fopen(argv[2], "wb"); size_t n = 0, regd = 0;
    while (std::getline(mf, line)) {
        if (line.empty() || line[0] == '#') continue; std::istringstream is(line); long long id; std::string sp; if (!(is >> id >> sp)) continue;
        size_t sl = sp.find('/'); int N = atoi(sp.substr(0, sl).c_str());
        if (!regd && N < ogr29_spec::MIN_CANON_MARKS) { if (!eng.build_custom_order(N, ogr29_spec::PROVEN_OGR_LB[N - 1], &err)) { fprintf(stderr, "custom: %s\n", err.c_str()); return 3; } regd = 1; }
        V31StubWorkunit wu{}; wu.nMarks = N; wu.allow_custom_order = true;
        std::string rest = sp.substr(sl + 1); size_t p = 0; int pm = 0;
        while (p < rest.size()) { size_t d = rest.find('-', p); std::string t = d == std::string::npos ? rest.substr(p) : rest.substr(p, d - p); if (!t.empty()) { wu.diffs.push_back(atoi(t.c_str())); pm += wu.diffs.back(); } if (d == std::string::npos) break; p = d + 1; }
        memset(g_probe_hit, 0, sizeof g_probe_hit); g_probe_depth = (int)wu.diffs.size() + 1;
        eng.run_stub(wu); g_probe_depth = -1;
        std::string marks; int hits = 0; for (int m = 0; m < 2048; ++m) if (g_probe_hit[m]) { marks += (hits ? "," : "") + std::to_string(m); ++hits; }
        fprintf(o, "%s %d %d %s\n", sp.c_str(), pm, hits, hits ? marks.c_str() : "-"); ++n;
    }
    fclose(o); printf("probed %zu parents\n", n); return 0;
}
