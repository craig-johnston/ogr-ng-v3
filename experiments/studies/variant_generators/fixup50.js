// Two-pass expansion for the device head: pass A (roots -> mid tasks at depth ED-1), pass B (mid tasks -> final tasks at depth ED), then R.
// Pass B has one task per mid task, so the expansion of the widest level uses every slot instead of one slot per stub.
const fs = require('fs');
const NL = String.fromCharCode(10), CRLF = String.fromCharCode(13, 10);
const bs = String.fromCharCode(92) + 'n';
// ---- drain_dev.inc ----
const fi = __dirname + '/drain_dev.inc';
let d = fs.readFileSync(fi, 'utf8').split(CRLF).join(NL);
if (d.includes('slice_b')) { console.log('inc already patched'); }
else {
  function rep(a, b) { const n = d.split(a).length - 1; if (n !== 1) throw new Error('inc anchor ' + n + ': ' + a.slice(0, 70)); d = d.replace(a, () => b); }
  rep('        std::vector<GpuSubTask> roots_e, roots_d;', '        std::vector<GpuSubTask> roots_e, roots_m, roots_d;');
  rep('        auto slice_e = [&](u32 nroots, int emit_depth) {',
`        // pass B: mid tasks (device buffer d_mid_tasks) -> final tasks (d_tasks)
        auto slice_b = [&](u32 nin, int emit_depth) {
            ++met.slices; ++n_e_slices;
            CUDA_CHECK(cudaMemsetAsync(&d_tel->active_slots_b, 0, sizeof(u32)));
            CUDA_CHECK(cudaEventRecord(ev0));
            kernel_e<<<grid_e, BLOCK_THREADS, smem_sz>>>(
                d_slots_b, slots_e, d_mid_tasks, (int)nin, &d_tel->queue_head_b,
                dt.d_pchoose_u8_all, dt.d_pchoose_u16_all, dt.d_minlen32, dt.d_wt_flat,
                1 << 22, &d_tel->active_slots_b, d_stub_nodes, d_stub_done_t, d_solutions, d_sol_count,
                d_tasks, &d_tel->emit_count, SOFT, emit_depth, d_tel->stub_emit_cnt);
            CUDA_CHECK(cudaEventRecord(ev1));
            CUDA_CHECK(cudaMemcpyAsync(h_tel, d_tel, sizeof(DeviceTelemetryBlock), cudaMemcpyDeviceToHost));
            CUDA_CHECK(cudaEventSynchronize(ev1));
            CUDA_CHECK(cudaDeviceSynchronize());
            float ms = 0.f; CUDA_CHECK(cudaEventElapsedTime(&ms, ev0, ev1)); met.gpu_kernel_ms += ms;
        };
        auto slice_e = [&](u32 nroots, int emit_depth) {`);
  // pass A now writes the mid buffer
  rep('                d_tasks, &d_tel->emit_count, SOFT, emit_depth, d_tel->stub_emit_cnt);\n            CUDA_CHECK(cudaEventRecord(ev1));\n            CUDA_CHECK(cudaMemcpyAsync(h_tel, d_tel, sizeof(DeviceTelemetryBlock), cudaMemcpyDeviceToHost));\n            CUDA_CHECK(cudaEventSynchronize(ev1));\n            CUDA_CHECK(cudaDeviceSynchronize());\n            float ms = 0.f; CUDA_CHECK(cudaEventElapsedTime(&ms, ev0, ev1)); met.gpu_kernel_ms += ms;\n        };\n\n        for (;;) {',
      '                d_mid_tasks, &d_tel->mid_count, SOFT, emit_depth, d_tel->stub_emit_cnt);\n            CUDA_CHECK(cudaEventRecord(ev1));\n            CUDA_CHECK(cudaMemcpyAsync(h_tel, d_tel, sizeof(DeviceTelemetryBlock), cudaMemcpyDeviceToHost));\n            CUDA_CHECK(cudaEventSynchronize(ev1));\n            CUDA_CHECK(cudaDeviceSynchronize());\n            float ms = 0.f; CUDA_CHECK(cudaEventElapsedTime(&ms, ev0, ev1)); met.gpu_kernel_ms += ms;\n        };\n\n        for (;;) {');
  rep('            roots_e.clear(); roots_d.clear();', '            roots_e.clear(); roots_m.clear(); roots_d.clear();');
  rep('                    ((int)t.start_depth < emit_depth ? roots_e : roots_d).push_back(t);',
      '                    ((int)t.start_depth < emit_depth - 1 ? roots_e : (int)t.start_depth < emit_depth ? roots_m : roots_d).push_back(t);');
  rep('            const u32 nE = (u32)roots_e.size(), nD = (u32)roots_d.size();', '            const u32 nE = (u32)roots_e.size(), nM = (u32)roots_m.size(), nD = (u32)roots_d.size();');
  rep('            CUDA_CHECK(cudaMemcpy(&d_tel->emit_count, &nD, sizeof(u32), cudaMemcpyHostToDevice));',
      '            CUDA_CHECK(cudaMemcpy(&d_tel->emit_count, &nD, sizeof(u32), cudaMemcpyHostToDevice));\n            CUDA_CHECK(cudaMemcpy(&d_tel->mid_count, &nM, sizeof(u32), cudaMemcpyHostToDevice));\n            CUDA_CHECK(cudaMemset(&d_tel->queue_head_b, 0, sizeof(u32)));\n            if (nM) CUDA_CHECK(cudaMemcpy(d_mid_tasks, roots_m.data(), nM * sizeof(GpuSubTask), cudaMemcpyHostToDevice));');
  rep('            h_tel->emit_count = nD;', '            h_tel->emit_count = nD; h_tel->mid_count = nM;');
  // replace the cycle loop
  const a = d.indexOf('            // ---- expand / run cycles ----');
  const b = d.indexOf('            if (aborted) { give_back_all(); break; }');
  if (a < 0 || b < 0) throw new Error('cycle markers');
  const neu = `            // ---- expand / run cycles: A (roots -> mid), B (mid -> final), R (final) ----
            bool a_done = (nE == 0), b_pending = false;
            u32 Nb = 0;
            const u32 zero = 0;
            for (;;) {
                if (ogr_v32_queue::OrderedStubWorkQueue::stop_requested()) { aborted = true; break; }
                const double te = now_ms();
                if (b_pending) {
                    slice_b(Nb, emit_depth);
                    if (h_tel->queue_head_b >= Nb && h_tel->active_slots_b == 0) {
                        b_pending = false;
                        CUDA_CHECK(cudaMemcpy(&d_tel->mid_count, &zero, sizeof(u32), cudaMemcpyHostToDevice));
                        CUDA_CHECK(cudaMemcpy(&d_tel->queue_head_b, &zero, sizeof(u32), cudaMemcpyHostToDevice));
                        h_tel->mid_count = 0;
                    }
                } else if (h_tel->mid_count > 0) {
                    Nb = h_tel->mid_count; b_pending = true;
                    CUDA_CHECK(cudaMemcpy(&d_tel->queue_head_b, &zero, sizeof(u32), cudaMemcpyHostToDevice));
                    continue;
                } else if (!a_done) {
                    slice_e(nE, emit_depth - 1);
                    a_done = (h_tel->queue_head_e >= nE && h_tel->active_slots_e == 0);
                }
                t_e += now_ms() - te;
                const u32 N = h_tel->emit_count;
                const bool expansion_over = a_done && !b_pending && h_tel->mid_count == 0;
                if (N > 0 && (N >= SOFT || expansion_over)) {
                    ++n_cycles;
                    const double tr = now_ms();
                    CUDA_CHECK(cudaMemsetAsync(d_queue_head, 0, sizeof(u32)));
                    for (;;) {
                        slice_r(N);
                        if (!drain_solutions()) { aborted = true; break; }
                        if (h_tel->queue_head >= N && h_tel->active_slots == 0) break;
                        if (ogr_v32_queue::OrderedStubWorkQueue::stop_requested()) { aborted = true; break; }
                    }
                    t_r += now_ms() - tr;
                    if (aborted) break;
                    CUDA_CHECK(cudaMemcpy(&d_tel->emit_count, &zero, sizeof(u32), cudaMemcpyHostToDevice));
                    h_tel->emit_count = 0;
                }
                if (a_done && !b_pending && h_tel->mid_count == 0 && h_tel->emit_count == 0) break;
            }
`;
  d = d.slice(0, a) + neu + d.slice(b);
  d = d.replace('CUDA_CHECK(cudaMemset(d_slots_e, 0, (size_t)slots_e * sizeof(GpuWorkerSlot)));', 'CUDA_CHECK(cudaMemset(d_slots_e, 0, (size_t)slots_e * sizeof(GpuWorkerSlot)));\n        CUDA_CHECK(cudaMemset(d_slots_b, 0, (size_t)slots_e * sizeof(GpuWorkerSlot)));');
  fs.writeFileSync(fi, d);
  console.log('inc patched');
}
// ---- derive_gpu_d.js ----
const fd = __dirname + '/derive_gpu_d.js';
let g = fs.readFileSync(fd, 'utf8').split(CRLF).join(NL);
if (g.includes('d_slots_b')) { console.log('derive already patched'); process.exit(0); }
function repg(a, b) { const n = g.split(a).length - 1; if (n !== 1) throw new Error('derive anchor ' + n + ': ' + a.slice(0, 70)); g = g.replace(a, () => b); }
repg('u32 queue_head_e;' + bs + '    u32 active_slots_e;' + bs + '    u32 pad1;', 'u32 queue_head_e;' + bs + '    u32 active_slots_e;' + bs + '    u32 mid_count;' + bs + '    u32 queue_head_b;' + bs + '    u32 active_slots_b;' + bs + '    u32 pad2[3];');
repg("GpuWorkerSlot*        d_slots_e      = nullptr;", "GpuWorkerSlot*        d_slots_e      = nullptr;" + bs + "    GpuWorkerSlot*        d_slots_b      = nullptr;" + bs + "    GpuSubTask*           d_mid_tasks    = nullptr;");
repg("CUDA_CHECK(cudaMalloc(&d_slots_e,    max_slots * sizeof(GpuWorkerSlot)));", "CUDA_CHECK(cudaMalloc(&d_slots_e,    max_slots * sizeof(GpuWorkerSlot)));" + bs + "        CUDA_CHECK(cudaMalloc(&d_slots_b,    max_slots * sizeof(GpuWorkerSlot)));");
repg("cudaFree(d_slots_e);", "cudaFree(d_slots_e); cudaFree(d_slots_b); cudaFree(d_mid_tasks);");
repg("CUDA_CHECK(cudaMalloc(&d_tasks,      (DEV_TASK_CAP + 8192) * sizeof(GpuSubTask)));", "CUDA_CHECK(cudaMalloc(&d_tasks,      (DEV_TASK_CAP + 65536) * sizeof(GpuSubTask)));" + bs + "        CUDA_CHECK(cudaMalloc(&d_mid_tasks,  (DEV_TASK_CAP + 65536) * sizeof(GpuSubTask)));");
fs.writeFileSync(fd, g);
console.log('derive patched');
