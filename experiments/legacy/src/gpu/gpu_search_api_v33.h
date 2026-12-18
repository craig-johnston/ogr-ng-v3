// Derived from src/gpu/gpu_search_api_v32.h (frozen v3.1, not edited) by _internal/work/v32/tools/derive_gpu.js for the v3.2 profile.
// Host-only interface of the v3.3 CUDA core for tools/ogr_search33 (implemented in v33_gpu_search.cu). UNTESTED on a GPU.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace ogr_gpu_search_v33 {

struct Stub { uint64_t id = 0; int nMarks = 0; std::vector<int> diffs; };

struct Params {
    std::vector<Stub> stubs;        // one order; stop_on_first is not supported by the GPU queue
    std::string ckpt;               // checkpoint file (CKPT_02, written by the engine at slice boundaries); empty: none
    double      ckpt_sec    = 30.0;
    int         device      = 0;
    int         quota       = 262144;   // kernel slice length per slot
    int         pool        = 32;
    int         cpu_workers = 0;    // 0..3 host threads sharing the queue (they use the host reference solver: slow)
    std::string cache_dir, choose16, stop_file;
    bool        quiet       = false;
};

struct StubResult {
    uint64_t id = 0;
    bool     done = false;
    int      status = 0, first_len = 0, root_counted = -1;
    uint64_t nodes = 0, found = 0, digest = 0;
};

struct Result {
    std::vector<StubResult> recs;   // same order as Params::stubs
    double   tables_sec = 0, upload_sec = 0, search_sec = 0;
    bool     interrupted = false;
    uint64_t canonical_extra = 0;   // distinct counted prefixes at/above the completed stubs (see src/cpu/COUNTING.md)
    std::vector<std::vector<int>> counted_prefixes;   // those prefixes themselves (stub roots and ancestors), for exact merging of ranges
    uint64_t probe_failures = 0;    // ancestor probes rejected by the host replay: canonical_extra is undercounted (treat as an error)
    uint64_t resumed_completed = 0;
    std::string device_name, err;
};

// 0 = ok (check `interrupted`), otherwise an exit code with `err` set.
int run(const Params& p, Result& r);

} // namespace ogr_gpu_search_v33
