// Derived from src/cpu/v31_cpu_queue.h (frozen v3.1, not edited) by _internal/work/v32/tools/derive_queue.js for the v3.2 profile.
// OGR v3.1 CPU stub queue: checkpointed, resumable, suspend-on-stop (shared by stub_queue_v32 and tools/ogr_search).
//
// Checkpoints (text, CRC-32 footer) hold the completed stubs and the in-flight DFS state of every running
// stub. They are written temp + fsync + rename, the previous generation is kept as <ckpt>.prev, and the
// loader picks the newest valid of <ckpt>, <ckpt>.tmp, <ckpt>.prev. Format V1 (completed stubs only) is
// still read and can be written (save_checkpoint_atomic(..., v1=true)). A stop request (Ctrl+C, SIGTERM,
// stop file, stop_after_sec) suspends every running stub, saves its state and the queue returns `interrupted`;
// a hard kill loses at most one checkpoint interval.
//
// Totals: `nodes` is the sum of the raw per-stub counts (unchanged engine accounting, frozen goldens).
// `canonical_nodes` adds the placements at and above the stub roots (see COUNTING.md) and is identical for
// every cut of the same search space.
#pragma once
#include "ogr_v32_champion.h"
#include <csignal>
#include <mutex>
#include <thread>
#include <fstream>
#include <sstream>
#include <functional>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace ogr_v32_cpu {

static inline void sleep_ms(int ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000);
#endif
}
static inline bool file_exists(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (f) std::fclose(f);
    return f != nullptr;
}
// Reads a whole text file; false if it cannot be opened or is larger than `max_bytes` (no unbounded allocation from an untrusted file).
static inline bool read_file_limited(const std::string& p, std::string& out, size_t max_bytes, bool* too_big = nullptr) {
    if (too_big) *too_big = false;
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    const std::streamoff sz = in.tellg();
    if (sz < 0 || (unsigned long long)sz > max_bytes) { if (too_big) *too_big = true; return false; }
    in.seekg(0, std::ios::beg);
    out.resize((size_t)sz);
    if (sz) in.read(&out[0], sz);
    return (std::streamoff)in.gcount() == sz;
}
static inline bool commit_file(FILE* f) {
#ifdef _WIN32
    return _commit(_fileno(f)) == 0;
#else
    return fsync(fileno(f)) == 0;
#endif
}
// Replaces `to` by `from` durably.
static inline bool replace_file(const std::string& from, const std::string& to) {
#ifdef _WIN32
    return MoveFileExA(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}


struct U128 {
    u64 lo = 0;
    u64 hi = 0;

    void add64(u64 v) {
        u64 next_lo = lo + v;
        if (next_lo < lo) ++hi;
        lo = next_lo;
    }

    std::string to_dec_string() const {
        if (hi == 0) {
            char b[32];
            std::snprintf(b, sizeof(b), "%llu", (unsigned long long)lo);
            return b;
        }
        u32 limbs[4] = {
            (u32)(hi >> 32), (u32)(hi & 0xFFFFFFFFu),
            (u32)(lo >> 32), (u32)(lo & 0xFFFFFFFFu)
        };
        std::string digits;
        for (;;) {
            bool all_zero = true;
            u64 rem = 0;
            for (int i = 0; i < 4; ++i) {
                u64 cur = (rem << 32) | limbs[i];
                limbs[i] = (u32)(cur / 10ULL);
                rem      = cur % 10ULL;
                if (limbs[i] != 0) all_zero = false;
            }
            digits.push_back((char)('0' + rem));
            if (all_zero) break;
        }
        std::reverse(digits.begin(), digits.end());
        return digits;
    }
};

static std::atomic<bool> g_stop_requested{false};

#ifdef _WIN32
static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT ||
        ctrl_type == CTRL_CLOSE_EVENT || ctrl_type == CTRL_SHUTDOWN_EVENT)
    {
        g_stop_requested.store(true, std::memory_order_release);
        return TRUE;
    }
    return FALSE;
}
#endif

static void posix_sig_handler(int) { g_stop_requested.store(true, std::memory_order_release); }

static void install_stop_handlers() {
#ifdef _WIN32
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#endif
    std::signal(SIGINT,  posix_sig_handler);
    std::signal(SIGTERM, posix_sig_handler);
}

static bool parse_stub_spec(const std::string& spec_str, int& out_marks, std::vector<int>& out_diffs) {
    out_marks = 0;
    out_diffs.clear();
    size_t slash = spec_str.find('/');
    if (slash == std::string::npos) return false;
    out_marks = std::atoi(spec_str.substr(0, slash).c_str());
    std::string rest = spec_str.substr(slash + 1);
    if (rest.empty() || rest == "empty") return true;
    size_t pos = 0;
    while (pos < rest.size()) {
        size_t dash = rest.find('-', pos);
        if (dash == pos) dash = rest.find('-', pos + 1);
        std::string tok = (dash == std::string::npos) ? rest.substr(pos) : rest.substr(pos, dash - pos);
        if (!tok.empty()) out_diffs.push_back(std::atoi(tok.c_str()));
        if (dash == std::string::npos) break;
        pos = dash + 1;
    }
    return true;
}

static std::string format_stub_spec(int nMarks, const std::vector<int>& diffs) {
    std::ostringstream oss;
    oss << nMarks << "/";
    if (diffs.empty()) oss << "empty";
    for (size_t i = 0; i < diffs.size(); ++i) {
        if (i) oss << "-";
        oss << diffs[i];
    }
    return oss.str();
}

struct QueueSummary {
    size_t completed_stubs     = 0;
    U128   total_nodes         = {};
    u64    total_found         = 0;
    u64    xor_solution_digest = 0;
};

struct CkptState {
    std::unordered_map<u64, V32StubResultRecord> completed;
    std::unordered_map<u64, V32StubSnapshot>     inflight;
    std::vector<std::string>                     anc;   // "ANC <order>/<prefix>" lines (counted ancestors, written to --out files only)
    std::vector<std::string>                     tail;  // further verbatim lines after the ANC lines ("CANON 0|1", "ORDER n", "PFX <id> <order>/<prefix>"; --out files only)
    u64 gen = 0;
    u64 manifest_fnv = 0;
};

static u64 manifest_fingerprint(const std::vector<V32StubWorkunit>& m) {
    u64 h = 0xCBF29CE484222325ULL;
    auto mix = [&](u64 v) { for (int b = 0; b < 8; ++b) { h ^= (v >> (8 * b)) & 0xFF; h *= 0x100000001B3ULL; } };
    mix(m.size());
    for (const auto& w : m) {
        mix(w.stub_id); mix((u64)w.nMarks); mix(w.diffs.size());
        for (int d : w.diffs) mix((u64)(u32)d);
    }
    return h;
}

static std::string to_hex(const std::vector<u8>& b) {
    static const char* H = "0123456789ABCDEF";
    std::string s;
    s.reserve(b.size() * 2);
    for (u8 v : b) { s.push_back(H[v >> 4]); s.push_back(H[v & 15]); }
    return s;
}

static bool from_hex(const std::string& s, std::vector<u8>& out) {
    if (s.size() % 2) return false;
    out.resize(s.size() / 2);
    auto nib = [](char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (size_t i = 0; i < out.size(); ++i) {
        int a = nib(s[2 * i]), b = nib(s[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        out[i] = (u8)(a * 16 + b);
    }
    return true;
}

static int g_write_delay_ms = 0;
static const size_t MAX_CKPT_BYTES = (size_t)1 << 30;   // checkpoints / result files / manifests are read whole: refuse anything above 1 GiB

// Checkpoint V2:
//   OGR_V32_CHECKPOINT_V2
//   HEADER crc_enc=u32x8_le spec_crc32_le=0x.. manifest=0x.. gen=N completed=N inflight=N nodes_hi=0x.. nodes_lo=0x.. nodes_dec=D found=N xor_digest=0x..
//   REC <id> <status> <nodes> <found> <first_len> <digest> <spec_crc32> <root_counted>
//   INFL <id> <hex of V32StubSnapshot bytes (state + CRC-32)>
//   FOOTER_CRC32 0x..           (CRC-32 of everything before the footer)
// Totals in HEADER cover completed stubs only (128-bit exact). V1 files have no manifest/gen/inflight/root_counted.
// v1=true writes the completed stubs only, as OGR_V32_CHECKPOINT_V1 with an extra trailing root_counted field per REC
// (what ogr_dist reads; V1 readers ignore the extra field).
static bool save_checkpoint_atomic(const std::string& ckpt_path, u32 spec_crc32, const CkptState& st, bool v1 = false) {
    std::vector<u64> ids;
    ids.reserve(st.completed.size());
    for (const auto& kv : st.completed) ids.push_back(kv.first);
    std::sort(ids.begin(), ids.end());
    std::vector<u64> inf_ids;
    for (const auto& kv : st.inflight) inf_ids.push_back(kv.first);
    std::sort(inf_ids.begin(), inf_ids.end());

    U128 tot_nodes{};
    u64  tot_found = 0;
    u64  xor_dig   = 0;
    for (u64 id : ids) {
        const auto& r = st.completed.at(id);
        tot_nodes.add64(r.nodes);
        tot_found += r.found;
        xor_dig   ^= r.solution_digest;
    }

    std::ostringstream body;
    body << (v1 ? "OGR_V32_CHECKPOINT_V1\n" : "OGR_V32_CHECKPOINT_V2\n");
    char hdr[480];
    if (v1) {
        std::snprintf(hdr, sizeof(hdr),
                      "HEADER crc_enc=u32x8_le spec_crc32_le=0x%08X completed=%zu nodes_hi=0x%016llX nodes_lo=0x%016llX nodes_dec=%s found=%llu xor_digest=0x%016llX\n",
                      spec_crc32, ids.size(), (unsigned long long)tot_nodes.hi, (unsigned long long)tot_nodes.lo,
                      tot_nodes.to_dec_string().c_str(), (unsigned long long)tot_found, (unsigned long long)xor_dig);
        inf_ids.clear();
    } else {
        std::snprintf(hdr, sizeof(hdr),
                      "HEADER crc_enc=u32x8_le spec_crc32_le=0x%08X manifest=0x%016llX gen=%llu completed=%zu inflight=%zu nodes_hi=0x%016llX nodes_lo=0x%016llX nodes_dec=%s found=%llu xor_digest=0x%016llX\n",
                      spec_crc32, (unsigned long long)st.manifest_fnv, (unsigned long long)st.gen, ids.size(), inf_ids.size(),
                      (unsigned long long)tot_nodes.hi, (unsigned long long)tot_nodes.lo,
                      tot_nodes.to_dec_string().c_str(),
                      (unsigned long long)tot_found, (unsigned long long)xor_dig);
    }
    body << hdr;

    for (u64 id : ids) {
        const auto& r = st.completed.at(id);
        char line[256];
        std::snprintf(line, sizeof(line), "REC %llu %u %llu %llu %d 0x%016llX 0x%08X %d\n",
                      (unsigned long long)r.stub_id, (unsigned)r.status, (unsigned long long)r.nodes,
                      (unsigned long long)r.found, r.first_len, (unsigned long long)r.solution_digest,
                      r.spec_crc32, r.root_counted);
        body << line;
    }
    for (const auto& s : st.anc) body << "ANC " << s << '\n';
    for (const auto& s : st.tail) body << s << '\n';
    for (u64 id : inf_ids) body << "INFL " << id << " " << to_hex(st.inflight.at(id).bytes) << "\n";

    const std::string payload = body.str();
    const u32 file_crc = ogr29_spec::crc32_bytes(payload.data(), payload.size());
    char ftr[64];
    std::snprintf(ftr, sizeof(ftr), "FOOTER_CRC32 0x%08X\n", file_crc);
    const std::string full_text = payload + ftr;

    const std::string tmp_path  = ckpt_path + ".tmp";
    const std::string prev_path = ckpt_path + ".prev";
    FILE* f = std::fopen(tmp_path.c_str(), "wb");
    if (!f) return false;
    if (std::fwrite(full_text.data(), 1, full_text.size(), f) != full_text.size() ||
        std::fflush(f) != 0 || !commit_file(f))
    {
        std::fclose(f);
        return false;
    }
    std::fclose(f);
    if (g_write_delay_ms > 0) sleep_ms(g_write_delay_ms);

    if (file_exists(ckpt_path)) {
        if (!replace_file(ckpt_path, prev_path)) return false;
        if (g_write_delay_ms > 0) sleep_ms(g_write_delay_ms);
    }
    return replace_file(tmp_path, ckpt_path);
}

// Parses one checkpoint file (V1 or V2). Returns 1 ok, 0 absent, -1 invalid.
static int load_checkpoint_file(const std::string& path, u32 expected_spec_crc32, CkptState& out,
                                QueueSummary& sum, std::string& err)
{
    out = CkptState{};
    sum = QueueSummary{};
    if (!file_exists(path)) return 0;
    std::string content;
    bool too_big = false;
    if (!read_file_limited(path, content, MAX_CKPT_BYTES, &too_big)) { err = too_big ? "file implausibly large" : "cannot read file"; return -1; }
    const std::string tag = "FOOTER_CRC32 ";
    size_t pos = content.rfind(tag);
    if (pos == std::string::npos) { err = "missing FOOTER_CRC32"; return -1; }
    u32 stored_crc = 0;
    if (std::sscanf(content.c_str() + pos + tag.size(), "0x%x", &stored_crc) != 1) { err = "malformed FOOTER_CRC32"; return -1; }
    if (ogr29_spec::crc32_bytes(content.data(), pos) != stored_crc) { err = "FOOTER_CRC32 integrity check failed"; return -1; }

    std::istringstream iss(content.substr(0, pos));
    std::string line;
    if (!std::getline(iss, line)) { err = "empty checkpoint"; return -1; }
    const bool v2 = (line == "OGR_V32_CHECKPOINT_V2");
    if (!v2 && line != "OGR_V32_CHECKPOINT_V1") { err = "invalid magic line"; return -1; }
    if (!std::getline(iss, line)) { err = "missing HEADER"; return -1; }

    u32 hdr_spec_crc = 0;
    unsigned long long hdr_comp = 0, hdr_infl = 0, hdr_hi = 0, hdr_lo = 0, hdr_found = 0, hdr_dig = 0, hdr_gen = 0, hdr_man = 0;
    char dec_buf[64]{};
    bool parsed_hdr;
    if (v2) {
        parsed_hdr = std::sscanf(line.c_str(),
            "HEADER crc_enc=u32x8_le spec_crc32_le=0x%x manifest=0x%llx gen=%llu completed=%llu inflight=%llu nodes_hi=0x%llx nodes_lo=0x%llx nodes_dec=%63s found=%llu xor_digest=0x%llx",
            &hdr_spec_crc, &hdr_man, &hdr_gen, &hdr_comp, &hdr_infl, &hdr_hi, &hdr_lo, dec_buf, &hdr_found, &hdr_dig) == 10;
    } else {
        parsed_hdr =
            (std::sscanf(line.c_str(),
                         "HEADER crc_enc=u32x8_le spec_crc32_le=0x%x completed=%llu nodes_hi=0x%llx nodes_lo=0x%llx nodes_dec=%63s found=%llu xor_digest=0x%llx",
                         &hdr_spec_crc, &hdr_comp, &hdr_hi, &hdr_lo, dec_buf, &hdr_found, &hdr_dig) == 7) ||
            (std::sscanf(line.c_str(),
                         "HEADER spec_crc32=0x%x completed=%llu nodes_hi=0x%llx nodes_lo=0x%llx nodes_dec=%63s found=%llu xor_digest=0x%llx",
                         &hdr_spec_crc, &hdr_comp, &hdr_hi, &hdr_lo, dec_buf, &hdr_found, &hdr_dig) == 7);
    }
    if (!parsed_hdr) { err = "malformed HEADER"; return -1; }
    if (hdr_spec_crc != expected_spec_crc32) { err = "spec_crc32 mismatches active engine"; return -1; }
    out.gen = hdr_gen;
    out.manifest_fnv = hdr_man;

    U128 chk_nodes{};
    u64  chk_found = 0, chk_dig = 0;
    while (std::getline(iss, line)) {
        if (line.empty()) continue;
        if (line.compare(0, 4, "ANC ") == 0 || line.compare(0, 4, "PFX ") == 0 || line.compare(0, 6, "ORDER ") == 0 || line.compare(0, 6, "CANON ") == 0) continue;
        if (line.compare(0, 5, "INFL ") == 0) {
            unsigned long long sid = 0;
            char* hex = nullptr;
            sid = std::strtoull(line.c_str() + 5, &hex, 10);
            V32StubSnapshot sn;
            if (!hex || *hex != ' ' || !from_hex(std::string(hex + 1), sn.bytes)) { err = "malformed INFL line"; return -1; }
            out.inflight[(u64)sid] = std::move(sn);
            continue;
        }
        unsigned long long sid = 0, nodes = 0, found = 0, dig = 0;
        unsigned st_u = 0, scrc = 0;
        int flen = 0, rc = -1;
        int n = std::sscanf(line.c_str(), "REC %llu %u %llu %llu %d 0x%llx 0x%x %d",
                            &sid, &st_u, &nodes, &found, &flen, &dig, &scrc, &rc);
        if (n < 7) { err = "malformed REC line"; return -1; }
        if (n == 7) rc = -1;
        if (scrc != expected_spec_crc32) { err = "record spec_crc32 mismatch"; return -1; }
        V32StubResultRecord r{};
        r.stub_id         = (u64)sid;
        r.status          = (StubStatus)st_u;
        r.nodes           = (u64)nodes;
        r.found           = (u64)found;
        r.first_len       = flen;
        r.solution_digest = (u64)dig;
        r.spec_crc32      = scrc;
        r.root_counted    = rc;
        out.completed[r.stub_id] = r;
        chk_nodes.add64(r.nodes);
        chk_found += r.found;
        chk_dig   ^= r.solution_digest;
    }
    if (out.completed.size() != (size_t)hdr_comp || out.inflight.size() != (size_t)hdr_infl ||
        chk_nodes.hi != (u64)hdr_hi || chk_nodes.lo != (u64)hdr_lo ||
        chk_found != (u64)hdr_found || chk_dig != (u64)hdr_dig)
    {
        err = "record totals do not match HEADER";
        return -1;
    }
    for (const auto& kv : out.inflight) if (out.completed.count(kv.first)) { err = "stub both completed and in flight"; return -1; }
    sum.completed_stubs     = out.completed.size();
    sum.total_nodes         = chk_nodes;
    sum.total_found         = chk_found;
    sum.xor_solution_digest = chk_dig;
    return 1;
}

// Loads the newest valid generation among <path>, <path>.tmp, <path>.prev.
static bool load_checkpoint_verified(const std::string& path, u32 expected_spec_crc32, CkptState& out,
                                     QueueSummary& sum, std::string* err_out = nullptr)
{
    out = CkptState{};
    sum = QueueSummary{};
    const char* suffix[3] = {"", ".tmp", ".prev"};
    bool any = false, have = false;
    std::string last_err;
    for (const char* sfx : suffix) {
        CkptState cs;
        QueueSummary qs;
        std::string e;
        int rc = load_checkpoint_file(path + sfx, expected_spec_crc32, cs, qs, e);
        if (rc == 0) continue;
        any = true;
        if (rc < 0) {
            last_err = path + sfx + ": " + e;
            fprintf(stderr, "[Checkpoint] ignoring %s%s: %s\n", path.c_str(), sfx, e.c_str());
            continue;
        }
        if (!have || cs.gen > out.gen) { out = std::move(cs); sum = qs; have = true; }
    }
    if (!any) return true;
    if (!have) { if (err_out) *err_out = last_err; return false; }
    return true;
}

struct WorkerSlot {
    V32StubControl ctl;
    std::mutex     mu;
    bool           active = false;
    u64            stub_id = 0;
    bool           has_snap = false;
    V32StubSnapshot snap;
    u64            pub_gen = 0;     // value of ctl.snap_gen when the last snapshot of the running stub was published (0: none yet)
    u64            start_gen = 0;   // value of ctl.snap_gen when the running stub was started
};

static void slot_publish(void* user, const V32StubSnapshot& s) {
    WorkerSlot* sl = (WorkerSlot*)user;
    std::lock_guard<std::mutex> lk(sl->mu);
    sl->snap = s;
    sl->has_snap = true;
    sl->pub_gen = sl->ctl.snap_gen.load(std::memory_order_acquire);
}

static bool prepare_engine_orders(V32ChampionEngine& engine, const std::vector<V32StubWorkunit>& manifest, std::string& err) {
    std::unordered_set<int> done;
    for (const auto& w : manifest) {
        if (w.nMarks >= 4 && w.nMarks < ogr29_spec::MIN_CANON_MARKS && done.insert(w.nMarks).second) {
            if (!engine.build_custom_order(w.nMarks, ogr29_spec::PROVEN_OGR_LB[w.nMarks - 1], &err)) return false;
        }
    }
    return true;
}

// Manifest lines: "<id> <nMarks>/<d1>-<d2>-... [stop_on_first]"; '#' starts a comment line.
static bool read_manifest_file(const std::string& path, std::vector<V32StubWorkunit>& manifest, std::string& err) {
    std::string text;
    bool too_big = false;
    if (!read_file_limited(path, text, MAX_CKPT_BYTES, &too_big)) { err = (too_big ? "manifest file implausibly large: " : "cannot open manifest file ") + path; return false; }
    std::istringstream mf(text);
    std::string line;
    while (std::getline(mf, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find_first_not_of(" \t") == std::string::npos || line[0] == '#') continue;
        std::istringstream iss(line);
        u64 sid = 0;
        std::string sspec;
        int stop1 = 0;
        if (!(iss >> sid >> sspec)) { err = "malformed manifest line: " + line; return false; }
        iss >> stop1;
        V32StubWorkunit wu{};
        wu.stub_id            = sid;
        wu.stop_on_first      = (stop1 != 0);
        wu.allow_custom_order = true;
        wu.want_root_counted  = true;
        if (!parse_stub_spec(sspec, wu.nMarks, wu.diffs)) { err = "malformed manifest line: " + line; return false; }
        manifest.push_back(std::move(wu));
    }
    return true;
}

struct CpuQueueOptions {
    std::string state_path;          // checkpoint file (V2); empty: no checkpoint is read or written
    int         threads     = 1;
    double      ckpt_sec    = 30.0;
    double      stop_after  = 0.0;   // test hook: request a stop after this many seconds
    double      snap_wait_sec = 5.0; // longest wait for the running stubs to publish their state before a periodic checkpoint is written
    int         poll_every  = 4096;
    int         priority    = 1;     // 0 idle, 1 below normal, 2 normal (worker threads; the caller sets the process class)
    std::string stop_file;           // when this file appears it is deleted and a stop is requested
    bool        quiet       = false;
};

struct CpuQueueOutcome {
    CkptState    disk;               // state as re-read from the final checkpoint (or in-memory when no state_path)
    QueueSummary sum;
    bool         interrupted = false;
    double       run_sec     = 0.0;
    size_t       ckpt_writes = 0;
    size_t       ckpt_unsaved = 0;   // periodic checkpoints written without the state of a stub that was running at the time (kept its older record or none)
    size_t       resumed_completed = 0, resumed_inflight = 0, pending = 0;
    U128         resumed_nodes;       // raw nodes of the stubs that were already complete at start
};

// Runs the manifest to completion or until a stop request. Returns 0 (ok, check `interrupted`) or an exit code
// (2 checkpoint/manifest mismatch, 4 write failure, 5 verification failure) with `err` set.
static int run_cpu_queue(V32ChampionEngine& engine, const std::vector<V32StubWorkunit>& manifest, const CpuQueueOptions& opt,
                         CpuQueueOutcome& out, std::string& err)
{
    const u64 man_fnv = manifest_fingerprint(manifest);
    const bool have_ckpt = !opt.state_path.empty();
    CkptState ck;
    QueueSummary init_sum{};
    if (have_ckpt && !load_checkpoint_verified(opt.state_path, engine.protocol_crc32(), ck, init_sum, &err)) {
        err = "checkpoint verification failed on " + opt.state_path + ": " + err;
        return 2;
    }
    if (ck.manifest_fnv != 0 && ck.manifest_fnv != man_fnv) {
        err = "checkpoint " + opt.state_path + " belongs to a different manifest/work selection (use --fresh to discard it)";
        return 2;
    }
    ck.manifest_fnv = man_fnv;
    {   // every stub the checkpoint knows must be in the work list (a tampered file with a valid CRC could otherwise add foreign results)
        std::unordered_set<u64> ids;
        for (const auto& w : manifest) ids.insert(w.stub_id);
        for (const auto& kv : ck.completed) if (!ids.count(kv.first)) { err = "checkpoint " + opt.state_path + " lists stub id " + std::to_string((unsigned long long)kv.first) + " which is not in the work list (use --fresh to discard it)"; return 2; }
        for (const auto& kv : ck.inflight) if (!ids.count(kv.first)) { err = "checkpoint " + opt.state_path + " has an in-flight stub id " + std::to_string((unsigned long long)kv.first) + " which is not in the work list (use --fresh to discard it)"; return 2; }
    }
    std::unordered_map<u64, V32StubResultRecord>& completed_map = ck.completed;

    std::vector<size_t> pending_indices;
    pending_indices.reserve(manifest.size());
    for (size_t i = 0; i < manifest.size(); ++i)
        if (ck.inflight.count(manifest[i].stub_id) && !completed_map.count(manifest[i].stub_id)) pending_indices.push_back(i);
    const size_t n_resumed_inflight = pending_indices.size();
    for (size_t i = 0; i < manifest.size(); ++i) {
        if (!completed_map.count(manifest[i].stub_id) && !ck.inflight.count(manifest[i].stub_id)) pending_indices.push_back(i);
    }
    out.resumed_completed = completed_map.size();
    out.resumed_nodes     = init_sum.total_nodes;
    out.resumed_inflight  = n_resumed_inflight;
    out.pending           = pending_indices.size();

    const int n_threads = std::max(1, opt.threads);
    std::mutex ckpt_mtx;
    std::atomic<size_t> next_pend{0};
    std::atomic<int> alive{n_threads};
    std::vector<std::unique_ptr<WorkerSlot>> slots;
    for (int t = 0; t < n_threads; ++t) { slots.emplace_back(new WorkerSlot()); slots.back()->ctl.poll_every = opt.poll_every; }

    // Every running stub is recorded: its newest published state, else the in-flight record it was resumed from. `want`
    // (periodic checkpoints) holds the snapshot request each slot was asked to answer; `unsaved` counts the running stubs
    // that were asked, did not answer and have no record at all (they restart from their root on a resume).
    auto build_ckpt_locked = [&](CkptState& snap, const std::vector<u64>* want, size_t* unsaved) {
        snap.completed = completed_map;
        snap.manifest_fnv = man_fnv;
        snap.gen = ck.gen + 1;
        snap.inflight.clear();
        if (unsaved) *unsaved = 0;
        for (size_t t = 0; t < slots.size(); ++t) {
            WorkerSlot& sl = *slots[t];
            std::lock_guard<std::mutex> lk(sl.mu);
            if (!sl.active) continue;
            if (sl.has_snap) snap.inflight[sl.stub_id] = sl.snap;
            else {
                auto it = ck.inflight.find(sl.stub_id);
                if (it != ck.inflight.end()) snap.inflight[sl.stub_id] = it->second;
                else if (unsaved && want && sl.start_gen < (*want)[t]) ++*unsaved;
            }
        }
        for (const auto& kv : ck.inflight)
            if (!snap.inflight.count(kv.first) && !completed_map.count(kv.first)) {
                bool running = false;
                for (auto& sl : slots) { std::lock_guard<std::mutex> lk(sl->mu); if (sl->active && sl->stub_id == kv.first) running = true; }
                if (!running) snap.inflight[kv.first] = kv.second;
            }
    };

    auto worker_fn = [&](int tid) {
#ifdef _WIN32
        if (opt.priority == 1) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        else if (opt.priority == 0) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
#endif
        WorkerSlot& slot = *slots[(size_t)tid];
        for (;;) {
            if (g_stop_requested.load(std::memory_order_acquire)) break;
            size_t pi = next_pend.fetch_add(1, std::memory_order_relaxed);
            if (pi >= pending_indices.size()) break;

            V32StubWorkunit wu = manifest[pending_indices[pi]];
            V32StubSnapshot resume_snap, susp;
            bool resuming = false;
            {
                std::lock_guard<std::mutex> lk(ckpt_mtx);
                auto it = ck.inflight.find(wu.stub_id);
                if (it != ck.inflight.end()) { resume_snap = it->second; resuming = true; }
            }
            {
                std::lock_guard<std::mutex> lk(slot.mu);
                slot.active = true; slot.stub_id = wu.stub_id;
                slot.has_snap = resuming;
                slot.pub_gen = 0;
                slot.start_gen = slot.ctl.snap_gen.load(std::memory_order_acquire);
                if (resuming) slot.snap = resume_snap;
            }
            wu.ctl = &slot.ctl; wu.publish = slot_publish; wu.publish_user = &slot; wu.suspend_out = &susp;
            if (resuming) wu.resume = &resume_snap;
            V32StubResultRecord rec = engine.run_stub(wu);
            if (resuming && rec.status == StubStatus::InvalidStateContract) {
                fprintf(stderr, "[Queue] in-flight state of stub %llu rejected, restarting it from its root\n", (unsigned long long)wu.stub_id);
                wu.resume = nullptr;
                { std::lock_guard<std::mutex> lk(ckpt_mtx); ck.inflight.erase(wu.stub_id); }
                { std::lock_guard<std::mutex> lk(slot.mu); slot.has_snap = false; }
                rec = engine.run_stub(wu);
            }

            std::lock_guard<std::mutex> lk(ckpt_mtx);
            std::lock_guard<std::mutex> lks(slot.mu);
            if (rec.suspended) {
                slot.snap = susp; slot.has_snap = true;
                break;
            }
            completed_map[rec.stub_id] = rec;
            ck.inflight.erase(rec.stub_id);
            slot.active = false; slot.has_snap = false;
        }
        --alive;
    };

    size_t last_saved = 0, last_unsaved = 0;
    auto write_ckpt = [&](const std::vector<u64>* want = nullptr) -> bool {
        if (!have_ckpt) return true;
        CkptState snap;
        std::lock_guard<std::mutex> lk(ckpt_mtx);
        build_ckpt_locked(snap, want, &last_unsaved);
        last_saved = snap.inflight.size();
        if (!save_checkpoint_atomic(opt.state_path, engine.protocol_crc32(), snap)) return false;
        ck.gen = snap.gen;
        return true;
    };

    auto t_run0 = std::chrono::steady_clock::now();
    std::vector<std::thread> pool;
    pool.reserve((size_t)n_threads);
    for (int t = 0; t < n_threads; ++t) pool.emplace_back(worker_fn, t);

    bool stop_sent = false;
    auto last_ckpt_tp = t_run0, last_stopfile_tp = t_run0;
    while (alive.load() > 0) {
        sleep_ms(10);
        auto now = std::chrono::steady_clock::now();
        if (opt.stop_after > 0.0 && std::chrono::duration<double>(now - t_run0).count() >= opt.stop_after) g_stop_requested.store(true);
        if (!opt.stop_file.empty() && std::chrono::duration<double>(now - last_stopfile_tp).count() >= 0.5) {
            last_stopfile_tp = now;
            if (file_exists(opt.stop_file)) {
                std::remove(opt.stop_file.c_str());
                if (!opt.quiet) printf("[Queue] stop file %s found: suspending and saving\n", opt.stop_file.c_str());
                g_stop_requested.store(true);
            }
        }
        if (g_stop_requested.load(std::memory_order_acquire) && !stop_sent) {
            for (auto& sl : slots) sl->ctl.stop.store(true);
            stop_sent = true;
        }
        if (!stop_sent && have_ckpt && std::chrono::duration<double>(now - last_ckpt_tp).count() >= opt.ckpt_sec) {
            std::vector<u64> want(slots.size());
            for (size_t t = 0; t < slots.size(); ++t) want[t] = slots[t]->ctl.snap_gen.fetch_add(1) + 1;
            // Wait until every stub that was running at the request has published a state at or after it (bounded; the
            // workers answer within a few poll intervals, a stub that finishes meanwhile is simply complete).
            const auto t_wait = std::chrono::steady_clock::now();
            for (;;) {
                bool all = true;
                for (size_t t = 0; t < slots.size(); ++t) {
                    std::lock_guard<std::mutex> lk(slots[t]->mu);
                    if (slots[t]->active && slots[t]->start_gen < want[t] && slots[t]->pub_gen < want[t]) all = false;
                }
                if (all || g_stop_requested.load(std::memory_order_acquire) ||
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - t_wait).count() >= opt.snap_wait_sec) break;
                sleep_ms(2);
            }
            if (!write_ckpt(&want)) {
                err = "periodic atomic checkpoint write failed";
                g_stop_requested.store(true);
                for (auto& sl : slots) sl->ctl.stop.store(true);
                stop_sent = true;
            }
            last_ckpt_tp = std::chrono::steady_clock::now();
            ++out.ckpt_writes;
            if (last_unsaved) {
                ++out.ckpt_unsaved;
                fprintf(stderr, "[Checkpoint] warning: %zu running stub(s) did not publish a state within %.1f s and have no earlier record; a resume restarts them from their root\n",
                        last_unsaved, opt.snap_wait_sec);
            }
            if (!opt.quiet)
                printf("[Checkpoint] #%zu -> %zu/%zu stubs completed, %zu in flight, unsaved=%zu, saved to %s\n",
                       out.ckpt_writes, completed_map.size(), manifest.size(), last_saved, last_unsaved, opt.state_path.c_str());
        }
    }
    for (auto& th : pool) th.join();
    out.run_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_run0).count();
    if (!err.empty()) return 4;

    if (!write_ckpt()) { err = "final atomic checkpoint write failed"; return 4; }
    if (have_ckpt) {
        ++out.ckpt_writes;
        if (!load_checkpoint_verified(opt.state_path, engine.protocol_crc32(), out.disk, out.sum, &err)) {
            err = "post-flush checkpoint verification failed: " + err;
            return 5;
        }
    } else {
        out.disk.completed = completed_map;
        for (auto& sl : slots) if (sl->active && sl->has_snap) out.disk.inflight[sl->stub_id] = sl->snap;
        for (const auto& kv : completed_map) {
            out.sum.total_nodes.add64(kv.second.nodes);
            out.sum.total_found += kv.second.found;
            out.sum.xor_solution_digest ^= kv.second.solution_digest;
        }
        out.sum.completed_stubs = completed_map.size();
    }
    out.interrupted = g_stop_requested.load(std::memory_order_acquire);
    return 0;
}

} // namespace ogr_v32_cpu
