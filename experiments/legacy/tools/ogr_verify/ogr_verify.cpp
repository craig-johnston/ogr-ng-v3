// ogr_verify: frozen-profile verification of the v3.1 pruning specification.
//   ogr_verify spec   [--quick|--full] [--golden FILE]   CRCs, protocol CRCs, golden node counts, regressions, CPU vs SubWarp-16
//   ogr_verify oracle [--quick|--full]                   independent WT zero-false-prune oracle
//   ogr_verify all    [--quick|--full] [--golden FILE]   both
// Tables: --cache-dir DIR (default $OGR_CACHE_DIR, else ./cache next to the exe), --choose16 FILE (seed for a first build), --no-cache (derive everything).
// Exit code 0 = all checks passed, 1 = a check failed, 2 = usage or setup error.
#define NOMINMAX
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <map>
#include <numeric>
#include <string>
#include <vector>
#include "ref_engines.h"
#include "spec_tables.h"



// Frozen expected values (data/golden/frozen_values.txt): "key = value" lines, '#' comments.
struct Golden {
    std::map<std::string, std::string> kv;
    std::string path;
    bool load(const std::string& p) {
        std::ifstream f(p);
        if (!f) return false;
        path = p;
        std::string line;
        while (std::getline(f, line)) {
            size_t h = line.find('#');
            if (h != std::string::npos) line.resize(h);
            size_t e = line.find('=');
            if (e == std::string::npos) continue;
            auto trim = [](std::string s) {
                size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
                return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
            };
            kv[trim(line.substr(0, e))] = trim(line.substr(e + 1));
        }
        return true;
    }
    u64 U(const char* key) const {
        auto it = kv.find(key);
        if (it == kv.end()) {
            fprintf(stderr, "FAIL: key '%s' missing from %s\n", key, path.c_str());
            std::exit(2);
        }
        std::string s;
        for (char c : it->second) if (c != ',' && c != '_') s += c;
        return strtoull(s.c_str(), nullptr, 0);
    }
};

#include "verify_spec.inc"
#include "verify_oracle.inc"

static std::string dir_of(const char* argv0) {
    std::string s = argv0;
    size_t p = s.find_last_of("/\\");
    return p == std::string::npos ? "." : s.substr(0, p);
}

int ogr_verify_main_v31(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    vtab::take_args(argc, argv);
    std::string cmd, golden_path;
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--quick") quick = true;
        else if (a == "--full") quick = false;
        else if (a == "--golden" && i + 1 < argc) golden_path = argv[++i];
        else if (cmd.empty() && a[0] != '-') cmd = a;
        else cmd = "?";
    }
    if (cmd != "spec" && cmd != "oracle" && cmd != "all") {
        fprintf(stderr, "usage: ogr_verify spec|oracle|all [--quick|--full] [--golden frozen_values.txt] [--cache-dir DIR] [--choose16 FILE] [--no-cache]\n");
        return 2;
    }
    Golden G;
    if (cmd != "oracle") {
        std::vector<std::string> cand;
        if (!golden_path.empty()) cand.push_back(golden_path);
        if (const char* e = getenv("OGR_GOLDEN")) cand.push_back(e);
        std::string d = dir_of(argv[0]);
        for (const char* rel : {"/frozen_values.txt", "/../../data/golden/frozen_values.txt", "/../data/golden/frozen_values.txt",
                                "/data/golden/frozen_values.txt"})
            cand.push_back(d + rel);
        cand.push_back("data/golden/frozen_values.txt");
        cand.push_back("../../data/golden/frozen_values.txt");
        bool ok = false;
        for (auto& c : cand) if ((ok = G.load(c))) break;
        if (!ok) {
            fprintf(stderr, "FAIL: cannot find data/golden/frozen_values.txt (use --golden FILE or OGR_GOLDEN)\n");
            return 2;
        }
        printf("golden values: %s\n", G.path.c_str());
    }
    if (cmd == "spec" || cmd == "all") if (int r = run_spec(quick, G)) return r;
    if (cmd == "oracle" || cmd == "all") if (int r = run_oracle(quick)) return r;
    printf("\nOGR_VERIFY: PASS\n");
    return 0;
}
