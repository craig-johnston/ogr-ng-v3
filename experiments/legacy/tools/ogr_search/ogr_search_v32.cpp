// Derived from tools/ogr_search/ogr_search.cpp (v3.1) by _internal/work/v32/tools/derive_tools.js for the v3.2 profile. Do not edit; change the v3.1 source or the derive script.
// ogr_search: exhaustive OGR search over a selected part of the stub space (CPU and CUDA engines, one CLI).
// See README.md. Node counts: canonical_nodes is cut independent (src/cpu/COUNTING.md); stub_nodes is the raw sum.
#include "../../src/cpu/v32_cpu_queue.h"
#include "../../src/spec/ogr32_spec.h"
#include "work_select.h"
#include "out_guard.h"
#ifdef OGR_SEARCH_GPU
#include "../../src/gpu/gpu_search_api_v32.h"
#endif

using namespace ogr_v32_cpu;

namespace {

struct Args {
    int         order = 0, depth = 0;
    std::string manifest, ranges, range_ids, from, to, write_manifest;
    std::string engine = "cpu";
    int         threads = 0, gpu = 0, quota = 2048, pool = 32, cpu_workers = 0, poll_every = 4096;
    std::string checkpoint, out, cache_dir, choose16, stop_file;
    double      ckpt_sec = 30.0, stop_after = 0.0;
    int         priority = 1;       // 0 idle, 1 below normal (default), 2 normal
    bool        fresh = false, quiet = false, list_only = false, cleanup = false, allow_overlap = false;
};

void usage() {
    fprintf(stderr,
"ogr_search --order N  <work>  [engine] [checkpoint] [output]\n"
"  work (one of):\n"
"    --depth K                          all legal depth-K stubs of the order\n"
"    --manifest FILE                    stub list '<id> <marks>/<d1>-<d2>-... <stop_on_first>'\n"
"    --ranges FILE --range ID[,ID...]   ranges written by ogr_ranges / ogr_dist (prefix keyed)\n"
"    --from PREFIX [--to PREFIX]        depth-K stubs in [PREFIX, TO) in DFS order; PREFIX = '1-2-3' or 'N/1-2-3'\n"
"               stubs must be disjoint with unique ids; --allow-overlap runs overlapping stubs anyway (e.g. golden vectors; canonical_nodes is then n/a)\n"
"  engine:      --engine cpu|gpu (cpu)  --threads N (all cores)  --gpu INDEX (0)  --quota Q (2048 in profile v3.2; 262144 in v3.1)  --pool P (32)\n"
"               --cpu-workers N (0, gpu engine only: host threads sharing the GPU queue)\n"
"  checkpoint:  --checkpoint FILE  --checkpoint-sec S (30)  --fresh (ignore and delete an existing checkpoint)  --cleanup (delete it after a complete run)\n"
"               a STOP file (--stop-file FILE, default <checkpoint>.stop) or Ctrl+C saves the in-flight state and exits with 130\n"
"  output:      --out FILE (per-stub results, OGR_V32_CHECKPOINT_V1 text read by ogr_dist)  --write-manifest FILE (the selected stubs)\n"
"               --list (print the number of selected stubs and exit)  --quiet\n"
"  merge:       ogr_search --merge OUT1 OUT2 ...   exact totals of disjoint ranges from their --out files (refuses overlapping stubs and mixed profiles;\n"
"               canonical_nodes is n/a unless every file carries CANON 1 + PFX lines)\n"
"  tables:      --cache-dir DIR ($OGR_CACHE_DIR or ./cache next to the executable)  --choose16 FILE (only to build a missing cache)\n"
"  priority:    --idle | --normal (default: below normal)\n");
}



void set_process_priority(int prio) {
#ifdef _WIN32
    SetPriorityClass(GetCurrentProcess(), prio == 0 ? IDLE_PRIORITY_CLASS : prio == 1 ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
#else
    (void)!nice(prio == 0 ? 19 : prio == 1 ? 10 : 0);
#endif
}

void remove_checkpoint_files(const std::string& p) {
    for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((p + sfx).c_str());
}

struct Totals {
    U128 nodes{};
    u64  found = 0, digest = 0;
    int  first_len = 0;
    size_t completed = 0;
};

Totals totals_of(const std::unordered_map<u64, V32StubResultRecord>& done) {
    Totals t;
    for (const auto& kv : done) {
        t.nodes.add64(kv.second.nodes);
        t.found += kv.second.found;
        t.digest ^= kv.second.solution_digest;
        if (kv.second.found && (t.first_len == 0 || kv.second.first_len < t.first_len)) t.first_len = kv.second.first_len;
    }
    t.completed = done.size();
    return t;
}

using outguard::parse_prefix_strict;

// --merge FILE...: exact totals of disjoint ranges from their --out files (canonical = sum of stub nodes + |union of ANC prefixes|).
// Refuses (exit 3, no RESULT) files of different profiles or orders and stubs covered twice (identical files, overlapping ranges,
// ancestor/descendant stubs). `canonical_nodes` is printed only when every file is canonical-aware (CANON 1 and one PFX line per
// REC); files of older versions or runs without ancestor information make it n/a (exit 0, the raw totals are still printed).
int merge_files(const std::vector<std::string>& files) {
    if (files.empty()) { fprintf(stderr, "--merge needs at least one --out file\n"); return 1; }
    U128 nodes{};
    u64 found = 0, digest = 0, stubs = 0;
    int first_len = 0;
    std::unordered_set<std::string> anc;
    std::vector<std::vector<int>> pfx;               // every stub prefix of every file
    std::unordered_set<int> orders;
    std::vector<std::string> reasons;                 // why canonical_nodes is n/a
    long long profile = -1;
    for (const auto& path : files) {
        std::string c;
        if (!read_file_limited(path, c, MAX_CKPT_BYTES)) { fprintf(stderr, "cannot read %s (missing, unreadable or implausibly large)\n", path.c_str()); return 2; }
        const size_t p = c.rfind("FOOTER_CRC32 ");
        unsigned crc = 0;
        if (p == std::string::npos || std::sscanf(c.c_str() + p, "FOOTER_CRC32 0x%x", &crc) != 1 || ogr29_spec::crc32_bytes(c.data(), p) != crc) {
            fprintf(stderr, "%s: missing or bad CRC footer\n", path.c_str());
            return 2;
        }
        std::istringstream is(c.substr(0, p));
        std::string line;
        if (!std::getline(is, line) || (line != "OGR_V32_CHECKPOINT_V1" && line != "OGR_V32_CHECKPOINT_V2")) { fprintf(stderr, "%s: not an ogr_search result file\n", path.c_str()); return 2; }
        int canon_flag = -1;                          // CANON line: -1 absent, 0 no ancestor information, 1 canonical-aware
        size_t file_recs = 0, file_pfx = 0;
        std::unordered_set<u64> rec_ids, pfx_ids;
        auto note_profile = [&](unsigned long long v) {
            if (profile < 0) profile = (long long)v;
            return profile == (long long)v;
        };
        while (std::getline(is, line)) {
            if (line.compare(0, 7, "HEADER ") == 0) {
                unsigned v = 0;
                const char* q = std::strstr(line.c_str(), "spec_crc32_le=0x");
                if (q) q += 16; else if ((q = std::strstr(line.c_str(), "spec_crc32=0x"))) q += 13;
                if (!q || std::sscanf(q, "%x", &v) != 1) { fprintf(stderr, "%s: malformed HEADER\n", path.c_str()); return 2; }
                if (!note_profile(v)) {
                    fprintf(stderr, "ERROR: %s: spec profile differs from the other input (spec_crc32 0x%08X vs 0x%08llX): refusing to merge different profiles\n", path.c_str(), v, (unsigned long long)profile);
                    return 3;
                }
                continue;
            }
            if (line.compare(0, 4, "ANC ") == 0) {
                int o; std::vector<int> d;
                if (!parse_prefix_strict(line.substr(4), o, d)) { fprintf(stderr, "%s: bad ANC line\n", path.c_str()); return 2; }
                anc.insert(line.substr(4)); orders.insert(o);
                continue;
            }
            if (line.compare(0, 6, "CANON ") == 0) { canon_flag = std::atoi(line.c_str() + 6) ? 1 : 0; continue; }
            if (line.compare(0, 6, "ORDER ") == 0) { orders.insert(std::atoi(line.c_str() + 6)); continue; }
            if (line.compare(0, 4, "PFX ") == 0) {
                unsigned long long sid = 0; int o = 0; std::vector<int> d;
                const char* sp = line.c_str() + 4;
                char* e = nullptr;
                sid = std::strtoull(sp, &e, 10);
                if (e == sp || *e != ' ' || !parse_prefix_strict(e + 1, o, d) || !pfx_ids.insert(sid).second) { fprintf(stderr, "%s: bad or repeated PFX line\n", path.c_str()); return 2; }
                orders.insert(o); pfx.push_back(std::move(d)); ++file_pfx;
                continue;
            }
            unsigned long long sid, n, f, d; unsigned st, scrc; int fl;
            if (std::sscanf(line.c_str(), "REC %llu %u %llu %llu %d 0x%llx 0x%x", &sid, &st, &n, &f, &fl, &d, &scrc) != 7) continue;
            if (!rec_ids.insert(sid).second) { fprintf(stderr, "%s: stub id %llu is listed twice\n", path.c_str(), sid); return 2; }
            if (!note_profile(scrc)) {
                fprintf(stderr, "ERROR: %s: REC spec_crc32 0x%08X differs from the other records (0x%08llX): refusing to merge different profiles\n", path.c_str(), scrc, (unsigned long long)profile);
                return 3;
            }
            if (st != 0) { fprintf(stderr, "ERROR: %s: stub %llu was not searched (status %u)\n", path.c_str(), sid, st); return 3; }
            nodes.add64(n); found += f; digest ^= d; ++stubs; ++file_recs;
            if (f && (first_len == 0 || fl < first_len)) first_len = fl;
        }
        if (canon_flag == 1 && (file_pfx != file_recs || pfx_ids != rec_ids)) { fprintf(stderr, "%s: CANON 1 but the PFX lines do not match the REC lines\n", path.c_str()); return 2; }
        if (canon_flag != 1) {
            reasons.push_back(path + (canon_flag == 0 ? ": no ancestor information (stop_on_first stubs or a run that could not count ancestors)" : ": written without CANON/PFX lines (older ogr_search or another writer), disjointness not verifiable"));
        }
    }
    if (profile != (long long)ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32) {
        fprintf(stderr, "ERROR: unknown spec profile 0x%08llX (expected 0x%08X, profile v3.2 B16)\n", (unsigned long long)profile, ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32);
        return 3;
    }
    if (orders.size() > 1) { fprintf(stderr, "ERROR: files are of different orders\n"); return 3; }
    // coverage: no prefix may equal or be an ancestor of another one (also catches the same file given twice)
    {
        std::string what;
        if (outguard::overlaps(pfx, what)) {
            fprintf(stderr, "ERROR: stub prefix %s: the inputs overlap (same file twice, overlapping ranges, or an ancestor and its descendant)\n", what.c_str());
            return 3;
        }
    }
    bool anc_ok = true;                                // every ANC must be a stub prefix or an ancestor of one
    if (reasons.empty()) {
        std::unordered_set<std::string> up;
        for (const auto& d : pfx) for (size_t l = 2; l <= d.size(); ++l) up.insert(format_stub_spec(*orders.begin(), std::vector<int>(d.begin(), d.begin() + l)));
        for (const auto& a : anc) if (!up.count(a)) anc_ok = false;
        if (!anc_ok) { fprintf(stderr, "ERROR: an ANC line is not above any stub of the inputs\n"); return 2; }
    }
    U128 canon = nodes;
    canon.add64((u64)anc.size());
    const std::string canon_s = reasons.empty() ? canon.to_dec_string() : std::string("n/a");
    for (const auto& r : reasons) fprintf(stderr, "[merge] canonical_nodes n/a: %s\n", r.c_str());
    printf("RESULT merged files=%zu stubs=%llu canonical_nodes=%s stub_nodes=%s found=%llu first_len=%d digest=0x%016llX profile=%s\n",
           files.size(), (unsigned long long)stubs, canon_s.c_str(), nodes.to_dec_string().c_str(),
           (unsigned long long)found, first_len, (unsigned long long)digest, "B16");
    return 0;
}

} // namespace

int ogr_search_main_v32(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    Args a;
    for (int i = 1; i < argc; ++i) {
        const std::string o = argv[i];
        auto val = [&]() -> const char* { if (i + 1 >= argc) { fprintf(stderr, "option %s needs a value\n", o.c_str()); std::exit(1); } return argv[++i]; };
        if (o == "--order") a.order = atoi(val());
        else if (o == "--depth") a.depth = atoi(val());
        else if (o == "--manifest") a.manifest = val();
        else if (o == "--ranges") a.ranges = val();
        else if (o == "--range") a.range_ids = val();
        else if (o == "--from") a.from = val();
        else if (o == "--to") a.to = val();
        else if (o == "--write-manifest") a.write_manifest = val();
        else if (o == "--engine") a.engine = val();
        else if (o == "--threads") a.threads = std::max(1, atoi(val()));
        else if (o == "--gpu") a.gpu = atoi(val());
        else if (o == "--quota") a.quota = std::max(1, atoi(val()));
        else if (o == "--pool") a.pool = std::max(1, atoi(val()));
        else if (o == "--cpu-workers") a.cpu_workers = std::max(0, atoi(val()));
        else if (o == "--checkpoint") a.checkpoint = val();
        else if (o == "--checkpoint-sec") a.ckpt_sec = std::max(0.2, atof(val()));
        else if (o == "--fresh") a.fresh = true;
        else if (o == "--stop-file") a.stop_file = val();
        else if (o == "--out") a.out = val();
        else if (o == "--cache-dir") a.cache_dir = val();
        else if (o == "--choose16") a.choose16 = val();
        else if (o == "--idle") a.priority = 0;
        else if (o == "--normal") a.priority = 2;
        else if (o == "--quiet") a.quiet = true;
        else if (o == "--list") a.list_only = true;
        else if (o == "--cleanup") a.cleanup = true;
        else if (o == "--allow-overlap") a.allow_overlap = true;
        else if (o == "--stop-after-sec") a.stop_after = atof(val());
        else if (o == "--poll-every") a.poll_every = std::max(1, atoi(val()));
        else if (o == "--write-delay-ms") g_write_delay_ms = std::max(0, atoi(val()));
        else if (o == "--merge") { std::vector<std::string> fl; while (i + 1 < argc && argv[i + 1][0] != (char)45) fl.push_back(argv[++i]); return merge_files(fl); }
        else if (o == "-h" || o == "--help") { usage(); return 0; }
        else { fprintf(stderr, "unknown option %s\n", o.c_str()); usage(); return 1; }
    }
    if (a.engine != "cpu" && a.engine != "gpu") { fprintf(stderr, "--engine must be cpu or gpu\n"); return 1; }
#ifndef OGR_SEARCH_GPU
    if (a.engine == "gpu") { fprintf(stderr, "this build has no GPU engine (build with build.cmd gpu)\n"); return 1; }
#endif
    if (!a.range_ids.empty() && a.ranges.empty()) { fprintf(stderr, "--range needs --ranges FILE\n"); return 1; }
    if (a.threads <= 0) a.threads = std::max(1u, std::thread::hardware_concurrency());
    if (a.stop_file.empty() && !a.checkpoint.empty()) a.stop_file = a.checkpoint + ".stop";

    // ---- work selection (no tables needed) ----
    std::vector<V32StubWorkunit> manifest;
    std::string err, work_desc;
    int order = a.order;
    if (!a.manifest.empty()) {
        if (!a.ranges.empty() || !a.from.empty() || !a.to.empty() || a.depth) { fprintf(stderr, "--manifest cannot be combined with --depth/--ranges/--from/--to\n"); return 1; }
        if (!read_manifest_file(a.manifest, manifest, err)) { fprintf(stderr, "FATAL: %s\n", err.c_str()); return 1; }
        if (manifest.empty()) { fprintf(stderr, "FATAL: empty manifest\n"); return 1; }
        for (auto& w : manifest) {
            if (w.nMarks != manifest[0].nMarks) { fprintf(stderr, "FATAL: manifest mixes orders\n"); return 1; }
            if (order && w.nMarks != order) { fprintf(stderr, "FATAL: manifest stubs are of order %d, --order says %d\n", w.nMarks, order); return 1; }
        }
        order = manifest[0].nMarks;
        work_desc = "manifest " + a.manifest;
    } else {
        wsel::Request rq;
        rq.order = a.order; rq.depth = a.depth; rq.ranges_file = a.ranges; rq.range_ids = a.range_ids; rq.from = a.from; rq.to = a.to;
        wsel::Selection sel;
        if (!wsel::select(rq, sel, err)) { fprintf(stderr, "FATAL: %s\n", err.c_str()); usage(); return 1; }
        order = sel.order;
        work_desc = sel.description;
        u64 id = 1;
        for (auto& p : sel.stubs) {
            V32StubWorkunit w{};
            w.stub_id = id++; w.nMarks = order; w.diffs = p; w.allow_custom_order = true; w.want_root_counted = true;
            manifest.push_back(std::move(w));
        }
        if (manifest.empty()) { fprintf(stderr, "FATAL: the selection contains no stubs\n"); return 1; }
    }
    if (a.order && a.order != order) { fprintf(stderr, "FATAL: --order %d does not match the work (order %d)\n", a.order, order); return 1; }
    bool overlapping = false;
    {   // ids must be unique and the stubs disjoint: a stub that is listed twice (or under its ancestor) would silently count its nodes twice
        std::unordered_set<u64> ids;
        std::vector<std::vector<int>> pf;
        for (auto& w : manifest) {
            if (!ids.insert(w.stub_id).second) { fprintf(stderr, "FATAL: stub id %llu appears twice in the work list\n", (unsigned long long)w.stub_id); return 1; }
            pf.push_back(w.diffs);
        }
        std::string what;
        if (outguard::overlaps(pf, what)) {
            if (!a.allow_overlap) { fprintf(stderr, "FATAL: the work list is not disjoint: stub prefix %s is listed twice or is an ancestor of another stub (--allow-overlap to run it anyway: the raw sums then count overlapping work twice and canonical_nodes is n/a)\n", what.c_str()); return 1; }
            overlapping = true;
            if (!a.quiet) fprintf(stderr, "[ogr_search] note: overlapping stubs (%s): canonical_nodes is n/a\n", what.c_str());
        }
    }
    bool any_stop1 = false;
    for (auto& w : manifest) any_stop1 |= w.stop_on_first;

    if (!a.write_manifest.empty()) {
        FILE* f = std::fopen(a.write_manifest.c_str(), "wb");
        if (!f) { fprintf(stderr, "FATAL: cannot write %s\n", a.write_manifest.c_str()); return 1; }
        fprintf(f, "# ogr_search selection: order %d, %s, %zu stubs\n", order, work_desc.c_str(), manifest.size());
        for (auto& w : manifest) fprintf(f, "%llu %s %d\n", (unsigned long long)w.stub_id, format_stub_spec(w.nMarks, w.diffs).c_str(), w.stop_on_first ? 1 : 0);
        std::fclose(f);
    }
    printf("[ogr_search] engine=%s order=%d work=\"%s\" stubs=%zu\n", a.engine.c_str(), order, work_desc.c_str(), manifest.size());
    if (a.list_only) return 0;

    set_process_priority(a.priority);
    install_stop_handlers();
    if (a.fresh && !a.checkpoint.empty()) remove_checkpoint_files(a.checkpoint);
    if (a.checkpoint.empty() && !a.quiet) fprintf(stderr, "[ogr_search] note: no --checkpoint; an interruption loses all progress\n");

    std::unordered_map<u64, V32StubResultRecord> done;   // completed stubs by manifest id
    double tables_sec = 0.0, search_sec = 0.0;
    bool interrupted = false;
    u64 canon_extra = 0;
    bool canon_ok = !any_stop1 && !overlapping;
    size_t probe_failures = 0;
    U128 resumed_nodes{};
    std::vector<std::vector<int>> counted_pfx;
    std::string device_note;
    const u32 proto = ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32;
    u32 spec_crc = proto;

    if (a.engine == "cpu") {
        V32ChampionEngine engine;
        auto t0 = std::chrono::steady_clock::now();
        if (!engine.init_cached(16, &err, a.cache_dir, a.choose16)) { fprintf(stderr, "FATAL: tables: %s\n", err.c_str()); return 2; }
        if (!prepare_engine_orders(engine, manifest, err)) { fprintf(stderr, "FATAL: custom order setup failed: %s\n", err.c_str()); return 2; }
        tables_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        spec_crc = engine.protocol_crc32();
        if (!a.quiet) printf("[Tables] ready in %.3f s (verified cache; excluded from the search time)\n", tables_sec);

        CpuQueueOptions opt;
        opt.state_path = a.checkpoint; opt.threads = a.threads; opt.ckpt_sec = a.ckpt_sec; opt.stop_after = a.stop_after;
        opt.poll_every = a.poll_every; opt.priority = a.priority; opt.stop_file = a.stop_file; opt.quiet = a.quiet;
        CpuQueueOutcome oc;
        int rc = run_cpu_queue(engine, manifest, opt, oc, err);
        if (rc != 0) { fprintf(stderr, "FATAL: %s\n", err.c_str()); return rc; }
        done = oc.disk.completed;
        search_sec = oc.run_sec;
        interrupted = oc.interrupted;
        resumed_nodes = oc.resumed_nodes;
        if (oc.resumed_completed || oc.resumed_inflight)
            printf("[ogr_search] resumed from checkpoint: %zu completed stubs, %zu in-flight stubs restored\n", oc.resumed_completed, oc.resumed_inflight);
        if (canon_ok) {
            std::vector<std::vector<int>> pf;
            for (auto& w : manifest) if (done.count(w.stub_id)) pf.push_back(w.diffs);
            if (!pf.empty()) canon_extra = engine.canonical_extra_nodes(order, pf, nullptr, true, &counted_pfx, &probe_failures);
        }
        device_note = "threads=" + std::to_string(a.threads);
    } else {
#ifdef OGR_SEARCH_GPU
        if (any_stop1) { fprintf(stderr, "FATAL: the GPU engine does not support stop_on_first stubs\n"); return 1; }
        ogr_gpu_search_v32::Params gp;
        for (auto& w : manifest) gp.stubs.push_back({w.stub_id, w.nMarks, w.diffs});
        gp.ckpt = a.checkpoint; gp.ckpt_sec = a.ckpt_sec; gp.device = a.gpu; gp.quota = a.quota; gp.pool = a.pool;
        gp.cpu_workers = a.cpu_workers; gp.cache_dir = a.cache_dir; gp.choose16 = a.choose16; gp.stop_file = a.stop_file; gp.quiet = a.quiet;
        ogr_gpu_search_v32::Result gr;
        int rc = ogr_gpu_search_v32::run(gp, gr);
        if (rc != 0) { fprintf(stderr, "FATAL: %s\n", gr.err.c_str()); return rc; }
        tables_sec = gr.tables_sec + gr.upload_sec;
        search_sec = gr.search_sec;
        interrupted = gr.interrupted;
        canon_extra = gr.canonical_extra;
        counted_pfx = gr.counted_prefixes;
        probe_failures = (size_t)gr.probe_failures;
        for (auto& r : gr.recs) {
            if (!r.done) continue;
            V32StubResultRecord x{};
            x.stub_id = r.id; x.status = (StubStatus)r.status; x.nodes = r.nodes; x.found = r.found; x.first_len = r.first_len;
            x.solution_digest = r.digest; x.root_counted = r.root_counted; x.spec_crc32 = proto;
            done[x.stub_id] = x;
        }
        device_note = "gpu=" + std::to_string(a.gpu) + " (" + gr.device_name + ")";
        if (gr.resumed_completed) printf("[ogr_search] resumed from checkpoint: %llu completed stubs\n", (unsigned long long)gr.resumed_completed);
#endif
    }

    const Totals t = totals_of(done);
    // A rejected stub (validation status != Ok) or a failed ancestor probe means the totals cannot be trusted: no --out file, canonical n/a, exit 5.
    int rc_err = 0;
    {
        size_t bad = 0; u64 bad_id = 0; unsigned bad_st = 0;
        for (auto& kv : done) if (kv.second.status != StubStatus::Ok && bad++ == 0) { bad_id = kv.first; bad_st = (unsigned)kv.second.status; }
        if (bad) { fprintf(stderr, "FATAL: %zu stub(s) were rejected by the engine's validation (first: stub id %llu, status %u): the totals are not valid\n", bad, (unsigned long long)bad_id, bad_st); rc_err = 5; canon_ok = false; }
        if (probe_failures) { fprintf(stderr, "FATAL: %zu ancestor probe(s) were rejected: the canonical node total is not available\n", probe_failures); rc_err = 5; canon_ok = false; }
    }
    if (!a.out.empty() && !rc_err) {
        CkptState cs;
        cs.completed = done;
        if (!canon_ok) for (auto& kv : cs.completed) kv.second.root_counted = -1;   // no ancestor information: ogr_dist reads such a file as not canonical-aware
        for (auto& p : counted_pfx) cs.anc.push_back(format_stub_spec(order, p));
        cs.tail.push_back(canon_ok ? "CANON 1" : "CANON 0");
        cs.tail.push_back("ORDER " + std::to_string(order));
        for (auto& w : manifest) if (done.count(w.stub_id)) cs.tail.push_back("PFX " + std::to_string((unsigned long long)w.stub_id) + " " + format_stub_spec(order, w.diffs));
        if (!save_checkpoint_atomic(a.out, spec_crc, cs, true)) { fprintf(stderr, "FATAL: cannot write %s\n", a.out.c_str()); return 4; }
    }
    U128 canon = t.nodes;
    canon.add64(canon_extra);
    const bool partial = t.completed != manifest.size();
    const std::string canon_s = canon_ok ? canon.to_dec_string() : std::string("n/a");
    const double rate = search_sec > 0 ? (double)(t.nodes.lo - resumed_nodes.lo) / search_sec : 0.0;

    printf("[ogr_search %s] engine=%s %s | order %d | stubs %zu/%zu%s\n", rc_err ? "ERROR (totals not valid)" : interrupted ? "INTERRUPTED (state saved)" : "COMPLETE", a.engine.c_str(), device_note.c_str(),
           order, t.completed, manifest.size(), partial ? " (partial: totals cover the completed stubs only)" : "");
    printf("  canonical_nodes : %s%s\n", canon_s.c_str(), canon_ok ? "   (cut independent; includes the counted ancestors of the stub roots)" : rc_err ? "   (not available: see the FATAL message)" : overlapping ? "   (overlapping stubs: not defined)" : "   (stop_on_first stubs: not defined)");
    printf("  stub_nodes      : %s   (raw sum over the stubs; depends on how the space was cut)\n", t.nodes.to_dec_string().c_str());
    printf("  found           : %llu   first_len=%d   digest=0x%016llX\n", (unsigned long long)t.found, t.first_len, (unsigned long long)t.digest);
    printf("  tables ready    : %.3f s (excluded)   search wall: %.3f s   rate: %.1f Mnodes/s (stub nodes searched in this session / search wall)\n",
           tables_sec, search_sec, rate / 1e6);
    printf("RESULT engine=%s order=%d stubs=%zu completed=%zu canonical_nodes=%s stub_nodes=%s found=%llu first_len=%d digest=0x%016llX wall_sec=%.3f tables_sec=%.3f nodes_per_sec=%.0f status=%s\n",
           a.engine.c_str(), order, manifest.size(), t.completed, canon_s.c_str(), t.nodes.to_dec_string().c_str(), (unsigned long long)t.found,
           t.first_len, (unsigned long long)t.digest, search_sec, tables_sec, rate, rc_err ? "error" : interrupted ? "interrupted" : "complete");
    if (rc_err) return rc_err;
    if (!interrupted && a.cleanup && !a.checkpoint.empty()) remove_checkpoint_files(a.checkpoint);
    return interrupted ? 130 : 0;
}
