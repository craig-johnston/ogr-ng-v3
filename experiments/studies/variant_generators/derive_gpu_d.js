// D60: device-side head expansion. Second-stage generator: src/gpu/v32t_cuda_engine.cu (tuning copy of the frozen v3.2 engine) -> src/gpu/v32d_cuda_engine.cu + v32d_gpu_search.cu.
// Defaults reproduce v3.2 (OGR_DEV_HEAD unset: the host split path, unchanged apart from the extra kernel arguments).
const fs = require('fs');
const root = '<repo>/';
const NL = String.fromCharCode(10);
let s = fs.readFileSync(root + 'src/gpu/v32t_cuda_engine.cu', 'utf8').split(String.fromCharCode(13, 10)).join(NL);
function rep(a, b) {
  const n = s.split(a).length - 1;
  if (n !== 1) throw new Error('anchor count ' + n + ': ' + a.slice(0, 80));
  s = s.replace(a, () => b);
}
function repK(a, b) {
  const k = s.indexOf("void kernel_v32_persistent_subwarp(");
  if (k < 0) throw new Error("kernel marker");
  const p = s.indexOf(a, k);
  if (p < 0) throw new Error("anchorK: " + a.slice(0, 80));
  s = s.slice(0, p) + b + s.slice(p + a.length);
}
rep('static inline int tune_env_int', '#ifndef OGR_DEV_DEFAULT\n#define OGR_DEV_DEFAULT 0\n#endif\nstatic inline int tune_env_int');
// ---- constants, telemetry, engine members ----
rep('struct alignas(16) GpuRawStub {', '#ifndef OGR_DEV_TASK_CAP\n#define OGR_DEV_TASK_CAP 196608\n#endif\nstruct alignas(16) GpuRawStub {');
rep('static constexpr int MAX_ACTIVE_STUBS   = 256;', '#ifndef OGR_MAX_ACTIVE\n#define OGR_MAX_ACTIVE 2048\n#endif\nstatic constexpr int MAX_ACTIVE_STUBS   = OGR_MAX_ACTIVE;');
rep('struct alignas(16) DeviceTelemetryBlock {\n    u32 queue_head;\n    u32 active_slots;\n    u32 sol_count;\n    u32 pad0;\n    u32 stub_done_t[MAX_ACTIVE_STUBS];\n    unsigned long long stub_nodes[MAX_ACTIVE_STUBS];\n};',
    'struct alignas(16) DeviceTelemetryBlock {\n    u32 queue_head;\n    u32 active_slots;\n    u32 sol_count;\n    u32 pad0;\n    u32 emit_count;\n    u32 queue_head_e;\n    u32 active_slots_e;\n    u32 mid_count;\n    u32 queue_head_b;\n    u32 active_slots_b;\n    u32 pad2[3];\n    u32 stub_done_t[MAX_ACTIVE_STUBS];\n    unsigned long long stub_nodes[MAX_ACTIVE_STUBS];\n    u32 stub_emit_cnt[MAX_ACTIVE_STUBS];\n};');
rep('    static constexpr size_t TASK_RING_CAP = 65536;', '    static constexpr size_t TASK_RING_CAP = 65536;\n    static constexpr size_t DEV_TASK_CAP  = OGR_DEV_TASK_CAP;   // device task buffer of the head-expansion path (soft cap; slack 8192 above it)');
rep('    GpuWorkerSlot*        d_slots        = nullptr;', '    GpuWorkerSlot*        d_slots        = nullptr;\n    GpuWorkerSlot*        d_slots_e      = nullptr;\n    GpuWorkerSlot*        d_slots_b      = nullptr;\n    GpuSubTask*           d_mid_tasks    = nullptr;\n    GpuSubTask*           d_root_tasks   = nullptr;');
rep('        CUDA_CHECK(cudaMalloc(&d_tasks,      (TASK_RING_CAP + 8192) * sizeof(GpuSubTask)));', '        CUDA_CHECK(cudaMalloc(&d_tasks,      (DEV_TASK_CAP + 65536) * sizeof(GpuSubTask)));\n        CUDA_CHECK(cudaMalloc(&d_mid_tasks,  (DEV_TASK_CAP + 65536) * sizeof(GpuSubTask)));\n        CUDA_CHECK(cudaMalloc(&d_root_tasks, MAX_ACTIVE_STUBS * sizeof(GpuSubTask)));');
rep('        CUDA_CHECK(cudaMalloc(&d_slots,      max_slots * sizeof(GpuWorkerSlot)));', '        CUDA_CHECK(cudaMalloc(&d_slots,      max_slots * sizeof(GpuWorkerSlot)));\n        CUDA_CHECK(cudaMalloc(&d_slots_e,    max_slots * sizeof(GpuWorkerSlot)));\n        CUDA_CHECK(cudaMalloc(&d_slots_b,    max_slots * sizeof(GpuWorkerSlot)));');
rep('        cudaFree(d_slots); cudaFree(d_tel);', '        cudaFree(d_slots); cudaFree(d_slots_e); cudaFree(d_slots_b); cudaFree(d_mid_tasks); cudaFree(d_root_tasks); cudaFree(d_tel);');
// ---- kernel: emit variant ----
rep('template <int BLOCK_THREADS, int MIN_BLOCKS_PER_SM, int SUBWARP_LANES, int TIGHT_SMEM, int MAX_BMAP_BITS>\n__global__ __launch_bounds__(BLOCK_THREADS, MIN_BLOCKS_PER_SM)\nvoid kernel_v32_persistent_subwarp(',
    'template <int BLOCK_THREADS, int MIN_BLOCKS_PER_SM, int SUBWARP_LANES, int TIGHT_SMEM, int MAX_BMAP_BITS, int EMIT = 0>\n__global__ __launch_bounds__(BLOCK_THREADS, MIN_BLOCKS_PER_SM)\nvoid kernel_v32_persistent_subwarp(');
rep('    u32*               __restrict__ out_sol_count)\n{\n    using SmemT = PersistentSubWarpShared<BLOCK_THREADS, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS>;\n    extern __shared__ char smem_raw[];',
    '    u32*               __restrict__ out_sol_count,\n    GpuSubTask*        __restrict__ emit_tasks,\n    u32*               __restrict__ emit_count,\n    u32                             emit_soft_cap,\n    int                             emit_depth,\n    u32*               __restrict__ stub_emit_cnt)\n{\n    using SmemT = PersistentSubWarpShared<BLOCK_THREADS, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS>;\n    extern __shared__ char smem_raw[];');
repK('            for (;;) {\n                int s = (lead == 32) ? 32 : (lead + 1);\n',
    '            for (;;) {\n                if constexpr (EMIT) {\n                    if (*(volatile u32*)emit_count >= emit_soft_cap) { rem_quota = 0; break; }   // task buffer full: suspend this slot (state is saved below)\n                }\n                int s = (lead == 32) ? 32 : (lead + 1);\n');
repK('                int sp = depth - start_depth;\n                if (lane < WORDS_TREE) {\n                    smem->list[sp][smem_col] = list_w;',
    `                if constexpr (EMIT) {
                    if (next_d == emit_depth) {   // emit the child frame as a task instead of descending (same record as the host split)
                        u32 eidx = 0;
                        if (lane == 0) eidx = atomicAdd(emit_count, 1u);
                        eidx = __shfl_sync(sw_mask, eidx, 0, 16);
                        GpuSubTask& T = emit_tasks[eidx];
                        T.list[lane] = list_w; T.dist[lane] = dist_next; T.comp[lane] = comp_next;
                        for (int idx = lane; idx < 30; idx += 16) {
                            int v = 0;
                            if (idx == 0) v = 0;
                            else if (idx < start_depth) v = (int)sl.prefix_marks[idx];
                            else if (idx < depth) v = (int)(smem->mark_limit[idx - start_depth][sw_local] & 0xFFFFu);
                            else if (idx == depth) v = mark;
                            T.prefix_marks[idx] = (u16)v;
                        }
                        if (lane == 0) {
                            T.mark = (u16)mark; T.limit = (u16)next_lim; T.half_mark = (u16)half_mark; T.half2_mark = (u16)half2_mark;
                            T.nMarks = (u8)nMarks; T.start_depth = (u8)next_d; T.pad0 = 0; T.stub_slot = stub_slot;
                            atomicAdd(&stub_emit_cnt[stub_slot], 1u);
                        }
                        lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                        if (rem_quota <= 0) break;
                        continue;
                    }
                }

                int sp = depth - start_depth;
                if (lane < WORDS_TREE) {
                    smem->list[sp][smem_col] = list_w;`);
// the original drain passes the extra (unused) kernel arguments
rep('                eff_quota_K, d_active_slots, d_stub_nodes, d_stub_done_t, d_solutions, d_sol_count);', '                eff_quota_K, d_active_slots, d_stub_nodes, d_stub_done_t, d_solutions, d_sol_count,\n                nullptr, nullptr, 0u, 0, nullptr);');
// ---- host: root task of a replayed stub ----
rep('    bool next_batch(std::vector<GpuSubTask>& out, size_t cap) {',
    `    // Root task of the stub: the frame to scan after the replay (the same record emit_frame writes for a single-task stub).
    bool root_task(GpuSubTask& t) {
        using namespace ogr29_spec;
        if (finished) return false;
        const Frame6& fr = L[depth];
        const int d_start = depth;
        t = GpuSubTask{};
        pack_u64x6_to_u32x16(fr.list, n_words, t.list);
        pack_u64x6_to_u32x16(fr.dist, n_words, t.dist);
        pack_u64x6_to_u32x16(fr.comp, n_words, t.comp);
        for (int i = 0; i < d_start && i < 30; ++i) t.prefix_marks[i] = (u16)placed_marks[i];
        t.mark        = (u16)fr.mark;
        t.limit       = (u16)fr.limit;
        t.half_mark   = (d_start > half_depth)  ? (u16)placed_marks[half_depth]  : 0;
        t.half2_mark  = (d_start > half_depth2) ? (u16)placed_marks[half_depth2] : 0;
        t.nMarks      = (u8)nMarks;
        t.start_depth = (u8)d_start;
        t.stub_slot   = stub_slot;
        return true;
    }

    bool next_batch(std::vector<GpuSubTask>& out, size_t cap) {`);
// ---- host: the new drain, inserted before the FLEGE counter ----
rep('    // Exact GPU FLEGE-320/384 Node Counter for fast FLEGE-equivalent ratio calibration!', fs.readFileSync(__dirname + '/drain_dev.inc', 'utf8').split(String.fromCharCode(13, 10)).join(NL) + '    // Exact GPU FLEGE-320/384 Node Counter for fast FLEGE-equivalent ratio calibration!');
s = s.replace('#include <windows.h>', '#define OGR_PORT_SHIM 1\n#ifdef _WIN32\n#include <windows.h>\n#define OGR_BELOW_NORMAL_THREAD() SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL)\n#else\n#include <unistd.h>\n#include <stdio.h>\n#include <sys/resource.h>\n#include <sys/syscall.h>\n#define Sleep(ms) usleep((ms) * 1000)\n#define _fileno fileno\n#define _commit fsync\n#define _ftelli64 ftello\n#define MOVEFILE_REPLACE_EXISTING 1\n#define MOVEFILE_WRITE_THROUGH 2\nstatic inline int MoveFileExA(const char* a, const char* b, int) { return rename(a, b) == 0; }\n#define OGR_BELOW_NORMAL_THREAD() setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10)\n#endif');
s = s.split('SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);').join('OGR_BELOW_NORMAL_THREAD();');
s = s.split('cudaFuncAttributePreferredSharedMemoryCarveout, 100').join('cudaFuncAttributePreferredSharedMemoryCarveout, tune_env_int("OGR_CARVEOUT", 100)');
s = s.replace('// PHASE-2 TUNING COPY', '// PHASE-2 D60 COPY (device-side head expansion, OGR_DEV_HEAD=1) of the tuning copy');
fs.writeFileSync(root + 'src/gpu/v32d_cuda_engine.cu', s);
let e = fs.readFileSync(root + 'src/gpu/v32t_gpu_search.cu', 'utf8').split(String.fromCharCode(13, 10)).join(NL);
e = e.replace('#include "v32t_cuda_engine.cu"', '#include "v32d_cuda_engine.cu"').split('eng.drain_ordered_queue<').join('eng.drain_dispatch<');
fs.writeFileSync(root + 'src/gpu/v32d_gpu_search.cu', e);
console.log('written');
