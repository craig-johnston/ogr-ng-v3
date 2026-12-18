// Derived from src/gpu/v31_gpu_search.cu (frozen v3.1, not edited) by _internal/work/v32/tools/derive_gpu.js for the v3.2 profile.
// CUDA search entry for tools/ogr_search: the engine (v32_cuda_engine.cu, included without its CLI main) plus the
// ordered stub queue, behind the plain C++ interface of gpu_search_api.h. UNTESTED on a GPU (compiled only).
#define OGR_GPU_NO_MAIN
#include "../../../../../src/gpu/v32_cuda_engine.cu"
#include "../../../../../src/gpu/gpu_search_api.h"

#include <thread>

namespace ogr_gpu_search {

int run(const Params& P, Result& R) {
    using ogr_v32_queue::OrderedStubWorkQueue;
    if (P.stubs.empty()) { R.err = "no stubs"; return 3; }
    int ndev = 0;
    if (cudaGetDeviceCount(&ndev) != cudaSuccess || P.device < 0 || P.device >= ndev) { R.err = "invalid --gpu index"; return 3; }
    CUDA_CHECK(cudaSetDevice(P.device));
    cudaDeviceProp prop{};
    CUDA_CHECK(cudaGetDeviceProperties(&prop, P.device));
    R.device_name = prop.name;

    // ---- startup (not part of the search time): verified table cache + device upload ----
    auto t0 = std::chrono::steady_clock::now();
    g_cache_dir = P.cache_dir;
    g_choose16_file = P.choose16;
    ogr29_spec::CanonicalSpecTables spec;
    ogr_cache::Cache table_cache;
    std::string table_err;
    if (!ogr_cache::load_or_build(spec, 16, [](const uint16_t* p) { ogr29_spec::set_choose_seed(p); }, &table_err, &table_cache,
                                  g_cache_dir, 4, g_choose16_file)) {
        R.err = "tables unavailable: " + table_err;
        return 2;
    }
    R.tables_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    auto t1 = std::chrono::steady_clock::now();
    if (const char* ot = std::getenv("OGR_T")) { spec.build_order_pchoose(P.stubs[0].nMarks, std::atoi(ot), 4); std::fprintf(stderr, "ceiling of order %d set to %s\n", P.stubs[0].nMarks, ot); }
    DeviceV32Tables dev_tbls{};
    std::string upload_err;
    if (!upload_verified_v32_tables_to_gpu(spec, dev_tbls, &upload_err, false, /*verified_by_table_cache=*/true)) {
        R.err = "table upload refused: " + upload_err;
        return 2;
    }
    const int order = P.stubs[0].nMarks;
    std::vector<ogr_v32_queue::WorkStubItem> base_stubs;
    for (const auto& s : P.stubs) {
        if (s.nMarks != order) { R.err = "mixed orders"; return 3; }
        ogr_v32_queue::WorkStubItem it;
        it.nMarks = s.nMarks;
        it.diffs  = s.diffs;
        base_stubs.push_back(std::move(it));
    }
    ogr29_spec::CanonicalSpecTables cust_spec;
    DeviceV32Tables cust_dt{};
    const ogr29_spec::CanonicalSpecTables* qspec = &spec;
    const DeviceV32Tables* qdt = &dev_tbls;
    bool custom_order = false;
    if (order >= 4 && order < ogr29_spec::MIN_CANON_MARKS) {
        cust_spec = spec;
        cust_spec.build_order_pchoose(order, ogr29_spec::PROVEN_OGR_LB[order - 1], 1);
        std::string cerr_;
        if (!upload_verified_v32_tables_to_gpu(cust_spec, cust_dt, &cerr_, true)) { R.err = "custom order upload failed: " + cerr_; return 3; }
        qspec = &cust_spec; qdt = &cust_dt; custom_order = true;
    }
    GpuV32Engine eng{};
    eng.init(prop.multiProcessorCount);
    R.upload_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
    if (!P.quiet) printf("[GPU] %s (CC %d.%d, %d SMs): tables ready in %.3f s (cache %.3f s, upload %.3f s)\n", prop.name, prop.major, prop.minor,
                         prop.multiProcessorCount, R.tables_sec + R.upload_sec, R.tables_sec, R.upload_sec);

    // ---- search ----
    OrderedStubWorkQueue::reset_stop_signal();
    OrderedStubWorkQueue wq(*qspec, base_stubs, P.ckpt, P.ckpt_sec);
    std::string load_err;
    if (!wq.load_checkpoint_if_exists(&load_err)) {
        R.err = "checkpoint load error: " + load_err + " (a checkpoint of another work selection or engine? use --fresh)";
        eng.destroy(); dev_tbls.free_all(); cust_dt.free_all();
        return 2;
    }
    R.resumed_completed = wq.completed_stubs();

    std::atomic<bool> watch_done{false};
    std::thread watcher;
    if (!P.stop_file.empty()) {
        watcher = std::thread([&]() {
            while (!watch_done.load()) {
                FILE* f = std::fopen(P.stop_file.c_str(), "rb");
                if (f) { std::fclose(f); std::remove(P.stop_file.c_str()); OrderedStubWorkQueue::request_stop(); break; }
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        });
    }
    CpuV32Worker cpu_adapter(*qspec);
    std::vector<std::thread> cpu_pool;
    for (int c = 0; c < std::clamp(P.cpu_workers, 0, 3); ++c)
        cpu_pool.emplace_back([&]() { OrderedStubWorkQueue::run_cpu_worker_loop(wq, cpu_adapter); });

    auto t2 = std::chrono::steady_clock::now();
    // v3.2: OGR-30 (L_max 680, 384-bit bitmaps) needs the 384-bit instantiation; the frozen v3.1 entry only instantiates 320.
    const bool wide = ogr29_spec::canon_bitmap_bits_for_len(qspec->target_len[order]) > 320;
    auto met = wide ? eng.drain_ordered_queue<TUNE_BLOCK_THREADS, TUNE_MIN_BLOCKS_PER_SM, TUNE_SUBWARP_LANES, TUNE_TIGHT_SMEM, 384>(
                          wq, *qspec, *qdt, std::max(1, P.quota), std::max(1, P.pool), 0.0, custom_order)
                    : eng.drain_ordered_queue<TUNE_BLOCK_THREADS, TUNE_MIN_BLOCKS_PER_SM, TUNE_SUBWARP_LANES, TUNE_TIGHT_SMEM, 320>(
                          wq, *qspec, *qdt, std::max(1, P.quota), std::max(1, P.pool), 0.0, custom_order);
    for (auto& th : cpu_pool) th.join();
    R.search_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t2).count();
    watch_done = true;
    if (watcher.joinable()) watcher.join();
    wq.flush_checkpoint();
    R.interrupted = OrderedStubWorkQueue::stop_requested();
    if (met.solution_overflow) { R.err = "unrecoverable GPU solution buffer overflow"; eng.destroy(); dev_tbls.free_all(); cust_dt.free_all(); return 9; }

    auto recs = wq.snapshot_records();
    const auto done = wq.done_flags();
    std::vector<std::vector<int>> done_prefixes;
    R.recs.resize(P.stubs.size());
    for (size_t i = 0; i < P.stubs.size(); ++i) {
        StubResult& o = R.recs[i];
        o.id = P.stubs[i].id;
        o.done = done[i] != 0;
        o.status = (int)recs[i].status; o.nodes = recs[i].nodes; o.found = recs[i].found; o.first_len = recs[i].first_len;
        o.digest = recs[i].solution_digest; o.root_counted = recs[i].root_counted;
        if (o.done) done_prefixes.push_back(P.stubs[i].diffs);
    }
    size_t probe_failures = 0;
    R.canonical_extra = done_prefixes.empty() ? 0 : v32_host::canonical_extra(*qspec, order, done_prefixes, nullptr, custom_order, &R.counted_prefixes, &probe_failures);
    R.probe_failures = probe_failures;
    eng.destroy();
    dev_tbls.free_all();
    cust_dt.free_all();
    return 0;
}

} // namespace ogr_gpu_search
