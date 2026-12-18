// scalar v3.2 reference nodes per stub for a manifest (id n d1 d2 ...), used with patched copies of the spec for rule experiments
#include "src/spec/table_cache.h"
#include "tools/ogr_verify/ref_engines_v32.h"
#include <fstream>
#include <sstream>
#include <thread>
#include <atomic>
int main(int argc, char** argv) {
    CanonicalSpecTables spec; ogr_cache::Cache c; std::string err;
    if (!ogr_cache::load("<repo>/_internal/work/v32/cache_v31/ogr_v31_b16.tables", 16, c, &err, 2, 1)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    ogr_cache::fill_spec(c, spec);
    struct It { int n; std::vector<int> d; unsigned long long nodes = 0, found = 0, dig = 0; };
    std::vector<It> items; std::ifstream in(argv[1]); std::string line;
    while (std::getline(in, line)) { if (line.empty() || line[0] == '#') continue; std::istringstream is(line); unsigned long long id; It it; is >> id >> it.n; for (int d; is >> d;) it.d.push_back(d); items.push_back(it); }
    std::atomic<size_t> next{0}; std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t i; (i = next++) < items.size();) { auto r = solve_cpu_leafbatch_v32(spec, items[i].n, items[i].d); items[i].nodes = r.nodes; items[i].found = r.found; items[i].dig = r.solution_digest; } });
    for (auto& t : pool) t.join();
    unsigned long long tot = 0; FILE* f = std::fopen(argv[2], "w");
    for (auto& it : items) { std::fprintf(f, "%llu %llu %llu\n", it.nodes, it.found, it.dig); tot += it.nodes; }
    std::fclose(f); std::printf("%zu stubs nodes %llu\n", items.size(), tot);
}
