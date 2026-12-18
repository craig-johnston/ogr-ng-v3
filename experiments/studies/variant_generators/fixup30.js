// Phase 2, step 1: parallel host splitting in the tuning copy (OGR_HOST_THREADS, default 1 = v3.2 behaviour) and a larger active-stub table (OGR_MAX_ACTIVE via compile-time 256)
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const f = __dirname + '/derive_gpu_t.js';
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
if (d.includes('HostForkPool')) { console.log('already'); process.exit(0); }
const marker = "s = s.replace('// Derived from src/gpu/v31_cuda_engine.cu'";
const i = d.indexOf(marker);
if (i < 0) throw new Error('marker');
const code = String.raw`
// ---- parallel host split ----
rep('static constexpr int MAX_ACTIVE_STUBS   = 64;', 'static constexpr int MAX_ACTIVE_STUBS   = 256;');
rep('#include <thread>', '#include <thread>\n#include <mutex>\n#include <condition_variable>\n#include <functional>');
rep('struct GpuV32Engine {', 'struct HostForkPool {\n    std::vector<std::thread> th; std::mutex m; std::condition_variable cv, cvd;\n    std::function<void(int)> fn; int n = 0, done = 0; unsigned gen = 0; bool quit = false; std::atomic<int> next{0};\n    void start(int extra) {\n        for (int t = 0; t < extra; ++t) th.emplace_back([this]() {\n            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);\n            unsigned seen = 0;\n            for (;;) {\n                { std::unique_lock<std::mutex> lk(m); cv.wait(lk, [&]() { return quit || gen != seen; }); if (quit) return; seen = gen; }\n                for (;;) { const int i = next.fetch_add(1); if (i >= n) break; fn(i); }\n                { std::lock_guard<std::mutex> lk(m); ++done; } cvd.notify_all();\n            }\n        });\n    }\n    void run(int count, const std::function<void(int)>& f) {\n        if (th.empty() || count <= 1) { for (int i = 0; i < count; ++i) f(i); return; }\n        { std::lock_guard<std::mutex> lk(m); fn = f; n = count; done = 0; next = 0; ++gen; }\n        cv.notify_all();\n        for (;;) { const int i = next.fetch_add(1); if (i >= n) break; fn(i); }\n        std::unique_lock<std::mutex> lk(m); cvd.wait(lk, [&]() { return done == (int)th.size(); });\n    }\n    ~HostForkPool() { { std::lock_guard<std::mutex> lk(m); quit = true; } cv.notify_all(); for (auto& t : th) t.join(); }\n};\n\nstruct GpuV32Engine {');
rep('        std::vector<GpuSubTask> host_batch;\n        host_batch.reserve(TASK_RING_CAP);', '        std::vector<GpuSubTask> host_batch;\n        host_batch.reserve(TASK_RING_CAP);\n        static const int host_threads = std::max(1, tune_env_int("OGR_HOST_THREADS", 1));\n        HostForkPool fork_pool; fork_pool.start(host_threads - 1);');
rep('                while (host_batch.size() < ring_cap) {\n                    bool more = false;', '                if (host_threads > 1) {\n                    std::vector<int> act;\n                    for (int k = 0; k < eff_pool_sz; ++k) if (pool[k].active && !pool[k].streamer.finished) act.push_back(k);\n                    if (!act.empty()) {\n                        const size_t per = std::max<size_t>(1, (ring_cap - act.size()) / act.size());\n                        std::vector<std::vector<GpuSubTask>> loc(act.size());\n                        fork_pool.run((int)act.size(), [&](int i) { pool[act[i]].streamer.next_batch(loc[i], per); });\n                        for (auto& v : loc) host_batch.insert(host_batch.end(), v.begin(), v.end());\n                    }\n                }\n                while (host_threads == 1 && host_batch.size() < ring_cap) {\n                    bool more = false;');
`;
d = d.slice(0, i) + code + d.slice(i);
fs.writeFileSync(f, d);
console.log('ok');
