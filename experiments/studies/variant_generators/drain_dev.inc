    // ------------------------------------------------------------------------------------------------------------------
    // D60: device-side head expansion. Roots (one task per stub, built by the host replay) are expanded to the task depth by the emit
    // variant of the persistent kernel; the emitted tasks are consumed by the normal persistent kernel; no host DFS, no host-to-device
    // task copy. Phases alternate on the device: E (expand, own slot array) until done or the task buffer is full, then R (run) until
    // the buffer is drained, then E again. Stubs restart from their root after a stop (no in-flight state is saved).
    // A stub is complete when done_tasks == 1 + emitted_tasks (the root counts as one task).
    // ------------------------------------------------------------------------------------------------------------------
    template <int BLOCK_THREADS, int MIN_BLOCKS_PER_SM, int SUBWARP_LANES, int TIGHT_SMEM, int MAX_BMAP_BITS>
    QueueRunMetrics drain_ordered_queue_dev(
        ogr_v32_queue::OrderedStubWorkQueue& queue,
        const ogr29_spec::CanonicalSpecTables& spec,
        const DeviceV32Tables& dt,
        int quota_K,
        int group_size,
        bool allow_custom_order)
    {
        using SmemT = PersistentSubWarpShared<BLOCK_THREADS, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS>;
        auto kernel_r = kernel_v32_persistent_subwarp<BLOCK_THREADS, MIN_BLOCKS_PER_SM, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS, 0>;
        auto kernel_e = kernel_v32_persistent_subwarp<BLOCK_THREADS, MIN_BLOCKS_PER_SM, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS, 1>;
        const size_t smem_sz = sizeof(SmemT);
        CUDA_CHECK(cudaFuncSetAttribute(kernel_r, cudaFuncAttributePreferredSharedMemoryCarveout, 100));
        CUDA_CHECK(cudaFuncSetAttribute(kernel_r, cudaFuncAttributeMaxDynamicSharedMemorySize, (int)smem_sz));
        CUDA_CHECK(cudaFuncSetAttribute(kernel_e, cudaFuncAttributePreferredSharedMemoryCarveout, 100));
        CUDA_CHECK(cudaFuncSetAttribute(kernel_e, cudaFuncAttributeMaxDynamicSharedMemorySize, (int)smem_sz));
        int mb_r = 0, mb_e = 0;
        CUDA_CHECK(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&mb_r, kernel_r, BLOCK_THREADS, smem_sz));
        CUDA_CHECK(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&mb_e, kernel_e, BLOCK_THREADS, smem_sz));
        if (mb_r <= 0 || mb_e <= 0) { fprintf(stderr, "FATAL: 0 active blocks/SM (dev drain)\n"); std::exit(1); }
        const int grid_r = num_sms * mb_r, grid_e = num_sms * mb_e;
        const int slots_r = grid_r * (BLOCK_THREADS / SUBWARP_LANES), slots_e = grid_e * (BLOCK_THREADS / SUBWARP_LANES);
        if ((size_t)slots_r > max_slots || (size_t)slots_e > max_slots) { fprintf(stderr, "FATAL: dev drain needs %d / %d slots > %zu\n", slots_r, slots_e, max_slots); std::exit(1); }
        CUDA_CHECK(cudaMemset(d_slots,   0, (size_t)slots_r * sizeof(GpuWorkerSlot)));
        CUDA_CHECK(cudaMemset(d_slots_e, 0, (size_t)slots_e * sizeof(GpuWorkerSlot)));
        CUDA_CHECK(cudaMemset(d_slots_b, 0, (size_t)slots_e * sizeof(GpuWorkerSlot)));
        CUDA_CHECK(cudaMemset(d_tel, 0, sizeof(DeviceTelemetryBlock)));
        std::memset(h_tel, 0, sizeof(DeviceTelemetryBlock));

        const int G = std::clamp(group_size, 1, MAX_ACTIVE_STUBS);
        struct Ent { bool active = false; ogr_v32_queue::WorkStubItem item; std::vector<std::array<int, 32>> sols; };
        std::vector<Ent> ent(G);
        QueueRunMetrics met{};
        met.active_blks_sm = mb_r;
        const auto wall_t0 = std::chrono::steady_clock::now();
        auto now_ms = []() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        double t_fill = 0, t_e = 0, t_r = 0; long long n_e_slices = 0, n_r_slices = 0, n_groups = 0, n_cycles = 0;
        const u32 SOFT = (u32)DEV_TASK_CAP;
        cudaEvent_t ev0, ev1;
        CUDA_CHECK(cudaEventCreate(&ev0)); CUDA_CHECK(cudaEventCreate(&ev1));
        std::vector<GpuSubTask> roots_e, roots_m, roots_d;
        bool aborted = false;

        auto give_back_all = [&]() {
            for (int s = 0; s < G; ++s) if (ent[s].active) { queue.return_uncommitted_stub(ent[s].item.stub_index); ent[s].active = false; }
        };
        auto drain_solutions = [&]() -> bool {
            const u32 scnt = h_tel->sol_count;
            if (scnt > MAX_SOLUTIONS_BUF) { met.solution_overflow = true; return false; }
            if (scnt > 0) {
                std::vector<GpuSolutionRecord> h_sols(scnt);
                CUDA_CHECK(cudaMemcpy(h_sols.data(), d_solutions, h_sols.size() * sizeof(GpuSolutionRecord), cudaMemcpyDeviceToHost));
                CUDA_CHECK(cudaMemsetAsync(d_sol_count, 0, sizeof(u32)));
                h_tel->sol_count = 0;
                for (const auto& gs : h_sols) {
                    if (gs.stub_slot < (u32)G && ent[gs.stub_slot].active) {
                        std::array<int, 32> arr{};
                        for (int i = 0; i < gs.nMarks; ++i) arr[i] = gs.marks[i];
                        ent[gs.stub_slot].sols.push_back(arr);
                    }
                }
            }
            return true;
        };
        auto slice_r = [&](u32 ntasks) {
            ++met.slices; ++n_r_slices;
            CUDA_CHECK(cudaMemsetAsync(d_active_slots, 0, sizeof(u32)));
            CUDA_CHECK(cudaEventRecord(ev0));
            kernel_r<<<grid_r, BLOCK_THREADS, smem_sz>>>(
                d_slots, slots_r, d_tasks, (int)ntasks, d_queue_head,
                dt.d_pchoose_u8_all, dt.d_pchoose_u16_all, dt.d_minlen32, dt.d_wt_flat,
                std::max(1, quota_K), d_active_slots, d_stub_nodes, d_stub_done_t, d_solutions, d_sol_count,
                nullptr, nullptr, 0u, 0, nullptr);
            CUDA_CHECK(cudaEventRecord(ev1));
            CUDA_CHECK(cudaMemcpyAsync(h_tel, d_tel, sizeof(DeviceTelemetryBlock), cudaMemcpyDeviceToHost));
            CUDA_CHECK(cudaEventSynchronize(ev1));
            CUDA_CHECK(cudaDeviceSynchronize());
            float ms = 0.f; CUDA_CHECK(cudaEventElapsedTime(&ms, ev0, ev1)); met.gpu_kernel_ms += ms;
        };
        // pass B: mid tasks (device buffer d_mid_tasks) -> final tasks (d_tasks)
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
        auto slice_e = [&](u32 nroots, int emit_depth) {
            ++met.slices; ++n_e_slices;
            CUDA_CHECK(cudaMemsetAsync(&d_tel->active_slots_e, 0, sizeof(u32)));
            CUDA_CHECK(cudaEventRecord(ev0));
            kernel_e<<<grid_e, BLOCK_THREADS, smem_sz>>>(
                d_slots_e, slots_e, d_root_tasks, (int)nroots, &d_tel->queue_head_e,
                dt.d_pchoose_u8_all, dt.d_pchoose_u16_all, dt.d_minlen32, dt.d_wt_flat,
                1 << 22, &d_tel->active_slots_e, d_stub_nodes, d_stub_done_t, d_solutions, d_sol_count,
                d_mid_tasks, &d_tel->mid_count, SOFT, emit_depth, d_tel->stub_emit_cnt);
            CUDA_CHECK(cudaEventRecord(ev1));
            CUDA_CHECK(cudaMemcpyAsync(h_tel, d_tel, sizeof(DeviceTelemetryBlock), cudaMemcpyDeviceToHost));
            CUDA_CHECK(cudaEventSynchronize(ev1));
            CUDA_CHECK(cudaDeviceSynchronize());
            float ms = 0.f; CUDA_CHECK(cudaEventElapsedTime(&ms, ev0, ev1)); met.gpu_kernel_ms += ms;
        };

        for (;;) {
            if (ogr_v32_queue::OrderedStubWorkQueue::stop_requested()) break;
            // ---- fill a group: validate, replay on the host (stub depth nodes only), one root task per stub ----
            const double tq = now_ms();
            roots_e.clear(); roots_m.clear(); roots_d.clear();
            int n_act = 0, order_M = 0;
            for (int s = 0; s < G; ++s) {
                ent[s].active = false; ent[s].sols.clear();
                ogr_v32_queue::WorkStubItem it;
                while (queue.claim_next_stub(it)) {
                    auto st = ogr29_spec::validate_stub(spec, it.nMarks, it.diffs, allow_custom_order);
                    if (st != ogr29_spec::StubStatus::Ok) {
                        ogr_v32_queue::CompletedStubRecord rej{};
                        rej.stub_index = it.stub_index; rej.status = st; rej.worker_kind = ogr_v32_queue::WorkerKind::ValidationReject;
                        queue.complete_stub(rej);
                        continue;
                    }
                    if constexpr (MAX_BMAP_BITS == 320) {
                        if (ogr29_spec::canon_bitmap_bits_for_len(spec.target_len[it.nMarks]) > 320) { fprintf(stderr, "FATAL: 320b kernel cannot run >320b order %d\n", it.nMarks); std::exit(1); }
                    }
                    ResumableV32StubStreamer sm;
                    sm.init(spec, it.stub_index, (u32)s, it.nMarks, it.diffs);
                    GpuSubTask t{};
                    if (!sm.root_task(t)) {   // the replay found no work: same record as the host path (nodes 0, found 0)
                        ogr_v32_queue::CompletedStubRecord rec{};
                        rec.stub_index = it.stub_index; rec.status = ogr29_spec::StubStatus::Ok; rec.worker_kind = ogr_v32_queue::WorkerKind::GpuCuda;
                        rec.nodes = 0;
                        std::vector<std::array<int, 32>> none;
                        finalize_solutions_for_stub(spec, it.nMarks, none, rec.found, rec.first_len, rec.solution_digest);
                        rec.root_counted = v32_host::prefix_counted(spec, it.nMarks, it.diffs, allow_custom_order) ? 1 : 0;
                        queue.complete_stub(rec);
                        continue;
                    }
                    ent[s].active = true; ent[s].item = it; order_M = it.nMarks - 1;
                    const int emit_depth = order_M - MAX_PERSIST_FRAMES + 1;
                    ((int)t.start_depth < emit_depth - 1 ? roots_e : (int)t.start_depth < emit_depth ? roots_m : roots_d).push_back(t);
                    ++n_act;
                    break;
                }
                if (!ent[s].active) break;   // queue exhausted
            }
            t_fill += now_ms() - tq;
            if (n_act == 0) break;
            ++n_groups;
            const int emit_depth = order_M - MAX_PERSIST_FRAMES + 1;
            const u32 nE = (u32)roots_e.size(), nM = (u32)roots_m.size(), nD = (u32)roots_d.size();
            CUDA_CHECK(cudaMemset(d_stub_nodes,    0, (size_t)G * sizeof(unsigned long long)));
            CUDA_CHECK(cudaMemset(d_stub_done_t,   0, (size_t)G * sizeof(u32)));
            CUDA_CHECK(cudaMemset(d_tel->stub_emit_cnt, 0, (size_t)G * sizeof(u32)));
            CUDA_CHECK(cudaMemset(d_sol_count, 0, sizeof(u32)));
            CUDA_CHECK(cudaMemset(&d_tel->queue_head_e, 0, sizeof(u32)));
            CUDA_CHECK(cudaMemcpy(&d_tel->emit_count, &nD, sizeof(u32), cudaMemcpyHostToDevice));
            CUDA_CHECK(cudaMemcpy(&d_tel->mid_count, &nM, sizeof(u32), cudaMemcpyHostToDevice));
            CUDA_CHECK(cudaMemset(&d_tel->queue_head_b, 0, sizeof(u32)));
            if (nM) CUDA_CHECK(cudaMemcpy(d_mid_tasks, roots_m.data(), nM * sizeof(GpuSubTask), cudaMemcpyHostToDevice));
            if (nE) CUDA_CHECK(cudaMemcpy(d_root_tasks, roots_e.data(), nE * sizeof(GpuSubTask), cudaMemcpyHostToDevice));
            if (nD) CUDA_CHECK(cudaMemcpy(d_tasks, roots_d.data(), nD * sizeof(GpuSubTask), cudaMemcpyHostToDevice));
            h_tel->emit_count = nD; h_tel->mid_count = nM;

            // ---- expand / run cycles: A (roots -> mid), B (mid -> final), R (final) ----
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
            if (aborted) { give_back_all(); break; }

            // ---- complete the group ----
            for (int s = 0; s < G; ++s) {
                if (!ent[s].active) continue;
                if (h_tel->stub_done_t[s] != 1u + h_tel->stub_emit_cnt[s]) {
                    fprintf(stderr, "FATAL: dev drain: stub slot %d done_tasks %u != 1 + emitted %u\n", s, h_tel->stub_done_t[s], h_tel->stub_emit_cnt[s]);
                    std::exit(3);
                }
                ogr_v32_queue::CompletedStubRecord rec{};
                rec.stub_index = ent[s].item.stub_index; rec.status = ogr29_spec::StubStatus::Ok; rec.worker_kind = ogr_v32_queue::WorkerKind::GpuCuda;
                rec.nodes = (u64)h_tel->stub_nodes[s];
                finalize_solutions_for_stub(spec, ent[s].item.nMarks, ent[s].sols, rec.found, rec.first_len, rec.solution_digest);
                rec.root_counted = v32_host::prefix_counted(spec, ent[s].item.nMarks, ent[s].item.diffs, allow_custom_order) ? 1 : 0;
                met.gpu_dev_nod.add((u64)h_tel->stub_nodes[s]);
                ent[s].active = false;
                queue.complete_stub(rec);
            }
            ++met.batches;
            if (queue.checkpoint_due()) queue.flush_checkpoint();
        }
        queue.clear_engine_state();
        queue.flush_checkpoint();
        CUDA_CHECK(cudaEventDestroy(ev0)); CUDA_CHECK(cudaEventDestroy(ev1));
        met.wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - wall_t0).count();
        if (std::getenv("OGR_TUNE_TRACE")) fprintf(stderr, "TRACE dev groups=%lld cycles=%lld e_slices=%lld r_slices=%lld wall_ms=%.1f gpu_kernel_ms=%.1f fill_ms=%.1f e_ms=%.1f r_ms=%.1f gpu_nodes=%llu blocks_r=%d blocks_e=%d\n",
                                                  n_groups, n_cycles, n_e_slices, n_r_slices, met.wall_ms, met.gpu_kernel_ms, t_fill, t_e, t_r, (unsigned long long)met.gpu_dev_nod.lo, mb_r, mb_e);
        return met;
    }

    // Chooses the drain: OGR_DEV_HEAD=1 selects the device-side head expansion (orders >= 20 only), default is the v3.2 host split.
    template <int BLOCK_THREADS, int MIN_BLOCKS_PER_SM, int SUBWARP_LANES, int TIGHT_SMEM, int MAX_BMAP_BITS>
    QueueRunMetrics drain_dispatch(
        ogr_v32_queue::OrderedStubWorkQueue& queue,
        const ogr29_spec::CanonicalSpecTables& spec,
        const DeviceV32Tables& dt,
        int quota_K = 262144,
        int max_inflight_stubs = 24,
        double stop_after_sec = 0.0,
        bool allow_custom_order = false)
    {
        static const bool dev = tune_env_int("OGR_DEV_HEAD", OGR_DEV_DEFAULT) != 0;
        if (dev && !allow_custom_order && stop_after_sec <= 0.0)
            return drain_ordered_queue_dev<BLOCK_THREADS, MIN_BLOCKS_PER_SM, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS>(
                queue, spec, dt, quota_K, tune_env_int("OGR_DEV_GROUP", 1024), allow_custom_order);
        return drain_ordered_queue<BLOCK_THREADS, MIN_BLOCKS_PER_SM, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS>(
            queue, spec, dt, quota_K, max_inflight_stubs, stop_after_sec, allow_custom_order);
    }

