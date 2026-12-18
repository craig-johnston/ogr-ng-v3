// Derived from tools/ogr_bench/ogr_bench.cpp (v3.1) by _internal/work/v32/tools/derive_bench.js for the v3.2 profile. Do not edit.
// ogr_bench: time-based benchmark of the OGR search engines (v3.2-profile CPU and CUDA engines, FLEGE-pruning assembly cores).
// See README.md. The timed window starts only after tables are loaded, the engine is initialised and a warm-up has run;
// it counts the nodes the engine searched inside the window on heavy stubs that are never finished.
#include "../../src/cpu/ogr_v32_champion.h"
#include "bench_common.h"
#include "bench_estimates_v32.h"
#include "../../tests/engine_v32/golden_v32.h"
#ifdef OGR_BENCH_ASM
#include "../../src/asm/cj1_core.h"
#endif
#ifdef OGR_BENCH_GPU
#include "bench_gpu_api_v32.h"
#endif
#include <ctime>
#include <map>
#include <mutex>
#include <thread>
#include <csignal>
#include <cstdarg>
#ifndef _WIN32
#include <cpuid.h>
#include <unistd.h>
#endif

using namespace obench;
using ogr_v32_cpu::V32ChampionEngine;
using ogr_v32_cpu::V32KernelState;
using ogr_v32_cpu::V32StubControl;
using ogr_v32_cpu::V32StubResultRecord;
using ogr_v32_cpu::V32StubSnapshot;
using ogr_v32_cpu::V32StubWorkunit;

namespace {

const char* VERSION = "1.0";

// Frozen reference results of the fixed-work check (nodes of the v3.2 profile: src/spec golden vectors, data/golden/frozen_values.txt).
const u64 GOLD20_V32_NODES = golden_v32::SUM_20, GOLD30_V32_NODES = golden_v32::SUM_OGR30;
const u64 GOLD20_ASM_NODES = 499119934ULL;        // FLEGE-pruning cores, continuing after every solution (tools/ogr_search_asm count of the same 20 stubs)
const u64 GOLD20_FOUND = 5, GOLD30_FOUND = 2;
const u64 GOLD20_DIGEST = 0x710849D917BF9743ULL;  // XOR of the per-solution digests (engine independent)
const u64 GOLD30_DIGEST = 0x0ULL;                 // the two OGR-30 hits are the same ruler (parent and child stub): the XOR cancels
const bool GOLD30_DIGEST_KNOWN = true;

struct Args {
    std::string engine = "all", cache_dir, choose16, json, manifest, asm_core = "auto";
    double seconds = 60.0, warmup = 3.0;
    int threads = 0, gpu = 0, quota = 8192, pool = 32, priority = 1;   // 0 idle, 1 below normal, 2 normal
    bool verify = true, verify_only = false, ratio = true, quiet = false, list_stubs = false, list_sample = false, inject_failure = false;   // inject_failure: test hook
    int sample_depth = 5;                                   // depth of the fixed-work region sample
    int ratio_order = DEFAULT_RATIO_ORDER, passes = DEFAULT_PASSES;
    double ratio_value = 0;                                 // --ratio X: overrides the survey ratio (0 = not given)
};

std::atomic<bool> g_stop{false};
bool g_inject_failure = false;
bool g_inject_asm_state_failure = false;
int g_sample_deadline_ms = 3000;   // per-worker deadline of a v32-cpu count sample (test hook: --sample-deadline-ms)
FILE* g_out = stdout;   // human-readable text (stderr when the JSON goes to stdout)
int out(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const int r = std::vfprintf(g_out, fmt, ap);
    va_end(ap);
    return r;
}
#ifdef _WIN32
BOOL WINAPI console_handler(DWORD t) {
    if (t == CTRL_C_EVENT || t == CTRL_BREAK_EVENT || t == CTRL_CLOSE_EVENT || t == CTRL_SHUTDOWN_EVENT) { g_stop.store(true); return TRUE; }
    return FALSE;
}
#endif
void sig_handler(int) { g_stop.store(true); }

void usage() {
    fprintf(stderr,
"ogr_bench [options]      time-based benchmark of the OGR search engines (startup and tables are never timed)\n"
"  --engine E        v32-cpu | v32-gpu | flege-asm | all   (default all = every engine available in this build)\n"
"  --seconds N       timed window per engine (default 60)         --warmup S   warm-up before the window (default 3)\n"
"  --threads N       CPU worker threads (default: logical cores - 2, at most 18)\n"
"  --gpu INDEX       CUDA device (default 0)    --quota Q  GPU nodes per slice (default 8192, ~25 ms slices)    --pool P  stubs in flight (default 32)\n"
"  --verify / --no-verify    fixed-work golden check before the timed run (default on; a failing engine gets no rate)\n"
"  --verify-only     run the golden checks only, no timed window\n"
"  --no-ratio        skip the fixed-work node-ratio context runs (golden-20 and an order-21 sample on both pruning rules)\n"
"  --ratio-order N   survey ratio FLEGE/v3.2 nodes used for the FLEGE-equivalent ESTIMATE: 28 | 29 | 30 (default 29)   --ratio X  override it (marked)\n"
"  --passes N        passes of the project-size ESTIMATE (default 2: every stub was verified twice)\n"
"  --asm-core C      auto | generic | sse2 | sse2-lzcnt  (flege-asm)\n"
"  --json FILE       write the result as JSON ('-' = JSON on stdout, human text on stderr)\n"
"  --cache-dir DIR   table cache ($OGR_CACHE_DIR, else ./cache next to the executable)   --choose16 FILE   seed table, only to build a missing cache\n"
"  --normal | --idle process priority (default: below normal)\n"
"  --manifest FILE   benchmark your own stubs instead of the built-in heavy set      --list-stubs   print the built-in stub set and exit\n"
"  --quiet           no progress lines\n");
}

// ---------------------------------------------------------------- system
std::string cpu_brand() {
    char b[64] = {0};
#ifdef _MSC_VER
    int r[4];
    __cpuid(r, (int)0x80000000);
    if ((unsigned)r[0] >= 0x80000004u)
        for (int i = 0; i < 3; ++i) { __cpuid(r, (int)(0x80000002u + i)); std::memcpy(b + 16 * i, r, 16); }
#else
    unsigned a[4];
    if (__get_cpuid_max(0x80000000u, nullptr) >= 0x80000004u)
        for (unsigned i = 0; i < 3; ++i) { __get_cpuid(0x80000002u + i, &a[0], &a[1], &a[2], &a[3]); std::memcpy(b + 16 * i, a, 16); }
#endif
    std::string s = b;
    while (!s.empty() && s.back() == ' ') s.pop_back();
    size_t p = 0;
    while (p < s.size() && s[p] == ' ') ++p;
    s = s.substr(p);
    std::string o;
    for (char c : s) if (!(c == ' ' && !o.empty() && o.back() == ' ')) o += c;
    return o.empty() ? "unknown CPU" : o;
}

std::string os_name() {
#ifdef _WIN32
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW*);
    OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof vi;
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    RtlGetVersionFn fn = nt ? (RtlGetVersionFn)GetProcAddress(nt, "RtlGetVersion") : nullptr;
    if (fn && fn(&vi) == 0) return "Windows " + std::to_string(vi.dwMajorVersion) + "." + std::to_string(vi.dwMinorVersion) + " build " + std::to_string(vi.dwBuildNumber);
    return "Windows";
#else
    return "Linux";
#endif
}

void set_process_priority(int prio) {
#ifdef _WIN32
    SetPriorityClass(GetCurrentProcess(), prio == 0 ? IDLE_PRIORITY_CLASS : prio == 1 ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);   // the coordinator only samples; it must not wait behind the workers
#else
    (void)!nice(prio == 0 ? 19 : prio == 1 ? 10 : 0);
#endif
}

void worker_thread_priority(int prio) {
#ifdef _WIN32
    if (prio == 0) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);   // below normal / normal come from the process class
#else
    (void)prio;
#endif
}

const char* prio_name(int p) { return p == 0 ? "idle" : p == 1 ? "below-normal" : "normal"; }

// Sleeps until `tp` in small steps; false when a stop was requested (user) or `abort` (an engine failure) was raised.
bool sleep_until(Clock::time_point tp, const std::atomic<bool>* abort = nullptr) {
    while (Clock::now() < tp) {
        if (g_stop.load() || (abort && abort->load())) return false;
        const auto left = tp - Clock::now();
        std::this_thread::sleep_for(std::min<Clock::duration>(left, std::chrono::milliseconds(20)));
    }
    return !g_stop.load() && !(abort && abort->load());
}

template <class F>
void run_parallel(int threads, size_t n, int prio, F f) {
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < std::max(1, std::min<int>(threads, (int)n)); ++t)
        pool.emplace_back([&]() {
            worker_thread_priority(prio);
            for (;;) { const size_t i = next.fetch_add(1); if (i >= n) break; f(i); }
        });
    for (auto& t : pool) t.join();
}

// ---------------------------------------------------------------- window accounting (shared by the CPU engines)
struct Snap {
    std::vector<u64> n;                       // cumulative nodes per worker slot
    std::vector<Clock::time_point> t;         // time at which that count was exact
};

struct WindowStats {
    u64 nodes = 0;
    double window_sec = 0, rate = 0, thr_min = 0, thr_med = 0, thr_max = 0, int_min = 0, int_max = 0;
    int intervals = 0;
};

double snap_rate(const Snap& a, const Snap& b) {
    u64 dn = 0;
    double dt = 0;
    for (size_t k = 0; k < a.n.size(); ++k) { dn += b.n[k] - a.n[k]; dt += secs(a.t[k], b.t[k]); }
    dt /= (double)a.n.size();
    return dt > 0 ? (double)dn / dt : 0.0;
}

WindowStats window_stats(const std::vector<Snap>& s) {
    WindowStats w;
    const Snap &a = s.front(), &b = s.back();
    double dt = 0;
    std::vector<double> thr;
    for (size_t k = 0; k < a.n.size(); ++k) {
        w.nodes += b.n[k] - a.n[k];
        const double d = secs(a.t[k], b.t[k]);
        dt += d;
        thr.push_back(d > 0 ? (double)(b.n[k] - a.n[k]) / d : 0.0);
    }
    w.window_sec = dt / (double)a.n.size();
    w.rate = w.window_sec > 0 ? (double)w.nodes / w.window_sec : 0.0;
    std::sort(thr.begin(), thr.end());
    w.thr_min = thr.front(); w.thr_max = thr.back(); w.thr_med = thr[thr.size() / 2];
    bool first = true;
    for (size_t i = 1; i < s.size(); ++i) {
        if (secs(s[i - 1].t[0], s[i].t[0]) < 0.5) continue;   // a short closing sub-interval is not representative
        const double r = snap_rate(s[i - 1], s[i]);
        if (first) { w.int_min = w.int_max = r; first = false; } else { w.int_min = std::min(w.int_min, r); w.int_max = std::max(w.int_max, r); }
        ++w.intervals;
    }
    return w;
}

// Warm-up, then samples at the window start, every second and at the end. `sample()` returns the cumulative nodes of every worker slot,
// `stop_workers()` asks all workers to stop and returns after they were joined (a last count is then available through sample()).
// `abort` (optional) ends the run early after an engine failure; `interrupted` is then false (only the user's stop sets it).
template <class SampleFn, class StopFn>
bool timed_window(const Args& a, SampleFn sample, StopFn stop_workers, std::vector<Snap>& snaps, double& warm_sec, bool& interrupted, const std::atomic<bool>* abort = nullptr) {
    const auto t_begin = Clock::now();
    interrupted = false;
    if (!sleep_until(t_begin + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(a.warmup)), abort)) { interrupted = g_stop.load(); stop_workers(); return false; }
    warm_sec = secs(t_begin, Clock::now());
    snaps.push_back(sample());
    const auto t0 = Clock::now();
    const auto t_end = t0 + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(a.seconds));
    int tick = 1;
    bool aborted = false;
    for (;;) {
        const auto t_tick = t0 + std::chrono::seconds(tick);
        if (t_tick >= t_end) break;
        if (!sleep_until(t_tick, abort)) { interrupted = g_stop.load(); aborted = !interrupted; break; }
        snaps.push_back(sample());
        if (!a.quiet && tick % 10 == 0) {
            const double r = snap_rate(snaps[snaps.size() - 2], snaps.back());
            out("  [window %3d/%d s] %s (last second)\n", tick, (int)a.seconds, si_rate(r).c_str());
        }
        ++tick;
    }
    if (!interrupted && !aborted && !sleep_until(t_end, abort)) { interrupted = g_stop.load(); aborted = !interrupted; }
    stop_workers();
    snaps.push_back(sample());
    return !interrupted && !aborted;
}

// ---------------------------------------------------------------- v3.2 CPU engine
struct V32Slot {
    V32StubControl ctl;
    std::mutex mu;
    u64 completed = 0, pub_nodes = 0, pub_seq = 0;
    Clock::time_point pub_t = Clock::now();
    bool active = true;
    int done = 0, bad = 0;
};

void v32_publish(void* user, const V32StubSnapshot& sn) {
    V32Slot* s = (V32Slot*)user;
    V32KernelState ks;
    if (!ogr_v32_cpu::v32_snapshot_decode(sn, ks)) return;
    const auto t = Clock::now();
    std::lock_guard<std::mutex> lk(s->mu);
    s->pub_nodes = s->completed + ks.nodes; s->pub_t = t; ++s->pub_seq;
}

struct V32Bench {
    const V32ChampionEngine& eng;
    int order;
    const std::vector<Pfx>& stubs;
    int threads, prio;
    std::vector<std::unique_ptr<V32Slot>> slots;
    std::vector<std::thread> pool;
    std::atomic<size_t> next{0};
    std::atomic<size_t> started{0};
    int sample_timeouts = 0;   // worker samples that hit the 3 s deadline (coordinator thread only)

    V32Bench(const V32ChampionEngine& e, int ord, const std::vector<Pfx>& st, int thr, int pr) : eng(e), order(ord), stubs(st), threads(thr), prio(pr) {}

    void worker(int tid) {
        worker_thread_priority(prio);
        V32Slot& slot = *slots[(size_t)tid];
        for (;;) {
            const size_t i = next.fetch_add(1);
            if (i >= stubs.size()) break;
            ++started;
            V32StubWorkunit wu{};
            V32StubSnapshot susp;
            wu.stub_id = i + 1; wu.nMarks = order; wu.diffs = stubs[i]; wu.allow_custom_order = true;
            wu.ctl = &slot.ctl; wu.publish = v32_publish; wu.publish_user = &slot; wu.suspend_out = &susp;
            const V32StubResultRecord rec = eng.run_stub(wu);
            const auto t = Clock::now();
            std::lock_guard<std::mutex> lk(slot.mu);
            if (rec.suspended) {
                V32KernelState ks;
                if (ogr_v32_cpu::v32_snapshot_decode(susp, ks)) slot.pub_nodes = slot.completed + ks.nodes;
                slot.pub_t = t; ++slot.pub_seq;
                break;
            }
            if (rec.status != ogr29_spec::StubStatus::Ok) ++slot.bad;
            slot.completed += rec.nodes; ++slot.done;
            slot.pub_nodes = slot.completed; slot.pub_t = t; ++slot.pub_seq;
        }
        std::lock_guard<std::mutex> lk(slot.mu);
        slot.active = false;
    }

    void start() {
        const int n = (int)std::min<size_t>((size_t)threads, stubs.size());
        for (int t = 0; t < n; ++t) slots.emplace_back(new V32Slot());
        for (int t = 0; t < n; ++t) pool.emplace_back(&V32Bench::worker, this, t);
    }

    Snap read_all() {
        Snap s;
        for (auto& sl : slots) { std::lock_guard<std::mutex> lk(sl->mu); s.n.push_back(sl->pub_nodes); s.t.push_back(sl->pub_t); }
        return s;
    }

    // Asks every running stub to publish its exact state (cooperative snapshot at the next poll) and returns the counts.
    Snap sample() {
        std::vector<u64> seq0;
        for (auto& sl : slots) { std::lock_guard<std::mutex> lk(sl->mu); seq0.push_back(sl->pub_seq); }
        for (auto& sl : slots) sl->ctl.snap_gen.fetch_add(1);
        const auto deadline = Clock::now() + std::chrono::milliseconds(g_sample_deadline_ms);
        for (size_t k = 0; k < slots.size(); ++k) {
            for (;;) {
                { std::lock_guard<std::mutex> lk(slots[k]->mu); if (slots[k]->pub_seq > seq0[k] || !slots[k]->active) break; }
                if (Clock::now() > deadline) { ++sample_timeouts; break; }   // stale count of this worker: the result is flagged invalid
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        }
        return read_all();
    }

    void stop_and_join() {
        for (auto& sl : slots) sl->ctl.stop.store(true);
        next.store(stubs.size());
        for (auto& t : pool) t.join();
        pool.clear();
    }
};

GoldenRun v32_golden(const V32ChampionEngine& eng, int threads, int prio) {
    GoldenRun g;
    const auto t0 = Clock::now();
    struct Item { const ogr29_spec::GoldenConsensusVector* v; bool o30; };
    std::vector<Item> items;
    for (const auto& v : ogr29_spec::GOLDEN_VECTORS_20) items.push_back({&v, false});
    for (const auto& v : ogr29_spec::GOLDEN_VECTORS_OGR30) items.push_back({&v, true});
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.v->flege_nodes > b.v->flege_nodes; });
    std::vector<V32StubResultRecord> res(items.size());
    run_parallel(threads, items.size(), prio, [&](size_t i) {
        V32StubWorkunit wu{};
        wu.stub_id = (u64)items[i].v->id; wu.nMarks = items[i].v->marks; wu.diffs.assign(items[i].v->diffs, items[i].v->diffs + items[i].v->length);
        res[i] = eng.run_stub(wu);
    });
    g.ok = true;
    std::string bad;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& v = *items[i].v;
        const auto& r = res[i];
        u64 &n = items[i].o30 ? g.nodes30 : g.nodes20, &f = items[i].o30 ? g.found30 : g.found20, &d = items[i].o30 ? g.dig30 : g.dig20;
        n += r.nodes; f += r.found; d ^= r.solution_digest;
        const bool vec_ok = r.status == ogr29_spec::StubStatus::Ok && (r.nodes == golden_v32::NODES[v.id - 1]) && r.found == v.expected_found &&
                            (!v.expected_found || r.first_len == v.expected_first_len);
        if (!vec_ok) { g.ok = false; bad += " vector" + std::to_string(v.id); }
    }
    g.sec = secs(t0, Clock::now());
    if (g_inject_failure) g.ok = false;
    char b[512];
    const bool d30 = !GOLD30_DIGEST_KNOWN || g.dig30 == GOLD30_DIGEST;
    if (g.nodes20 != GOLD20_V32_NODES || g.nodes30 != GOLD30_V32_NODES || g.found20 != GOLD20_FOUND || g.found30 != GOLD30_FOUND || g.dig20 != GOLD20_DIGEST || !d30) g.ok = false;
    std::snprintf(b, sizeof b, "golden-20: %s nodes (expect %s), found %llu, digest 0x%016llX; OGR-30 fixtures: %s nodes (expect %s), found %llu, digest 0x%016llX%s",
                  with_commas(g.nodes20).c_str(), with_commas(GOLD20_V32_NODES).c_str(), (unsigned long long)g.found20, (unsigned long long)g.dig20,
                  with_commas(g.nodes30).c_str(), with_commas(GOLD30_V32_NODES).c_str(), (unsigned long long)g.found30, (unsigned long long)g.dig30,
                  bad.empty() ? "" : (" | per-vector mismatch:" + bad).c_str());
    g.detail = b;
    g.done = true;
    return g;
}

// ---------------------------------------------------------------- FLEGE-pruning assembly cores
#ifdef OGR_BENCH_ASM
using cj1::State;
using cj1::u16;
using Core = cj1::Core;

bool cpu_has_lzcnt() {
#ifdef _WIN32
    int r[4]; __cpuid(r, (int)0x80000000);
    if ((unsigned)r[0] < 0x80000001u) return false;
    __cpuid(r, (int)0x80000001);
    return (r[2] >> 5) & 1;
#else
    unsigned a, b, c, d;
    return __get_cpuid(0x80000001u, &a, &b, &c, &d) && ((c >> 5) & 1);
#endif
}

bool verify_ruler(const int* marks, int n, int max_len) {
    if (marks[0] != 0 || marks[n - 1] > max_len) return false;
    std::vector<char> seen((size_t)max_len + 1, 0);
    for (int i = 0; i < n; ++i) {
        if (i && marks[i] <= marks[i - 1]) return false;
        for (int j = 0; j < i; ++j) { const int d = marks[i] - marks[j]; if (d > max_len || seen[d]) return false; seen[d] = 1; }
    }
    return true;
}

struct AsmCtx {
    std::vector<u16> seed;
    int cols = 0;
    std::map<int, cj1::LimitTable> tables;
    cj1::CycleFn fn = nullptr;
    Core core = Core::Sse2;
    int slice = 1 << 21;

    bool load_seed(const std::string& dir_arg, const std::string& file_arg, std::string& err) {
        const std::string dir = dir_arg.empty() ? ogr_cache32::default_dir() : dir_arg;
        const std::string f = file_arg.empty() ? (std::filesystem::path(dir) / "choose16.bin").string() : file_arg;
        uint32_t c = 0;
        std::string e1;
        if (ogr_cache32::load_choose16(f, seed, c, &e1)) {
            cols = (int)c;
            if (cols >= 15 && ogr_cache32::fletcher16(seed.data(), seed.size()) != ogr_cache32::FLETCHER16_CHOOSE) { err = "choose16 Fletcher-16 mismatch: " + f; return false; }
            return true;
        }
        if (file_arg.empty()) {
            ogr_cache32::Cache cache;
            std::string e2;
            const std::string tf = (std::filesystem::path(dir) / "ogr_v32_b16.tables").string();
            if (ogr_cache32::load(tf.c_str(), 16, cache, &e2, 1, 4)) { seed.assign(cache.choose16, cache.choose16 + 65536 * 16); cols = 15; return true; }
            err = e1 + "; " + tf + ": " + e2;
        } else err = e1;
        return false;
    }
    bool add_order(int order, std::string& err) {
        if (tables.count(order)) return true;
        if (order < 4 || order > 29) { err = "the assembly cores support orders 4..29"; return false; }
        cj1::LimitTable t;
        if (!t.build(order, seed.data(), cols, ogr_cache32::PROVEN_LB, ogr_cache32::TARGET_LEN)) { err = "choose16 has too few columns for order " + std::to_string(order); return false; }
        tables[order] = std::move(t);
        return true;
    }
};

struct AsmRec { u64 nodes = 0, found = 0, digest = 0; int first_len = 0; };

// Runs one stub to completion (golden check): continues after every solution.
AsmRec asm_complete_stub(const AsmCtx& C, int order, const Pfx& diffs) {
    AsmRec acc;
    const cj1::LimitTable& T = C.tables.at(order);
    State* st = new State;
    if (!cj1::make_state(*st, T, diffs.data(), (int)diffs.size())) { delete st; return acc; }
    for (;;) {
        int nodes = C.slice;
        st->depth = C.fn(st, &nodes, T.lim.data());
        acc.nodes += (u64)nodes;
        if (st->depth == st->maxdepthm1 && nodes != C.slice) {
            int marks[32];
            marks[0] = 0;
            for (int i = 1; i <= st->maxdepthm1; ++i) marks[i] = st->levels[i].mark;
            if (verify_ruler(marks, st->maxdepth, st->max)) {
                if (acc.found == 0) acc.first_len = marks[st->maxdepthm1];
                ++acc.found;
                acc.digest ^= ogr29_spec::hash_ruler_marks(0ULL, marks, st->maxdepth);
            }
        } else if (st->depth <= st->stopdepth) break;
    }
    delete st;
    return acc;
}

GoldenRun asm_golden(AsmCtx& C, int threads, int prio, std::string& err) {
    GoldenRun g;
    const auto t0 = Clock::now();
    for (const auto& v : ogr29_spec::GOLDEN_VECTORS_20) if (!C.add_order(v.marks, err)) return g;
    std::vector<const ogr29_spec::GoldenConsensusVector*> items;
    for (const auto& v : ogr29_spec::GOLDEN_VECTORS_20) items.push_back(&v);
    std::stable_sort(items.begin(), items.end(), [](const ogr29_spec::GoldenConsensusVector* a, const ogr29_spec::GoldenConsensusVector* b) { return a->flege_nodes > b->flege_nodes; });
    std::vector<AsmRec> res(items.size());
    run_parallel(threads, items.size(), prio, [&](size_t i) { res[i] = asm_complete_stub(C, items[i]->marks, Pfx(items[i]->diffs, items[i]->diffs + items[i]->length)); });
    g.ok = true;
    std::string bad;
    for (size_t i = 0; i < items.size(); ++i) {
        g.nodes20 += res[i].nodes; g.found20 += res[i].found; g.dig20 ^= res[i].digest;
        if (res[i].found != items[i]->expected_found || (items[i]->expected_found && res[i].first_len != items[i]->expected_first_len)) { g.ok = false; bad += " vector" + std::to_string(items[i]->id); }
    }
    if (g.nodes20 != GOLD20_ASM_NODES || g.found20 != GOLD20_FOUND || g.dig20 != GOLD20_DIGEST) g.ok = false;
    g.sec = secs(t0, Clock::now());
    if (g_inject_failure) g.ok = false;
    char b[400];
    std::snprintf(b, sizeof b, "golden-20: %s nodes (expect %s), found %llu, digest 0x%016llX (same rulers as the v3.2 engines)%s", with_commas(g.nodes20).c_str(),
                  with_commas(GOLD20_ASM_NODES).c_str(), (unsigned long long)g.found20, (unsigned long long)g.dig20, bad.empty() ? "" : (" | per-vector mismatch:" + bad).c_str());
    g.detail = b;
    g.done = true;
    return g;
}

struct AsmSlot {
    std::mutex mu;
    u64 nodes = 0;
    Clock::time_point t = Clock::now();
    int done = 0;
};

struct AsmBench {
    AsmCtx& C;
    int order;
    const std::vector<Pfx>& stubs;
    int threads, prio;
    std::vector<std::unique_ptr<AsmSlot>> slots;
    std::vector<std::thread> pool;
    std::atomic<size_t> next{0}, started{0};
    std::atomic<bool> stop{false}, failed{false};   // failed: make_state rejected a stub (error, not a completed stub)
    std::atomic<int> state_failures{0};

    AsmBench(AsmCtx& c, int ord, const std::vector<Pfx>& st, int thr, int pr) : C(c), order(ord), stubs(st), threads(thr), prio(pr) {}

    // Accounting: a slice (2^21 nodes) cannot be interrupted, so a worker publishes (cumulative nodes, time) together after every slice,
    // also after the slice that was running when the stop was raised (the stop is checked only between slices). The window of a worker runs
    // from its last publication before the start sample to its last publication after the stop: nodes and time always describe the same
    // slice boundaries, so no partial slice is counted without its time and none is timed without its nodes (no bias, only a window that is
    // up to about one slice longer than requested at each end; `window_sec` is the real length).
    void worker(int tid) {
        worker_thread_priority(prio);
        AsmSlot& slot = *slots[(size_t)tid];
        const cj1::LimitTable& T = C.tables.at(order);
        State* st = new State;
        u64 base = 0;
        while (!stop.load()) {
            const size_t i = next.fetch_add(1);
            if (i >= stubs.size()) break;
            ++started;
            if (g_inject_asm_state_failure || !cj1::make_state(*st, T, stubs[i].data(), (int)stubs[i].size())) { ++state_failures; failed.store(true); stop.store(true); break; }
            u64 acc = 0;
            bool finished = false;
            while (!stop.load()) {
                int nodes = C.slice;
                st->depth = C.fn(st, &nodes, T.lim.data());
                acc += (u64)nodes;
                const auto t = Clock::now();
                {
                    std::lock_guard<std::mutex> lk(slot.mu);
                    slot.nodes = base + acc; slot.t = t;
                }
                if (!(st->depth == st->maxdepthm1 && nodes != C.slice) && st->depth <= st->stopdepth) { finished = true; break; }
            }
            base += acc;
            if (finished) { std::lock_guard<std::mutex> lk(slot.mu); ++slot.done; }
        }
        delete st;
    }

    void start() {
        const int n = (int)std::min<size_t>((size_t)threads, stubs.size());
        for (int t = 0; t < n; ++t) slots.emplace_back(new AsmSlot());
        for (int t = 0; t < n; ++t) pool.emplace_back(&AsmBench::worker, this, t);
    }
    Snap sample() {
        Snap s;
        for (auto& sl : slots) { std::lock_guard<std::mutex> lk(sl->mu); s.n.push_back(sl->nodes); s.t.push_back(sl->t); }
        return s;
    }
    void stop_and_join() { stop.store(true); next.store(stubs.size()); for (auto& t : pool) t.join(); pool.clear(); }
};

// Picks the faster of the two SSE2 cores on a real bench stub (two probes of 2^24 nodes each, excluded from the window).
Core pick_core(AsmCtx& C, const std::string& want, int order, const Pfx& probe_stub, std::string& err) {
    const bool lz = cpu_has_lzcnt();
    if (want == "generic") return Core::Generic;
    if (want == "sse2") return Core::Sse2;
    if (want == "sse2-lzcnt") { if (!lz) err = "this CPU has no LZCNT; the sse2-lzcnt core would silently compute wrong shifts"; return Core::Sse2Lzcnt; }
    if (!lz) return Core::Sse2;
    const cj1::LimitTable& T = C.tables.at(order);
    State* st = new State;
    double t[2] = {0, 0};
    if (cj1::make_state(*st, T, probe_stub.data(), (int)probe_stub.size())) {
        for (int round = 0; round < 2; ++round)
            for (int c = 0; c < 2; ++c) {
                State* s = new State(*st);
                int nodes = 1 << 24;
                const auto t0 = Clock::now();
                cj1::core_fn(c ? Core::Sse2Lzcnt : Core::Sse2)(s, &nodes, T.lim.data());
                t[c] += secs(t0, Clock::now());
                delete s;
            }
    }
    delete st;
    return t[1] < t[0] ? Core::Sse2Lzcnt : Core::Sse2;
}
#endif  // OGR_BENCH_ASM

// ---------------------------------------------------------------- run one engine
struct Context {
    Args a;
    int order = 0;
    std::vector<Pfx> stubs;
    std::string work_desc;
    int threads = 1;
    V32ChampionEngine eng;
    bool eng_ready = false;
    double eng_tables_sec = 0;
    GoldenRun v32_gold, asm_gold;
    bool interrupted = false;
    int rc = 0;
#ifdef OGR_BENCH_ASM
    AsmCtx asmc;
    bool asm_ready = false;
    double asm_tables_sec = 0;
    std::string asm_err;
#endif
};

bool ensure_v32(Context& cx, std::string& err) {
    if (cx.eng_ready) return true;
    const auto t0 = Clock::now();
    if (!cx.eng.init_cached(16, &err, cx.a.cache_dir, cx.a.choose16)) return false;
    if (cx.order > 0 && cx.order < ogr29_spec::MIN_CANON_MARKS && !cx.eng.build_custom_order(cx.order, ogr29_spec::PROVEN_OGR_LB[cx.order - 1], &err)) return false;
    cx.eng_tables_sec = secs(t0, Clock::now());
    cx.eng_ready = true;
    return true;
}

void finish_window(EngineResult& er, const WindowStats& w, double warm_sec, bool interrupted, size_t started, int completed) {
    er.warmup_sec = warm_sec; er.window_sec = w.window_sec; er.nodes = w.nodes; er.rate = w.rate;
    er.thr_min = w.thr_min; er.thr_med = w.thr_med; er.thr_max = w.thr_max; er.int_min = w.int_min; er.int_max = w.int_max; er.intervals = w.intervals;
    er.stubs_started = started; er.stubs_completed = completed;
    er.status = interrupted ? "interrupted" : "ok";
}

EngineResult run_v32_cpu(Context& cx) {
    EngineResult er;
    er.id = "v32-cpu"; er.label = "v3.2 profile, CPU";
    er.threads = cx.threads; er.stubs_total = cx.stubs.size();
    std::string err;
    if (!ensure_v32(cx, err)) { er.status = "error"; er.message = "tables: " + err; return er; }
    er.tables_sec = cx.eng_tables_sec;
    if (cx.a.verify || cx.a.verify_only) {
        if (!cx.v32_gold.done) cx.v32_gold = v32_golden(cx.eng, cx.threads, cx.a.priority);
        er.verify.ran = true; er.verify.pass = cx.v32_gold.ok; er.verify.detail = cx.v32_gold.detail; er.verify.sec = cx.v32_gold.sec;
        out("  verify: %s  (%.1f s)\n    %s\n", er.verify.pass ? "PASS" : "FAIL", er.verify.sec, er.verify.detail.c_str());
        if (!er.verify.pass) { er.status = "verify_failed"; er.message = "golden check failed; no rate reported"; return er; }
    }
    if (cx.a.verify_only) { er.status = "ok"; er.message = "verify only"; return er; }
    out("  tables ready in %.3f s (excluded); starting %d workers, warm-up %.1f s, window %.0f s\n", er.tables_sec, (int)std::min<size_t>(cx.threads, cx.stubs.size()), cx.a.warmup, cx.a.seconds);
    V32Bench B(cx.eng, cx.order, cx.stubs, cx.threads, cx.a.priority);
    B.start();
    er.workers = (int)B.slots.size();
    std::vector<Snap> snaps;
    double warm = 0;
    bool interrupted = false;
    timed_window(cx.a, [&]() { return B.sample(); }, [&]() { B.stop_and_join(); }, snaps, warm, interrupted);
    if (snaps.empty()) { er.status = "interrupted"; er.message = "stopped during warm-up"; return er; }
    if (snaps.size() < 2) snaps.push_back(B.read_all());
    int completed = 0, bad = 0;
    for (auto& sl : B.slots) { completed += sl->done; bad += sl->bad; }
    finish_window(er, window_stats(snaps), warm, interrupted, B.started.load(), completed);
    if (bad) { er.status = "error"; er.message = std::to_string(bad) + " stubs were rejected by the engine"; }
    else if (B.sample_timeouts) {
        er.sampling_incomplete = true;
        if (er.status == "ok") { er.status = "error"; er.message = "sampling incomplete: " + std::to_string(B.sample_timeouts) + " worker count(s) were not refreshed within 3 s (stale counts); rate invalid, machine too loaded?"; }
    }
    return er;
}

#ifdef OGR_BENCH_ASM
bool ensure_asm(Context& cx, std::string& err) {
    if (cx.asm_ready) return true;
    const auto t0 = Clock::now();
    if (!cx.asmc.load_seed(cx.a.cache_dir, cx.a.choose16, err)) return false;
    if (!cx.asmc.add_order(cx.order, err)) return false;
    cx.asm_tables_sec = secs(t0, Clock::now());
    cx.asm_ready = true;
    return true;
}

EngineResult run_flege_asm(Context& cx) {
    EngineResult er;
    er.id = "flege-asm"; er.label = "FLEGE pruning, assembly cores (CPU)";
    er.threads = cx.threads; er.stubs_total = cx.stubs.size();
    std::string err;
    if (!ensure_asm(cx, err)) { er.status = "error"; er.message = "tables: " + err; return er; }
    er.tables_sec = cx.asm_tables_sec;
    const auto t1 = Clock::now();
    cx.asmc.core = pick_core(cx.asmc, cx.a.asm_core, cx.order, cx.stubs[0], err);
    if (!err.empty()) { er.status = "error"; er.message = err; return er; }
    cx.asmc.fn = cj1::core_fn(cx.asmc.core);
    er.core = cj1::core_name(cx.asmc.core);
    er.setup_sec = secs(t1, Clock::now());
    if (cx.a.verify || cx.a.verify_only) {
        if (!cx.asm_gold.done) cx.asm_gold = asm_golden(cx.asmc, cx.threads, cx.a.priority, err);
        if (!cx.asm_gold.done) { er.status = "error"; er.message = err; return er; }
        er.verify.ran = true; er.verify.pass = cx.asm_gold.ok; er.verify.detail = cx.asm_gold.detail; er.verify.sec = cx.asm_gold.sec;
        out("  verify: %s  (%.1f s)\n    %s\n", er.verify.pass ? "PASS" : "FAIL", er.verify.sec, er.verify.detail.c_str());
        if (!er.verify.pass) { er.status = "verify_failed"; er.message = "golden check failed; no rate reported"; return er; }
    }
    if (cx.a.verify_only) { er.status = "ok"; er.message = "verify only"; return er; }
    out("  tables ready in %.3f s, core %s selected in %.3f s (both excluded); starting %d workers, warm-up %.1f s, window %.0f s\n", er.tables_sec,
           er.core.c_str(), er.setup_sec, (int)std::min<size_t>(cx.threads, cx.stubs.size()), cx.a.warmup, cx.a.seconds);
    AsmBench B(cx.asmc, cx.order, cx.stubs, cx.threads, cx.a.priority);
    B.start();
    er.workers = (int)B.slots.size();
    std::vector<Snap> snaps;
    double warm = 0;
    bool interrupted = false;
    timed_window(cx.a, [&]() { return B.sample(); }, [&]() { B.stop_and_join(); }, snaps, warm, interrupted, &B.failed);
    if (B.failed.load()) { er.status = "error"; er.message = "make_state rejected " + std::to_string(B.state_failures.load()) + " stub(s) (invalid stub for the assembly core); no rate reported"; return er; }
    if (snaps.empty()) { er.status = "interrupted"; er.message = "stopped during warm-up"; return er; }
    if (snaps.size() < 2) snaps.push_back(B.sample());
    int completed = 0;
    for (auto& sl : B.slots) completed += sl->done;
    finish_window(er, window_stats(snaps), warm, interrupted, B.started.load(), completed);
    return er;
}
#endif

#ifdef OGR_BENCH_GPU
EngineResult run_v32_gpu(Context& cx) {
    EngineResult er;
    er.id = "v32-gpu"; er.label = "v3.2 profile, CUDA";
    er.stubs_total = cx.stubs.size();
    ogr_bench_gpu_v32::Params p;
    p.order = cx.order; p.stubs = cx.stubs; p.device = cx.a.gpu; p.quota = cx.a.quota; p.pool = cx.a.pool;
    p.exp_nodes = GOLD20_V32_NODES + GOLD30_V32_NODES; p.exp_found = GOLD20_FOUND + GOLD30_FOUND; p.exp_digest = GOLD20_DIGEST ^ GOLD30_DIGEST; p.check_digest = GOLD30_DIGEST_KNOWN;
    p.warmup = cx.a.warmup; p.seconds = cx.a.seconds; p.verify = cx.a.verify || cx.a.verify_only; p.cache_dir = cx.a.cache_dir; p.choose16 = cx.a.choose16; p.quiet = cx.a.quiet;
    if (cx.a.verify_only) p.seconds = 0;
    if (cx.a.inject_failure) ++p.exp_nodes;
    ogr_bench_gpu_v32::Result r;
    const int rc = ogr_bench_gpu_v32::run(p, r);
    er.info = r.info;
    er.tables_sec = r.tables_sec; er.setup_sec = r.upload_sec;
    if (r.verify_ran) {
        er.verify.ran = true; er.verify.pass = r.verify_pass; er.verify.detail = r.verify_detail; er.verify.sec = r.verify_sec;
        out("  verify: %s  (%.1f s)\n    %s\n", er.verify.pass ? "PASS" : "FAIL", er.verify.sec, er.verify.detail.c_str());
    }
    if (rc != 0) { er.status = (rc == 3 && r.err.find("no CUDA") != std::string::npos) ? "unavailable" : "error"; er.message = r.err; return er; }
    if (r.verify_ran && !r.verify_pass) { er.status = "verify_failed"; er.message = "golden check failed; no rate reported"; return er; }
    if (cx.a.verify_only) { er.status = "ok"; er.message = "verify only"; return er; }
    er.workers = 1; er.threads = 1;
    er.warmup_sec = r.warmup_sec; er.window_sec = r.window_sec; er.nodes = r.nodes;
    er.rate = r.window_sec > 0 ? (double)r.nodes / r.window_sec : 0.0;
    er.int_min = r.int_min; er.int_max = r.int_max; er.intervals = r.intervals;
    er.stubs_started = (size_t)r.stubs_started; er.stubs_completed = r.stubs_completed;
    er.status = r.interrupted ? "interrupted" : r.ok ? "ok" : "error";
    if (er.status == "error") er.message = "no timed window was measured (the GPU queue ended early)";
    return er;
}
#endif

// ---------------------------------------------------------------- reporting
std::string utc_now() {
    const time_t t = std::time(nullptr);
    char b[40];
    std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&t));
    return b;
}

// Node reduction (FLEGE nodes / v3.2 nodes) of one fixed-work set run to completion with both pruning rules.
struct RatioEntry {
    std::string key, desc;
    u64 flege = 0, v32 = 0;
    bool have = false, flege_measured = false, v32_measured = false;
    double ratio() const { return v32 ? (double)flege / (double)v32 : 0.0; }
};

bool is_gpu(const EngineResult& e) { return e.id == "v32-gpu"; }
bool is_flege(const EngineResult& e) { return e.id == "flege-asm"; }
const char* pruning_of(const std::string& id) { return id == "flege-asm" ? "FLEGE-pruned nodes" : "v3.2-pruned nodes"; }
bool has_rate(const EngineResult& e) { return e.status == "ok" && e.window_sec > 0 && e.rate > 0 && !e.sampling_incomplete; }

void emit_engine_json(Json& j, const EngineResult& e) {
    j.open_obj();
    j.str("engine", e.id); j.str("label", e.label); j.str("status", e.status);
    if (!e.message.empty()) j.str("message", e.message);
    j.str("kind", is_gpu(e) ? "gpu" : "cpu"); j.str("pruning", e.pruning);
    j.i64("threads", (u64)e.threads); j.i64("workers", (u64)e.workers);
    j.boolean("sampling_incomplete", e.sampling_incomplete);
    if (!e.core.empty()) j.str("core", e.core);
    j.num("tables_sec", e.tables_sec); j.num("setup_sec", e.setup_sec);
    j.open_obj("verify");
    j.boolean("ran", e.verify.ran);
    if (e.verify.ran) { j.boolean("pass", e.verify.pass); j.str("detail", e.verify.detail); j.num("sec", e.verify.sec); }
    j.close_obj();
    if (e.status == "ok" && e.window_sec > 0) {
        j.num("warmup_sec", e.warmup_sec); j.num("window_sec", e.window_sec);
        j.i64("nodes", e.nodes); j.num("nodes_per_sec", e.rate);
        j.num("interval_rate_min", e.int_min); j.num("interval_rate_max", e.int_max); j.i64("intervals", (u64)e.intervals);
        if (e.thr_max > 0) { j.num("thread_rate_min", e.thr_min); j.num("thread_rate_median", e.thr_med); j.num("thread_rate_max", e.thr_max); }
        j.i64("stubs_total", e.stubs_total); j.i64("stubs_started", e.stubs_started); j.i64("stubs_completed", (u64)e.stubs_completed);
    }
    j.open_obj("info");
    for (auto& kv : e.info) j.str(kv.first.c_str(), kv.second.c_str());
    j.close_obj();
    j.close_obj();
}

// Runs a list of stubs to completion on the v3.2 CPU engine / the assembly cores (fixed-work node-reduction sample).
GoldenRun v32_sample(const V32ChampionEngine& eng, int order, const std::vector<Pfx>& list, int threads, int prio) {
    GoldenRun g;
    const auto t0 = Clock::now();
    std::vector<V32StubResultRecord> res(list.size());
    run_parallel(threads, list.size(), prio, [&](size_t i) {
        V32StubWorkunit wu{};
        wu.stub_id = i + 1; wu.nMarks = order; wu.diffs = list[i]; wu.allow_custom_order = true;
        res[i] = eng.run_stub(wu);
    });
    g.ok = true;
    for (auto& r : res) { g.ok = g.ok && r.status == ogr29_spec::StubStatus::Ok; g.nodes20 += r.nodes; g.found20 += r.found; g.dig20 ^= r.solution_digest; }
    g.sec = secs(t0, Clock::now());
    g.done = true;
    return g;
}

#ifdef OGR_BENCH_ASM
GoldenRun asm_sample(AsmCtx& C, int order, const std::vector<Pfx>& list, int threads, int prio) {
    GoldenRun g;
    const auto t0 = Clock::now();
    std::vector<AsmRec> res(list.size());
    run_parallel(threads, list.size(), prio, [&](size_t i) { res[i] = asm_complete_stub(C, order, list[i]); });
    for (auto& r : res) { g.nodes20 += r.nodes; g.found20 += r.found; g.dig20 ^= r.digest; }
    g.ok = true;
    g.sec = secs(t0, Clock::now());
    g.done = true;
    return g;
}
#endif

// ---------------------------------------------------------------- estimates (inputs: bench_estimates.h)
struct RatioUse {
    const SurveyRow* row = nullptr;
    bool override_ = false;
    double ratio = 0, lo = 0, hi = 0, work_lo = 0, work_hi = 0;   // lo/hi/work_*: 0 = none
};

RatioUse make_ratio(int order, double override_value) {
    RatioUse u;
    u.row = survey_row32(order);
    u.override_ = override_value > 0;
    if (u.override_) u.ratio = override_value;
    else { u.ratio = u.row->ratio; u.lo = u.row->ratio_lo; u.hi = u.row->ratio_hi; u.work_lo = u.row->ratio_work_lo; u.work_hi = u.row->ratio_work_hi; }
    return u;
}

std::string fmt_big(double v) {
    char b[48];
    if (v >= 1000) return with_commas((u64)(v + 0.5));
    std::snprintf(b, sizeof b, v >= 100 ? "%.0f" : v >= 10 ? "%.1f" : "%.2f", v);
    return b;
}
std::string fmt_g(double v, int sig = 4) { char b[48]; std::snprintf(b, sizeof b, "%.*g", sig, v); return b; }
std::string fmt_exa_span(const Span& s) { return fmt_g(s.mid, 5) + " Exa [" + fmt_g(s.lo, 4) + ", " + fmt_g(s.hi, 4) + "]"; }
std::string fmt_duration(double sec) { return fmt_big(sec / SEC_PER_YEAR) + " years (" + fmt_big(sec / SEC_PER_DAY) + " days)"; }

std::string who(const EngineResult& e, int gpu_index) {
    if (is_gpu(e)) {
        std::string name;
        for (auto& kv : e.info) if (kv.first == "gpu_name") name = kv.second;
        return "GPU " + std::to_string(gpu_index) + (name.empty() ? "" : " (" + name + ")");
    }
    return std::to_string(e.threads) + " threads";
}

Span exa_span_scaled(const Span& s, double k) { return {s.mid * k, s.lo * k, s.hi * k}; }
Span time_span(const Span& exa, int passes, double rate) { return {project_seconds(exa.mid, passes, rate), project_seconds(exa.lo, passes, rate), project_seconds(exa.hi, passes, rate)}; }

void print_estimates(const std::vector<EngineResult>& results, const Args& a, const RatioUse& ru, const std::vector<RatioEntry>& ratios, int gpu_index, bool interrupted) {
    const EngineResult *flege = nullptr;
    std::vector<const EngineResult*> v32;
    for (auto& r : results) if (has_rate(r)) { if (is_flege(r)) flege = &r; else v32.push_back(&r); }

    out("\n(2) FLEGE-EQUIVALENT ESTIMATE  [ESTIMATE, not a measurement]\n");
    out("  What the measured v3.2 rate would be if counted in FLEGE-pruned nodes: v3.2 nodes/s x (FLEGE nodes / v3.2 nodes).\n");
    if (ru.override_) out("  Ratio used: %.4g  ** OVERRIDE (--ratio): user supplied, not the survey value **\n", ru.ratio);
    else {
        out("  Ratio used: %.4g = survey, full-tree OGR-%d", ru.ratio, ru.row->order);
        if (ru.lo > 0) out(", bracket %.4g-%.4g", ru.lo, ru.hi);
        if (ru.work_lo > 0) out(", working range %.4gx-%.4gx", ru.work_lo, ru.work_hi);
        out("\n");
    }
    if (interrupted) out("  (not computed: the run was interrupted)\n");
    else if (v32.empty()) out("  No v3.2 engine was measured in this run (nothing to convert): run --engine all, or --engine v32-cpu / v32-gpu.\n");
    for (const EngineResult* e : v32) {
        out("  %-9s %s x %.4g = %s FLEGE-equivalent nodes/s", e->id.c_str(), si_rate(e->rate).c_str(), ru.ratio, si_rate(e->rate * ru.ratio).c_str());
        if (ru.lo > 0) out("   [bracket %s - %s]", si_rate(e->rate * ru.lo).c_str(), si_rate(e->rate * ru.hi).c_str());
        if (ru.work_lo > 0) out("   [working range %s - %s]", si_rate(e->rate * ru.work_lo).c_str(), si_rate(e->rate * ru.work_hi).c_str());
        out("\n");
    }
    if (flege) out("  flege-asm already counts FLEGE-pruned nodes: its measured rate needs no conversion.\n");
    out("  Other ratios, for context (they are NOT used above):\n");
    for (const SurveyRow& r : SURVEY_TABLE) if (r.order != ru.row->order || ru.override_) out("    survey, full-tree OGR-%d: %.4gx\n", r.order, r.ratio);
    for (const ContextRatio& c : CONTEXT_RATIOS) out("    %s: %.4gx (%s)\n", c.name, c.ratio, c.note);
    if (!ratios.empty()) {
        out("  Measured in this run on fixed work (both rules run to completion; --no-ratio skips):\n");
        for (auto& r : ratios)
            out("    %-13s FLEGE %s (%s) / v3.2 %s (%s) = %.2fx   [%s]\n", r.key.c_str(), with_commas(r.flege).c_str(), r.flege_measured ? "measured" : "recorded", with_commas(r.v32).c_str(), r.v32_measured ? "measured" : "recorded", r.ratio(), r.desc.c_str());
    }
    out("  The ratio depends strongly on the stub mix, the order and where the space is cut: the full-tree value is the right one for a whole project;\n"
        "  it is not a measurement of the stubs timed above (those are the heavy early order-21 region, where pruning helps least).\n");

    out("\n(3) PROJECT-SIZE ESTIMATE, OGR-28 / 29 / 30  [ESTIMATE, not a measurement]\n");
    out("  FLEGE = previous cores (FLEGE pruning); v3.2 = new core, new pruning. Node totals: %s; brackets in [low, high].\n", SURVEY_SOURCE);
    out("  Passes: %d (distributed.net verified each stub twice; --passes N). Time on this machine = nodes x passes / measured rate of the engine.\n", a.passes);
    for (const SurveyRow& r : SURVEY_TABLE) {
        out("\n  OGR-%d\n", r.order);
        out("    nodes, single pass : FLEGE %s | v3.2 %s\n", fmt_exa_span(r.flege_exa).c_str(), fmt_exa_span(r.v32_exa).c_str());
        out("    nodes, %d pass(es)  : FLEGE %s | v3.2 %s\n", a.passes, fmt_exa_span(exa_span_scaled(r.flege_exa, a.passes)).c_str(), fmt_exa_span(exa_span_scaled(r.v32_exa, a.passes)).c_str());
        if (r.v32_work_lo > 0) out("    v3.2 working range (single pass): %.4g-%.4g Exa\n", r.v32_work_lo, r.v32_work_hi);
        if (interrupted) continue;
        auto side = [&](const EngineResult* e, const char* what, const Span& exa) {
            const Span t = time_span(exa, a.passes, e->rate);
            const bool gpu = is_gpu(*e);
            out("    on this machine, %s nodes, engine %s (%s, %s%s):\n", what, e->id.c_str(), who(*e, gpu_index).c_str(), si_rate(e->rate).c_str(),
                gpu ? "" : (", " + si_rate(e->rate / std::max(1, e->threads)) + " per thread").c_str());
            const char* nm[3] = {"low ", "mid ", "high"};
            const double sec[3] = {t.lo, t.mid, t.hi};
            for (int k = 0; k < 3; ++k) {
                const double years = sec[k] / SEC_PER_YEAR;
                out("      %s: %s = %s %s-years\n", nm[k], fmt_duration(sec[k]).c_str(), fmt_big(gpu ? years : years * e->threads).c_str(), gpu ? "GPU" : "CPU-core");
            }
        };
        if (flege) side(flege, "FLEGE", r.flege_exa);
        for (const EngineResult* e : v32) side(e, "v3.2", r.v32_exa);
        if (r.order == 30) out("    OGR-30 runs on the 384-bit profile, which may be about %.0f%% slower than the 320-bit rate measured here (assumption, not measured; times above are not adjusted).\n", OGR30_384_SLOWDOWN * 100);
    }
    if (!interrupted) {
        if (!flege) out("\n  FLEGE side not shown: flege-asm was not measured in this run.\n");
        if (v32.empty()) out("\n  v3.2 side not shown: no v3.2 engine was measured in this run.\n");
        if (!flege || v32.empty()) out("  Run --engine all (every engine of the build, one after the other) to see both sides.\n");
    }
    out("\n  This is a projection from estimated node totals and from a rate measured on heavy order-21 stubs. The average rate over a full tree differs\n"
        "  (for example 0.75 vs 1.15 Gnodes/s on an RTX 4070 between OGR-29-type and order-20 stubs). It assumes this one machine at the measured rate,\n"
        "  with no downtime and no verification overhead. The low/mid/high rows apply the survey bracket of the node total only.\n");
}

void emit_span(Json& j, const char* k, const Span& s) { j.open_obj(k); j.num("mid", s.mid); j.num("low", s.lo); j.num("high", s.hi); j.close_obj(); }

void emit_estimates_json(Json& j, const std::vector<EngineResult>& results, const Args& a, const RatioUse& ru, bool interrupted) {
    const EngineResult* flege = nullptr;
    std::vector<const EngineResult*> v32;
    for (auto& r : results) if (has_rate(r) && !interrupted) { if (is_flege(r)) flege = &r; else v32.push_back(&r); }
    j.open_obj("estimates");
    j.str("basis", std::string("ESTIMATES, not measurements. Inputs: the measured rates above, the survey ratio and node totals of bench_estimates.h (") + SURVEY_SOURCE +
                   "). Raw nodes/s of different pruning rules are different quantities.");
    j.open_obj("flege_equivalent");
    j.str("basis", "v3.2 nodes/s x (FLEGE nodes / v3.2 nodes); ratio from the survey (full tree) unless overridden");
    j.i64("ratio_order", (u64)ru.row->order);
    j.num("ratio", ru.ratio);
    j.str("ratio_source", ru.override_ ? "override (--ratio)" : "survey, full-tree OGR-" + std::to_string(ru.row->order));
    j.boolean("ratio_overridden", ru.override_);
    if (ru.lo > 0) { j.num("ratio_bracket_low", ru.lo); j.num("ratio_bracket_high", ru.hi); }
    if (ru.work_lo > 0) { j.num("ratio_working_low", ru.work_lo); j.num("ratio_working_high", ru.work_hi); }
    j.open_arr("engines");
    for (const EngineResult* e : v32) {
        j.open_obj();
        j.str("engine", e->id); j.num("measured_nodes_per_sec", e->rate); j.num("flege_equivalent_nodes_per_sec", e->rate * ru.ratio);
        if (ru.lo > 0) { j.num("bracket_low", e->rate * ru.lo); j.num("bracket_high", e->rate * ru.hi); }
        if (ru.work_lo > 0) { j.num("working_low", e->rate * ru.work_lo); j.num("working_high", e->rate * ru.work_hi); }
        j.close_obj();
    }
    j.close_arr();
    j.open_arr("context_ratios");
    for (const SurveyRow& r : SURVEY_TABLE) {
        j.open_obj(); j.str("name", "survey, full-tree OGR-" + std::to_string(r.order)); j.num("flege_over_v32", r.ratio); j.close_obj();
    }
    for (const ContextRatio& c : CONTEXT_RATIOS) { j.open_obj(); j.str("name", c.name); j.num("flege_over_v32", c.ratio); j.str("note", c.note); j.close_obj(); }
    j.close_arr();
    j.close_obj();
    j.open_obj("project_size");
    j.str("source", SURVEY_SOURCE);
    j.str("unit", "Exa = 1e18 nodes");
    j.i64("passes", (u64)a.passes);
    j.str("basis", "time on this machine = nodes x passes / measured rate of the engine (flege-asm rate for FLEGE nodes, v3.2 engine rate for v3.2 nodes); low/mid/high apply the survey bracket of the node total");
    j.open_arr("caveats");
    j.item_str("projection from estimated node totals and from a rate measured on heavy order-21 stubs; the average rate over a full tree differs (e.g. 0.75 vs 1.15 Gnodes/s on an RTX 4070 between OGR-29-type and order-20 stubs)");
    j.item_str("single machine at the measured rate, no downtime, no verification overhead");
    j.item_str("OGR-30 on the 384-bit profile may be about 7% slower than the rate measured here (assumption, not measured; not applied)");
    j.close_arr();
    j.open_arr("orders");
    for (const SurveyRow& r : SURVEY_TABLE) {
        j.open_obj();
        j.i64("order", (u64)r.order);
        for (int side = 0; side < 2; ++side) {
            const Span& exa = side == 0 ? r.flege_exa : r.v32_exa;
            j.open_obj(side == 0 ? "flege" : "v32");
            emit_span(j, "exa_single_pass", exa);
            emit_span(j, "exa_all_passes", exa_span_scaled(exa, a.passes));
            if (side == 1 && r.v32_work_lo > 0) { j.num("working_low_exa_single_pass", r.v32_work_lo); j.num("working_high_exa_single_pass", r.v32_work_hi); }
            j.open_arr("machine_time");
            auto one = [&](const EngineResult* e) {
                const Span t = time_span(exa, a.passes, e->rate);
                const bool gpu = is_gpu(*e);
                j.open_obj();
                j.str("engine", e->id); j.str("kind", gpu ? "gpu" : "cpu"); j.num("nodes_per_sec", e->rate); j.i64("threads", (u64)e->threads);
                if (!gpu) j.num("nodes_per_sec_per_thread", e->rate / std::max(1, e->threads));
                emit_span(j, "seconds", t);
                emit_span(j, "days", {t.mid / SEC_PER_DAY, t.lo / SEC_PER_DAY, t.hi / SEC_PER_DAY});
                const double k = gpu ? 1.0 : (double)e->threads;
                emit_span(j, "years", {t.mid / SEC_PER_YEAR, t.lo / SEC_PER_YEAR, t.hi / SEC_PER_YEAR});
                emit_span(j, gpu ? "gpu_years" : "cpu_core_years", {t.mid / SEC_PER_YEAR * k, t.lo / SEC_PER_YEAR * k, t.hi / SEC_PER_YEAR * k});
                j.close_obj();
            };
            if (side == 0 && flege) one(flege);
            if (side == 1) for (const EngineResult* e : v32) one(e);
            j.close_arr();
            j.close_obj();
        }
        j.close_obj();
    }
    j.close_arr();
    j.close_obj();
    j.close_obj();
}

}  // namespace

int ogr_bench_main_v32(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::unique_ptr<Context> cxp(new Context);   // the engine object is large
    Context& cx = *cxp;
    Args& a = cx.a;
    for (int i = 1; i < argc; ++i) {
        const std::string o = argv[i];
        auto val = [&]() -> const char* { if (i + 1 >= argc) { fprintf(stderr, "option %s needs a value\n", o.c_str()); std::exit(1); } return argv[++i]; };
        if (o == "--engine") a.engine = val();
        else if (o == "--seconds") a.seconds = std::max(0.0, atof(val()));
        else if (o == "--warmup") a.warmup = std::max(0.0, atof(val()));
        else if (o == "--threads") a.threads = std::max(1, atoi(val()));
        else if (o == "--gpu") a.gpu = std::max(0, atoi(val()));
        else if (o == "--quota") a.quota = std::max(1, atoi(val()));
        else if (o == "--pool") a.pool = std::max(1, atoi(val()));
        else if (o == "--verify") a.verify = true;
        else if (o == "--no-verify") a.verify = false;
        else if (o == "--verify-only") { a.verify = true; a.verify_only = true; }
        else if (o == "--no-ratio") a.ratio = false;
        else if (o == "--ratio-order") a.ratio_order = atoi(val());
        else if (o == "--ratio") { a.ratio_value = atof(val()); if (!(a.ratio_value > 0)) { fprintf(stderr, "--ratio needs a positive number\n"); return 1; } }
        else if (o == "--passes") { a.passes = atoi(val()); if (a.passes < 1) { fprintf(stderr, "--passes needs an integer >= 1\n"); return 1; } }
        else if (o == "--asm-core") a.asm_core = val();
        else if (o == "--json") a.json = val();
        else if (o == "--cache-dir") a.cache_dir = val();
        else if (o == "--choose16") a.choose16 = val();
        else if (o == "--normal") a.priority = 2;
        else if (o == "--idle") a.priority = 0;
        else if (o == "--manifest") a.manifest = val();
        else if (o == "--list-stubs") a.list_stubs = true;
        else if (o == "--sample-depth") a.sample_depth = std::max(4, atoi(val()));   // hidden: depth of the region sample
        else if (o == "--list-sample") a.list_sample = true;                              // hidden: print the region sample manifest
        else if (o == "--sample-deadline-ms") g_sample_deadline_ms = std::max(0, atoi(val()));   // test hook
        else if (o == "--inject-asm-state-failure") g_inject_asm_state_failure = true;           // test hook: make_state fails for every stub
        else if (o == "--inject-verify-failure") a.inject_failure = true;   // test hook: the golden check of every engine reports FAIL
        else if (o == "--quiet") a.quiet = true;
        else if (o == "-h" || o == "--help") { usage(); return 0; }
        else { fprintf(stderr, "unknown option %s\n", o.c_str()); usage(); return 1; }
    }
    if (!survey_row32(a.ratio_order)) { fprintf(stderr, "--ratio-order must be 28, 29 or 30\n"); return 1; }
    if (a.seconds < 1.0 && !a.verify_only) { fprintf(stderr, "--seconds must be at least 1 (use --verify-only for the golden check alone)\n"); return 1; }
    if (a.engine != "all" && a.engine != "v32-cpu" && a.engine != "v32-gpu" && a.engine != "flege-asm") { fprintf(stderr, "--engine must be v32-cpu, v32-gpu, flege-asm or all\n"); return 1; }
    if (a.asm_core != "auto" && a.asm_core != "generic" && a.asm_core != "sse2" && a.asm_core != "sse2-lzcnt") { fprintf(stderr, "--asm-core must be auto, generic, sse2 or sse2-lzcnt\n"); return 1; }
#ifndef OGR_BENCH_ASM
    if (a.engine == "flege-asm") { fprintf(stderr, "this build has no flege-asm engine (NASM was not available at build time)\n"); return 1; }
#endif
#ifndef OGR_BENCH_GPU
    if (a.engine == "v32-gpu") { fprintf(stderr, "this build has no GPU engine (nvcc was not available at build time; see README)\n"); return 1; }
#endif
    if (a.json == "-") g_out = stderr;
    g_inject_failure = a.inject_failure;
    const unsigned logical = std::max(1u, std::thread::hardware_concurrency());
    cx.threads = a.threads > 0 ? a.threads : (int)std::max(1u, std::min(18u, logical > 2 ? logical - 2 : 1u));

    // ---- work (needs no tables)
    if (!a.manifest.empty()) {
        std::string err;
        if (!read_manifest(a.manifest, cx.order, cx.stubs, err)) { fprintf(stderr, "FATAL: %s\n", err.c_str()); return 1; }
        cx.work_desc = "manifest " + a.manifest + " (" + std::to_string(cx.stubs.size()) + " stubs of order " + std::to_string(cx.order) + ")";
    } else {
        cx.order = BENCH_ORDER;
        cx.stubs = builtin_stubs();
        cx.work_desc = "built-in: " + std::to_string(cx.stubs.size()) + " heavy stubs, order " + std::to_string(BENCH_ORDER) + ", depth " + std::to_string(BENCH_DEPTH) +
                       ", gap sum <= " + std::to_string(BENCH_MAX_GAPSUM) + ", heaviest first";
    }
    if (a.list_stubs) {
        out("# order %d, %s\n", cx.order, cx.work_desc.c_str());
        for (size_t i = 0; i < cx.stubs.size(); ++i) out("%zu %s 0\n", i + 1, fmt_stub(cx.order, cx.stubs[i]).c_str());
        return 0;
    }
    if (a.list_sample) {
        const auto sm = region_sample(cx.order, cx.stubs, 3, a.sample_depth, 8);
        for (size_t i = 0; i < sm.size(); ++i) std::printf("%zu %s 0\n", i + 1, fmt_stub(cx.order, sm[i]).c_str());
        return 0;
    }
    if (cx.stubs.empty()) { fprintf(stderr, "FATAL: no stubs\n"); return 1; }
    cx.threads = std::min<int>(cx.threads, (int)cx.stubs.size());

    set_process_priority(a.priority);
#ifdef _WIN32
    SetConsoleCtrlHandler(console_handler, TRUE);
#endif
    std::signal(SIGINT, sig_handler);
    std::signal(SIGTERM, sig_handler);

    std::vector<std::string> engines;
    if (a.engine == "all") {
        engines.push_back("v32-cpu");
#ifdef OGR_BENCH_ASM
        engines.push_back("flege-asm");
#endif
#ifdef OGR_BENCH_GPU
        engines.push_back("v32-gpu");
#endif
    } else engines.push_back(a.engine);

    const std::string cpu = cpu_brand(), os = os_name();
    out("ogr_bench %s - OGR search engine benchmark (time-based; tables, upload and warm-up are never counted)\n", VERSION);
    out("machine : %s, %u logical cores, %s\n", cpu.c_str(), logical, os.c_str());
    out("settings: window %.0f s after %.1f s warm-up, %d CPU threads, priority %s, verify %s\n", a.seconds, a.warmup, cx.threads, prio_name(a.priority),
           a.verify_only ? "only" : a.verify ? "on" : "off");
    out("work    : %s\n", cx.work_desc.c_str());

    std::vector<EngineResult> results;
    for (const std::string& id : engines) {
        if (g_stop.load()) break;
        out("\n[engine %s]\n", id.c_str());
        EngineResult er;
        if (id == "v32-cpu") er = run_v32_cpu(cx);
#ifdef OGR_BENCH_ASM
        else if (id == "flege-asm") er = run_flege_asm(cx);
#endif
#ifdef OGR_BENCH_GPU
        else if (id == "v32-gpu") er = run_v32_gpu(cx);
#endif
        er.pruning = pruning_of(id);
        if (er.status == "ok" && !a.verify_only) {
            out("  window %.3f s (warm-up %.1f s excluded), %s nodes counted -> %s\n", er.window_sec, er.warmup_sec, with_commas(er.nodes).c_str(), si_rate(er.rate).c_str());
            if (er.thr_max > 0) out("  per-thread rate min / median / max: %s / %s / %s   (%d workers)\n", si_rate(er.thr_min).c_str(), si_rate(er.thr_med).c_str(), si_rate(er.thr_max).c_str(), er.workers);
            if (er.intervals) out("  1 s sub-interval rate min / max: %s / %s\n", si_rate(er.int_min).c_str(), si_rate(er.int_max).c_str());
            out("  stubs started %zu, completed inside warm-up+window: %d%s\n", er.stubs_started, er.stubs_completed,
                   er.stubs_completed ? "   ** WARNING: a stub finished, the work was too light for this window/engine (tail effect possible) **" : " (as intended: work never runs out)");
            for (auto& kv : er.info) out("  %s: %s\n", kv.first.c_str(), kv.second.c_str());
        } else {
            out("  %s%s%s\n", er.status.c_str(), er.message.empty() ? "" : ": ", er.message.c_str());
            for (auto& kv : er.info) out("  %s: %s\n", kv.first.c_str(), kv.second.c_str());
        }
        if (er.status == "verify_failed") cx.rc = 3;
        else if (er.status == "error" && cx.rc == 0) cx.rc = 2;
        else if (er.status == "interrupted") { cx.interrupted = true; cx.rc = 130; }
        results.push_back(er);
        if (cx.interrupted) break;
    }
    // ---- node-reduction context: fixed work run to completion with both pruning rules
    //   region sample: depth-5 descendants of the heaviest built-in stubs (the kind of work that is timed)
    //   golden-20    : 20 stubs of orders 25..29 (the large-order regime), frozen v3.2 count
    std::vector<RatioEntry> ratios;
    bool any_verify_failed = false;
    for (auto& r : results) any_verify_failed |= r.status == "verify_failed";
    if (a.ratio && !cx.interrupted && !a.verify_only && !any_verify_failed) {
        std::string err;
        RatioEntry reg, gold;
        reg.key = "region_sample";
        gold.key = "golden20";
        gold.desc = "golden-20: 20 stubs of orders 25-29";
        gold.flege = GOLD20_ASM_NODES; gold.v32 = GOLD20_V32_NODES;
        const std::vector<Pfx> sample = region_sample(cx.order, cx.stubs, 3, a.sample_depth, 8);
        reg.desc = std::to_string(sample.size()) + " depth-" + std::to_string(a.sample_depth) + " stubs below the heaviest built-in stubs (order " + std::to_string(cx.order) + ")";
        if (!cx.v32_gold.done && ensure_v32(cx, err)) cx.v32_gold = v32_golden(cx.eng, cx.threads, a.priority);
        GoldenRun v32_reg, asm_reg;
        if (cx.eng_ready && !g_stop.load() && !sample.empty()) v32_reg = v32_sample(cx.eng, cx.order, sample, cx.threads, a.priority);
#ifdef OGR_BENCH_ASM
        if (!g_stop.load() && ensure_asm(cx, err)) {
            if (!cx.asmc.fn) { cx.asmc.core = pick_core(cx.asmc, a.asm_core, cx.order, cx.stubs[0], err); cx.asmc.fn = cj1::core_fn(cx.asmc.core); }
            if (!cx.asm_gold.done) cx.asm_gold = asm_golden(cx.asmc, cx.threads, a.priority, err);
            if (!g_stop.load() && !sample.empty()) asm_reg = asm_sample(cx.asmc, cx.order, sample, cx.threads, a.priority);
        }
#endif
        if (cx.v32_gold.done && cx.v32_gold.ok) { gold.v32 = cx.v32_gold.nodes20; gold.v32_measured = true; gold.have = true; }
        if (cx.asm_gold.done && cx.asm_gold.ok) { gold.flege = cx.asm_gold.nodes20; gold.flege_measured = true; }
        // the same rulers must come out of both rules, otherwise the sample is not comparable
        if (v32_reg.done && v32_reg.ok && asm_reg.done && asm_reg.found20 == v32_reg.found20 && asm_reg.dig20 == v32_reg.dig20) {
            reg.v32 = v32_reg.nodes20; reg.flege = asm_reg.nodes20; reg.v32_measured = reg.flege_measured = reg.have = true;
        }
        if (reg.have) ratios.push_back(reg);
        if (gold.have) ratios.push_back(gold);
    }

    const RatioUse ru = make_ratio(a.ratio_order, a.ratio_value);
    out("\n==================================================================================================\n");
    out("Summary (%s, window %.0f s per engine, startup and warm-up excluded)\n", cpu.c_str(), a.seconds);
    out("\n(1) MEASURED  [headline: raw nodes/s counted inside the window]\n");
    out("%-10s %-19s %-26s %-9s %-20s %-17s %s\n", "engine", "nodes pruned by", "threads / GPU", "window", "nodes counted", "rate", "verify");
    for (auto& r : results) {
        const std::string ver = r.verify.ran ? (r.verify.pass ? "PASS" : "FAIL") : a.verify ? "-" : "not run (--no-verify)";
        if (r.status == "ok" && r.window_sec > 0) {
            char win[24];
            std::snprintf(win, sizeof win, "%.1f s", r.window_sec);
            out("%-10s %-19s %-26s %-9s %-20s %-17s %s%s\n", r.id.c_str(), r.pruning.c_str(), who(r, a.gpu).c_str(), win, with_commas(r.nodes).c_str(), si_rate(r.rate).c_str(), ver.c_str(),
                r.stubs_completed ? "  (stub finished!)" : "");
        } else
            out("%-10s %-19s %-26s %-9s %-20s %-17s %s\n", r.id.c_str(), r.pruning.c_str(), "-", "-", "-", "-", (r.status + (r.message.empty() ? "" : ": " + r.message) + ", verify " + ver).c_str());
    }
    for (auto& r : results) if (r.sampling_incomplete) out("SAMPLING INCOMPLETE for engine %s: a count sample hit its deadline, the rate is invalid and not reported.\n", r.id.c_str());
    out("Raw nodes/s counted under different pruning rules (v3.2-pruned vs FLEGE-pruned nodes) are different quantities, not a speed comparison;\n"
        "compare machines with the same engine's own rate.\n");
    if (!a.verify_only) print_estimates(results, a, ru, ratios, a.gpu, cx.interrupted);

    if (cx.interrupted) out("\nINTERRUPTED by the user: partial figures above are not a valid benchmark result.\n");
    for (auto& r : results) if (r.status == "verify_failed") out("\nVERIFY FAILED for engine %s: no rate is reported for it.\n", r.id.c_str());

    if (!a.json.empty()) {
        Json j;
        j.open_obj();
        j.str("tool", "ogr_bench"); j.str("version", VERSION); j.i64("schema", 2); j.str("timestamp_utc", utc_now());
        j.open_obj("machine"); j.str("cpu", cpu); j.i64("logical_cores", logical); j.str("os", os); j.close_obj();
        j.open_obj("settings");
        j.num("seconds", a.seconds); j.num("warmup", a.warmup); j.i64("threads", (u64)cx.threads); j.str("priority", prio_name(a.priority));
        j.boolean("verify", a.verify); j.i64("gpu_quota", (u64)a.quota); j.i64("gpu_pool", (u64)a.pool); j.str("engine_selection", a.engine);
        j.close_obj();
        j.open_obj("work");
        j.i64("order", (u64)cx.order); j.i64("stubs", cx.stubs.size()); j.str("description", cx.work_desc); j.boolean("builtin", a.manifest.empty());
        j.close_obj();
        j.open_arr("engines");
        for (auto& r : results) emit_engine_json(j, r);
        j.close_arr();
        emit_estimates_json(j, results, a, ru, cx.interrupted || a.verify_only);
        j.open_obj("node_reduction_context");
        j.str("note", "measured on fixed work run to completion with both pruning rules; v3.2 and FLEGE nodes are different quantities. The ratio depends on the stub mix.");
        j.open_arr("sets");
        for (auto& r : ratios) {
            j.open_obj();
            j.str("key", r.key); j.str("description", r.desc);
            j.i64("flege_nodes", r.flege); j.boolean("flege_measured", r.flege_measured);
            j.i64("v32_nodes", r.v32); j.boolean("v32_measured", r.v32_measured);
            j.num("flege_over_v32", r.ratio());
            j.close_obj();
        }
        j.close_arr();
        j.close_obj();
        j.boolean("interrupted", cx.interrupted);
        j.i64("exit_code", (u64)cx.rc);
        j.close_obj();
        j.s += "\n";
        if (a.json == "-") { std::fwrite(j.s.data(), 1, j.s.size(), stdout); }
        else {
            FILE* f = std::fopen(a.json.c_str(), "wb");
            if (!f) { fprintf(stderr, "cannot write %s\n", a.json.c_str()); if (!cx.rc) cx.rc = 4; }
            else { std::fwrite(j.s.data(), 1, j.s.size(), f); std::fclose(f); out("\nJSON written to %s\n", a.json.c_str()); }
        }
    }
    return cx.rc;
}
