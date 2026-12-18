// Derived from src/cpu/stub_queue_v31.cpp (frozen v3.1, not edited) by _internal/work/v32/tools/derive_queue.js for the v3.2 profile.
// OGR v3.1 resumable stub queue (CPU); thin front-end over v32_cpu_queue.h.
//
//   stub_queue_v32 --run-one <id> <nMarks/d1-d2-...> [--stop-on-first] [--cache-dir D] [--choose16 FILE]
//   stub_queue_v32 --make-manifest <file> <repeats>
//   stub_queue_v32 --manifest <file> --state <ckpt> [--threads N] [--checkpoint-sec S] [--cache-dir D] [--choose16 FILE]
//                  [--normal-priority] [--poll-every N] [--stop-after-sec S] [--write-delay-ms MS]
//
// Tables come from the verified table cache (<D>/ogr_v32_b16.tables; D defaults to $OGR_CACHE_DIR or ./cache next to the
// executable). A missing cache is built once from <D>/choose16.bin or --choose16 FILE. Table startup is reported as
// "tables ready" and is not part of the timed run.
// A stop request (Ctrl+C, SIGTERM, --stop-after-sec) suspends every running stub, saves its state and exits with
// code 130; a hard kill loses at most one --checkpoint-sec interval. See v32_cpu_queue.h for the checkpoint format.
// `nodes` is the raw per-stub sum (frozen goldens); `canonical_nodes` is cut independent (COUNTING.md).

#include "v32_cpu_queue.h"

using namespace ogr_v32_cpu;

static int make_manifest_file(const std::string& path, int repeats) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) { fprintf(stderr, "Failed to open manifest %s for writing\n", path.c_str()); return 1; }
    fprintf(f, "# OGR v3.1 stub manifest (stub_id nMarks/d1-d2-... stop_on_first)\n");
    u64 sid = 1;
    const int order[24] = {
        1, 3, 5, 8, 9, 13, 14, 15, 16, 19, 20, 21, 22, 23,
        2, 6, 10, 12, 17, 18,
        11, 24, 4, 7
    };
    for (int r = 0; r < repeats; ++r) {
        for (int idx = 0; idx < 24; ++idx) {
            int gid = order[idx];
            int nM = 0, len = 0;
            const int* dptr = nullptr;
            if (gid <= 20) {
                const auto& gv = ogr29_spec::GOLDEN_VECTORS_20[gid - 1];
                nM = gv.marks; len = gv.length; dptr = gv.diffs;
            } else {
                const auto& gv = ogr29_spec::GOLDEN_VECTORS_OGR30[gid - 21];
                nM = gv.marks; len = gv.length; dptr = gv.diffs;
            }
            std::vector<int> diffs(dptr, dptr + len);
            std::string spec_s = format_stub_spec(nM, diffs);
            fprintf(f, "%llu %s 0\n", (unsigned long long)sid++, spec_s.c_str());
        }
    }
    std::fclose(f);
    printf("[Manifest] Wrote %llu stubs (%d x 24 golden vectors) to %s\n",
           (unsigned long long)(sid - 1), repeats, path.c_str());
    return 0;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    install_stop_handlers();

    if (argc >= 4 && std::strcmp(argv[1], "--make-manifest") == 0) {
        return make_manifest_file(argv[2], std::max(1, std::atoi(argv[3])));
    }

    bool test_u128_overflow = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--test-u128-overflow") == 0) test_u128_overflow = true;
    }

    std::string manifest_path;
    std::string state_path;
    std::string cache_dir;      // empty: $OGR_CACHE_DIR or ./cache next to the executable
    std::string choose16_file;  // optional seed table used only when the cache has to be built
    CpuQueueOptions opt;
    opt.ckpt_sec = 30.0;
    bool        run_one    = false;
    u64         one_id     = 0;
    std::string one_spec;
    bool        one_stop1  = false;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--run-one") == 0 && i + 2 < argc) {
            run_one  = true;
            one_id   = (u64)std::strtoull(argv[++i], nullptr, 10);
            one_spec = argv[++i];
        } else if (std::strcmp(argv[i], "--stop-on-first") == 0) {
            one_stop1 = true;
        } else if (std::strcmp(argv[i], "--manifest") == 0 && i + 1 < argc) {
            manifest_path = argv[++i];
        } else if (std::strcmp(argv[i], "--state") == 0 && i + 1 < argc) {
            state_path = argv[++i];
        } else if (std::strcmp(argv[i], "--cache-dir") == 0 && i + 1 < argc) {
            cache_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--cache") == 0 && i + 1 < argc) {
            fprintf(stderr, "warning: --cache %s ignored (the old cache file format is gone; use --cache-dir DIR)\n", argv[++i]);
        } else if (std::strcmp(argv[i], "--choose16") == 0 && i + 1 < argc) {
            choose16_file = argv[++i];
        } else if (std::strcmp(argv[i], "--checkpoint-sec") == 0 && i + 1 < argc) {
            opt.ckpt_sec = std::max(0.2, std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--threads") == 0 && i + 1 < argc) {
            opt.threads = std::max(1, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--poll-every") == 0 && i + 1 < argc) {
            opt.poll_every = std::max(1, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--stop-after-sec") == 0 && i + 1 < argc) {
            opt.stop_after = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--write-delay-ms") == 0 && i + 1 < argc) {
            g_write_delay_ms = std::max(0, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--normal-priority") == 0) {
            opt.priority = 2;
        }
    }

#ifdef _WIN32
    if (opt.priority == 1) SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
#endif

    V32ChampionEngine engine;
    std::string err;
    auto t_tab0 = std::chrono::steady_clock::now();
    if (!engine.init_cached(16, &err, cache_dir, choose16_file)) {
        fprintf(stderr, "FATAL: Startup table verification failed: %s\n", err.c_str());
        return 2;
    }
    const double tables_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_tab0).count();
    printf("[Tables] ready in %.3f s (verified cache, outside the timed run)\n", tables_sec);

    if (test_u128_overflow) {
        const std::string tmp_ckpt = "u128_overflow_test.ckpt";
        std::remove(tmp_ckpt.c_str());
        CkptState cs;
        V32StubResultRecord r1{};
        r1.stub_id    = 1;
        r1.status     = StubStatus::Ok;
        r1.nodes      = 0xFFFFFFFFFFFFFF00ULL;
        r1.spec_crc32 = engine.protocol_crc32();
        cs.completed[1] = r1;
        V32StubResultRecord r2{};
        r2.stub_id    = 2;
        r2.status     = StubStatus::Ok;
        r2.nodes      = 0x0000000000000250ULL;
        r2.spec_crc32 = engine.protocol_crc32();
        cs.completed[2] = r2;
        if (!save_checkpoint_atomic(tmp_ckpt, engine.protocol_crc32(), cs)) {
            fprintf(stderr, "FATAL: save_checkpoint_atomic failed in u128 test!\n");
            return 1;
        }
        CkptState loaded;
        QueueSummary mid_sum{};
        if (!load_checkpoint_verified(tmp_ckpt, engine.protocol_crc32(), loaded, mid_sum, &err)) {
            fprintf(stderr, "FATAL: load failed at >2^64 midpoint: %s\n", err.c_str());
            return 1;
        }
        if (mid_sum.total_nodes.hi != 1ULL || mid_sum.total_nodes.lo != 0x150ULL ||
            mid_sum.total_nodes.to_dec_string() != "18446744073709551952")
        {
            fprintf(stderr, "FATAL: >2^64 midpoint mismatch! got %s\n", mid_sum.total_nodes.to_dec_string().c_str());
            return 1;
        }
        V32StubWorkunit wu3{3, 29, {7, 4, 20, 12, 10, 47, 21, 23, 6, 52}, false, false};
        loaded.completed[3] = engine.run_stub(wu3);
        ++loaded.gen;
        if (!save_checkpoint_atomic(tmp_ckpt, engine.protocol_crc32(), loaded)) {
            fprintf(stderr, "FATAL: final save_checkpoint_atomic failed in u128 test!\n");
            return 1;
        }
        std::string hdr_line;
        {
            std::ifstream chk_in(tmp_ckpt);
            std::getline(chk_in, hdr_line);
            std::getline(chk_in, hdr_line);
        }
        CkptState final_cs;
        QueueSummary final_s{};
        if (!load_checkpoint_verified(tmp_ckpt, engine.protocol_crc32(), final_cs, final_s, &err)) {
            fprintf(stderr, "FATAL: final load failed in u128 test: %s\n", err.c_str());
            return 1;
        }
        std::remove(tmp_ckpt.c_str());
        std::remove((tmp_ckpt + ".prev").c_str());
        if (final_s.completed_stubs != 3u ||
            final_s.total_nodes.hi != 1ULL ||
            final_s.total_nodes.lo != 0x11BA0ULL ||
            final_s.total_nodes.to_dec_string() != "18446744073709624224" ||
            final_s.total_found != 1ULL ||
            final_s.xor_solution_digest != 0x94CA8ABFBC77A5EDULL ||
            hdr_line.find("crc_enc=u32x8_le spec_crc32_le=0xD6D3B319") == std::string::npos)
        {
            fprintf(stderr, "FATAL: Final >2^64 verification failed! hdr=%s\n", hdr_line.c_str());
            return 1;
        }
        printf("[PASS] 128-bit (>2^64) queue accumulator and checkpoint round trip:\n  %s\n", hdr_line.c_str());
        return 0;
    }

    if (run_one) {
        V32StubWorkunit wu{};
        wu.stub_id       = one_id;
        wu.stop_on_first = one_stop1;
        wu.want_root_counted = true;
        if (!parse_stub_spec(one_spec, wu.nMarks, wu.diffs)) {
            fprintf(stderr, "Invalid stub format: %s (expected nMarks/d1-d2-...)\n", one_spec.c_str());
            return 1;
        }
        std::vector<V32StubWorkunit> one{wu};
        if (!prepare_engine_orders(engine, one, err)) { fprintf(stderr, "FATAL: %s\n", err.c_str()); return 2; }
        wu.allow_custom_order = true;
        V32StubResultRecord r = engine.run_stub(wu);
        printf("RESULT stub_id=%llu status=%s nodes=%llu found=%llu first_len=%d digest=0x%016llX root_counted=%d spec_crc32=0x%08X wt_crc32=0x%08X minlen_crc32=0x%08X u8_crc32=0x%08X elapsed_ms=%.3f\n",
               (unsigned long long)r.stub_id, stub_status_name(r.status),
               (unsigned long long)r.nodes, (unsigned long long)r.found,
               r.first_len, (unsigned long long)r.solution_digest, r.root_counted,
               r.spec_crc32, r.wt_crc32, r.minlen_crc32, r.order_u8_crc32, r.elapsed_ms);
        return r.valid() ? 0 : 3;
    }

    if (manifest_path.empty() || state_path.empty()) {
        fprintf(stderr, "Usage:\n"
                        "  stub_queue_v32 --run-one <id> <nMarks/d1-d2-...> [--stop-on-first] [--cache-dir D] [--choose16 FILE]\n"
                        "  stub_queue_v32 --make-manifest <manifest_file> <repeats>\n"
                        "  stub_queue_v32 --manifest <file> --state <ckpt_file> [--threads N] [--checkpoint-sec 30] [--cache-dir D] [--choose16 FILE]\n"
                        "                 [--poll-every N] [--stop-after-sec S] [--write-delay-ms MS] [--normal-priority]\n");
        return 1;
    }

    std::vector<V32StubWorkunit> manifest;
    if (!read_manifest_file(manifest_path, manifest, err)) { fprintf(stderr, "FATAL: %s\n", err.c_str()); return 1; }
    if (!prepare_engine_orders(engine, manifest, err)) {
        fprintf(stderr, "FATAL: custom order setup failed: %s\n", err.c_str());
        return 2;
    }
    opt.state_path = state_path;

    CpuQueueOutcome oc;
    int rc = run_cpu_queue(engine, manifest, opt, oc, err);
    if (rc != 0) { fprintf(stderr, "FATAL: %s\n", err.c_str()); return rc; }
    printf("[Queue] PID=%lu | spec_crc32=0x%08X | manifest=%zu | resumed=%zu | inflight=%zu | pending=%zu | threads=%d | ckpt_sec=%.1fs\n",
#ifdef _WIN32
           (unsigned long)GetCurrentProcessId(),
#else
           (unsigned long)getpid(),
#endif
           engine.protocol_crc32(), manifest.size(), oc.resumed_completed, oc.resumed_inflight, oc.pending, opt.threads, opt.ckpt_sec);

    int first_len = 0;
    bool all_full = !manifest.empty();
    int common_n = manifest.empty() ? 0 : manifest[0].nMarks;
    std::vector<std::vector<int>> done_prefixes;
    for (const auto& w : manifest) {
        auto it = oc.disk.completed.find(w.stub_id);
        if (it == oc.disk.completed.end()) continue;
        if (it->second.found && (first_len == 0 || it->second.first_len < first_len)) first_len = it->second.first_len;
        if (w.stop_on_first || w.nMarks != common_n) all_full = false;
        done_prefixes.push_back(w.diffs);
    }
    std::string canon = "n/a";
    bool probe_error = false;
    if (all_full && !done_prefixes.empty()) {
        U128 c = oc.sum.total_nodes;
        size_t probe_failures = 0;
        c.add64(engine.canonical_extra_nodes(common_n, done_prefixes, nullptr, true, nullptr, &probe_failures));
        if (probe_failures) { fprintf(stderr, "ERROR: %zu ancestor probes were rejected: canonical_nodes is not available\n", probe_failures); probe_error = true; }
        else canon = c.to_dec_string();
    }

    printf("[Queue %s] completed=%zu/%zu | inflight_saved=%zu | nodes=%s | canonical_nodes=%s | found=%llu | first_len=%d | xor_digest=0x%016llX | spec_crc32=0x%08X | ckpt_flushes=%zu | elapsed=%.3fs\n",
           oc.interrupted ? "INTERRUPTED_SAVED" : "COMPLETE",
           oc.sum.completed_stubs, manifest.size(), oc.disk.inflight.size(),
           oc.sum.total_nodes.to_dec_string().c_str(), canon.c_str(),
           (unsigned long long)oc.sum.total_found, first_len,
           (unsigned long long)oc.sum.xor_solution_digest,
           engine.protocol_crc32(), oc.ckpt_writes, oc.run_sec);

    if (probe_error) return 5;
    return oc.interrupted ? 130 : 0;
}
