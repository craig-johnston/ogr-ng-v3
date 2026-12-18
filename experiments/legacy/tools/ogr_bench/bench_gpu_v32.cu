// Derived from tools/ogr_bench/bench_gpu.cu (v3.1) by _internal/work/v32/tools/derive_bench.js for the v3.2 profile.
// CUDA benchmark engine for ogr_bench: the engine (v32_cuda_engine.cu, included without its CLI main) drains an ordered queue of heavy stubs;
// a sampler thread reads the device-side per-stub node counters (the engine's pinned telemetry block, refreshed after every slice)
// at the start and end of the window, then requests a clean stop. UNTESTED on a GPU (compiled only).
#define OGR_GPU_NO_MAIN
#include "../../src/gpu/v32_cuda_engine.cu"
#include "bench_gpu_api_v32.h"

#include <thread>
#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace ogr_bench_gpu_v32 {

namespace {

using Clock = std::chrono::steady_clock;
double secs(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

std::string with_commas(unsigned long long v) {
    std::string d = std::to_string(v), o;
    for (size_t i = 0; i < d.size(); ++i) { if (i && (d.size() - i) % 3 == 0) o += ','; o += d[i]; }
    return o;
}

// NVML through the driver's own library, loaded at run time (read-only queries: driver version, SM clock, temperature). Optional.
struct Nvml {
    void* lib = nullptr;
    void* dev = nullptr;
    int (*init)() = nullptr;
    int (*shutdown)() = nullptr;
    int (*by_pci)(const char*, void**) = nullptr;
    int (*clock)(void*, int, unsigned*) = nullptr;
    int (*temp)(void*, int, unsigned*) = nullptr;
    int (*drv)(char*, unsigned) = nullptr;
    template <class F> void sym(F& f, const char* name) {
#ifdef _WIN32
        f = (F)GetProcAddress((HMODULE)lib, name);
#else
        f = (F)dlsym(lib, name);
#endif
    }
    bool open(const char* pci_bus_id) {
#ifdef _WIN32
        lib = (void*)LoadLibraryA("nvml.dll");
#else
        lib = dlopen("libnvidia-ml.so.1", RTLD_NOW);
#endif
        if (!lib) return false;
        sym(init, "nvmlInit_v2"); sym(shutdown, "nvmlShutdown"); sym(by_pci, "nvmlDeviceGetHandleByPciBusId_v2");
        sym(clock, "nvmlDeviceGetClockInfo"); sym(temp, "nvmlDeviceGetTemperature"); sym(drv, "nvmlSystemGetDriverVersion");
        if (!init || !by_pci || init() != 0) return false;
        return by_pci(pci_bus_id, &dev) == 0;
    }
    int sm_clock_mhz() { unsigned v = 0; return (dev && clock && clock(dev, 1, &v) == 0) ? (int)v : -1; }   // NVML_CLOCK_SM
    int temperature_c() { unsigned v = 0; return (dev && temp && temp(dev, 0, &v) == 0) ? (int)v : -1; }    // NVML_TEMPERATURE_GPU
    std::string driver() { char b[96] = {0}; return (drv && drv(b, sizeof b) == 0) ? b : ""; }
    void close() { if (shutdown && dev) shutdown(); }
};

}  // namespace

int run(const Params& P, Result& R) {
    using ogr_v32_queue::OrderedStubWorkQueue;
    using ogr_v32_queue::WorkStubItem;
    if (P.stubs.empty()) { R.err = "no stubs"; return 3; }
    int ndev = 0;
    if (cudaGetDeviceCount(&ndev) != cudaSuccess || ndev == 0) { R.err = "no CUDA device or driver available"; return 3; }
    if (P.device < 0 || P.device >= ndev) { R.err = "invalid --gpu index (" + std::to_string(ndev) + " device(s) found)"; return 3; }
    CUDA_CHECK(cudaSetDevice(P.device));
    cudaDeviceProp prop{};
    CUDA_CHECK(cudaGetDeviceProperties(&prop, P.device));
    int drv_ver = 0, rt_ver = 0, clk_khz = 0, mem_khz = 0;
    cudaDriverGetVersion(&drv_ver);
    cudaRuntimeGetVersion(&rt_ver);
#if CUDART_VERSION < 13000
    cudaDeviceGetAttribute(&clk_khz, cudaDevAttrClockRate, P.device);
    cudaDeviceGetAttribute(&mem_khz, cudaDevAttrMemoryClockRate, P.device);
#endif
    char pci[64] = {0};
    cudaDeviceGetPCIBusId(pci, (int)sizeof pci, P.device);
    Nvml nvml;
    const bool have_nvml = nvml.open(pci);
    auto ver = [](int v) { return std::to_string(v / 1000) + "." + std::to_string((v % 1000) / 10); };
    R.info.push_back({"gpu_name", prop.name});
    R.info.push_back({"gpu_compute_capability", std::to_string(prop.major) + "." + std::to_string(prop.minor)});
    R.info.push_back({"gpu_sms", std::to_string(prop.multiProcessorCount)});
    R.info.push_back({"cuda_driver_api", ver(drv_ver)});
    R.info.push_back({"cuda_runtime", ver(rt_ver)});
    if (have_nvml && !nvml.driver().empty()) R.info.push_back({"gpu_driver_version", nvml.driver()});
    if (clk_khz > 0) R.info.push_back({"gpu_max_sm_clock_mhz", std::to_string(clk_khz / 1000)});   // the attribute is gone in CUDA 13 (0)
    if (mem_khz > 0) R.info.push_back({"gpu_memory_clock_mhz", std::to_string(mem_khz / 1000)});
    R.info.push_back({"gpu_quota", std::to_string(P.quota)});
    R.info.push_back({"gpu_pool", std::to_string(P.pool)});

    // ---- startup (never part of the window): verified table cache + device upload + engine init
    auto t0 = Clock::now();
    g_cache_dir = P.cache_dir;
    g_choose16_file = P.choose16;
    ogr29_spec::CanonicalSpecTables spec;
    ogr_cache32::Cache table_cache;
    std::string table_err;
    if (!ogr_cache32::load_or_build(spec, 16, [](const uint16_t* p) { ogr29_spec::set_choose_seed(p); }, &table_err, &table_cache, g_cache_dir, 4, g_choose16_file)) {
        R.err = "tables unavailable: " + table_err;
        return 2;
    }
    R.tables_sec = secs(t0, Clock::now());
    auto t1 = Clock::now();
    DeviceV32Tables dev_tbls{};
    std::string upload_err;
    if (!upload_verified_v32_tables_to_gpu(spec, dev_tbls, &upload_err, false, /*verified_by_table_cache=*/true)) { R.err = "table upload refused: " + upload_err; return 2; }
    const int order = P.order;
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
    R.upload_sec = secs(t1, Clock::now());
    if (!P.quiet) std::printf("  [GPU] %s (CC %d.%d, %d SMs): tables ready in %.3f s (cache %.3f s, upload %.3f s), excluded\n", prop.name, prop.major, prop.minor,
                              prop.multiProcessorCount, R.tables_sec + R.upload_sec, R.tables_sec, R.upload_sec);
    constexpr int BT = TUNE_BLOCK_THREADS, MB = TUNE_MIN_BLOCKS_PER_SM, SW = TUNE_SUBWARP_LANES, TS = TUNE_TIGHT_SMEM;
    const bool wide = ogr29_spec::canon_bitmap_bits_for_len(qspec->target_len[order]) > 320;
    auto cleanup = [&]() { eng.destroy(); dev_tbls.free_all(); cust_dt.free_all(); nvml.close(); };

    // ---- fixed-work golden check (golden-20 + OGR-30 fixtures, mixed orders in one queue, as the engine's own --bench-golden)
    if (P.verify) {
        const auto tv = Clock::now();
        OrderedStubWorkQueue::reset_stop_signal();
        OrderedStubWorkQueue gq(spec, build_golden_24_queue(false));
        eng.drain_ordered_queue<BT, MB, SW, TS, 384>(gq, spec, dev_tbls, 65536, 24);
        const auto nodes = gq.total_nodes_128();
        const unsigned long long found = gq.total_found(), dig = gq.combined_solution_digest();
        R.verify_ran = true;
        R.verify_pass = gq.completed_stubs() == gq.total_stubs() && nodes.hi == 0 && nodes.lo == P.exp_nodes && found == P.exp_found && (!P.check_digest || dig == P.exp_digest);
        char b[400];
        std::snprintf(b, sizeof b, "golden-20 + OGR-30 fixtures (24 stubs, one queue): %s nodes (expect %s), found %llu (expect %llu), digest 0x%016llX%s", with_commas(nodes.lo).c_str(),
                      with_commas(P.exp_nodes).c_str(), found, (unsigned long long)P.exp_found, dig, P.check_digest ? "" : " (digest not checked)");
        R.verify_detail = b;
        R.verify_sec = secs(tv, Clock::now());
        if (!R.verify_pass) { cleanup(); R.ok = false; return 0; }
    }
    if (P.seconds <= 0) { cleanup(); R.ok = true; return 0; }

    // ---- timed window
    OrderedStubWorkQueue::reset_stop_signal();
    std::vector<WorkStubItem> items;
    for (const auto& d : P.stubs) { WorkStubItem it; it.nMarks = order; it.diffs = d; items.push_back(std::move(it)); }
    OrderedStubWorkQueue wq(*qspec, items);
    const int pool_sz = std::clamp(P.pool, 1, (int)MAX_ACTIVE_STUBS);
    std::atomic<bool> mine{false}, finished{false};
    struct Smp { unsigned long long n; Clock::time_point t; };
    std::vector<Smp> smp;
    int clk_mid = -1, temp_end = -1;
    std::thread sampler([&]() {
        unsigned long long last[MAX_ACTIVE_STUBS] = {0}, retired = 0;
        auto read = [&]() {   // monotone sum of the per-stub device counters (a counter that falls was reset by a refill: its last value is kept)
            unsigned long long tot = retired;
            for (int s = 0; s < pool_sz; ++s) {
                const unsigned long long v = *(volatile unsigned long long*)&eng.h_tel->stub_nodes[s];
                if (v < last[s]) retired += last[s], tot += last[s];
                last[s] = v;
                tot += v;
            }
            return Smp{tot, Clock::now()};
        };
        auto user_stop = [&]() { return OrderedStubWorkQueue::stop_requested() && !mine.load(); };
        auto wait_until = [&](Clock::time_point tp) {
            while (Clock::now() < tp && !finished.load()) { if (user_stop()) return false; std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
            return !user_stop() && !finished.load();
        };
        const auto tb = Clock::now();
        const auto dur = [](double s) { return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(s)); };
        if (!wait_until(tb + dur(P.warmup))) { finished.store(true); return; }
        R.warmup_sec = secs(tb, Clock::now());
        smp.push_back(read());
        const auto t0s = smp.back().t, tend = t0s + dur(P.seconds);
        for (int tick = 1;; ++tick) {
            const auto tt = t0s + std::chrono::seconds(tick);
            if (tt >= tend) break;
            if (!wait_until(tt)) { finished.store(true); return; }
            smp.push_back(read());
            if (clk_mid < 0 && tick == (int)(P.seconds / 2)) clk_mid = nvml.sm_clock_mhz();
        }
        if (!wait_until(tend)) { finished.store(true); return; }
        smp.push_back(read());
        temp_end = nvml.temperature_c();
        if (clk_mid < 0) clk_mid = nvml.sm_clock_mhz();
        mine.store(true);
        OrderedStubWorkQueue::request_stop();
        finished.store(true);
    });
    const auto trun = Clock::now();
    if (wide) eng.drain_ordered_queue<BT, MB, SW, TS, 384>(wq, *qspec, *qdt, std::max(1, P.quota), pool_sz, 0.0, custom_order);
    else eng.drain_ordered_queue<BT, MB, SW, TS, 320>(wq, *qspec, *qdt, std::max(1, P.quota), pool_sz, 0.0, custom_order);
    (void)trun;
    finished.store(true);
    sampler.join();
    R.interrupted = OrderedStubWorkQueue::stop_requested() && !mine.load();
    R.stubs_completed = (int)wq.completed_stubs();
    R.stubs_started = pool_sz;
    if (smp.size() >= 2) {
        R.nodes = smp.back().n - smp.front().n;
        R.window_sec = secs(smp.front().t, smp.back().t);
        bool first = true;
        for (size_t i = 1; i < smp.size(); ++i) {
            const double dt = secs(smp[i - 1].t, smp[i].t);
            if (dt < 0.5) continue;
            const double r = (double)(smp[i].n - smp[i - 1].n) / dt;
            if (first) { R.int_min = R.int_max = r; first = false; } else { R.int_min = std::min(R.int_min, r); R.int_max = std::max(R.int_max, r); }
            ++R.intervals;
        }
        R.ok = true;
    }
    if (clk_mid > 0) R.info.push_back({"gpu_sm_clock_in_window_mhz", std::to_string(clk_mid)});
    if (temp_end > 0) R.info.push_back({"gpu_temperature_end_c", std::to_string(temp_end)});
    R.info.push_back({"gpu_node_definition", "device-kernel nodes (host-side splitting of the top levels of each stub is not included, negligible)"});
    cleanup();
    return 0;
}

}  // namespace ogr_bench_gpu_v32
