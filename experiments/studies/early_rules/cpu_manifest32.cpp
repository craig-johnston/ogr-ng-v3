// CPU v3.2 per-stub results for a GPU panel manifest (lines: <id> <nMarks> <d1> <d2> ...), to compare with the GPU runner's --csv.
//   cpu_manifest32 MANIFEST OUT.csv [--threads N] [--cache-dir D] [--v31]
// OUT lines: id nodes found digest   (same columns as gpu_panel --csv). --v31 uses the frozen v3.1 CPU engine instead.
#include "../../../../src/cpu/ogr_v32_champion.h"
#include "../../../../src/cpu/ogr_v31_champion.h"
#include <fstream>
#include <sstream>
#include <thread>

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: cpu_manifest32 MANIFEST OUT.csv [--threads N] [--cache-dir D] [--v31]\n"); return 1; }
    int threads = 4; std::string cache = "<repo>/build/cache_i"; bool v31 = false;
    for (int i = 3; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = atoi(argv[++i]);
        else if (a == "--cache-dir" && i + 1 < argc) cache = argv[++i];
        else if (a == "--v31") v31 = true;
    }
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    struct Item { unsigned long long id; int n; std::vector<int> d; unsigned long long nodes = 0, found = 0, digest = 0; };
    std::vector<Item> items;
    std::ifstream in(argv[1]); std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line); Item it; is >> it.id >> it.n; for (int d; is >> d;) it.d.push_back(d);
        items.push_back(it);
    }
    std::string err;
    ogr_v32_cpu::V32ChampionEngine e32; ogr_v31_cpu::V31ChampionEngine e31;
    if (v31) { if (!e31.init_cached(16, &err, cache)) { std::fprintf(stderr, "init: %s\n", err.c_str()); return 2; } }
    else if (!e32.init_cached(16, &err, cache)) { std::fprintf(stderr, "init: %s\n", err.c_str()); return 2; }
    for (auto& it : items) if (it.n < 20) { static bool done[32] = {}; if (!done[it.n]) { done[it.n] = true; if (v31) e31.build_custom_order(it.n, ogr29_spec::PROVEN_OGR_LB[it.n - 1], &err); else e32.build_custom_order(it.n, ogr29_spec::PROVEN_OGR_LB[it.n - 1], &err); } }
    if (const char* ot = getenv("OGR_T")) {   // experiment: rebuild the per-order tables for another ceiling (strict-ceiling study)
        const int T = atoi(ot), n = items[0].n;
        if (v31) { auto& s = e31.mutable_spec_for_testing(); s.build_order_pchoose(n, T, 4); e31.rebuild_hot_context_from_spec(); }
        else { auto& s = e32.mutable_spec_for_testing(); s.build_order_pchoose(n, T, 4); e32.rebuild_hot_context_from_spec(); }
        std::fprintf(stderr, "ceiling of order %d set to %d\n", n, T);
    }
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        for (size_t i; (i = next++) < items.size();) {
            Item& it = items[i];
            if (v31) { ogr_v31_cpu::V31StubWorkunit w{}; w.nMarks = it.n; w.diffs = it.d; w.allow_custom_order = it.n < 20; auto r = e31.run_stub(w); it.nodes = r.nodes; it.found = r.found; it.digest = r.solution_digest; }
            else { ogr_v32_cpu::V32StubWorkunit w{}; w.nMarks = it.n; w.diffs = it.d; w.allow_custom_order = it.n < 20; auto r = e32.run_stub(w); it.nodes = r.nodes; it.found = r.found; it.digest = r.solution_digest; }
        }
    });
    for (auto& t : pool) t.join();
    FILE* f = std::fopen(argv[2], "w");
    unsigned long long total = 0;
    for (auto& it : items) { std::fprintf(f, "%llu %llu %llu %llu\n", it.id, it.nodes, it.found, it.digest); total += it.nodes; }
    std::fclose(f);
    std::printf("%zu stubs, %s nodes %llu\n", items.size(), v31 ? "v3.1" : "v3.2", total);
    return 0;
}
