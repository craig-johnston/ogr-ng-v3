// Derived from tools/ogr_bench/bench_gpu_api.h (v3.1) by _internal/work/v32/tools/derive_bench.js.
// Host-only interface of the CUDA benchmark engine (implemented in bench_gpu.cu). UNTESTED on a GPU (compiled only).
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ogr_bench_gpu_v32 {

struct Params {
    int         order = 0;
    std::vector<std::vector<int>> stubs;    // one order, heaviest first
    int         device = 0, quota = 8192, pool = 32;
    double      warmup = 3.0, seconds = 60.0;
    bool        verify = true;
    uint64_t    exp_nodes = 0, exp_found = 0, exp_digest = 0;   // golden-24 (golden-20 + OGR-30 fixtures) totals the check must reproduce
    bool        check_digest = false;
    std::string cache_dir, choose16;
    bool        quiet = false;
};

struct Result {
    bool        ok = false, interrupted = false;
    std::string err;
    double      tables_sec = 0, upload_sec = 0, warmup_sec = 0, window_sec = 0;
    uint64_t    nodes = 0;                      // device-kernel nodes counted inside the window
    double      int_min = 0, int_max = 0;
    int         intervals = 0, stubs_completed = 0, stubs_started = 0;
    bool        verify_ran = false, verify_pass = false;
    std::string verify_detail;
    double      verify_sec = 0;
    std::vector<std::pair<std::string, std::string>> info;   // name, driver, runtime, SMs, clocks, temperature
};

int run(const Params& p, Result& r);   // 0 = ok (see Result::ok / interrupted), otherwise an exit code with `err` set

}  // namespace ogr_bench_gpu_v32
