// Derived from src/gpu/v31_work_queue.h (frozen v3.1, not edited) by _internal/work/v32/tools/derive_gpu.js for the v3.2 profile.
#pragma once
// ============================================================================
// Ordered Stub Work-Queue & Atomic Checkpoint Manager for OGR-NG v3.1
// File: src/gpu/v32_work_queue.h
//
// Hardware-agnostic C++17 header usable by BOTH GPU dispatchers and CPU worker
// threads (`claim_next_stub` / `claim_stub_batch` + `complete_stub`).
//   - Enforces ordered stub dispatch with deterministic `queue_digest` pinning.
//   - Tracks whole-run totals in a checked 128-bit (`u64 lo, hi`) accumulator.
//   - Atomically writes CRC32-protected checkpoint files (write temp -> flush
//     OS buffers -> atomic rename) every `ckpt_interval_sec` (default 30s) and
//     immediately upon Ctrl+C / SIGINT / console close.
//   - Checkpoint format OGR_V32_CKPT_02 (CKPT_01 files are still read): CKPT_01 + generation counter, the stubs
//     whose search was in flight and an opaque engine state blob (CUDA: host streamers, pending tasks, device
//     slots). The previous generation is kept as <ckpt>.prev; the loader takes the newest valid of <ckpt>,
//     <ckpt>.tmp and <ckpt>.prev. Completed records carry the stub's `root_counted` flag (see src/cpu/COUNTING.md).
// ============================================================================

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "../spec/ogr29_canonical_spec.h"

namespace ogr_v32_queue {

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s32 = int32_t;

struct U128Counter {
    u64 lo = 0;
    u64 hi = 0;

    void add(u64 v) {
        u64 next_lo = lo + v;
        if (next_lo < lo) ++hi;
        lo = next_lo;
    }

    void add_u128(const U128Counter& o) {
        u64 next_lo = lo + o.lo;
        u64 carry   = (next_lo < lo) ? 1ULL : 0ULL;
        lo = next_lo;
        hi += o.hi + carry;
    }

    double to_f64() const {
        return (double)hi * 18446744073709551616.0 + (double)lo;
    }

    bool operator==(const U128Counter& o) const { return lo == o.lo && hi == o.hi; }
    bool operator!=(const U128Counter& o) const { return !(*this == o); }

    std::string to_dec_string() const {
        if (hi == 0) return std::to_string(lo);
        // Simple base-10 formatting for 128-bit unsigned integer:
        u32 words[4] = {
            (u32)(lo & 0xFFFFFFFFULL), (u32)(lo >> 32),
            (u32)(hi & 0xFFFFFFFFULL), (u32)(hi >> 32)
        };
        std::string digits;
        auto is_zero = [&]() { return words[0] == 0 && words[1] == 0 && words[2] == 0 && words[3] == 0; };
        while (!is_zero()) {
            u64 rem = 0;
            for (int i = 3; i >= 0; --i) {
                u64 cur = (rem << 32) | words[i];
                words[i] = (u32)(cur / 10ULL);
                rem = cur % 10ULL;
            }
            digits.push_back((char)('0' + rem));
        }
        std::reverse(digits.begin(), digits.end());
        return digits;
    }
};

enum class WorkerKind : u8 {
    ValidationReject = 0,
    GpuCuda          = 1,
    CpuHost          = 2
};

struct WorkStubItem {
    u32              stub_index = 0;
    int              nMarks     = 0;
    std::vector<int> diffs;

    std::string format_id() const {
        std::ostringstream oss;
        oss << nMarks << "/";
        for (size_t i = 0; i < diffs.size(); ++i) {
            if (i) oss << "-";
            oss << diffs[i];
        }
        return oss.str();
    }
};

struct CompletedStubRecord {
    u32                    stub_index      = 0;
    ogr29_spec::StubStatus status          = ogr29_spec::StubStatus::Ok;
    WorkerKind             worker_kind     = WorkerKind::GpuCuda;
    u64                    nodes           = 0;
    u64                    found           = 0;
    int                    first_len       = 0;
    u64                    solution_digest = 0;
    int                    root_counted    = -1; // 1: the parent search counts this stub's root placement, 0: not, -1: unknown
};

// Abstract worker interface so CPU workers (`src/cpu/`) and GPU workers
// (`src/gpu/`) can share and drain the exact same OrderedStubWorkQueue.
class OrderedStubWorkQueue;

class IV32StubWorker {
public:
    virtual ~IV32StubWorker() = default;
    virtual CompletedStubRecord evaluate_stub(const WorkStubItem& item) = 0;
};

namespace detail {

inline std::atomic<bool>& global_stop_flag() {
    static std::atomic<bool> flag{false};
    return flag;
}

#if defined(_WIN32)
inline BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT ||
        ctrl_type == CTRL_CLOSE_EVENT || ctrl_type == CTRL_SHUTDOWN_EVENT) {
        global_stop_flag().store(true, std::memory_order_relaxed);
        return TRUE;
    }
    return FALSE;
}
#endif

inline void sigint_handler(int) {
    global_stop_flag().store(true, std::memory_order_relaxed);
}

inline void install_signal_handlers_once() {
    static std::atomic<bool> installed{false};
    bool expected = false;
    if (installed.compare_exchange_strong(expected, true)) {
#if defined(_WIN32)
        SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#endif
        std::signal(SIGINT, sigint_handler);
        std::signal(SIGTERM, sigint_handler);
    }
}

inline u64 compute_queue_digest(const std::vector<WorkStubItem>& items) {
    u64 h = 0xCBF29CE484222325ULL;
    auto mix32 = [&](u32 v) {
        for (int b = 0; b < 4; ++b) {
            h ^= (u64)((v >> (8 * b)) & 0xFFu);
            h *= 0x100000001B3ULL;
        }
    };
    mix32((u32)items.size());
    for (const auto& it : items) {
        mix32(it.stub_index);
        mix32((u32)it.nMarks);
        mix32((u32)it.diffs.size());
        for (int d : it.diffs) mix32((u32)d);
    }
    return h;
}

#pragma pack(push, 1)
struct CheckpointFileHeader {
    char magic[16];          // "OGR_V32_CKPT_01\0"
    u32  spec_version;       // 31
    u32  choose_bits;        // 16
    u32  crc_wt_minlen;      // 0x6D7F8764
    u32  crc_minlen_tbl;     // 0xE70CEC54
    u32  crc_u8_29;          // 0xE12CC338
    u32  crc_u8_30;          // 0xFB2BB282
    u64  queue_digest;       // FNV-1a over ordered WorkStubItem vector
    u32  total_stubs;
    u32  completed_count;
    u64  total_nodes_lo;
    u64  total_nodes_hi;
    u64  total_found;
    u64  combined_sol_digest;
};

// CKPT_02 = CKPT_01 + Ext02 after the header + (inflight indices, engine state blob) after the entries.
struct Ext02 {
    u64 gen;          // monotonically increasing checkpoint generation
    u32 n_inflight;   // stubs whose search state is stored in the blob
    u32 pad;
    u64 blob_len;
};

struct DiskCompletedEntry {
    u32 stub_index;
    u8  status;
    u8  worker_kind;
    u16 reserved;     // bit0: root_counted known, bit1: root_counted value (0 in CKPT_01 files)
    u64 nodes;
    u64 found;
    s32 first_len;
    u32 pad;
    u64 solution_digest;
};
#pragma pack(pop)

} // namespace detail

class OrderedStubWorkQueue {
public:
    explicit OrderedStubWorkQueue(
        const ogr29_spec::CanonicalSpecTables& spec,
        const std::vector<WorkStubItem>& ordered_stubs,
        const std::string& checkpoint_path = "",
        double ckpt_interval_sec = 30.0)
        : spec_(spec),
          stubs_(ordered_stubs),
          ckpt_path_(checkpoint_path),
          ckpt_interval_sec_(ckpt_interval_sec)
    {
        detail::install_signal_handlers_once();
        for (size_t i = 0; i < stubs_.size(); ++i) {
            stubs_[i].stub_index = (u32)i;
        }
        queue_digest_ = detail::compute_queue_digest(stubs_);
        done_flags_.assign(stubs_.size(), 0);
        reserved_.assign(stubs_.size(), 0);
        records_.resize(stubs_.size());
        last_ckpt_time_ = std::chrono::steady_clock::now();
    }

    static void reset_stop_signal() {
        detail::global_stop_flag().store(false, std::memory_order_relaxed);
    }

    static void request_stop() {
        detail::global_stop_flag().store(true, std::memory_order_relaxed);
    }

    static bool stop_requested() {
        return detail::global_stop_flag().load(std::memory_order_relaxed);
    }

    // Loads the newest valid generation among <path>, <path>.tmp and <path>.prev (CKPT_01 and CKPT_02).
    bool load_checkpoint_if_exists(std::string* err_msg = nullptr) {
        std::lock_guard<std::mutex> lk(mu_);
        if (ckpt_path_.empty()) return true;
        struct Cand { std::string path; u64 gen; };
        std::vector<Cand> cands;
        std::string last_err;
        bool any = false;
        for (const char* sfx : {"", ".tmp", ".prev"}) {
            std::string p = ckpt_path_ + sfx;
            FILE* f = std::fopen(p.c_str(), "rb");
            if (!f) continue;
            std::fclose(f);
            any = true;
            u64 gen = 0;
            std::string e;
            if (!peek_checkpoint(p, gen, e)) { last_err = p + ": " + e; continue; }
            cands.push_back({p, gen});
        }
        if (!any) return true;
        std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.gen > b.gen; });
        for (const auto& c : cands) {
            std::string e;
            if (load_file_locked(c.path, e)) return true;
            last_err = c.path + ": " + e;
        }
        if (err_msg) *err_msg = last_err.empty() ? "no valid checkpoint generation" : last_err;
        return false;
    }

    // Claim single next uncompleted stub in queue order (ideal for CPU threads or GPU feeder).
    // Stubs whose search state was restored from a checkpoint are reserved for claim_reserved_stub().
    bool claim_next_stub(WorkStubItem& out_item) {
        if (stop_requested()) return false;
        std::lock_guard<std::mutex> lk(mu_);
        if (!retry_indices_.empty()) {
            u32 idx = retry_indices_.front();
            retry_indices_.pop_front();
            if (!done_flags_[idx] && !reserved_[idx]) {
                out_item = stubs_[idx];
                return true;
            }
        }
        while (next_cursor_ < stubs_.size()) {
            u32 idx = (u32)next_cursor_++;
            if (!done_flags_[idx] && !reserved_[idx]) {
                out_item = stubs_[idx];
                return true;
            }
        }
        return false;
    }

    // Return an uncommitted stub to the front of the queue (e.g., on Ctrl+C mid-stub):
    void return_uncommitted_stub(u32 stub_index) {
        std::lock_guard<std::mutex> lk(mu_);
        if (stub_index < stubs_.size() && !done_flags_[stub_index]) {
            reserved_[stub_index] = 0;
            retry_indices_.push_back(stub_index);
        }
    }

    // In-flight search state loaded from the checkpoint (empty if none): opaque engine blob and the stubs it covers.
    const std::vector<u8>&  loaded_engine_state() const { return loaded_blob_; }
    const std::vector<u32>& loaded_inflight_stubs() const { return loaded_inflight_; }

    bool claim_reserved_stub(u32 stub_index, WorkStubItem& out_item) {
        std::lock_guard<std::mutex> lk(mu_);
        if (stub_index >= stubs_.size() || done_flags_[stub_index] || !reserved_[stub_index]) return false;
        reserved_[stub_index] = 0;
        out_item = stubs_[stub_index];
        return true;
    }

    // Drops restored in-flight state: its stubs are searched again from their roots.
    void release_reserved_stubs() {
        std::lock_guard<std::mutex> lk(mu_);
        for (u32 idx : loaded_inflight_) {
            if (idx < stubs_.size() && reserved_[idx] && !done_flags_[idx]) { reserved_[idx] = 0; retry_indices_.push_back(idx); }
        }
        loaded_inflight_.clear();
        loaded_blob_.clear();
        engine_blob_.clear();
        inflight_idx_.clear();
    }

    // Registers the engine's current in-flight state; it is written by every following checkpoint until replaced/cleared.
    // The caller guarantees the state matches the completed set (stubs listed here must not complete afterwards).
    void set_engine_state(std::vector<u8> blob, std::vector<u32> inflight_stubs) {
        std::lock_guard<std::mutex> lk(mu_);
        engine_blob_ = std::move(blob);
        inflight_idx_ = std::move(inflight_stubs);
    }
    void clear_engine_state() {
        std::lock_guard<std::mutex> lk(mu_);
        engine_blob_.clear();
        inflight_idx_.clear();
    }

    // When set, complete_stub never writes checkpoints itself; the engine writes them (with consistent state).
    void set_external_checkpointing(bool on) { std::lock_guard<std::mutex> lk(mu_); external_ckpt_ = on; }

    bool checkpoint_due() const {
        std::lock_guard<std::mutex> lk(mu_);
        if (ckpt_path_.empty()) return false;
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - last_ckpt_time_).count() >= ckpt_interval_sec_;
    }

    // Record a completed stub and trigger periodic atomic checkpoint if >= ckpt_interval_sec:
    bool complete_stub(const CompletedStubRecord& rec, bool force_ckpt = false) {
        std::lock_guard<std::mutex> lk(mu_);
        if (rec.stub_index >= stubs_.size() || done_flags_[rec.stub_index]) return true;
        apply_completed_locked(rec);
        reserved_[rec.stub_index] = 0;
        dirty_since_ckpt_ = true;

        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(now - last_ckpt_time_).count();
        if (force_ckpt || (!external_ckpt_ && !ckpt_path_.empty() && elapsed >= ckpt_interval_sec_)) {
            return save_checkpoint_locked();
        }
        return true;
    }

    bool flush_checkpoint() {
        std::lock_guard<std::mutex> lk(mu_);
        if (ckpt_path_.empty()) return true;
        return save_checkpoint_locked();
    }

    // Helper for CPU worker threads to drain from the shared queue concurrently with GPU:
    static void run_cpu_worker_loop(OrderedStubWorkQueue& queue, IV32StubWorker& worker) {
        WorkStubItem item;
        while (queue.claim_next_stub(item)) {
            if (stop_requested()) {
                queue.return_uncommitted_stub(item.stub_index);
                break;
            }
            CompletedStubRecord rec = worker.evaluate_stub(item);
            if (stop_requested()) {
                queue.return_uncommitted_stub(item.stub_index);
                break;
            }
            queue.complete_stub(rec);
        }
    }

    size_t total_stubs() const { return stubs_.size(); }
    const WorkStubItem& stub_at(u32 idx) const { return stubs_[idx]; }
    size_t completed_stubs() const { std::lock_guard<std::mutex> lk(mu_); return completed_count_; }
    U128Counter total_nodes_128() const { std::lock_guard<std::mutex> lk(mu_); return total_nodes_; }
    u64 total_found() const { std::lock_guard<std::mutex> lk(mu_); return total_found_; }
    int first_len_overall() const { std::lock_guard<std::mutex> lk(mu_); return first_len_overall_; }
    u64 combined_solution_digest() const { std::lock_guard<std::mutex> lk(mu_); return combined_sol_digest_; }
    u32 checkpoints_written() const { std::lock_guard<std::mutex> lk(mu_); return ckpt_write_count_; }
    u64 queue_digest() const { return queue_digest_; }

    std::vector<u8> done_flags() const { std::lock_guard<std::mutex> lk(mu_); return done_flags_; }

    std::vector<CompletedStubRecord> snapshot_records() const {
        std::lock_guard<std::mutex> lk(mu_);
        return records_;
    }

private:
    void apply_completed_locked(const CompletedStubRecord& rec) {
        done_flags_[rec.stub_index] = 1;
        records_[rec.stub_index]    = rec;
        ++completed_count_;
        total_nodes_.add(rec.nodes);
        total_found_         += rec.found;
        combined_sol_digest_ ^= rec.solution_digest;
        if (rec.found > 0 && rec.stub_index < first_stub_idx_) {
            first_stub_idx_    = rec.stub_index;
            first_len_overall_ = rec.first_len;
        }
    }

    static bool read_file_bytes(const std::string& path, std::vector<u8>& buf, std::string& err) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) { err = "cannot open"; return false; }
        std::fseek(f, 0, SEEK_END);
        long fsz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (fsz < (long)(sizeof(detail::CheckpointFileHeader) + sizeof(u32))) {
            std::fclose(f);
            err = "Checkpoint file truncated";
            return false;
        }
        if ((unsigned long)fsz > (1ul << 30)) { std::fclose(f); err = "Checkpoint file implausibly large"; return false; }
        buf.resize((size_t)fsz);
        bool ok = std::fread(buf.data(), 1, buf.size(), f) == buf.size();
        std::fclose(f);
        if (!ok) { err = "Failed reading checkpoint bytes"; return false; }
        u32 stored_crc = 0;
        std::memcpy(&stored_crc, buf.data() + buf.size() - sizeof(u32), sizeof(u32));
        if (stored_crc != ogr29_spec::crc32_bytes(buf.data(), buf.size() - sizeof(u32))) {
            err = "Checkpoint CRC-32 mismatch (corrupted file)";
            return false;
        }
        return true;
    }

    // Validates identity (magic, tables, queue) without touching queue state; reports the generation.
    bool peek_checkpoint(const std::string& path, u64& gen, std::string& err) const {
        std::vector<u8> buf;
        if (!read_file_bytes(path, buf, err)) return false;
        detail::CheckpointFileHeader hdr{};
        std::memcpy(&hdr, buf.data(), sizeof(hdr));
        const bool v2 = std::memcmp(hdr.magic, "OGR_V32_CKPT_02", 16) == 0;
        if (!v2 && std::memcmp(hdr.magic, "OGR_V32_CKPT_01", 16) != 0) { err = "Invalid checkpoint magic"; return false; }
        if (hdr.spec_version != (u32)spec_.version || hdr.choose_bits != (u32)spec_.choose_bits ||
            hdr.crc_wt_minlen != spec_.crc32_wt_minlen || hdr.crc_minlen_tbl != spec_.crc32_minlen_tbl ||
            hdr.crc_u8_29 != spec_.crc32_u8_29 || hdr.crc_u8_30 != spec_.crc32_u8_30) {
            err = "Checkpoint table/protocol CRC mismatch against active v3.1 spec";
            return false;
        }
        if (hdr.queue_digest != queue_digest_ || hdr.total_stubs != stubs_.size()) {
            err = "Checkpoint queue_digest / stub count mismatch";
            return false;
        }
        gen = 0;
        if (v2) {
            if (buf.size() < sizeof(hdr) + sizeof(detail::Ext02) + sizeof(u32)) { err = "Checkpoint file truncated"; return false; }
            detail::Ext02 ext{};
            std::memcpy(&ext, buf.data() + sizeof(hdr), sizeof(ext));
            gen = ext.gen;
        }
        return true;
    }

    bool load_file_locked(const std::string& path, std::string& err) {
        std::vector<u8> buf;
        if (!read_file_bytes(path, buf, err)) return false;
        u64 gen = 0;
        if (!peek_checkpoint(path, gen, err)) return false;

        detail::CheckpointFileHeader hdr{};
        std::memcpy(&hdr, buf.data(), sizeof(hdr));
        const bool v2 = std::memcmp(hdr.magic, "OGR_V32_CKPT_02", 16) == 0;
        detail::Ext02 ext{};
        size_t off = sizeof(hdr);
        if (v2) { std::memcpy(&ext, buf.data() + off, sizeof(ext)); off += sizeof(ext); }

        // every length is checked against the file size before it is used in a sum (a crafted blob_len must not wrap around)
        if (buf.size() < off + sizeof(u32)) { err = "Checkpoint payload size mismatch"; return false; }
        const u64 avail = (u64)buf.size() - off - sizeof(u32);
        if (hdr.completed_count > avail / sizeof(detail::DiskCompletedEntry) || hdr.completed_count > stubs_.size() ||
            (v2 && (ext.n_inflight > avail / sizeof(u32) || ext.blob_len > avail))) { err = "Checkpoint payload size mismatch"; return false; }
        const size_t entries_bytes = (size_t)hdr.completed_count * sizeof(detail::DiskCompletedEntry);
        const size_t tail_bytes = v2 ? (size_t)ext.n_inflight * sizeof(u32) + (size_t)ext.blob_len : 0;
        if (buf.size() != off + entries_bytes + tail_bytes + sizeof(u32)) { err = "Checkpoint payload size mismatch"; return false; }

        std::fill(done_flags_.begin(), done_flags_.end(), 0);
        std::fill(reserved_.begin(), reserved_.end(), 0);
        retry_indices_.clear();
        next_cursor_         = 0;
        completed_count_     = 0;
        total_nodes_         = U128Counter{};
        total_found_         = 0;
        first_len_overall_   = 0;
        first_stub_idx_      = 0xFFFFFFFFu;
        combined_sol_digest_ = 0;
        loaded_blob_.clear();
        loaded_inflight_.clear();

        for (u32 i = 0; i < hdr.completed_count; ++i) {
            detail::DiskCompletedEntry de{};
            std::memcpy(&de, buf.data() + off + (size_t)i * sizeof(de), sizeof(de));
            if (de.stub_index >= stubs_.size() || done_flags_[de.stub_index]) {
                err = "Duplicate or out-of-range stub_index in checkpoint";
                return false;
            }
            CompletedStubRecord rec{};
            rec.stub_index      = de.stub_index;
            rec.status          = (ogr29_spec::StubStatus)de.status;
            rec.worker_kind     = (WorkerKind)de.worker_kind;
            rec.nodes           = de.nodes;
            rec.found           = de.found;
            rec.first_len       = de.first_len;
            rec.solution_digest = de.solution_digest;
            rec.root_counted    = (de.reserved & 1u) ? (int)((de.reserved >> 1) & 1u) : -1;
            apply_completed_locked(rec);
        }
        if (total_nodes_.lo != hdr.total_nodes_lo || total_nodes_.hi != hdr.total_nodes_hi ||
            total_found_ != hdr.total_found || combined_sol_digest_ != hdr.combined_sol_digest) {
            err = "Checkpoint summary totals mismatch replayed records";
            return false;
        }

        if (v2) {
            size_t p = off + entries_bytes;
            for (u32 i = 0; i < ext.n_inflight; ++i) {
                u32 idx = 0;
                std::memcpy(&idx, buf.data() + p + (size_t)i * sizeof(u32), sizeof(u32));
                if (idx >= stubs_.size() || done_flags_[idx]) { err = "Invalid in-flight stub index in checkpoint"; return false; }
                loaded_inflight_.push_back(idx);
            }
            p += (size_t)ext.n_inflight * sizeof(u32);
            loaded_blob_.assign(buf.begin() + (std::ptrdiff_t)p, buf.begin() + (std::ptrdiff_t)(p + (size_t)ext.blob_len));
            for (u32 idx : loaded_inflight_) reserved_[idx] = 1;
            ckpt_gen_ = ext.gen;
        }

        while (next_cursor_ < stubs_.size() && (done_flags_[next_cursor_] || reserved_[next_cursor_])) {
            ++next_cursor_;
        }
        last_ckpt_time_ = std::chrono::steady_clock::now();
        return true;
    }

    bool save_checkpoint_locked() {
        if (ckpt_path_.empty()) return true;

        detail::CheckpointFileHeader hdr{};
        std::memset(&hdr, 0, sizeof(hdr));
        std::memcpy(hdr.magic, "OGR_V32_CKPT_02", 16);
        hdr.spec_version        = (u32)spec_.version;
        hdr.choose_bits         = (u32)spec_.choose_bits;
        hdr.crc_wt_minlen       = spec_.crc32_wt_minlen;
        hdr.crc_minlen_tbl      = spec_.crc32_minlen_tbl;
        hdr.crc_u8_29           = spec_.crc32_u8_29;
        hdr.crc_u8_30           = spec_.crc32_u8_30;
        hdr.queue_digest        = queue_digest_;
        hdr.total_stubs         = (u32)stubs_.size();
        hdr.completed_count     = (u32)completed_count_;
        hdr.total_nodes_lo      = total_nodes_.lo;
        hdr.total_nodes_hi      = total_nodes_.hi;
        hdr.total_found         = total_found_;
        hdr.combined_sol_digest = combined_sol_digest_;

        detail::Ext02 ext{};
        ext.gen        = ckpt_gen_ + 1;
        ext.n_inflight = (u32)inflight_idx_.size();
        ext.blob_len   = (u64)engine_blob_.size();

        std::vector<u8> payload;
        payload.resize(sizeof(hdr) + sizeof(ext) + completed_count_ * sizeof(detail::DiskCompletedEntry)
                       + inflight_idx_.size() * sizeof(u32) + engine_blob_.size() + sizeof(u32));
        size_t p = 0;
        std::memcpy(payload.data() + p, &hdr, sizeof(hdr)); p += sizeof(hdr);
        std::memcpy(payload.data() + p, &ext, sizeof(ext)); p += sizeof(ext);
        for (size_t i = 0; i < stubs_.size(); ++i) {
            if (!done_flags_[i]) continue;
            const auto& r = records_[i];
            detail::DiskCompletedEntry de{};
            de.stub_index      = r.stub_index;
            de.status          = (u8)r.status;
            de.worker_kind     = (u8)r.worker_kind;
            de.reserved        = (r.root_counted >= 0) ? (u16)(1u | ((u32)(r.root_counted & 1) << 1)) : (u16)0;
            de.nodes           = r.nodes;
            de.found           = r.found;
            de.first_len       = r.first_len;
            de.pad             = 0;
            de.solution_digest = r.solution_digest;
            std::memcpy(payload.data() + p, &de, sizeof(de)); p += sizeof(de);
        }
        if (!inflight_idx_.empty()) { std::memcpy(payload.data() + p, inflight_idx_.data(), inflight_idx_.size() * sizeof(u32)); p += inflight_idx_.size() * sizeof(u32); }
        if (!engine_blob_.empty()) { std::memcpy(payload.data() + p, engine_blob_.data(), engine_blob_.size()); p += engine_blob_.size(); }
        u32 crc = ogr29_spec::crc32_bytes(payload.data(), payload.size() - sizeof(u32));
        std::memcpy(payload.data() + payload.size() - sizeof(u32), &crc, sizeof(u32));

        std::string tmp_path  = ckpt_path_ + ".tmp";
        std::string prev_path = ckpt_path_ + ".prev";
        FILE* f = std::fopen(tmp_path.c_str(), "wb");
        if (!f) return false;
        if (std::fwrite(payload.data(), 1, payload.size(), f) != payload.size()) {
            std::fclose(f);
            return false;
        }
        std::fflush(f);
#if defined(_WIN32)
        _commit(_fileno(f));
#else
        fsync(fileno(f));
#endif
        std::fclose(f);

#if defined(_WIN32)
        if (GetFileAttributesA(ckpt_path_.c_str()) != INVALID_FILE_ATTRIBUTES &&
            !MoveFileExA(ckpt_path_.c_str(), prev_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return false;
        }
        if (!MoveFileExA(tmp_path.c_str(), ckpt_path_.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return false;
        }
#else
        if (access(ckpt_path_.c_str(), F_OK) == 0 && std::rename(ckpt_path_.c_str(), prev_path.c_str()) != 0) return false;
        if (std::rename(tmp_path.c_str(), ckpt_path_.c_str()) != 0) {
            return false;
        }
#endif
        ++ckpt_gen_;
        last_ckpt_time_   = std::chrono::steady_clock::now();
        dirty_since_ckpt_ = false;
        ++ckpt_write_count_;
        return true;
    }

    const ogr29_spec::CanonicalSpecTables& spec_;
    std::vector<WorkStubItem>              stubs_;
    std::string                            ckpt_path_;
    double                                 ckpt_interval_sec_ = 30.0;
    u64                                    queue_digest_      = 0;

    mutable std::mutex                     mu_;
    size_t                                 next_cursor_       = 0;
    std::deque<u32>                        retry_indices_;
    std::vector<u8>                        done_flags_;
    std::vector<u8>                        reserved_;
    std::vector<u8>                        engine_blob_, loaded_blob_;
    std::vector<u32>                       inflight_idx_, loaded_inflight_;
    u64                                    ckpt_gen_          = 0;
    bool                                   external_ckpt_     = false;
    std::vector<CompletedStubRecord>       records_;
    size_t                                 completed_count_   = 0;
    U128Counter                            total_nodes_{};
    u64                                    total_found_         = 0;
    int                                    first_len_overall_   = 0;
    u32                                    first_stub_idx_      = 0xFFFFFFFFu;
    u64                                    combined_sol_digest_ = 0;
    std::chrono::steady_clock::time_point  last_ckpt_time_;
    bool                                   dirty_since_ckpt_    = false;
    u32                                    ckpt_write_count_    = 0;
};

} // namespace ogr_v32_queue
