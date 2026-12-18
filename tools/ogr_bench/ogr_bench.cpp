// ogr_bench: FLEGE against the final OGR-NG v3 cores on the same stubs.
//
// It runs the three engines of this repository on one fixed set of stubs, repeated until the work is long enough to time, and compares them:
//   flege-asm   the production FLEGE 2.0 assembly cores (tools/ogr_search_asm)
//   cpu         the OGR-NG v3 CPU engine                       (tools/ogr_search --engine cpu)
//   gpu         the OGR-NG v3 CUDA engine                      (tools/ogr_search --engine gpu, only if that executable was built with GPU support)
// Every engine gets the same manifest and the same thread count. Each run is complete (never a time window): its own exact node count, its wall time
// without table loading and device upload (the tools report that separately), and its solutions. The benchmark then checks that all engines found the
// same rulers (found, first length, XOR digest) and that the CPU and GPU engines agree node for node. FLEGE counts more nodes by design.
//
//   ogr_bench [--fixture panel29|panel30|cases29|cases30] | [--order N --manifest FILE]
//             [--engine flege|cpu|gpu|all] [--threads N] [--passes N | --seconds S] [--gpu INDEX] [--normal|--idle]
//             [--cache-dir DIR] [--json FILE] [--quiet]
//
// Fixtures are in data/bench (panel29, panel30: the coarse panels of the OGR-29 and OGR-30 trees, 384 and 622 stubs) and tests/engine/cases (the fixed
// cases with known rulers). --passes N repeats the stub set N times (default: chosen so that the slowest engine runs about --seconds, default 20 s, from a
// one-pass calibration run of FLEGE).
// Exit code: 0 all engines agree, 1 usage, 2 setup error (tool missing, tables), 3 the engines disagree or a run failed, 4 cannot write the JSON file.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <filesystem>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define EXE ".exe"
#else
#include <unistd.h>
#define EXE ""
#endif

namespace fs = std::filesystem;

namespace {

struct Run {
    std::string engine;
    bool ran = false, ok = false;
    std::string why;
    unsigned long long nodes = 0, found = 0;
    long long stubs = 0, completed = 0;
    int first_len = 0;
    std::string digest, status;
    double wall = 0, tables = 0;
    double rate() const { return wall > 0 ? (double)nodes / wall : 0.0; }
};

// ---- survey constants for the whole-tree projection (docs/RESULTS.md): single-pass node counts in Exa (1e18) --------------------------------------
struct Survey { int order; double flege_exa, ours_exa; };
const Survey SURVEY[] = {
    {29, 84.20, 8.16},    // whole-tree node counts in Exa from ogr_survey (tests/bench/results/survey_o29.txt): FLEGE interval 75.5 to 93.7
    {30, 2275.8, 125.4},  // survey_o30.txt: FLEGE interval 1965 to 2660
};

std::string self_dir() {
#ifdef _WIN32
    char b[MAX_PATH]; DWORD n = GetModuleFileNameA(nullptr, b, MAX_PATH);
    return fs::path(std::string(b, n)).parent_path().string();
#else
    char b[4096]; ssize_t n = readlink("/proc/self/exe", b, sizeof b - 1);
    if (n <= 0) return ".";
    return fs::path(std::string(b, (size_t)n)).parent_path().string();
#endif
}

std::string quote(const std::string& s) { return "\"" + s + "\""; }

// Runs a command line, captures stdout+stderr in a temp file, returns the text (exit code in *rc).
std::string run_capture(const std::string& cmd, int* rc) {
    const fs::path tmp = fs::temp_directory_path() / ("ogr_bench_" + std::to_string((unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count()) + ".txt");
    std::string full = cmd + " > " + quote(tmp.string()) + " 2>&1";
#ifdef _WIN32
    full = "\"" + full + "\"";   // cmd /c strips one pair of outer quotes
#endif
    const int r = std::system(full.c_str());
    if (rc) *rc = r;
    std::ifstream in(tmp);
    std::stringstream ss; ss << in.rdbuf();
    std::error_code ec; fs::remove(tmp, ec);
    return ss.str();
}

std::string field(const std::string& line, const std::string& key) {
    const std::string k = " " + key + "=";
    const size_t p = line.find(k);
    if (p == std::string::npos) return "";
    const size_t s = p + k.size(), e = line.find(' ', s);
    return line.substr(s, e == std::string::npos ? std::string::npos : e - s);
}

bool parse_result(const std::string& text, Run& r) {
    std::istringstream is(text);
    std::string line, res;
    while (std::getline(is, line)) if (line.rfind("RESULT", 0) == 0) res = line;
    if (res.empty()) return false;
    res = " " + res;
    r.status = field(res, "status");
    r.nodes = std::strtoull(field(res, "stub_nodes").c_str(), nullptr, 10);
    r.found = std::strtoull(field(res, "found").c_str(), nullptr, 10);
    r.first_len = std::atoi(field(res, "first_len").c_str());
    r.digest = field(res, "digest");
    r.wall = std::atof(field(res, "wall_sec").c_str());
    r.tables = std::atof(field(res, "tables_sec").c_str());
    r.stubs = std::atoll(field(res, "stubs").c_str());
    r.completed = std::atoll(field(res, "completed").c_str());
    return true;
}

std::string human(double v) {
    char b[64];
    if (v >= 1e9) std::snprintf(b, sizeof b, "%.3f G", v / 1e9);
    else if (v >= 1e6) std::snprintf(b, sizeof b, "%.2f M", v / 1e6);
    else std::snprintf(b, sizeof b, "%.0f", v);
    return b;
}
std::string with_commas(unsigned long long v) {
    std::string d = std::to_string(v), o;
    for (size_t i = 0; i < d.size(); ++i) { if (i && (d.size() - i) % 3 == 0) o += ','; o += d[i]; }
    return o;
}

struct Args {
    std::string fixture = "panel29", manifest, engine = "all", cache_dir, json, search, asmtool;
    int order = 0, threads = 0, passes = 0, gpu = 0;
    double seconds = 20.0;
    bool normal = false, idle = false, quiet = false;
};

void usage() {
    std::fprintf(stderr,
        "usage: ogr_bench [--fixture panel29|panel30|cases29|cases30 | --order N --manifest FILE] [--engine flege|cpu|gpu|all] [--threads N]\n"
        "                 [--passes N | --seconds S (20)] [--gpu INDEX] [--normal|--idle] [--cache-dir DIR] [--json FILE] [--quiet]\n"
        "                 [--search PATH] [--search-asm PATH]   (default: the sibling tools of this executable)\n");
}

}  // namespace

int main(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        const std::string s = argv[i];
        auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (s == "--fixture") a.fixture = val();
        else if (s == "--manifest") a.manifest = val();
        else if (s == "--order") a.order = std::atoi(val().c_str());
        else if (s == "--engine") a.engine = val();
        else if (s == "--threads") a.threads = std::atoi(val().c_str());
        else if (s == "--passes") a.passes = std::atoi(val().c_str());
        else if (s == "--seconds") a.seconds = std::atof(val().c_str());
        else if (s == "--gpu") a.gpu = std::atoi(val().c_str());
        else if (s == "--cache-dir") a.cache_dir = val();
        else if (s == "--json") a.json = val();
        else if (s == "--search") a.search = val();
        else if (s == "--search-asm") a.asmtool = val();
        else if (s == "--normal") a.normal = true;
        else if (s == "--idle") a.idle = true;
        else if (s == "--quiet") a.quiet = true;
        else { usage(); return 1; }
    }
    if (a.engine != "all" && a.engine != "flege" && a.engine != "cpu" && a.engine != "gpu") { usage(); return 1; }
    const fs::path here = self_dir();
    fs::path root = here;
    for (int up = 0; up < 4 && !fs::exists(root / "data" / "bench"); ++up) root = root.parent_path();
    // fixture -> (order, manifest)
    int order = a.order;
    std::string manifest = a.manifest;
    if (manifest.empty()) {
        struct Fx { const char* name; int order; const char* file; };
        static const Fx FX[] = {{"panel29", 29, "data/bench/panel_o29.txt"}, {"panel30", 30, "data/bench/panel_o30.txt"},
                                {"cases29", 29, "data/bench/cases_o29.txt"}, {"cases30", 30, "data/bench/cases_o30.txt"}};
        bool found = false;
        for (const auto& f : FX) if (a.fixture == f.name) { order = f.order; manifest = (root / f.file).string(); found = true; }
        if (!found) { usage(); return 1; }
    }
    if (order <= 0 || !fs::exists(manifest)) { std::fprintf(stderr, "ogr_bench: need an existing manifest and an order (%s)\n", manifest.c_str()); return 2; }
    const fs::path tools = root / "tools";
    const std::string search = !a.search.empty() ? a.search : (tools / "ogr_search" / "bin" / ("ogr_search" EXE)).string();
    const std::string asmt = !a.asmtool.empty() ? a.asmtool : (tools / "ogr_search_asm" / "bin" / ("ogr_search_asm" EXE)).string();
    const int threads = a.threads > 0 ? a.threads : std::max(1, (int)std::thread::hardware_concurrency() - 2);

    // read the manifest ("<id> <marks>/<d1>-... <stop>" or the case files of tests/engine/cases)
    std::vector<std::string> lines;
    { std::ifstream in(manifest); std::string l; while (std::getline(in, l)) { if (!l.empty() && l[0] != '#') lines.push_back(l); } }
    if (lines.empty()) { std::fprintf(stderr, "ogr_bench: empty manifest\n"); return 2; }

    // The FLEGE assembly cores of ogr_search_asm cover orders up to 29 (320-bit bitmaps). For an order-30 fixture the FLEGE rate is measured on the order-29 panel
    // with the same core: its nodes/s is used for the projection, and the work of the two runs is not comparable (no time or node ratio is printed).
    int flege_order = order;
    std::vector<std::string> flege_lines = lines;
    bool flege_proxy = false;
    if (order > 29) {
        const fs::path p29 = root / "data" / "bench" / "panel_o29.txt";
        std::ifstream in(p29); std::string l;
        flege_lines.clear();
        while (std::getline(in, l)) if (!l.empty() && l[0] != '#') flege_lines.push_back(l);
        if (!flege_lines.empty()) { flege_order = 29; flege_proxy = true; } else flege_lines = lines;
    }
    auto make_manifest = [&](int passes, const std::vector<std::string>& lines, int order) {
        const fs::path out = fs::temp_directory_path() / ("ogr_bench_manifest_" + std::to_string(passes) + "_" + std::to_string(order) + ".txt");
        std::ofstream o(out);
        long long maxid = 0;
        for (const auto& l : lines) maxid = std::max(maxid, std::atoll(l.c_str()));
        for (int p = 0; p < passes; ++p)
            for (const auto& l : lines) {
                const size_t sp = l.find(' ');
                const long long id = std::atoll(l.c_str()) + (long long)p * (maxid + 1);
                o << id << l.substr(sp) << "\n";
            }
        return out.string();
    };
    auto cmd_for = [&](const std::string& engine, const std::string& mf, int order) {
        std::string c;
        if (engine == "flege") c = quote(asmt);
        else c = quote(search) + (engine == "gpu" ? " --engine gpu --gpu " + std::to_string(a.gpu) : std::string(" --engine cpu"));
        c += " --order " + std::to_string(order) + " --manifest " + quote(mf) + " --allow-overlap --quiet";
        if (engine != "gpu") c += " --threads " + std::to_string(threads);
        if (a.normal) c += " --normal"; else if (a.idle) c += " --idle";
        if (!a.cache_dir.empty()) c += " --cache-dir " + quote(a.cache_dir);
        return c;
    };
    auto run_engine = [&](const std::string& engine, int passes) {
        Run r; r.engine = engine;
        const std::string tool = engine == "flege" ? asmt : search;
        if (!fs::exists(tool)) { r.why = "tool not built: " + tool; return r; }
        const bool proxy = engine == "flege" && flege_proxy;
        const std::string mf = make_manifest(passes, proxy ? flege_lines : lines, proxy ? flege_order : order);
        int rc = 0;
        const std::string txt = run_capture(cmd_for(engine, mf, proxy ? flege_order : order), &rc);
        std::error_code ec; fs::remove(mf, ec);
        r.ran = true;
        if (!parse_result(txt, r)) { r.why = "no RESULT line (exit " + std::to_string(rc) + "): " + txt.substr(0, 300); return r; }
        r.ok = r.status == "complete" && r.completed == r.stubs;
        if (!r.ok) r.why = "status " + r.status;
        return r;
    };

    // calibration: one FLEGE pass decides the number of passes (the slowest engine runs about --seconds)
    int passes = a.passes;
    const bool want_flege = a.engine == "all" || a.engine == "flege";
    if (passes <= 0) {
        passes = 1;
        if (want_flege) {
            const Run c = run_engine("flege", 1);
            if (c.ok && c.wall > 0) passes = std::max(1, (int)(a.seconds / c.wall));
        }
        passes = std::min(passes, 200);
    }
    if (!a.quiet) std::fprintf(stderr, "ogr_bench: order %d, %zu stubs x %d passes, %d threads, manifest %s\n", order, lines.size(), passes, threads, manifest.c_str());

    std::vector<Run> runs;
    for (const char* e : {"flege", "cpu", "gpu"}) {
        if (a.engine != "all" && a.engine != e) continue;
        if (!a.quiet) std::fprintf(stderr, "  running %s ...\n", e);
        Run r = run_engine(e, passes);
        // with "all", an engine that is not available is skipped: a missing executable, or the CUDA engine on a build without GPU support or a machine without a GPU
        if (a.engine == "all" && (!r.ran || (!r.ok && std::string(e) == "gpu"))) { if (!a.quiet) std::fprintf(stderr, "  %s skipped: %s\n", e, r.why.empty() ? "not available" : r.why.c_str()); }
        else runs.push_back(r);
    }
    // verification
    bool agree = true;
    std::string verdict;
    const Run* ref = nullptr;
    for (const auto& r : runs) if (r.ok && !(r.engine == "flege" && flege_proxy)) { ref = &r; break; }
    for (const auto& r : runs) {
        if (!r.ran) { agree = false; verdict += r.engine + ": " + r.why + "; "; continue; }
        if (!r.ok) { agree = false; verdict += r.engine + " failed: " + r.why + "; "; continue; }
        if (ref && !(r.engine == "flege" && flege_proxy) && (r.found != ref->found || r.first_len != ref->first_len || r.digest != ref->digest)) { agree = false; verdict += r.engine + " solutions differ from " + ref->engine + "; "; }
    }
    const Run *cpu = nullptr, *gpu = nullptr, *fl = nullptr;
    for (const auto& r : runs) { if (r.engine == "cpu") cpu = &r; else if (r.engine == "gpu") gpu = &r; else fl = &r; }
    if (cpu && gpu && cpu->ok && gpu->ok && cpu->nodes != gpu->nodes) { agree = false; verdict += "cpu and gpu node counts differ; "; }

    std::printf("\nogr_bench: order %d, %zu stubs x %d passes, %d threads (CPU engines)\n\n", order, lines.size(), passes, threads);
    std::printf("%-10s %22s %10s %14s %14s %10s\n", "engine", "nodes", "wall s", "nodes/s", "time vs FLEGE", "nodes vs FLEGE");
    for (const auto& r : runs) {
        if (!r.ran || !r.ok) { std::printf("%-10s %s\n", r.engine.c_str(), r.why.c_str()); continue; }
        char tv[32] = "-", nv[32] = "-";
        if (fl && fl->ok && &r != fl && !flege_proxy) { std::snprintf(tv, sizeof tv, "%.2fx faster", fl->wall / r.wall); std::snprintf(nv, sizeof nv, "%.2fx fewer", (double)fl->nodes / (double)r.nodes); }
        std::printf("%-10s %22s %10.2f %14s %14s %10s\n", r.engine.c_str(), with_commas(r.nodes).c_str(), r.wall, human(r.rate()).c_str(), tv, nv);
    }
    if (flege_proxy) std::printf("\nnote: FLEGE ran the order-29 panel (its assembly cores stop at order 29); only its nodes/s is used for order %d, no time or node ratio is shown.\n", order);
    if (ref) std::printf("\nsolutions: found %llu, first length %d, digest %s (%s)\n", ref->found, ref->first_len, ref->digest.c_str(), agree ? "identical in every engine" : "ENGINES DISAGREE");
    if (cpu && gpu && cpu->ok && gpu->ok) std::printf("cpu and gpu node counts %s\n", cpu->nodes == gpu->nodes ? "identical" : "DIFFER");

    // projection: one complete pass of the tree on this machine from the survey node counts and the measured rates (ESTIMATE)
    const Survey* sv = nullptr;
    for (const auto& s : SURVEY) if (s.order == order) sv = &s;
    if (sv) {
        std::printf("\nESTIMATE, one complete pass of OGR-%d on this machine (survey node counts x measured rate of this fixture; the rate of a fixture is not the rate\n", order);
        std::printf("of the whole tree, so read it as a planning figure; threads: %d for the CPU engines):\n", threads);
        auto yrs = [](double nodes, double rate) { return rate > 0 ? nodes / rate / 31557600.0 : 0.0; };
        if (fl && fl->ok) std::printf("  flege-asm : %12.0f years  (%.2f Exa nodes at %s nodes/s)\n", yrs(sv->flege_exa * 1e18, fl->rate()), sv->flege_exa, human(fl->rate()).c_str());
        if (cpu && cpu->ok) std::printf("  OGR-NG v3 cpu  : %12.0f years  (%.2f Exa nodes at %s nodes/s)\n", yrs(sv->ours_exa * 1e18, cpu->rate()), sv->ours_exa, human(cpu->rate()).c_str());
        if (gpu && gpu->ok) std::printf("  OGR-NG v3 gpu  : %12.0f years  (%.2f Exa nodes at %s nodes/s)\n", yrs(sv->ours_exa * 1e18, gpu->rate()), sv->ours_exa, human(gpu->rate()).c_str());
    }
    if (!agree) std::printf("\nFAIL: %s\n", verdict.c_str());

    if (!a.json.empty()) {
        std::ofstream j(a.json);
        if (!j) { std::fprintf(stderr, "ogr_bench: cannot write %s\n", a.json.c_str()); return 4; }
        j << "{\n  \"order\": " << order << ", \"stubs\": " << lines.size() << ", \"passes\": " << passes << ", \"threads\": " << threads << ", \"agree\": " << (agree ? "true" : "false") << ",\n  \"engines\": [\n";
        for (size_t i = 0; i < runs.size(); ++i) {
            const auto& r = runs[i];
            j << "    {\"engine\": \"" << r.engine << "\", \"ran\": " << (r.ran ? "true" : "false") << ", \"ok\": " << (r.ok ? "true" : "false") << ", \"nodes\": " << r.nodes
              << ", \"wall_sec\": " << r.wall << ", \"nodes_per_sec\": " << r.rate() << ", \"found\": " << r.found << ", \"first_len\": " << r.first_len << ", \"digest\": \"" << r.digest << "\"}"
              << (i + 1 < runs.size() ? "," : "") << "\n";
        }
        j << "  ]\n}\n";
    }
    return agree ? 0 : 3;
}
