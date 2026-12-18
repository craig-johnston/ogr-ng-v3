// HostForkPool with spin-waiting (the condition-variable wake-up costs ~1.3 ms per fork on this machine, as much as a small batch's work)
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const f = __dirname + '/derive_gpu_t.js';
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
if (d.includes('spin_ns')) { console.log('already'); process.exit(0); }
const a = d.indexOf("rep('struct GpuV32Engine {', 'struct HostForkPool {");
const b = d.indexOf("struct GpuV32Engine {');", a);
if (a < 0 || b < 0) throw new Error('markers');
const end = b + "struct GpuV32Engine {');".length;
const cpp = `struct HostForkPool {
    std::vector<std::thread> th; std::mutex m; std::condition_variable cv;
    std::function<void(int)> fn; int n = 0; std::atomic<unsigned> gen{0}; std::atomic<int> done{0}, next{0}; std::atomic<bool> quit{false};
    static constexpr long long spin_ns = 3000000;   // workers spin 3 ms after the last job before sleeping
    void start(int extra) {
        for (int t = 0; t < extra; ++t) th.emplace_back([this]() {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            unsigned seen = 0;
            for (;;) {
                auto t0 = std::chrono::steady_clock::now();
                while (gen.load(std::memory_order_acquire) == seen && !quit.load()) {
                    _mm_pause();
                    if (std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count() > spin_ns) {
                        std::unique_lock<std::mutex> lk(m); cv.wait_for(lk, std::chrono::milliseconds(2), [&]() { return quit.load() || gen.load() != seen; });
                        t0 = std::chrono::steady_clock::now();
                    }
                }
                if (quit.load()) return;
                seen = gen.load(std::memory_order_acquire);
                for (;;) { const int i = next.fetch_add(1); if (i >= n) break; fn(i); }
                done.fetch_add(1, std::memory_order_release);
            }
        });
    }
    void run(int count, const std::function<void(int)>& f) {
        if (th.empty() || count <= 1) { for (int i = 0; i < count; ++i) f(i); return; }
        fn = f; n = count; done.store(0); next.store(0);
        gen.fetch_add(1, std::memory_order_release); cv.notify_all();
        for (;;) { const int i = next.fetch_add(1); if (i >= n) break; fn(i); }
        while (done.load(std::memory_order_acquire) != (int)th.size()) _mm_pause();
    }
    ~HostForkPool() { quit.store(true); cv.notify_all(); for (auto& t : th) t.join(); }
};

struct GpuV32Engine {');`;
const lit = "rep('struct GpuV32Engine {', " + JSON.stringify(cpp.slice(0, -"');".length)).replace(/^"/, "'").replace(/"$/, "'") + "');";
d = d.slice(0, a) + lit + d.slice(end);
fs.writeFileSync(f, d);
console.log('ok');
