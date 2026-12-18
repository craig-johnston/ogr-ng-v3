// host-time breakdown in the tuning copy: fill (validate + init), split (batch building), kernel wall (launch .. sync), rest
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const f = __dirname + '/derive_gpu_t.js';
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
if (d.includes('t_fill_ms')) { console.log('already'); process.exit(0); }
const marker = "s = s.replace('// Derived from src/gpu/v31_cuda_engine.cu'";
const i = d.indexOf(marker);
const code = String.raw`
// ---- timing breakdown ----
rep('        std::vector<GpuSubTask> host_batch;\n        host_batch.reserve(TASK_RING_CAP);', '        double t_fill_ms = 0, t_split_ms = 0, t_kern_ms = 0;\n        auto now_ms = []() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };\n        std::vector<GpuSubTask> host_batch;\n        host_batch.reserve(TASK_RING_CAP);');
rep('        for (;;) {\n            try_fill_pool();\n            int drain_st = drain_gpu_solutions();', '        for (;;) {\n            { const double tq = now_ms(); try_fill_pool(); t_fill_ms += now_ms() - tq; }\n            int drain_st = drain_gpu_solutions();');
rep('            try_fill_pool();\n            any_pool_active = false;', '            { const double tq = now_ms(); try_fill_pool(); t_fill_ms += now_ms() - tq; }\n            any_pool_active = false;');
rep('            if (qhead >= (u32)cur_batch_tasks) {\n                host_batch.clear();', '            if (qhead >= (u32)cur_batch_tasks) {\n                const double tq_split = now_ms();\n                host_batch.clear();');
rep('                if (!host_batch.empty()) {\n                    cur_batch_tasks = (int)host_batch.size();', '                t_split_ms += now_ms() - tq_split;\n                if (!host_batch.empty()) {\n                    cur_batch_tasks = (int)host_batch.size();');
rep('            ++met.slices;\n            CUDA_CHECK(cudaMemsetAsync(d_active_slots, 0, sizeof(u32)));', '            ++met.slices;\n            const double tq_kern = now_ms();\n            CUDA_CHECK(cudaMemsetAsync(d_active_slots, 0, sizeof(u32)));');
rep('            CUDA_CHECK(cudaDeviceSynchronize());\n\n            float slice_ms = 0.0f;', '            CUDA_CHECK(cudaDeviceSynchronize());\n            t_kern_ms += now_ms() - tq_kern;\n\n            float slice_ms = 0.0f;');
rep('blocks_per_sm=%d\\n", (int)met.slices', 'blocks_per_sm=%d fill_ms=%.1f split_ms=%.1f kern_wall_ms=%.1f\\n", (int)met.slices');
rep('met.active_blks_sm);\n        return met;', 'met.active_blks_sm, t_fill_ms, t_split_ms, t_kern_ms);\n        return met;');
`;
d = d.slice(0, i) + code + d.slice(i);
fs.writeFileSync(f, d);
console.log('ok');
