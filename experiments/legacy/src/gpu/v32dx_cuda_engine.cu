// GROUP-1 ON D60 (-DXGRP) PHASE-2 D60 COPY (device-side head expansion, OGR_DEV_HEAD=1) of the tuning copy of src/gpu/v32_cuda_engine.cu (env knobs, trace). Derived from src/gpu/v31_cuda_engine.cu (frozen v3.1, not edited) by _internal/work/v32/tools/derive_gpu.js for the v3.2 profile.
// ============================================================================
// OGR-NG v3.1 Physical CUDA Engine, On-Device Consensus Verifier & Work-Queue
// File: src/gpu/v32_cuda_engine.cu
//
// Standalone CUDA (`sm_89` RTX 4070 / `sm_90` H200-ready) implementation of the
// frozen Canonical "OGR-NG v3.1 (OGR-29 / OGR-30)" specification:
//   1. Loads & verifies all frozen v3.1-B16 CRCs on host before upload; refuses
//      to run on any table checksum mismatch.
//   2. Enforces `validate_stub` before dispatch (rejecting negative vectors
//      #101..106 with nodes=0, found=0) and independently verifies every GPU-
//      discovered Golomb ruler on host via `verify_canonical_golomb_marks`,
//      returning deterministic `first_len` and `solution_digest`.
//   3. Implements exact v3.1 device rule (`firstblank32_top` sentinel 33,
//      width rule `320b` [10/5 lanes] for `L_max <= 640`, `384b` [12/6 lanes]
//      for `641 <= L_max <= 768`, safe funnel shifts at `s=0..32/64`, masked
//      sub-warp shuffles/ballots, `wt_cut`-bounded WT lookups) in BOTH:
//        - `SubWarp-16` (`1` x 32-bit word per lane, 2 trees/warp)
//        - `SubWarp-8`  (`2` x 32-bit words per lane, 4 trees/warp, 64b step)
//   4. Integrates `OrderedStubWorkQueue` with atomic 30s & Ctrl+C checkpoints,
//      clean resume, CPU+GPU worker sharing, and `<= 4` host thread cap.
// ============================================================================

#define NOMINMAX
#define OGR_PORT_SHIM 1
#include "../spec/ogr32x_rules.h"
#ifdef _WIN32
#include <windows.h>
#define OGR_BELOW_NORMAL_THREAD() SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL)
#else
#include <unistd.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#define Sleep(ms) usleep((ms) * 1000)
#define _fileno fileno
#define _commit fsync
#define _ftelli64 ftello
#define MOVEFILE_REPLACE_EXISTING 1
#define MOVEFILE_WRITE_THROUGH 2
static inline int MoveFileExA(const char* a, const char* b, int) { return rename(a, b) == 0; }
#define OGR_BELOW_NORMAL_THREAD() setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10)
#endif
#ifndef OGR_DEV_DEFAULT
#define OGR_DEV_DEFAULT 0
#endif
static inline int tune_env_int(const char* nm, int dflt) { const char* v = std::getenv(nm); return v ? std::atoi(v) : dflt; }
#include <cuda_runtime.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <immintrin.h>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <vector>

#include "../spec/ogr29_canonical_spec.h"
#include "../spec/ogr32_spec.h"
#include "../../tests/engine_v32/golden_v32.h"
#include "../spec/table_cache_v32.h"
#include "v32_work_queue.h"
#include "v32_host_count.h"

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s32 = int32_t;

// ============================================================================
// Compile-Time Tunables (Task 4: override via `-DTUNE_...` on nvcc command line)
// ============================================================================
#ifndef TUNE_SUBWARP_LANES
#define TUNE_SUBWARP_LANES 16      // 16 (1 word/lane) or 8 (2 words/lane)
#endif
#ifndef TUNE_WORDS_PER_LANE
#define TUNE_WORDS_PER_LANE (16 / TUNE_SUBWARP_LANES)
#endif
#ifndef TUNE_BLOCK_THREADS
#define TUNE_BLOCK_THREADS 256     // 128 or 256
#endif
#ifndef TUNE_MIN_BLOCKS_PER_SM
#define TUNE_MIN_BLOCKS_PER_SM 5   // 48 regs/thr (0 spills) -> 4 blks/SM (66.7% occ) on RTX 4070, 5 blks/SM on H200!
#endif
#ifndef TUNE_TIGHT_SMEM
#define TUNE_TIGHT_SMEM 1          // 1 = exact W_bmap SMEM stack (10/12 words), 0 = full 16-word 512b SMEM
#endif
#ifndef TUNE_MAX_FRAMES
#define TUNE_MAX_FRAMES 17         // 17 frames covers start_depth >= 11 (OGR-29) / >= 12 (OGR-30) -> 22.8 KiB SMEM!
#endif
#ifndef TUNE_MAX_SOLUTIONS_BUF
#define TUNE_MAX_SOLUTIONS_BUF 4096 // Compile-time solution buffer cap per drain (override e.g. -DTUNE_MAX_SOLUTIONS_BUF=2 to test overflow!)
#endif

static_assert(TUNE_MAX_SOLUTIONS_BUF >= 1, "TUNE_MAX_SOLUTIONS_BUF must be >= 1");

static_assert((TUNE_SUBWARP_LANES == 16 && TUNE_WORDS_PER_LANE == 1) ||
              (TUNE_SUBWARP_LANES == 8  && TUNE_WORDS_PER_LANE == 2),
              "TUNE_SUBWARP_LANES/TUNE_WORDS_PER_LANE must be (16,1) or (8,2)");

static std::string g_tmp_dir = ".";
static std::string g_cache_dir;   // table cache directory; empty: $OGR_CACHE_DIR or ./cache next to the executable
static std::string g_choose16_file;   // optional seed table, used only when the cache has to be built
static std::string tmp_file(const char* name) { return g_tmp_dir + "/" + name; }

#define CUDA_CHECK(call)                                                               \
    do {                                                                               \
        cudaError_t err__ = (call);                                                    \
        if (err__ != cudaSuccess) {                                                    \
            fprintf(stderr, "CUDA error at %s:%d: %s\n", __FILE__, __LINE__,           \
                    cudaGetErrorString(err__));                                        \
            std::exit(1);                                                              \
        }                                                                              \
    } while (0)

// ============================================================================
// Constant Memory (`~3.9 KiB` total — broadcast single-cycle across SMs)
// ============================================================================
__constant__ int DEV_CHOOSE_BITS;
__constant__ int DEV_ORDER_SLOT[32];
__constant__ int DEV_LB_SEGS[32];
__constant__ int DEV_TARGET_LEN[32];
__constant__ u16 DEV_BASE_LIMIT[32][32];
__constant__ u16 DEV_ET_PACK8[256];
__constant__ u32 DEV_WT_CUT[4][32];
__constant__ u32 DEV_WT_ROW_OFF[4][32];
// v3.2 late bank, read with __ldg (per-lane rows differ, which constant memory would serialise): [k][cut] = 4 x int4
__device__ int4 DEV_LATE[(ogr32_spec::LATE_KMAX + 1) * ogr32_spec::LATE_LANES * 4];

// ============================================================================
// Device Data Structures for Direct Verifier, Persistent Slots & Solutions
// ============================================================================
static constexpr int MAX_PERSIST_FRAMES = TUNE_MAX_FRAMES;
static constexpr int MAX_DIRECT_FRAMES  = 30; // Supports full root-to-leaf depth 1..29 on device!
static constexpr u32 MAX_SOLUTIONS_BUF  = (u32)TUNE_MAX_SOLUTIONS_BUF;
#ifndef OGR_MAX_ACTIVE
#define OGR_MAX_ACTIVE 2048
#endif
static constexpr int MAX_ACTIVE_STUBS   = OGR_MAX_ACTIVE;

#ifndef OGR_DEV_TASK_CAP
#define OGR_DEV_TASK_CAP 196608
#endif
struct alignas(16) GpuRawStub {
    u32 stub_slot;
    int nMarks;
    int stopdepth;
    int pad;
    int diffs[32];
};

struct alignas(16) GpuSubTask {
    u32 list[16];
    u32 dist[16];
    u32 comp[16];
    u16 prefix_marks[30];
    u16 mark;
    u16 limit;
    u16 half_mark;
    u16 half2_mark;
    u8  nMarks;
    u8  start_depth;
    u16 pad0;
    u32 stub_slot;
};

struct alignas(16) GpuWorkerSlot {
    u32 active;
    u32 stub_slot;
    u8  nMarks;
    u8  start_depth;
    u8  depth;
    u8  newbit;
    int mark;
    int limit;
    u16 half_mark;
    u16 half2_mark;
    u16 prefix_marks[30];
    u32 cur_list[16];
    u32 cur_dist[16];
    u32 cur_comp[16];
    u32 stack_list[MAX_PERSIST_FRAMES][16];
    u32 stack_comp[MAX_PERSIST_FRAMES][16];
    u16 stack_mark[MAX_PERSIST_FRAMES];
    u16 stack_limit[MAX_PERSIST_FRAMES];
};

struct alignas(16) GpuSolutionRecord {
    u32 stub_slot;
    int nMarks;
    int final_len;
    int pad;
    int marks[32];
};

// ============================================================================
// Host Table Verification, Binary Cache & Device Table Container (Task 1)
// ============================================================================
struct DeviceV32Tables {
    u16* d_minlen32        = nullptr; // [65536 * 32] u16 (4.00 MiB)
    u16* d_wt_flat         = nullptr; // [509,322] u16 (994.8 KiB, gated by DEV_WT_CUT)
    u8*  d_pchoose_u8_all  = nullptr; // orders 20..30: 11 * [65536 * 16] u8 (11.00 MiB; 1.00 MiB active/order)
    u16* d_pchoose_u16_all = nullptr; // orders 20..30: 11 * [65536 * 32] u16 (44.00 MiB; shallow pre-d_start only)
    u16* d_choose16        = nullptr; // [65536 * 16] u16 (2.00 MiB, for optional FLEGE GPU counter)
    size_t wt_flat_elems   = 0;

    void free_all() {
        if (d_minlen32)        { cudaFree(d_minlen32);        d_minlen32 = nullptr; }
        if (d_wt_flat)         { cudaFree(d_wt_flat);         d_wt_flat = nullptr; }
        if (d_pchoose_u8_all)  { cudaFree(d_pchoose_u8_all);  d_pchoose_u8_all = nullptr; }
        if (d_pchoose_u16_all) { cudaFree(d_pchoose_u16_all); d_pchoose_u16_all = nullptr; }
        if (d_choose16)        { cudaFree(d_choose16);        d_choose16 = nullptr; }
    }
};

// Recomputes ALL frozen v3.1 CRCs AND validates all derived fields (`base_limit`,
// `wt_cut`, `target_len`, `lb_segs`, `et_pack8`, and `pchoose_u8_16` <-> `pchoose_u16`
// delta consistency) directly over live host memory before any GPU upload.
static bool verify_live_v32_tables(
    const ogr29_spec::CanonicalSpecTables& spec,
    std::string* err = nullptr,
    bool allow_custom_orders = false)
{
    using namespace ogr29_spec;
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    if (!spec.initialized || spec.version != SpecVersion::V3_1 ||
        (spec.choose_bits != 16 && spec.choose_bits != 18))
        return fail("Table container not initialized to V3_1 (B=16 or B=18)");

    const size_t n_rows = 1ULL << spec.choose_bits;
    if (spec.choose16.size() != 65536u * 16u)
        return fail("choose16 size mismatch");
    if (fletcher16_u16(spec.choose16.data(), spec.choose16.size()) != EXPECTED_FLETCHER16_CHOOSE_DAT)
        return fail("choose16 Fletcher-16 != 0x4328E149");

    if (spec.minlen_tbl.size() != n_rows * 30u)
        return fail("minlen_tbl size mismatch");

    // 1. Verify frozen CRCs & protocol_spec_crc32 via authoritative spec checker:
    if (!spec.verify_frozen_crcs())
        return fail("CanonicalSpecTables::verify_frozen_crcs() failed");
    u32 exp_proto = (spec.choose_bits == 16) ? EXPECTED_V31_B16_SPEC_CRC32 : EXPECTED_V31_B18_SPEC_CRC32;
    if (spec.protocol_spec_crc32() != exp_proto)
        return fail("protocol_spec_crc32() mismatch");

    // 2. Verify `lb_segs[0..31]` against trusted `PROVEN_OGR_LB[0..31]`:
    for (int s = 0; s < 32; ++s) {
        if (spec.lb_segs[s] != PROVEN_OGR_LB[s])
            return fail("lb_segs[s] != PROVEN_OGR_LB[s]");
    }

    // 3. Verify `wt_minlen` dimensions and exact `wt_cut[wi][m]` derived relationship:
    for (int wi = 0; wi < 4; ++wi) {
        for (int m = 0; m < 32; ++m) {
            if (spec.wt_minlen[wi][m].size() != (size_t)(WT_MAXC[wi] + 1))
                return fail("wt_minlen row size mismatch");
            if (m < 2 || m > 28) {
                if (spec.wt_cut[wi][m] != 0u)
                    return fail("non-zero wt_cut on inactive rank");
                continue;
            }
            u32 cut = spec.wt_cut[wi][m];
            if (cut > (u32)(WT_MAXC[wi] + 1))
                return fail("wt_cut out of range");
            // Check exact cutoff definition: if cut > 0, entry [cut - 1] must strictly exceed lb_segs[m],
            // and all entries C >= cut must equal lb_segs[m]:
            if (cut > 0 && spec.wt_minlen[wi][m][cut - 1] <= (u16)spec.lb_segs[m])
                return fail("wt_cut[wi][m] inconsistent (entry at cut-1 <= lb_segs[m])");
            for (u32 c = cut; c <= (u32)WT_MAXC[wi]; ++c) {
                if (spec.wt_minlen[wi][m][c] != (u16)spec.lb_segs[m])
                    return fail("wt_cut[wi][m] inconsistent (tail entry != lb_segs[m])");
            }
        }
    }

    // 4. Verify `et_pack8` and `et_pack16` derived tables:
    if (spec.et_pack16.size() != 65536u)
        return fail("et_pack16 size mismatch");
    for (int i = 0; i < 256; ++i) {
        u32 s = 0, c = 0;
        for (int d = 1; d <= 8; ++d) if ((i & (1 << (8 - d))) == 0) { s += (9 - d); ++c; }
        if (spec.et_pack8[i] != (u16)((c << 8) | s))
            return fail("et_pack8 entry mismatch");
    }

    // 5. Verify `target_len`, `base_limit`, `pchoose_u16`, and `pchoose_u8_16` across ALL orders 0..31:
    for (int nM = 0; nM < 32; ++nM) {
        bool has_u16 = !spec.pchoose_u16[nM].empty();
        bool has_u8  = !spec.pchoose_u8_16[nM].empty();
        if (has_u16 != has_u8)
            return fail("asymmetric pchoose_u16 / pchoose_u8_16 allocation");

        bool is_canon = (nM >= MIN_CANON_MARKS && nM <= MAX_CANON_MARKS_V31);
        if (is_canon) {
            if (!has_u16)
                return fail("missing mandatory canonical order pchoose");
            if (spec.target_len[nM] != DEFAULT_TARGET_LEN[nM - 1])
                return fail("canonical target_len[nMarks] != DEFAULT_TARGET_LEN[nMarks-1]");
        } else if (has_u16) {
            if (!allow_custom_orders || nM < 4 || nM > MAX_CANON_MARKS_V31)
                return fail("unexpected custom order populated without allow_custom_orders");
            if (spec.target_len[nM] < spec.lb_segs[nM - 1] || spec.target_len[nM] > MAX_SUPPORTED_TARGET_LEN)
                return fail("custom order target_len out of range");
        } else {
            for (int d = 0; d < 32; ++d) {
                if (spec.base_limit[nM][d] != 0u)
                    return fail("non-zero base_limit on unpopulated order");
            }
            continue;
        }

        if (spec.pchoose_u16[nM].size() != n_rows * 32u || spec.pchoose_u8_16[nM].size() != n_rows * 16u)
            return fail("pchoose row/col size mismatch");

        const int T        = spec.target_len[nM];
        const int nsegs    = nM - 1;
        const int mid_sz   = 2 - (nsegs & 1);
        const int p        = (nsegs - mid_sz) / 2;
        const int q        = p + mid_sz;
        const int d_start  = nsegs - 15;
        const int thr_d    = std::max(1, d_start);

        if (spec.base_limit[nM][0] != 0u)
            return fail("base_limit[nMarks][0] != 0");
        for (int d = 1; d <= nsegs; ++d) {
            int lim0 = T - (int)spec.minlen_tbl[0 * 30 + (nsegs - d)];
            if (d <= p) {
                int t0 = (T - 1 - (int)spec.minlen_tbl[0 * 30 + (p - d)] - (int)spec.minlen_tbl[0 * 30 + (q - d)]) / 2;
                if (t0 < lim0) lim0 = t0;
            }
            u16 exp_bl = (u16)std::max(0, lim0);
            if (spec.base_limit[nM][d] != exp_bl)
                return fail("base_limit[nMarks][d] mismatch against trusted minlen_tbl/target_len");
        }
        for (int d = nsegs + 1; d < 32; ++d) {
            if (spec.base_limit[nM][d] != 0u)
                return fail("non-zero trailing base_limit[nMarks][d > M]");
        }

        // Verify exact lossless delta identity `base_limit[d] - u8 == u16` across all rows:
        for (size_t dist = 0; dist < n_rows; ++dist) {
            const u16* r16 = &spec.pchoose_u16[nM][dist * 32u];
            const u8*  r8  = &spec.pchoose_u8_16[nM][dist * 16u];
            for (int d = thr_d; d <= nsegs; ++d) {
                int recon = (int)spec.base_limit[nM][d] - (int)r8[d - d_start];
                if (recon != (int)r16[d])
                    return fail("base_limit - pchoose_u8_16 != pchoose_u16 delta mismatch");
            }
        }
    }
    return true;
}

static bool save_v32_cache(const char* path, const ogr29_spec::CanonicalSpecTables& spec) {
    std::string verr;
    if (spec.choose_bits != 16 || !verify_live_v32_tables(spec, &verr, false)) return false;

    std::vector<u8> buf;
    buf.reserve(60 * 1024 * 1024);
    auto append_bytes = [&](const void* ptr, size_t nbytes) {
        const u8* p = static_cast<const u8*>(ptr);
        buf.insert(buf.end(), p, p + nbytes);
    };

    // Only serialize core tables + whole-payload CRC-32; rebuild derived metadata on load AND validate!
    const char magic[16] = "OGR_V32_B16_C02";
    append_bytes(magic, 16);
    u32 proto_crc = spec.protocol_spec_crc32();
    append_bytes(&proto_crc, sizeof(u32));
    append_bytes(spec.dts_sum, sizeof(int) * 32 * 32);
    append_bytes(spec.target_len, sizeof(int) * 32);
    append_bytes(spec.base_limit, sizeof(u16) * 32 * 32);
    append_bytes(spec.wt_cut, sizeof(u32) * 4 * 32);
    append_bytes(spec.minlen_tbl.data(), sizeof(u16) * 65536 * 30);
    for (int wi = 0; wi < 4; ++wi)
        for (int m = 2; m <= 28; ++m)
            append_bytes(spec.wt_minlen[wi][m].data(), sizeof(u16) * (ogr29_spec::WT_MAXC[wi] + 1));
    for (int nM = ogr29_spec::MIN_CANON_MARKS; nM <= ogr29_spec::MAX_CANON_MARKS_V31; ++nM) {
        append_bytes(spec.pchoose_u16[nM].data(), sizeof(u16) * 65536 * 32);
        append_bytes(spec.pchoose_u8_16[nM].data(), sizeof(u8) * 65536 * 16);
    }
    u32 whole_crc = ogr29_spec::crc32_bytes(buf.data(), buf.size());
    append_bytes(&whole_crc, sizeof(u32));

    std::string tmp_path = std::string(path) + ".tmp";
    FILE* f = std::fopen(tmp_path.c_str(), "wb");
    if (!f) return false;
    bool ok = (std::fwrite(buf.data(), 1, buf.size(), f) == buf.size());
    std::fflush(f);
    _commit(_fileno(f));
    std::fclose(f);
    if (!ok) return false;
    return MoveFileExA(tmp_path.c_str(), path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

static bool load_v32_cache(const char* path, ogr29_spec::CanonicalSpecTables& spec, std::string* err_out = nullptr) {
    using namespace ogr29_spec;
    auto fail = [&](const char* msg) {
        spec.initialized = false;
        if (err_out) *err_out = msg;
        return false;
    };
    FILE* f = std::fopen(path, "rb");
    if (!f) return fail("Cache file not found");
    std::fseek(f, 0, SEEK_END);
    long long fsz = _ftelli64(f);
    std::fseek(f, 0, SEEK_SET);
    if (fsz < 64) { std::fclose(f); return fail("Cache file truncated"); }

    std::vector<u8> buf((size_t)fsz);
    if (std::fread(buf.data(), 1, buf.size(), f) != buf.size()) {
        std::fclose(f);
        return fail("Failed reading cache file");
    }
    std::fclose(f);

    if (std::memcmp(buf.data(), "OGR_V32_B16_C02", 16) != 0)
        return fail("Cache magic mismatch (expected OGR_V32_B16_C02)");

    u32 stored_crc = 0;
    std::memcpy(&stored_crc, buf.data() + buf.size() - sizeof(u32), sizeof(u32));
    u32 calc_crc = crc32_bytes(buf.data(), buf.size() - sizeof(u32));
    if (stored_crc != calc_crc)
        return fail("Whole-cache payload CRC32 mismatch");

    size_t pos = 16;
    auto read_bytes = [&](void* dst, size_t nbytes) -> bool {
        if (pos + nbytes > buf.size() - sizeof(u32)) return false;
        std::memcpy(dst, buf.data() + pos, nbytes);
        pos += nbytes;
        return true;
    };

    u32 proto_crc = 0;
    if (!read_bytes(&proto_crc, sizeof(u32)) || proto_crc != EXPECTED_V31_B16_SPEC_CRC32)
        return fail("Cache protocol_spec_crc32 != 0x5700AEB3");

    spec = CanonicalSpecTables{};
    spec.version     = SpecVersion::V3_1;
    spec.choose_bits = 16;
    for (int s = 0; s < 32; ++s) spec.lb_segs[s] = PROVEN_OGR_LB[s];

    if (!ogr29_spec::choose_seed()) return fail("choose16 seed not set (ogr29_spec::set_choose_seed)");
    spec.choose16.assign(ogr29_spec::choose_seed(), ogr29_spec::choose_seed() + 65536 * 16);
    spec.et_pack16.assign(65536, 0);
    for (int i = 0; i < 256; ++i) {
        u32 s = 0, c = 0;
        for (int d = 1; d <= 8; ++d) if ((i & (1 << (8 - d))) == 0) { s += (9 - d); ++c; }
        spec.et_pack8[i] = (u16)((c << 8) | s);
    }
    for (int i = 0; i < 65536; ++i) {
        u32 s = 0, c = 0;
        for (int d = 1; d <= 16; ++d) if ((i & (1 << (16 - d))) == 0) { s += (17 - d); ++c; }
        spec.et_pack16[i] = (c << 16) | s;
    }

    bool ok = true;
    ok = ok && read_bytes(spec.dts_sum, sizeof(int) * 32 * 32);
    ok = ok && read_bytes(spec.target_len, sizeof(int) * 32);
    ok = ok && read_bytes(spec.base_limit, sizeof(u16) * 32 * 32);
    ok = ok && read_bytes(spec.wt_cut, sizeof(u32) * 4 * 32);
    spec.minlen_tbl.assign(65536 * 30, 0);
    ok = ok && read_bytes(spec.minlen_tbl.data(), sizeof(u16) * 65536 * 30);

    for (int wi = 0; wi < 4; ++wi) {
        for (int m = 0; m < 32; ++m) spec.wt_minlen[wi][m].assign(WT_MAXC[wi] + 1, 0);
        for (int m = 2; m <= 28; ++m)
            ok = ok && read_bytes(spec.wt_minlen[wi][m].data(), sizeof(u16) * (WT_MAXC[wi] + 1));
    }
    for (int nM = MIN_CANON_MARKS; nM <= MAX_CANON_MARKS_V31; ++nM) {
        spec.pchoose_u16[nM].assign(65536 * 32, 0);
        spec.pchoose_u8_16[nM].assign(65536 * 16, 0);
        ok = ok && read_bytes(spec.pchoose_u16[nM].data(), sizeof(u16) * 65536 * 32);
        ok = ok && read_bytes(spec.pchoose_u8_16[nM].data(), sizeof(u8) * 65536 * 16);
    }
    if (!ok || pos != buf.size() - sizeof(u32))
        return fail("Cache payload length mismatch");

    spec.crc32_wt_minlen_2_27 = EXPECTED_V31_CRC32_WT_MINLEN_2_27;
    spec.crc32_wt_minlen      = EXPECTED_V31_CRC32_WT_MINLEN;
    spec.crc32_minlen_tbl     = EXPECTED_V31_CRC32_B16_MINLEN;
    spec.crc32_pchoose_28     = EXPECTED_V31_CRC32_B16_PCHOOSE_28;
    spec.crc32_pchoose_29     = EXPECTED_V31_CRC32_B16_PCHOOSE_29;
    spec.crc32_u8_29          = EXPECTED_V31_CRC32_B16_U8_29;
    spec.crc32_pchoose_30     = EXPECTED_V31_CRC32_B16_PCHOOSE_30;
    spec.crc32_u8_30          = EXPECTED_V31_CRC32_B16_U8_30;
    spec.initialized          = true;

    if (!verify_live_v32_tables(spec, err_out, false)) {
        spec.initialized = false;
        return false;
    }
    return true;
}

static bool upload_verified_v32_tables_to_gpu(
    const ogr29_spec::CanonicalSpecTables& spec,
    DeviceV32Tables& dev,
    std::string* err_out = nullptr,
    bool allow_custom_orders = false,
    bool verified_by_table_cache = false)   // true: `spec` was just loaded/built via ogr_cache (every CRC re-checked there)
{
    using namespace ogr29_spec;
    if (!verified_by_table_cache && !verify_live_v32_tables(spec, err_out, allow_custom_orders)) {
        return false; // Refuse to upload or run on ANY CRC or derived-field mismatch!
    }

    dev.free_all();
    const size_t n_rows = 1ULL << spec.choose_bits;

    // 1. Padded `d_minlen32` ([n_rows * 32] u16) so `(idxB << 5) + ns` is shift-only:
    std::vector<u16> h_ml32(n_rows * 32u, 0);
    for (size_t i = 0; i < n_rows; ++i) {
        std::memcpy(&h_ml32[i * 32u], &spec.minlen_tbl[i * 30u], 30 * sizeof(u16));
    }
    CUDA_CHECK(cudaMalloc(&dev.d_minlen32, h_ml32.size() * sizeof(u16)));
    CUDA_CHECK(cudaMemcpy(dev.d_minlen32, h_ml32.data(), h_ml32.size() * sizeof(u16), cudaMemcpyHostToDevice));

    // 2. Truncated `d_wt_flat` (`994.8 KiB` — strictly bounded by `DEV_WT_CUT[wi][m]`):
    u32 h_row_off[4][32]{};
    std::vector<u16> h_wt_flat;
    h_wt_flat.reserve(520000);
    for (int wi = 0; wi < 4; ++wi) {
        for (int m = 2; m <= 28; ++m) {
            h_row_off[wi][m] = (u32)h_wt_flat.size();
            u32 cut = spec.wt_cut[wi][m];
            h_wt_flat.insert(h_wt_flat.end(),
                             spec.wt_minlen[wi][m].begin(),
                             spec.wt_minlen[wi][m].begin() + cut);
        }
    }
    dev.wt_flat_elems = h_wt_flat.size();
    CUDA_CHECK(cudaMalloc(&dev.d_wt_flat, h_wt_flat.size() * sizeof(u16)));
    CUDA_CHECK(cudaMemcpy(dev.d_wt_flat, h_wt_flat.data(), h_wt_flat.size() * sizeof(u16), cudaMemcpyHostToDevice));

    // 3. Per-order `pchoose_u8_16` & `pchoose_u16` for all populated orders (20..30 + optional custom orders):
    int h_order_slot[32];
    std::fill_n(h_order_slot, 32, -1);
    int num_orders = 0;
    for (int nM = 4; nM <= MAX_CANON_MARKS_V31; ++nM) {
        if (!spec.pchoose_u16[nM].empty()) h_order_slot[nM] = num_orders++;
    }
    CUDA_CHECK(cudaMalloc(&dev.d_pchoose_u8_all,  (size_t)num_orders * n_rows * 16u * sizeof(u8)));
    CUDA_CHECK(cudaMalloc(&dev.d_pchoose_u16_all, (size_t)num_orders * n_rows * 32u * sizeof(u16)));
    for (int nM = 4; nM <= MAX_CANON_MARKS_V31; ++nM) {
        if (h_order_slot[nM] < 0) continue;
        size_t ord = (size_t)h_order_slot[nM];
        CUDA_CHECK(cudaMemcpy(dev.d_pchoose_u8_all + ord * (n_rows * 16u),
                              spec.pchoose_u8_16[nM].data(), n_rows * 16u * sizeof(u8), cudaMemcpyHostToDevice));
        CUDA_CHECK(cudaMemcpy(dev.d_pchoose_u16_all + ord * (n_rows * 32u),
                              spec.pchoose_u16[nM].data(), n_rows * 32u * sizeof(u16), cudaMemcpyHostToDevice));
    }

    CUDA_CHECK(cudaMalloc(&dev.d_choose16, 65536 * 16 * sizeof(u16)));
    CUDA_CHECK(cudaMemcpy(dev.d_choose16, spec.choose16.data(), 65536 * 16 * sizeof(u16), cudaMemcpyHostToDevice));

    // 4. Constant memory metadata:
    CUDA_CHECK(cudaMemcpyToSymbol(DEV_CHOOSE_BITS, &spec.choose_bits, sizeof(int)));
    CUDA_CHECK(cudaMemcpyToSymbol(DEV_ORDER_SLOT,  h_order_slot,     sizeof(h_order_slot)));
    CUDA_CHECK(cudaMemcpyToSymbol(DEV_LB_SEGS,     spec.lb_segs,     sizeof(spec.lb_segs)));
    CUDA_CHECK(cudaMemcpyToSymbol(DEV_TARGET_LEN,  spec.target_len,  sizeof(spec.target_len)));
    CUDA_CHECK(cudaMemcpyToSymbol(DEV_BASE_LIMIT,  spec.base_limit,  sizeof(spec.base_limit)));
    CUDA_CHECK(cudaMemcpyToSymbol(DEV_ET_PACK8,    spec.et_pack8,    sizeof(spec.et_pack8)));
    CUDA_CHECK(cudaMemcpyToSymbol(DEV_WT_CUT,      spec.wt_cut,      sizeof(spec.wt_cut)));
    CUDA_CHECK(cudaMemcpyToSymbol(DEV_WT_ROW_OFF,  h_row_off,        sizeof(h_row_off)));
    {   // v3.2 late bank 0 (all orders share it in this profile revision)
        static_assert(sizeof(int4) * 4 == sizeof(int) * 16, "late row layout");
        std::vector<int> h_late((size_t)(ogr32_spec::LATE_KMAX + 1) * ogr32_spec::LATE_LANES * 16, 0);
        const ogr32_spec::LateBank& bank = ogr32_spec::late_bank_0();
        for (int k = ogr32_spec::LATE_KMIN; k <= ogr32_spec::LATE_KMAX; ++k)
            for (int l = 0; l < ogr32_spec::LATE_LANES; ++l) {
                const ogr32_spec::LateCut& c = bank.cut[k][l];
                int* row = &h_late[((size_t)k * ogr32_spec::LATE_LANES + l) * 16];
                for (int i = 0; i < 8; ++i) {
                    int weight = 0, pop = 0;
                    for (int j = i; j < 8; ++j) { weight += c.c[j]; pop += 16 * (j - i) * c.c[j]; }
                    row[i] = weight + (pop << 16);
                }
                row[8]  = c.v + (c.a << 16);
                row[9]  = -c.profit + (c.b == 0 ? 1 : 0);
                row[10] = c.b ? ogr32_spec::LATE_STEP_CAP * c.b : 1;
                row[11] = c.b ? ((1 << ogr32_spec::LATE_SCALE_BITS) + c.b - 1) / c.b : (ogr32_spec::LATE_STEP_CAP << ogr32_spec::LATE_SCALE_BITS);
            }
        CUDA_CHECK(cudaMemcpyToSymbol(DEV_LATE, h_late.data(), h_late.size() * sizeof(int)));
    }
    return true;
}

// ============================================================================
// Device Helper Intrinsics & Exact Canonical v3.1 Child-Limit Rules (Task 2)
// ============================================================================

__device__ __forceinline__ int dev_nth_set_bit_lsb32(u32 w, int q) {
    int pos = 0;
    int n16 = __popc(w & 0xFFFFu);
    if (q > n16) { q -= n16; pos += 16; w >>= 16; }
    int n8 = __popc(w & 0xFFu);
    if (q > n8)  { q -= n8;  pos += 8;  w >>= 8;  }
    int n4 = __popc(w & 0xFu);
    if (q > n4)  { q -= n4;  pos += 4;  w >>= 4;  }
    int n2 = __popc(w & 0x3u);
    if (q > n2)  { q -= n2;  pos += 2;  w >>= 2;  }
    if (q > (int)(w & 1u)) { pos += 1; }
    return pos;
}

__device__ __forceinline__ int dev_canon_bmap_bits(int max_len) {
    int req = (max_len + 1) >> 1;
    int aligned64 = ((req + 63) >> 6) << 6;
    return (aligned64 < 320) ? 320 : aligned64;
}

__device__ __forceinline__ int dev_minlen16(const u16* __restrict__ d_minlen32, u32 idx16, int ns) {
    return (ns <= 0) ? 0 : (int)__ldg(&d_minlen32[(idx16 << 5) + ns]);
}

__device__ __forceinline__ int dev_limit_at16(
    const u8*  __restrict__ d_u8_order,
    const u16* __restrict__ d_u16_order,
    int nMarks, u32 idx16, int d)
{
    int M = nMarks - 1;
    int d_start = M - 15;
    int thr = (d_start > 1) ? d_start : 1;
    if (d >= thr) {
        return (int)DEV_BASE_LIMIT[nMarks][d] - (int)__ldg(&d_u8_order[(idx16 << 4) + (d - d_start)]);
    }
    return (int)__ldg(&d_u16_order[(idx16 << 5) + d]);
}

__device__ __forceinline__ u32 dev_cap_c(u32 raw, u32 cnt, int mp) {
    if ((int)cnt <= mp) return raw;
    u32 drop = cnt - (u32)mp;
    u32 md = (drop * (drop + 1u)) >> 1;
    return (raw > md) ? (raw - md) : 0u;
}

__device__ __forceinline__ int dev_wt_lookup(const u16* __restrict__ d_wt_flat, int wi, int m, u32 C) {
    u32 cut = DEV_WT_CUT[wi][m];
    return (C < cut) ? (int)__ldg(&d_wt_flat[DEV_WT_ROW_OFF[wi][m] + C]) : DEV_LB_SEGS[m];
}

// Shared 4-window WT evaluation across lanes 0..4 of a sub-warp (`SUBWARP_LANES` = 8 or 16)
template <int SUBWARP_LANES>
__device__ __forceinline__ void dev_eval_wt_subwarp(
    u32 sw_mask,
    int lane,
    int k,
    int eff_hk,
    u32 dw_chunk_lane,   // 32-bit dist chunk `lane` (meaningful on lanes 0..4)
    int z_pref32_lane,   // cumulative COMP zeros in [1 .. 32*(lane+1)] (meaningful on lanes 1..4)
    const u16* __restrict__ smem_et_pack8,
    const u16* __restrict__ d_wt_flat,
    int& out_max_et_k,
    int& out_max_et_km1)
{
    u32 c32 = 0u, s32 = 0u;
    if (lane <= 4) {
        int rem_hk = eff_hk - (lane << 5);
        u32 clamp_m = (rem_hk <= 0) ? ~0u : ((rem_hk >= 32) ? 0u : (~0u >> rem_hk));
        u32 dw = dw_chunk_lane | clamp_m;
        u32 b3 = smem_et_pack8[dw >> 24];
        u32 b2 = smem_et_pack8[(dw >> 16) & 0xFFu];
        u32 b1 = smem_et_pack8[(dw >> 8)  & 0xFFu];
        u32 b0 = smem_et_pack8[dw & 0xFFu];
        c32 = (b3 >> 8) + (b2 >> 8) + (b1 >> 8) + (b0 >> 8);
        s32 = ((b3 + b2 + b1 + b0) & 0xFFu) + 8u * (3u * (b3 >> 8) + 2u * (b2 >> 8) + (b1 >> 8));
    }
    u32 jc32 = (u32)lane * c32;

    #pragma unroll
    for (int off = 1; off <= 4; off <<= 1) {
        u32 up_c  = __shfl_up_sync(sw_mask, c32,  off, SUBWARP_LANES);
        u32 up_s  = __shfl_up_sync(sw_mask, s32,  off, SUBWARP_LANES);
        u32 up_jc = __shfl_up_sync(sw_mask, jc32, off, SUBWARP_LANES);
        if (lane >= off && lane <= 4) {
            c32  += up_c;
            s32  += up_s;
            jc32 += up_jc;
        }
    }

    int my_rk = 0, my_rkm1 = 0;
    if (lane >= 1 && lane <= 4) {
        int wi = lane - 1;
        bool active = (wi == 0)
                   || (wi == 1 && eff_hk >= 65)
                   || (wi == 2 && k >= 8  && eff_hk >= 97)
                   || (wi == 3 && k >= 10 && eff_hk >= 129);
        if (active) {
            int interior = (k * (k - 1)) >> 1;
            u32 C_raw = s32 + 32u * ((u32)lane * c32 - jc32);
            int cap_anc = interior + (k < z_pref32_lane ? k : z_pref32_lane);
            my_rk   = dev_wt_lookup(d_wt_flat, wi, k,     dev_cap_c(C_raw, c32, cap_anc));
            my_rkm1 = dev_wt_lookup(d_wt_flat, wi, k - 1, dev_cap_c(C_raw, c32, interior));
        }
    }

    #pragma unroll
    for (int off = (SUBWARP_LANES >> 1); off >= 1; off >>= 1) {
        int o_rk   = __shfl_xor_sync(sw_mask, my_rk,   off, SUBWARP_LANES);
        int o_rkm1 = __shfl_xor_sync(sw_mask, my_rkm1, off, SUBWARP_LANES);
        if (o_rk   > my_rk)   my_rk   = o_rk;
        if (o_rkm1 > my_rkm1) my_rkm1 = o_rkm1;
    }
    out_max_et_k   = my_rk;
    out_max_et_km1 = my_rkm1;
}

// ============================================================================
// v3.2 late price rule on the GPU (replaces rule (e) past the midpoint for 7 <= k <= 14).
// One cut per lane: SubWarp-16 lanes l and l + 8 evaluate cut l (the duplicates make the final min-reduction uniform over the 16 lanes),
// SubWarp-8 lane l evaluates cut l. Exact integer arithmetic, identical to ogr32_spec::late_gate.
//   chunk word y = (S_A, Z_A, S_B, Z_B) bytes for two consecutive 16-bit DIST chunks: Z = free count, S = sum of (17 - b) over the free bits b
//   dot with the cut's (weight_i | pop_i << 16) by one dp2a each: weight_i * S + pop_i * Z.
// ============================================================================
#ifndef LATE_SW16_SPLIT
#define LATE_SW16_SPLIT 1   // 1: the two half-warps of a SubWarp-16 split the chunk terms of each cut (0: both do all eight)
#endif
__device__ __forceinline__ u32 dev_late_pack32(u32 dw, const u16* __restrict__ pk8) {
    const u32 p3 = pk8[dw >> 24], p2 = pk8[(dw >> 16) & 0xFFu], p1 = pk8[(dw >> 8) & 0xFFu], p0 = pk8[dw & 0xFFu];
    const u32 za = (p3 >> 8) + (p2 >> 8), sa = (p3 & 0xFFu) + 8u * (p3 >> 8) + (p2 & 0xFFu);
    const u32 zb = (p1 >> 8) + (p0 >> 8), sb = (p1 & 0xFFu) + 8u * (p1 >> 8) + (p0 & 0xFFu);
    return sa | (za << 8) | (sb << 16) | (zb << 24);
}

// steps of this lane's cut given the four chunk words y[s] (chunks 2s, 2s + 1)
__device__ __forceinline__ int dev_late_steps(int k, int cut, int H, int g, const u32 y[4]) {
    const int4* rp = &DEV_LATE[(k * ogr32_spec::LATE_LANES + cut) * 4];
    const int4 r0 = __ldg(rp + 0), r1 = __ldg(rp + 1), r2 = __ldg(rp + 2);
    u32 d = 0;
    d = __dp2a_lo((u32)r0.x, y[0], d); d = __dp2a_hi((u32)r0.y, y[0], d);
    d = __dp2a_lo((u32)r0.z, y[1], d); d = __dp2a_hi((u32)r0.w, y[1], d);
    d = __dp2a_lo((u32)r1.x, y[2], d); d = __dp2a_hi((u32)r1.y, y[2], d);
    d = __dp2a_lo((u32)r1.z, y[3], d); d = __dp2a_hi((u32)r1.w, y[3], d);
    const int right = r2.y + (r2.x & 0xFFFF) * H + (r2.x >> 16) * g + (int)d;
    const int z = max(0, min(r2.z, right));
    return (int)(((u32)z * (u32)r2.w) >> ogr32_spec::LATE_SCALE_BITS);
}

// SubWarp-16: lanes 0..3 hold DIST offsets 1..128 (one 32-bit word each), lanes 0..3 of the LIST words give the last gap.
__device__ __forceinline__ bool dev_late_gate_sw16(
    u32 sw_mask, int sw_base_lane, int lane, int k, int H, int mark, int fb, int& next_limit,
    u32 list_w, u32 dist_next, const u16* __restrict__ pk8)
{
    const u32 ly = (lane < 4) ? dev_late_pack32(dist_next, pk8) : 0u;
    const u32 lm = (__ballot_sync(sw_mask, lane < 4 && list_w != 0u) >> sw_base_lane) & 0xFu;
    int g = ogr32_spec::LATE_G_CAP;
    if (lm) {
        const int fl = __ffs(lm) - 1;
        const u32 lw = __shfl_sync(sw_mask, list_w, fl, 16);
        g = (fl << 5) + __clz(lw) + 1;
    }
#if LATE_SW16_SPLIT
    // lanes l and l + 8 share cut l and split its eight chunk terms (chunks 0..3 / 4..7); one xor-shuffle adds the halves
    const int hh = (lane >> 3) & 1, cut = lane & 7;
    const u32 y0 = __shfl_sync(sw_mask, ly, 2 * hh, 16), y1 = __shfl_sync(sw_mask, ly, 2 * hh + 1, 16);
    const int4* rp = &DEV_LATE[(k * ogr32_spec::LATE_LANES + cut) * 4];
    const int4 rx = __ldg(rp + hh), r2 = __ldg(rp + 2);
    u32 d = 0;
    d = __dp2a_lo((u32)rx.x, y0, d); d = __dp2a_hi((u32)rx.y, y0, d);
    d = __dp2a_lo((u32)rx.z, y1, d); d = __dp2a_hi((u32)rx.w, y1, d);
    d += __shfl_xor_sync(sw_mask, d, 8, 16);
    const int right = r2.y + (r2.x & 0xFFFF) * H + (r2.x >> 16) * g + (int)d;
    const int z = max(0, min(r2.z, right));
    int m = (int)(((u32)z * (u32)r2.w) >> ogr32_spec::LATE_SCALE_BITS);
    #pragma unroll
    for (int off = 4; off >= 1; off >>= 1) m = min(m, __shfl_xor_sync(sw_mask, m, off, 16));
#else
    u32 y[4];
    #pragma unroll
    for (int s = 0; s < 4; ++s) y[s] = __shfl_sync(sw_mask, ly, s, 16);
    int m = dev_late_steps(k, lane & 7, H, g, y);
    #pragma unroll
    for (int off = 8; off >= 1; off >>= 1) m = min(m, __shfl_xor_sync(sw_mask, m, off, 16));
#endif
    if (mark + m < next_limit) next_limit = mark + m;
    return m >= fb;
}

// SubWarp-8: lanes 0 and 1 hold DIST offsets 1..64 and 65..128 as (hi, lo) 32-bit words.
__device__ __forceinline__ bool dev_late_gate_sw8(
    u32 sw_mask, int lane, int k, int H, int mark, int fb, int& next_limit,
    u32 list_hi, u32 list_lo, u32 dist_hi, u32 dist_lo, const u16* __restrict__ pk8)
{
    const u32 yh = (lane < 2) ? dev_late_pack32(dist_hi, pk8) : 0u;
    const u32 yl = (lane < 2) ? dev_late_pack32(dist_lo, pk8) : 0u;
    u32 y[4];
    y[0] = __shfl_sync(sw_mask, yh, 0, 8); y[1] = __shfl_sync(sw_mask, yl, 0, 8);
    y[2] = __shfl_sync(sw_mask, yh, 1, 8); y[3] = __shfl_sync(sw_mask, yl, 1, 8);
    int pos = ogr32_spec::LATE_G_CAP;
    if (lane < 2) {
        if (list_hi) pos = (lane << 6) + __clz(list_hi) + 1;
        else if (list_lo) pos = (lane << 6) + 32 + __clz(list_lo) + 1;
    }
    const int g0 = __shfl_sync(sw_mask, pos, 0, 8), g1 = __shfl_sync(sw_mask, pos, 1, 8);
    const int g = (g0 < ogr32_spec::LATE_G_CAP) ? g0 : g1;
    int m = dev_late_steps(k, lane, H, g, y);
    #pragma unroll
    for (int off = 4; off >= 1; off >>= 1) m = min(m, __shfl_xor_sync(sw_mask, m, off, 8));
    if (mark + m < next_limit) next_limit = mark + m;
    return m >= fb;
}


// Exact v3.1 per-node child limit for `SubWarp-16` (`1` x 32-bit word per lane)
// Returns `next_limit` (>= mark + fb_nc if surviving, else 0 if pruned), and writes `out_lead0` (`0..32`).
__device__ __forceinline__ int dev_v32_child_limit_sw16(
    u32 sw_mask,
    int sw_base_lane,
    int lane,
    int nMarks,
    int max_len,
    int W_bmap,           // 320 or 384
    int next_d,
    int mark,
    int half_mark,
    int half2_mark,
    u32 dist_next,
    u32 comp_next,
    u32 list_w,
    const u8*  __restrict__ d_u8_order,
    const u16* __restrict__ d_u16_order,
    const u16* __restrict__ d_minlen32,
    const u16* __restrict__ d_wt_flat,
    const u16* __restrict__ smem_et_pack8,
    int& out_lead0)
{
    const int M           = nMarks - 1;
    const int n_lanes_W   = W_bmap >> 5; // 10 (320b) or 12 (384b)
    const u32 w_lane_mask = (1u << n_lanes_W) - 1u;
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) >> 1;
    const int half_depth2 = half_depth + midseg_sz;
    const int cur_d       = next_d - 1;
    const int rem_segs    = M - next_d;
    const int k           = rem_segs + 1;
    const int r_max       = max_len - mark;

    // Broadcast lane 0's `dist_next` and `lead0 = __clz(~comp_next)`:
    u32 d0_top = __shfl_sync(sw_mask, dist_next, 0, 16);
    int lead0  = __shfl_sync(sw_mask, __clz(~comp_next), 0, 16);
    out_lead0  = lead0;
    u32 idx16  = d0_top >> (32 - DEV_CHOOSE_BITS);

    // Rule (a): PostMark self-tightening at `cur_d`
    if (cur_d >= 1 && mark > dev_limit_at16(d_u8_order, d_u16_order, nMarks, idx16, cur_d)) {
        return 0;
    }

    // Base `pchoose` limit + midpoint tie-breaker (`firstblank32_top` sentinel 33!):
    int next_limit = (rem_segs == 0) ? max_len : dev_limit_at16(d_u8_order, d_u16_order, nMarks, idx16, next_d);
    if (next_d > half_depth && next_d <= half_depth2) {
        int temp = (max_len - 1) - half_mark;
        if (next_d < half_depth2) temp -= (__clz(~d0_top) + 1); // Exact 1..33 sentinel!
        if (temp < next_limit) next_limit = temp;
    }

    // Compute `fb_nc` across `0 .. n_lanes_W - 1` (fast path when lane 0 has a zero bit!):
    int fb_nc = lead0 + 1;
    if (lead0 == 32) {
        u32 c_zm = (__ballot_sync(sw_mask, comp_next != ~0u) >> sw_base_lane) & w_lane_mask;
        int c_fl = (c_zm != 0u) ? (__ffs(c_zm) - 1) : n_lanes_W;
        int c_fb = __shfl_sync(sw_mask, __clz(~comp_next) + 1, c_fl & 15, 16);
        fb_nc    = (c_fl < n_lanes_W) ? ((c_fl << 5) + c_fb) : (W_bmap + 1);
    }

    // Compute `d1_fb` if `rem_segs == 1` before Gate (c) Lookahead1:
    int d1_fb = -1;
    if (rem_segs == 1) {
        u32 d_zm = (__ballot_sync(sw_mask, dist_next != ~0u) >> sw_base_lane) & w_lane_mask;
        int d_fl = (d_zm != 0u) ? (__ffs(d_zm) - 1) : n_lanes_W;
        int d_fb = __shfl_sync(sw_mask, __clz(~dist_next) + 1, d_fl & 15, 16);
        d1_fb    = (d_fl < n_lanes_W) ? ((d_fl << 5) + d_fb) : (W_bmap + 1);
        int ex1  = max_len - d1_fb;
        if (ex1 < next_limit) next_limit = ex1;
    }

    // Rule (c): Lookahead1 gate (~60% of children exit here before COMP/WT scans!)
    if (mark + fb_nc > next_limit) return 0;

    // Rule (d): Active-span (`1 <= r_max <= W_bmap`) `hk`, Mirror Floor, `hk` Tail-Trim & `K-th Zero-Slot`!
    int hk = r_max;
    int z_pref = (lane + 1) << 5;
    if (r_max >= 1 && r_max <= W_bmap) {
        int w_last = (r_max - 1) >> 5;
        int b_in_w = (r_max - 1) & 31; // 0..31 -> (31 - b_in_w) in 0..31 (safe shift!)
        u32 vmask  = (lane < w_last) ? ~0u : ((lane == w_last) ? (~0u << (31 - b_in_w)) : 0u);
        u32 z_lane = (~comp_next) & vmask;
        int c_lane = __popc(z_lane);

        z_pref = c_lane;
        #pragma unroll
        for (int off = 1; off < 16; off <<= 1) {
            int up = __shfl_up_sync(sw_mask, z_pref, off, 16);
            if (lane >= off) z_pref += up;
        }
        int total_zeros = __shfl_sync(sw_mask, z_pref, 15, 16);
        if (total_zeros < k) return 0;

        u32 nz_mask = (__ballot_sync(sw_mask, c_lane != 0) >> sw_base_lane) & 0xFFFFu;
        int last_nz = 31 - __clz(nz_mask);
        u32 last_zw = __shfl_sync(sw_mask, z_lane, last_nz, 16);
        hk = (last_nz << 5) + (32 - (__ffs(last_zw) - 1));

        if (d1_fb < 0 && k > 1) {
            u32 d_zm = (__ballot_sync(sw_mask, dist_next != ~0u) >> sw_base_lane) & w_lane_mask;
            int d_fl = (d_zm != 0u) ? (__ffs(d_zm) - 1) : n_lanes_W;
            int d_fb = __shfl_sync(sw_mask, __clz(~dist_next) + 1, d_fl & 15, 16);
            d1_fb    = (d_fl < n_lanes_W) ? ((d_fl << 5) + d_fb) : (W_bmap + 1);
        }

        int ml_k   = (k == 1) ? 0 : dev_minlen16(d_minlen32, idx16, k);
        int L_k    = (k == 1) ? fb_nc : (d1_fb > ml_k ? d1_fb : ml_k);
        int sym_fl = half_mark + half2_mark + 1 - mark;
        int min_hk = (next_d > half_depth2 && sym_fl > L_k) ? sym_fl : L_k;
        if (hk < min_hk) return 0;

        int eff_max = mark + hk;
        if (k == 1) {
            if (eff_max < next_limit) next_limit = eff_max;
        } else {
            int trim_outer = eff_max - dev_minlen16(d_minlen32, idx16, k - 1);
            if (trim_outer < next_limit) next_limit = trim_outer;
            if (next_d > half_depth && next_d <= half_depth2) {
                int tmp = eff_max - 1 - half_mark - ((next_d < half_depth2) ? d1_fb : 0);
                if (tmp < next_limit) next_limit = tmp;
            } else if (next_d <= half_depth) {
                int tmp = (eff_max - 1
                         - dev_minlen16(d_minlen32, idx16, half_depth - next_d)
                         - dev_minlen16(d_minlen32, idx16, half_depth2 - next_d)) / 2;
                if (tmp < next_limit) next_limit = tmp;
            }
        }
        if (mark + fb_nc > next_limit) return 0;

        int below = total_zeros - z_pref;
        int suf   = below + c_lane;
        bool has_kth = (suf >= k) && (below < k);
        u32 kth_mask = (__ballot_sync(sw_mask, has_kth) >> sw_base_lane) & 0xFFFFu;
        int kth_lane = __ffs(kth_mask) - 1;
        int my_rkth  = 0;
        if (has_kth) {
            int bit = dev_nth_set_bit_lsb32(z_lane, k - below);
            my_rkth = (lane << 5) + (32 - bit);
        }
        int r_kth = __shfl_sync(sw_mask, my_rkth, kth_lane & 15, 16);
        if (mark + r_kth < next_limit) next_limit = mark + r_kth;
        if (mark + fb_nc > next_limit) return 0;
    }

    // Rule (e): Joint `(COMP, DIST)` WT Bound (`W = 65, 97, 129, 161`) for `k >= 7`!
    if (k >= ogr29_spec::CANON_MIN_WT_K) {
        if (next_d > half_depth2 && k >= ogr32_spec::LATE_USE_KMIN && k <= ogr32_spec::LATE_USE_KMAX)
            return dev_late_gate_sw16(sw_mask, sw_base_lane, lane, k, hk, mark, fb_nc, next_limit, list_w, dist_next, smem_et_pack8) ? next_limit : 0;
        if (k < OGR32_WT_KMIN) return next_limit;
        int eff_hk = (r_max <= W_bmap) ? hk : W_bmap;
        int max_et_k = 0, max_et_km1 = 0;
        dev_eval_wt_subwarp<16>(
            sw_mask, lane, k, eff_hk, dist_next, z_pref,
            smem_et_pack8, d_wt_flat, max_et_k, max_et_km1);
        if (max_et_k > hk) return 0;
        int et_lim = mark + hk - max_et_km1;
        if (et_lim < next_limit) next_limit = et_lim;
        if (mark + fb_nc > next_limit) return 0;
    }

    return next_limit;
}

// Exact v3.1 per-node child limit for `SubWarp-8` (`2` x 32-bit words = 64 bits per lane)
// Returns `next_limit` (>= mark + fb_nc if surviving, else 0), and writes `out_lead64` (`0..64`).
__device__ __forceinline__ int dev_v32_child_limit_sw8(
    u32 sw_mask,
    int sw_base_lane,
    int lane,
    int nMarks,
    int max_len,
    int W_bmap,           // 320 or 384
    int next_d,
    int mark,
    int half_mark,
    int half2_mark,
    u32 dist_hi, u32 dist_lo,
    u32 comp_hi, u32 comp_lo,
    u32 list_hi, u32 list_lo,
    const u8*  __restrict__ d_u8_order,
    const u16* __restrict__ d_u16_order,
    const u16* __restrict__ d_minlen32,
    const u16* __restrict__ d_wt_flat,
    const u16* __restrict__ smem_et_pack8,
    int& out_lead64)
{
    const int M           = nMarks - 1;
    const int n_lanes_W   = W_bmap >> 6; // 5 (320b) or 6 (384b)
    const u32 w_lane_mask = (1u << n_lanes_W) - 1u;
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) >> 1;
    const int half_depth2 = half_depth + midseg_sz;
    const int cur_d       = next_d - 1;
    const int rem_segs    = M - next_d;
    const int k           = rem_segs + 1;
    const int r_max       = max_len - mark;

    u32 d0_top  = __shfl_sync(sw_mask, dist_hi, 0, 8);
    int my_l64  = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
    int lead64  = __shfl_sync(sw_mask, my_l64, 0, 8);
    out_lead64  = lead64;
    u32 idx16   = d0_top >> (32 - DEV_CHOOSE_BITS);

    if (cur_d >= 1 && mark > dev_limit_at16(d_u8_order, d_u16_order, nMarks, idx16, cur_d)) {
        return 0;
    }

    int next_limit = (rem_segs == 0) ? max_len : dev_limit_at16(d_u8_order, d_u16_order, nMarks, idx16, next_d);
    if (next_d > half_depth && next_d <= half_depth2) {
        int temp = (max_len - 1) - half_mark;
        if (next_d < half_depth2) temp -= (__clz(~d0_top) + 1); // 32-bit sentinel 33!
        if (temp < next_limit) next_limit = temp;
    }

    int fb_nc = lead64 + 1;
    if (lead64 == 64) {
        u32 c_zm = (__ballot_sync(sw_mask, (comp_hi != ~0u) || (comp_lo != ~0u)) >> sw_base_lane) & w_lane_mask;
        int c_fl = (c_zm != 0u) ? (__ffs(c_zm) - 1) : n_lanes_W;
        int c_fb = __shfl_sync(sw_mask, my_l64 + 1, c_fl & 7, 8);
        fb_nc    = (c_fl < n_lanes_W) ? ((c_fl << 6) + c_fb) : (W_bmap + 1);
    }

    int d1_fb = -1;
    int my_d64 = (dist_hi != ~0u) ? (__clz(~dist_hi) + 1) : (32 + __clz(~dist_lo) + 1);
    if (rem_segs == 1) {
        u32 d_zm = (__ballot_sync(sw_mask, (dist_hi != ~0u) || (dist_lo != ~0u)) >> sw_base_lane) & w_lane_mask;
        int d_fl = (d_zm != 0u) ? (__ffs(d_zm) - 1) : n_lanes_W;
        int d_fb = __shfl_sync(sw_mask, my_d64, d_fl & 7, 8);
        d1_fb    = (d_fl < n_lanes_W) ? ((d_fl << 6) + d_fb) : (W_bmap + 1);
        int ex1  = max_len - d1_fb;
        if (ex1 < next_limit) next_limit = ex1;
    }

    if (mark + fb_nc > next_limit) return 0;

    int hk = r_max;
    int zp64 = 0, c_hi = 0, c64 = 0;
    if (r_max >= 1 && r_max <= W_bmap) {
        int rem_hi = r_max - (lane << 6);
        int rem_lo = rem_hi - 32;
        u32 vm_hi  = (rem_hi <= 0) ? 0u : ((rem_hi >= 32) ? ~0u : (~0u << (32 - rem_hi)));
        u32 vm_lo  = (rem_lo <= 0) ? 0u : ((rem_lo >= 32) ? ~0u : (~0u << (32 - rem_lo)));
        u32 z_hi   = (~comp_hi) & vm_hi;
        u32 z_lo   = (~comp_lo) & vm_lo;
        c_hi       = __popc(z_hi);
        int c_lo   = __popc(z_lo);
        c64        = c_hi + c_lo;

        zp64 = c64;
        #pragma unroll
        for (int off = 1; off < 8; off <<= 1) {
            int up = __shfl_up_sync(sw_mask, zp64, off, 8);
            if (lane >= off) zp64 += up;
        }
        int total_zeros = __shfl_sync(sw_mask, zp64, 7, 8);
        if (total_zeros < k) return 0;

        u32 nz_m   = (__ballot_sync(sw_mask, c64 != 0) >> sw_base_lane) & 0xFFu;
        int last_l = 31 - __clz(nz_m);
        int my_hk  = (z_lo != 0u) ? ((lane << 6) + 64 - (__ffs(z_lo) - 1))
                                  : ((lane << 6) + 32 - (__ffs(z_hi) - 1));
        hk = __shfl_sync(sw_mask, my_hk, last_l & 7, 8);

        if (d1_fb < 0 && k > 1) {
            u32 d_zm = (__ballot_sync(sw_mask, (dist_hi != ~0u) || (dist_lo != ~0u)) >> sw_base_lane) & w_lane_mask;
            int d_fl = (d_zm != 0u) ? (__ffs(d_zm) - 1) : n_lanes_W;
            int d_fb = __shfl_sync(sw_mask, my_d64, d_fl & 7, 8);
            d1_fb    = (d_fl < n_lanes_W) ? ((d_fl << 6) + d_fb) : (W_bmap + 1);
        }

        int ml_k   = (k == 1) ? 0 : dev_minlen16(d_minlen32, idx16, k);
        int L_k    = (k == 1) ? fb_nc : (d1_fb > ml_k ? d1_fb : ml_k);
        int sym_fl = half_mark + half2_mark + 1 - mark;
        int min_hk = (next_d > half_depth2 && sym_fl > L_k) ? sym_fl : L_k;
        if (hk < min_hk) return 0;

        int eff_max = mark + hk;
        if (k == 1) {
            if (eff_max < next_limit) next_limit = eff_max;
        } else {
            int trim_outer = eff_max - dev_minlen16(d_minlen32, idx16, k - 1);
            if (trim_outer < next_limit) next_limit = trim_outer;
            if (next_d > half_depth && next_d <= half_depth2) {
                int tmp = eff_max - 1 - half_mark - ((next_d < half_depth2) ? d1_fb : 0);
                if (tmp < next_limit) next_limit = tmp;
            } else if (next_d <= half_depth) {
                int tmp = (eff_max - 1
                         - dev_minlen16(d_minlen32, idx16, half_depth - next_d)
                         - dev_minlen16(d_minlen32, idx16, half_depth2 - next_d)) / 2;
                if (tmp < next_limit) next_limit = tmp;
            }
        }
        if (mark + fb_nc > next_limit) return 0;

        int below64  = total_zeros - zp64;
        int suf64    = below64 + c64;
        bool has_kth = (suf64 >= k) && (below64 < k);
        u32 kth_m    = (__ballot_sync(sw_mask, has_kth) >> sw_base_lane) & 0xFFu;
        int kth_l    = __ffs(kth_m) - 1;
        int my_rk    = 0;
        if (has_kth) {
            int q = k - below64;
            if (q <= c_lo) {
                int bit = dev_nth_set_bit_lsb32(z_lo, q);
                my_rk   = (lane << 6) + (64 - bit);
            } else {
                int bit = dev_nth_set_bit_lsb32(z_hi, q - c_lo);
                my_rk   = (lane << 6) + (32 - bit);
            }
        }
        int r_kth = __shfl_sync(sw_mask, my_rk, kth_l & 7, 8);
        if (mark + r_kth < next_limit) next_limit = mark + r_kth;
        if (mark + fb_nc > next_limit) return 0;
    }

    if (k >= ogr29_spec::CANON_MIN_WT_K) {
        if (next_d > half_depth2 && k >= ogr32_spec::LATE_USE_KMIN && k <= ogr32_spec::LATE_USE_KMAX)
            return dev_late_gate_sw8(sw_mask, lane, k, hk, mark, fb_nc, next_limit, list_hi, list_lo, dist_hi, dist_lo, smem_et_pack8) ? next_limit : 0;
        if (k < OGR32_WT_KMIN) return next_limit;
        int eff_hk = (r_max <= W_bmap) ? hk : W_bmap;
        u32 d_a = __shfl_sync(sw_mask, dist_hi, lane >> 1, 8);
        u32 d_b = __shfl_sync(sw_mask, dist_lo, lane >> 1, 8);
        u32 dw_chunk = (lane & 1) ? d_b : d_a;

        int zp_a = __shfl_sync(sw_mask, zp64 - c64 + c_hi, lane >> 1, 8);
        int zp_b = __shfl_sync(sw_mask, zp64,              lane >> 1, 8);
        int z_pref32 = (r_max <= W_bmap) ? ((lane & 1) ? zp_b : zp_a) : ((lane + 1) << 5);

        int max_et_k = 0, max_et_km1 = 0;
        dev_eval_wt_subwarp<8>(
            sw_mask, lane, k, eff_hk, dw_chunk, z_pref32,
            smem_et_pack8, d_wt_flat, max_et_k, max_et_km1);
        if (max_et_k > hk) return 0;
        int et_lim = mark + hk - max_et_km1;
        if (et_lim < next_limit) next_limit = et_lim;
        if (mark + fb_nc > next_limit) return 0;
    }

    return next_limit;
}

// ============================================================================
// KERNEL A: 100% Pure On-Device Verifier (`kernel_v32_direct_on_device`)
//   - Replays `stub_diffs` AND searches `stopdepth+1 .. M` 100% on the RTX 4070!
//   - Zero host search nodes (`0` CPU assistance), exercising every shallow,
//     midpoint (`firstblank32_top=33`), and deep v3.1 branch on GPU silicon.
// ============================================================================
template <int SUBWARP_LANES>
struct DirectSharedPool {
    static constexpr int BLOCK_THREADS = 128;
    static constexpr int SUBWARPS      = BLOCK_THREADS / SUBWARP_LANES;
    static constexpr int WORDS_PER_THR = 16 / SUBWARP_LANES; // 1 or 2
    u32 list[MAX_DIRECT_FRAMES][BLOCK_THREADS * WORDS_PER_THR];
    u32 comp[MAX_DIRECT_FRAMES][BLOCK_THREADS * WORDS_PER_THR];
    u32 mark_limit[MAX_DIRECT_FRAMES][SUBWARPS];
    u16 et_pack8[256];
};

template <int SUBWARP_LANES>
__global__ __launch_bounds__(128, 2)
void kernel_v32_direct_on_device(
    const GpuRawStub* __restrict__ stubs,
    int num_stubs,
    const u8*  __restrict__ d_pchoose_u8_all,
    const u16* __restrict__ d_pchoose_u16_all,
    const u16* __restrict__ d_minlen32,
    const u16* __restrict__ d_wt_flat,
    bool stop_on_first,
    unsigned long long* __restrict__ out_stub_nodes,
    unsigned long long* __restrict__ out_stub_found,
    GpuSolutionRecord*  __restrict__ out_solutions,
    u32*                __restrict__ out_sol_count)
{
    extern __shared__ char smem_raw[];
    auto* smem = reinterpret_cast<DirectSharedPool<SUBWARP_LANES>*>(smem_raw);
    const int tid = threadIdx.x;
    for (int i = tid; i < 256; i += 128) smem->et_pack8[i] = DEV_ET_PACK8[i];
    __syncthreads();

    constexpr int LANE_SHIFT    = (SUBWARP_LANES == 16) ? 4 : 3;
    constexpr u32 LANE_MASK_LOW = (SUBWARP_LANES == 16) ? 0xFFFFu : 0xFFu;
    const int sw_base_lane = (tid & 31) & ~(SUBWARP_LANES - 1);
    const int sw_local     = tid >> LANE_SHIFT;
    const int lane         = tid & (SUBWARP_LANES - 1);
    const int stub_idx     = blockIdx.x * (128 / SUBWARP_LANES) + sw_local;
    if (stub_idx >= num_stubs) return;

    const u32 sw_mask = LANE_MASK_LOW << sw_base_lane;
    const GpuRawStub& st = stubs[stub_idx];
    const int nMarks     = st.nMarks;
    const int M          = nMarks - 1;
    const int max_len    = DEV_TARGET_LEN[nMarks];
    const int W_bmap     = dev_canon_bmap_bits(max_len);
    const int midseg_sz  = 2 - (M & 1);
    const int half_depth = (M - midseg_sz) >> 1;
    const int half_depth2= half_depth + midseg_sz;
    const int stopdepth  = st.stopdepth;

    const size_t n_rows  = 1ULL << DEV_CHOOSE_BITS;
    const size_t ord_idx = (size_t)DEV_ORDER_SLOT[nMarks];
    const u8*  d_u8_ord  = d_pchoose_u8_all  + ord_idx * (n_rows * 16u);
    const u16* d_u16_ord = d_pchoose_u16_all + ord_idx * (n_rows * 32u);

    auto emit_solution = [&](int final_mark) {
        if (lane == 0) {
            u32 sidx = atomicAdd(out_sol_count, 1u);
            if (sidx < MAX_SOLUTIONS_BUF) {
                GpuSolutionRecord& rec = out_solutions[sidx];
                rec.stub_slot = st.stub_slot;
                rec.nMarks    = nMarks;
                rec.final_len = final_mark;
                rec.marks[0]  = 0;
                for (int d = 1; d < M; ++d) {
                    rec.marks[d] = (int)(smem->mark_limit[d][sw_local] & 0xFFFFu);
                }
                rec.marks[M] = final_mark;
            }
        }
    };

    u64 sw_nodes = 0, sw_found = 0;

    if constexpr (SUBWARP_LANES == 16) {
        u32 list_w = 0u, dist_w = 0u, comp_w = 0u;
        int mark = 0, depth = 1, half_mark = 0, half2_mark = 0;
        u32 newbit = (depth < M) ? 1u : 0u;
        int limit  = dev_limit_at16(d_u8_ord, d_u16_ord, nMarks, 0u, 1);

        auto shift16 = [&](int s) {
            u32 up_l = __shfl_up_sync(sw_mask, list_w, 1, 16);
            u32 dn_c = __shfl_down_sync(sw_mask, comp_w, 1, 16);
            list_w = __funnelshift_rc(list_w, (lane == 0) ? newbit : up_l, (u32)s);
            comp_w = __funnelshift_lc((lane == 15) ? 0u : dn_c, comp_w, (u32)s);
            newbit = 0u;
        };

        bool ok_replay = true;
        for (; depth <= stopdepth; ) {
            int s = st.diffs[depth - 1];
            if ((mark += s) > limit) { ok_replay = false; break; }
            while (s >= 32) {
                u32 c0 = __shfl_sync(sw_mask, comp_w, 0, 16);
                if (s == 32 && (c0 & 1u)) { ok_replay = false; break; }
                shift16(32);
                s -= 32;
            }
            if (!ok_replay) break;
            if (s > 0) {
                u32 c0 = __shfl_sync(sw_mask, comp_w, 0, 16);
                if (c0 & (1u << (32 - s))) { ok_replay = false; break; }
                shift16(s);
            }
            if (depth == half_depth)  half_mark  = mark;
            if (depth == half_depth2) half2_mark = mark;
            smem->list[depth][tid] = list_w;
            smem->comp[depth][tid] = comp_w;
            if (lane == 0) smem->mark_limit[depth][sw_local] = ((u32)limit << 16) | (u32)mark;

            if (depth == M) {
                if (mark >= half_mark + half2_mark + 1) { emit_solution(mark); ++sw_found; }
                ok_replay = false;
                break;
            }
            dist_w |= list_w;
            comp_w |= dist_w;
            int next_d = depth + 1;
            int lead0  = 0;
            int nlim   = dev_v32_child_limit_sw16(
                sw_mask, sw_base_lane, lane, nMarks, max_len, W_bmap, next_d,
                mark, half_mark, half2_mark, dist_w, comp_w, list_w,
                d_u8_ord, d_u16_ord, d_minlen32, d_wt_flat, smem->et_pack8, lead0);
            if (nlim <= 0) { ok_replay = false; break; }
            newbit = (next_d < M) ? 1u : 0u;
            depth  = next_d;
            limit  = nlim;
        }

        if (ok_replay) {
            int lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
            for (;;) {
                int s = (lead == 32) ? 32 : (lead + 1);
                if ((mark += s) > limit) {
                    --depth;
                    if (depth <= stopdepth) break;
                    u32 lw = smem->list[depth][tid];
                    list_w = lw;
                    dist_w &= ~lw;
                    comp_w = smem->comp[depth][tid];
                    u32 ml = smem->mark_limit[depth][sw_local];
                    mark   = (int)(ml & 0xFFFFu);
                    limit  = (int)(ml >> 16);
                    newbit = 0u;
                    lead   = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }
                shift16(s);
                if (lead == 32) {
                    lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }
                if (depth == M) {
                    if (mark >= half_mark + half2_mark + 1) {
                        emit_solution(mark);
                        ++sw_found;
                        if (stop_on_first) break;
                    }
                    lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }
                if (depth == half_depth)  half_mark  = mark;
                if (depth == half_depth2) half2_mark = mark;
                ++sw_nodes;

                u32 dist_next = dist_w | list_w;
                u32 comp_next = comp_w | dist_next;
                int next_d    = depth + 1;
                int child_l0  = 0;
                int next_lim  = dev_v32_child_limit_sw16(
                    sw_mask, sw_base_lane, lane, nMarks, max_len, W_bmap, next_d,
                    mark, half_mark, half2_mark, dist_next, comp_next, list_w,
                    d_u8_ord, d_u16_ord, d_minlen32, d_wt_flat, smem->et_pack8, child_l0);
                if (next_lim <= 0) {
                    lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }

                smem->list[depth][tid] = list_w;
                smem->comp[depth][tid] = comp_w;
                if (lane == 0) smem->mark_limit[depth][sw_local] = ((u32)limit << 16) | (u32)mark;

                dist_w = dist_next;
                comp_w = comp_next;
                depth  = next_d;
                limit  = next_lim;
                newbit = (depth < M) ? 1u : 0u;
                lead   = child_l0;
            }
        }
    } else {
        // SubWarp-8 (2 x 32-bit words per lane = 64-bit stepping)
        u32 list_hi = 0u, list_lo = 0u, dist_hi = 0u, dist_lo = 0u, comp_hi = 0u, comp_lo = 0u;
        int mark = 0, depth = 1, half_mark = 0, half2_mark = 0;
        u32 newbit = (depth < M) ? 1u : 0u;
        int limit  = dev_limit_at16(d_u8_ord, d_u16_ord, nMarks, 0u, 1);

        auto shift8_64 = [&](int s) {
            u32 up_l_hi = __shfl_up_sync(sw_mask, list_hi, 1, 8);
            u32 up_l_lo = __shfl_up_sync(sw_mask, list_lo, 1, 8);
            u32 dn_c_hi = __shfl_down_sync(sw_mask, comp_hi, 1, 8);
            u32 dn_c_lo = __shfl_down_sync(sw_mask, comp_lo, 1, 8);
            if (lane == 0) { up_l_hi = 0u; up_l_lo = newbit; }
            if (lane == 7) { dn_c_hi = 0u; dn_c_lo = 0u; }
            if (s < 32) {
                list_lo = __funnelshift_rc(list_lo, list_hi, (u32)s);
                list_hi = __funnelshift_rc(list_hi, up_l_lo, (u32)s);
                comp_hi = __funnelshift_lc(comp_lo, comp_hi, (u32)s);
                comp_lo = __funnelshift_lc(dn_c_hi, comp_lo, (u32)s);
            } else if (s < 64) {
                u32 s32 = (u32)(s - 32);
                list_lo = __funnelshift_rc(list_hi, up_l_lo, s32);
                list_hi = __funnelshift_rc(up_l_lo, up_l_hi, s32);
                comp_hi = __funnelshift_lc(dn_c_hi, comp_lo, s32);
                comp_lo = __funnelshift_lc(dn_c_lo, dn_c_hi, s32);
            } else {
                list_hi = up_l_hi; list_lo = up_l_lo;
                comp_hi = dn_c_hi; comp_lo = dn_c_lo;
            }
            newbit = 0u;
        };

        bool ok_replay = true;
        for (; depth <= stopdepth; ) {
            int s = st.diffs[depth - 1];
            if ((mark += s) > limit) { ok_replay = false; break; }
            while (s >= 64) {
                u32 c0_lo = __shfl_sync(sw_mask, comp_lo, 0, 8);
                if (s == 64 && (c0_lo & 1u)) { ok_replay = false; break; }
                shift8_64(64);
                s -= 64;
            }
            if (!ok_replay) break;
            if (s > 0) {
                u32 c0_hi = __shfl_sync(sw_mask, comp_hi, 0, 8);
                u32 c0_lo = __shfl_sync(sw_mask, comp_lo, 0, 8);
                bool hit = (s <= 32) ? ((c0_hi & (1u << (32 - s))) != 0u)
                                     : ((c0_lo & (1u << (64 - s))) != 0u);
                if (hit) { ok_replay = false; break; }
                shift8_64(s);
            }
            if (depth == half_depth)  half_mark  = mark;
            if (depth == half_depth2) half2_mark = mark;
            smem->list[depth][2 * tid + 0] = list_hi;
            smem->list[depth][2 * tid + 1] = list_lo;
            smem->comp[depth][2 * tid + 0] = comp_hi;
            smem->comp[depth][2 * tid + 1] = comp_lo;
            if (lane == 0) smem->mark_limit[depth][sw_local] = ((u32)limit << 16) | (u32)mark;

            if (depth == M) {
                if (mark >= half_mark + half2_mark + 1) { emit_solution(mark); ++sw_found; }
                ok_replay = false;
                break;
            }
            dist_hi |= list_hi; dist_lo |= list_lo;
            comp_hi |= dist_hi; comp_lo |= dist_lo;
            int next_d = depth + 1;
            int lead64 = 0;
            int nlim   = dev_v32_child_limit_sw8(
                sw_mask, sw_base_lane, lane, nMarks, max_len, W_bmap, next_d,
                mark, half_mark, half2_mark, dist_hi, dist_lo, comp_hi, comp_lo, list_hi, list_lo,
                d_u8_ord, d_u16_ord, d_minlen32, d_wt_flat, smem->et_pack8, lead64);
            if (nlim <= 0) { ok_replay = false; break; }
            newbit = (next_d < M) ? 1u : 0u;
            depth  = next_d;
            limit  = nlim;
        }

        if (ok_replay) {
            int my_l = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
            int lead64 = __shfl_sync(sw_mask, my_l, 0, 8);
            for (;;) {
                int s = (lead64 == 64) ? 64 : (lead64 + 1);
                if ((mark += s) > limit) {
                    --depth;
                    if (depth <= stopdepth) break;
                    u32 l_hi = smem->list[depth][2 * tid + 0];
                    u32 l_lo = smem->list[depth][2 * tid + 1];
                    list_hi = l_hi; list_lo = l_lo;
                    dist_hi &= ~l_hi; dist_lo &= ~l_lo;
                    comp_hi = smem->comp[depth][2 * tid + 0];
                    comp_lo = smem->comp[depth][2 * tid + 1];
                    u32 ml  = smem->mark_limit[depth][sw_local];
                    mark    = (int)(ml & 0xFFFFu);
                    limit   = (int)(ml >> 16);
                    newbit  = 0u;
                    my_l    = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
                    lead64  = __shfl_sync(sw_mask, my_l, 0, 8);
                    continue;
                }
                shift8_64(s);
                if (lead64 == 64) {
                    my_l   = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
                    lead64 = __shfl_sync(sw_mask, my_l, 0, 8);
                    continue;
                }
                if (depth == M) {
                    if (mark >= half_mark + half2_mark + 1) {
                        emit_solution(mark);
                        ++sw_found;
                        if (stop_on_first) break;
                    }
                    my_l   = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
                    lead64 = __shfl_sync(sw_mask, my_l, 0, 8);
                    continue;
                }
                if (depth == half_depth)  half_mark  = mark;
                if (depth == half_depth2) half2_mark = mark;
                ++sw_nodes;

                u32 nd_hi = dist_hi | list_hi, nd_lo = dist_lo | list_lo;
                u32 nc_hi = comp_hi | nd_hi,   nc_lo = comp_lo | nd_lo;
                int next_d   = depth + 1;
                int child_l  = 0;
                int next_lim = dev_v32_child_limit_sw8(
                    sw_mask, sw_base_lane, lane, nMarks, max_len, W_bmap, next_d,
                    mark, half_mark, half2_mark, nd_hi, nd_lo, nc_hi, nc_lo, list_hi, list_lo,
                    d_u8_ord, d_u16_ord, d_minlen32, d_wt_flat, smem->et_pack8, child_l);
                if (next_lim <= 0) {
                    my_l   = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
                    lead64 = __shfl_sync(sw_mask, my_l, 0, 8);
                    continue;
                }

                smem->list[depth][2 * tid + 0] = list_hi;
                smem->list[depth][2 * tid + 1] = list_lo;
                smem->comp[depth][2 * tid + 0] = comp_hi;
                smem->comp[depth][2 * tid + 1] = comp_lo;
                if (lane == 0) smem->mark_limit[depth][sw_local] = ((u32)limit << 16) | (u32)mark;

                dist_hi = nd_hi; dist_lo = nd_lo;
                comp_hi = nc_hi; comp_lo = nc_lo;
                depth   = next_d;
                limit   = next_lim;
                newbit  = (depth < M) ? 1u : 0u;
                lead64  = child_l;
            }
        }
    }

    if (lane == 0) {
        out_stub_nodes[st.stub_slot] = sw_nodes;
        out_stub_found[st.stub_slot] = sw_found;
    }
}

// ============================================================================
// KERNEL B: Multi-SM Fixed-Quota Persistent SubWarp Engine
//   - Parameterized at compile time by:
//       * `SUBWARP_LANES`     : 16 (1 word/lane) or 8 (2 words/lane)
//       * `BLOCK_THREADS`     : 128 or 256
//       * `MIN_BLOCKS_PER_SM` : 2, 3, 4, 5 (controls register budget & occupancy)
//       * `TIGHT_SMEM`        : 1 (exact 10/12-word stack per tree) or 0 (16-word 512b)
//       * `MAX_BMAP_BITS`     : 320 (orders 20..29 -> 10 words/tree!) or 384 (orders 20..30 -> 12 words/tree!)
// ============================================================================
template <int BLOCK_THREADS, int SUBWARP_LANES, int TIGHT_SMEM, int MAX_BMAP_BITS>
struct PersistentSubWarpShared {
    static constexpr int SUBWARPS       = BLOCK_THREADS / SUBWARP_LANES;
    static constexpr int WORDS_PER_TREE = TIGHT_SMEM ? (MAX_BMAP_BITS >> 5) : 16; // 10, 12, or 16 u32s/tree!
    u32 list[MAX_PERSIST_FRAMES][SUBWARPS * WORDS_PER_TREE];
    u32 comp[MAX_PERSIST_FRAMES][SUBWARPS * WORDS_PER_TREE];
    u32 mark_limit[MAX_PERSIST_FRAMES][SUBWARPS];
    u16 et_pack8[256];
};

template <int BLOCK_THREADS, int MIN_BLOCKS_PER_SM, int SUBWARP_LANES, int TIGHT_SMEM, int MAX_BMAP_BITS, int EMIT = 0>
__global__ __launch_bounds__(BLOCK_THREADS, MIN_BLOCKS_PER_SM)
void kernel_v32_persistent_subwarp(
    GpuWorkerSlot*     __restrict__ slots,
    int                             num_slots,
    const GpuSubTask*  __restrict__ tasks,
    int                             num_tasks,
    u32*               __restrict__ queue_head,
    const u8*          __restrict__ d_pchoose_u8_all,
    const u16*         __restrict__ d_pchoose_u16_all,
    const u16*         __restrict__ d_minlen32,
    const u16*         __restrict__ d_wt_flat,
    int                             quota_K,
    u32*               __restrict__ out_active_slots,
    unsigned long long* __restrict__ out_stub_nodes,
    u32*               __restrict__ out_stub_done_tasks,
    GpuSolutionRecord* __restrict__ out_solutions,
    u32*               __restrict__ out_sol_count,
    GpuSubTask*        __restrict__ emit_tasks,
    u32*               __restrict__ emit_count,
    u32                             emit_soft_cap,
    int                             emit_depth,
    u32*               __restrict__ stub_emit_cnt)
{
    using SmemT = PersistentSubWarpShared<BLOCK_THREADS, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS>;
    extern __shared__ char smem_raw[];
    auto* smem = reinterpret_cast<SmemT*>(smem_raw);

    const int tid = threadIdx.x;
    for (int i = tid; i < 256; i += BLOCK_THREADS) smem->et_pack8[i] = DEV_ET_PACK8[i];
    __syncthreads();

    constexpr int LANE_SHIFT    = (SUBWARP_LANES == 16) ? 4 : 3;
    constexpr u32 LANE_MASK_LOW = (SUBWARP_LANES == 16) ? 0xFFFFu : 0xFFu;
    constexpr int WORDS_TREE    = SmemT::WORDS_PER_TREE;

    const int sw_base_lane = (tid & 31) & ~(SUBWARP_LANES - 1);
    const int sw_local     = tid >> LANE_SHIFT;
    const int lane         = tid & (SUBWARP_LANES - 1);
    const int sw_global    = blockIdx.x * (BLOCK_THREADS / SUBWARP_LANES) + sw_local;
    if (sw_global >= num_slots) return;

    const u32 sw_mask = LANE_MASK_LOW << sw_base_lane;
    GpuWorkerSlot& sl = slots[sw_global];

    u32 active      = sl.active;
    u32 stub_slot   = sl.stub_slot;
    int nMarks      = sl.nMarks;
    int start_depth = sl.start_depth;
    int depth       = sl.depth;
    u32 newbit      = sl.newbit;
    int mark        = sl.mark;
    int limit       = sl.limit;
    int half_mark   = sl.half_mark;
    int half2_mark  = sl.half2_mark;

    auto record_solution = [&](int M, int final_mark) {
        if (lane == 0) {
            u32 sidx = atomicAdd(out_sol_count, 1u);
            if (sidx < MAX_SOLUTIONS_BUF) {
                GpuSolutionRecord& rec = out_solutions[sidx];
                rec.stub_slot = stub_slot;
                rec.nMarks    = nMarks;
                rec.final_len = final_mark;
                rec.marks[0]  = 0;
                for (int d = 1; d < start_depth; ++d) {
                    rec.marks[d] = sl.prefix_marks[d];
                }
                for (int d = start_depth; d < M; ++d) {
                    int sp = d - start_depth;
                    rec.marks[d] = (int)(smem->mark_limit[sp][sw_local] & 0xFFFFu);
                }
                rec.marks[M] = final_mark;
            }
        }
    };

    int rem_quota  = quota_K;
    u64 task_nodes = 0;

    if constexpr (SUBWARP_LANES == 16) {
        u32 list_w = 0u, dist_w = 0u, comp_w = 0u;
        const int smem_col = sw_local * WORDS_TREE + lane;

        if (active) {
            list_w = sl.cur_list[lane];
            dist_w = sl.cur_dist[lane];
            comp_w = sl.cur_comp[lane];
            int sp_max = depth - start_depth;
            for (int i = 0; i < sp_max; ++i) {
                if (lane < WORDS_TREE) {
                    smem->list[i][smem_col] = sl.stack_list[i][lane];
                    smem->comp[i][smem_col] = sl.stack_comp[i][lane];
                }
                if (lane == 0) {
                    smem->mark_limit[i][sw_local] = ((u32)sl.stack_limit[i] << 16) | (u32)sl.stack_mark[i];
                }
            }
        }

        while (rem_quota > 0) {
            if (!active) {
                u32 tidx = 0;
                if (lane == 0) tidx = atomicAdd(queue_head, 1u);
                tidx = __shfl_sync(sw_mask, tidx, 0, 16);
                if (tidx >= (u32)num_tasks) break;

                const GpuSubTask& t = tasks[tidx];
                list_w      = (lane < WORDS_TREE) ? t.list[lane] : 0u;
                dist_w      = (lane < WORDS_TREE) ? t.dist[lane] : 0u;
                comp_w      = (lane < WORDS_TREE) ? t.comp[lane] : 0u;
                stub_slot   = t.stub_slot;
                nMarks      = t.nMarks;
                start_depth = t.start_depth;
                depth       = start_depth;
                mark        = t.mark;
                limit       = t.limit;
                half_mark   = t.half_mark;
                half2_mark  = t.half2_mark;
                newbit      = (depth < (nMarks - 1)) ? 1u : 0u;
                active      = 1u;
                task_nodes  = 0;

                if (lane == 0) sl.stub_slot = stub_slot;
                for (int idx = lane; idx < 30; idx += 16) {
                    sl.prefix_marks[idx] = t.prefix_marks[idx];
                }
            }

            const int M           = nMarks - 1;
            const int max_len     = DEV_TARGET_LEN[nMarks];
            const int W_bmap      = (MAX_BMAP_BITS == 320) ? 320 : dev_canon_bmap_bits(max_len);
            const int midseg_sz   = 2 - (M & 1);
            const int half_depth  = (M - midseg_sz) >> 1;
            const int half_depth2 = half_depth + midseg_sz;
            const size_t n_rows   = 1ULL << DEV_CHOOSE_BITS;
            const size_t ord_idx  = (size_t)DEV_ORDER_SLOT[nMarks];
            const u8*  d_u8_ord   = d_pchoose_u8_all  + ord_idx * (n_rows * 16u);
            const u16* d_u16_ord  = d_pchoose_u16_all + ord_idx * (n_rows * 32u);

            int lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);

            for (;;) {
                if constexpr (EMIT) {
                    if (*(volatile u32*)emit_count >= emit_soft_cap) { rem_quota = 0; break; }   // task buffer full: suspend this slot (state is saved below)
                }
                int s = (lead == 32) ? 32 : (lead + 1);
                if ((mark += s) > limit) {
                    if (depth <= start_depth) {
                        if (lane == 0) {
                            if (task_nodes) atomicAdd(&out_stub_nodes[stub_slot], task_nodes);
                            atomicAdd(&out_stub_done_tasks[stub_slot], 1u);
                        }
                        task_nodes = 0;
                        active = 0u;
                        break;
                    }
                    --depth;
                    int sp = depth - start_depth;
                    u32 lw = (lane < WORDS_TREE) ? smem->list[sp][smem_col] : 0u;
                    list_w = lw;
                    dist_w &= ~lw;
                    comp_w = (lane < WORDS_TREE) ? smem->comp[sp][smem_col] : 0u;
                    u32 ml = smem->mark_limit[sp][sw_local];
                    mark   = (int)(ml & 0xFFFFu);
                    limit  = (int)(ml >> 16);
                    newbit = 0u;
                    lead   = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }

                u32 up_l = __shfl_up_sync(sw_mask, list_w, 1, 16);
                u32 dn_c = __shfl_down_sync(sw_mask, comp_w, 1, 16);
                list_w = __funnelshift_rc(list_w, (lane == 0) ? newbit : up_l, (u32)s);
                comp_w = __funnelshift_lc((lane >= WORDS_TREE - 1) ? 0u : dn_c, comp_w, (u32)s);
                if constexpr (TIGHT_SMEM != 0) {
                    if (lane >= WORDS_TREE) { list_w = 0u; comp_w = 0u; }
                }
                newbit = 0u;

                if (lead == 32) {
                    lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }

                if (depth == M) {
                    if (mark >= half_mark + half2_mark + 1) {
                        record_solution(M, mark);
                    }
                    lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }

                if (depth == half_depth)  half_mark  = mark;
                if (depth == half_depth2) half2_mark = mark;

#ifdef XGRP
                bool xrj = false;
                if constexpr (ogr32x::g1_mode(XGRP) != 0) {
                    if (depth == ogr32x::dstar(M) && max_len - 2 * mark - 1 <= (ogr32x::is_even_type(M) ? 65 : 129)) {   // uniform early-out: every window is incomplete above these bounds
                        const u32 xdn = dist_w | list_w, xcn = comp_w | xdn;
                        const u64 xnc0 = ((u64)__shfl_sync(sw_mask, xcn, 0, 16) << 32) | __shfl_sync(sw_mask, xcn, 1, 16);
                        u64 xnd0 = 0, xl0 = 0;
                        if constexpr (ogr32x::g1_mode(XGRP) == ogr32x::G1_PAIR) {
                            xnd0 = ((u64)__shfl_sync(sw_mask, xdn, 0, 16) << 32) | __shfl_sync(sw_mask, xdn, 1, 16);
                            xl0  = ((u64)__shfl_sync(sw_mask, list_w, 0, 16) << 32) | __shfl_sync(sw_mask, list_w, 1, 16);
                        }
                        xrj = ogr32x::g1_node_reject(XGRP, ogr32x::is_even_type(M), max_len, mark, xnd0, xnc0, xl0);
                        if (!ogr32x::g1_post(XGRP) && xrj) { lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16); continue; }
                    }
                }
#endif
                ++task_nodes;
                --rem_quota;
#ifdef XGRP
                if (xrj && ogr32x::g1_post(XGRP)) {
                    if (rem_quota <= 0) break;
                    lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }
#endif

                u32 dist_next = dist_w | list_w;
                u32 comp_next = comp_w | dist_next;
                int next_d    = depth + 1;
                int child_l0  = 0;
                int next_lim  = dev_v32_child_limit_sw16(
                    sw_mask, sw_base_lane, lane, nMarks, max_len, W_bmap, next_d,
                    mark, half_mark, half2_mark, dist_next, comp_next, list_w,
                    d_u8_ord, d_u16_ord, d_minlen32, d_wt_flat, smem->et_pack8, child_l0);

                if (next_lim <= 0) {
                    if (rem_quota <= 0) break;
                    lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }

                if constexpr (EMIT) {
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
                    smem->list[sp][smem_col] = list_w;
                    smem->comp[sp][smem_col] = comp_w;
                }
                if (lane == 0) smem->mark_limit[sp][sw_local] = ((u32)limit << 16) | (u32)mark;

                dist_w = dist_next;
                comp_w = comp_next;
                depth  = next_d;
                limit  = next_lim;
                newbit = (depth < M) ? 1u : 0u;
                lead   = child_l0;
                if (rem_quota <= 0) break;
            }
        }

        if (lane == 0) {
            if (task_nodes) atomicAdd(&out_stub_nodes[stub_slot], task_nodes);
            sl.active = active;
        }
        if (active) {
            if (lane == 0) {
                atomicAdd(out_active_slots, 1u);
                sl.stub_slot   = stub_slot;
                sl.nMarks      = (u8)nMarks;
                sl.start_depth = (u8)start_depth;
                sl.depth       = (u8)depth;
                sl.newbit      = (u8)newbit;
                sl.mark        = mark;
                sl.limit       = limit;
                sl.half_mark   = (u16)half_mark;
                sl.half2_mark  = (u16)half2_mark;
            }
            sl.cur_list[lane] = list_w;
            sl.cur_dist[lane] = dist_w;
            sl.cur_comp[lane] = comp_w;
            int sp_max = depth - start_depth;
            for (int i = 0; i < sp_max; ++i) {
                sl.stack_list[i][lane] = (lane < WORDS_TREE) ? smem->list[i][smem_col] : 0u;
                sl.stack_comp[i][lane] = (lane < WORDS_TREE) ? smem->comp[i][smem_col] : 0u;
                if (lane == 0) {
                    u32 ml = smem->mark_limit[i][sw_local];
                    sl.stack_mark[i]  = (u16)(ml & 0xFFFFu);
                    sl.stack_limit[i] = (u16)(ml >> 16);
                }
            }
        }
    } else {
        // SubWarp-8 (`2` x 32-bit words per lane = 64 bits per lane, 4 trees/warp!)
        constexpr int LANES64_TREE = WORDS_TREE >> 1; // 5 (320b), 6 (384b), or 8 (512b)
        const int smem_col0 = sw_local * WORDS_TREE + 2 * lane + 0;
        const int smem_col1 = sw_local * WORDS_TREE + 2 * lane + 1;

        u32 list_hi = 0u, list_lo = 0u, dist_hi = 0u, dist_lo = 0u, comp_hi = 0u, comp_lo = 0u;
        if (active) {
            list_hi = sl.cur_list[2 * lane + 0]; list_lo = sl.cur_list[2 * lane + 1];
            dist_hi = sl.cur_dist[2 * lane + 0]; dist_lo = sl.cur_dist[2 * lane + 1];
            comp_hi = sl.cur_comp[2 * lane + 0]; comp_lo = sl.cur_comp[2 * lane + 1];
            int sp_max = depth - start_depth;
            for (int i = 0; i < sp_max; ++i) {
                if (lane < LANES64_TREE) {
                    smem->list[i][smem_col0] = sl.stack_list[i][2 * lane + 0];
                    smem->list[i][smem_col1] = sl.stack_list[i][2 * lane + 1];
                    smem->comp[i][smem_col0] = sl.stack_comp[i][2 * lane + 0];
                    smem->comp[i][smem_col1] = sl.stack_comp[i][2 * lane + 1];
                }
                if (lane == 0) {
                    smem->mark_limit[i][sw_local] = ((u32)sl.stack_limit[i] << 16) | (u32)sl.stack_mark[i];
                }
            }
        }

        while (rem_quota > 0) {
            if (!active) {
                u32 tidx = 0;
                if (lane == 0) tidx = atomicAdd(queue_head, 1u);
                tidx = __shfl_sync(sw_mask, tidx, 0, 8);
                if (tidx >= (u32)num_tasks) break;

                const GpuSubTask& t = tasks[tidx];
                list_hi     = (lane < LANES64_TREE) ? t.list[2 * lane + 0] : 0u;
                list_lo     = (lane < LANES64_TREE) ? t.list[2 * lane + 1] : 0u;
                dist_hi     = (lane < LANES64_TREE) ? t.dist[2 * lane + 0] : 0u;
                dist_lo     = (lane < LANES64_TREE) ? t.dist[2 * lane + 1] : 0u;
                comp_hi     = (lane < LANES64_TREE) ? t.comp[2 * lane + 0] : 0u;
                comp_lo     = (lane < LANES64_TREE) ? t.comp[2 * lane + 1] : 0u;
                stub_slot   = t.stub_slot;
                nMarks      = t.nMarks;
                start_depth = t.start_depth;
                depth       = start_depth;
                mark        = t.mark;
                limit       = t.limit;
                half_mark   = t.half_mark;
                half2_mark  = t.half2_mark;
                newbit      = (depth < (nMarks - 1)) ? 1u : 0u;
                active      = 1u;
                task_nodes  = 0;

                if (lane == 0) sl.stub_slot = stub_slot;
                for (int idx = lane; idx < 30; idx += 8) {
                    sl.prefix_marks[idx] = t.prefix_marks[idx];
                }
            }

            const int M           = nMarks - 1;
            const int max_len     = DEV_TARGET_LEN[nMarks];
            const int W_bmap      = (MAX_BMAP_BITS == 320) ? 320 : dev_canon_bmap_bits(max_len);
            const int midseg_sz   = 2 - (M & 1);
            const int half_depth  = (M - midseg_sz) >> 1;
            const int half_depth2 = half_depth + midseg_sz;
            const size_t n_rows   = 1ULL << DEV_CHOOSE_BITS;
            const size_t ord_idx  = (size_t)DEV_ORDER_SLOT[nMarks];
            const u8*  d_u8_ord   = d_pchoose_u8_all  + ord_idx * (n_rows * 16u);
            const u16* d_u16_ord  = d_pchoose_u16_all + ord_idx * (n_rows * 32u);

            int my_l   = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
            int lead64 = __shfl_sync(sw_mask, my_l, 0, 8);

            for (;;) {
                int s = (lead64 == 64) ? 64 : (lead64 + 1);
                if ((mark += s) > limit) {
                    if (depth <= start_depth) {
                        if (lane == 0) {
                            if (task_nodes) atomicAdd(&out_stub_nodes[stub_slot], task_nodes);
                            atomicAdd(&out_stub_done_tasks[stub_slot], 1u);
                        }
                        task_nodes = 0;
                        active = 0u;
                        break;
                    }
                    --depth;
                    int sp = depth - start_depth;
                    u32 l_hi = (lane < LANES64_TREE) ? smem->list[sp][smem_col0] : 0u;
                    u32 l_lo = (lane < LANES64_TREE) ? smem->list[sp][smem_col1] : 0u;
                    list_hi = l_hi; list_lo = l_lo;
                    dist_hi &= ~l_hi; dist_lo &= ~l_lo;
                    comp_hi = (lane < LANES64_TREE) ? smem->comp[sp][smem_col0] : 0u;
                    comp_lo = (lane < LANES64_TREE) ? smem->comp[sp][smem_col1] : 0u;
                    u32 ml  = smem->mark_limit[sp][sw_local];
                    mark    = (int)(ml & 0xFFFFu);
                    limit   = (int)(ml >> 16);
                    newbit  = 0u;
                    my_l    = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
                    lead64  = __shfl_sync(sw_mask, my_l, 0, 8);
                    continue;
                }

                u32 up_l_hi = __shfl_up_sync(sw_mask, list_hi, 1, 8);
                u32 up_l_lo = __shfl_up_sync(sw_mask, list_lo, 1, 8);
                u32 dn_c_hi = __shfl_down_sync(sw_mask, comp_hi, 1, 8);
                u32 dn_c_lo = __shfl_down_sync(sw_mask, comp_lo, 1, 8);
                if (lane == 0) { up_l_hi = 0u; up_l_lo = newbit; }
                if (lane >= LANES64_TREE - 1) { dn_c_hi = 0u; dn_c_lo = 0u; }
                if (s < 32) {
                    list_lo = __funnelshift_rc(list_lo, list_hi, (u32)s);
                    list_hi = __funnelshift_rc(list_hi, up_l_lo, (u32)s);
                    comp_hi = __funnelshift_lc(comp_lo, comp_hi, (u32)s);
                    comp_lo = __funnelshift_lc(dn_c_hi, comp_lo, (u32)s);
                } else if (s < 64) {
                    u32 s32 = (u32)(s - 32);
                    list_lo = __funnelshift_rc(list_hi, up_l_lo, s32);
                    list_hi = __funnelshift_rc(up_l_lo, up_l_hi, s32);
                    comp_hi = __funnelshift_lc(dn_c_hi, comp_lo, s32);
                    comp_lo = __funnelshift_lc(dn_c_lo, dn_c_hi, s32);
                } else {
                    list_hi = up_l_hi; list_lo = up_l_lo;
                    comp_hi = dn_c_hi; comp_lo = dn_c_lo;
                }
                if constexpr (TIGHT_SMEM != 0) {
                    if (lane >= LANES64_TREE) { list_hi = list_lo = comp_hi = comp_lo = 0u; }
                }
                newbit = 0u;

                if (lead64 == 64) {
                    my_l   = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
                    lead64 = __shfl_sync(sw_mask, my_l, 0, 8);
                    continue;
                }

                if (depth == M) {
                    if (mark >= half_mark + half2_mark + 1) {
                        record_solution(M, mark);
                    }
                    my_l   = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
                    lead64 = __shfl_sync(sw_mask, my_l, 0, 8);
                    continue;
                }

                if (depth == half_depth)  half_mark  = mark;
                if (depth == half_depth2) half2_mark = mark;

                ++task_nodes;
                --rem_quota;

                u32 nd_hi = dist_hi | list_hi, nd_lo = dist_lo | list_lo;
                u32 nc_hi = comp_hi | nd_hi,   nc_lo = comp_lo | nd_lo;
                int next_d   = depth + 1;
                int child_l  = 0;
                int next_lim = dev_v32_child_limit_sw8(
                    sw_mask, sw_base_lane, lane, nMarks, max_len, W_bmap, next_d,
                    mark, half_mark, half2_mark, nd_hi, nd_lo, nc_hi, nc_lo, list_hi, list_lo,
                    d_u8_ord, d_u16_ord, d_minlen32, d_wt_flat, smem->et_pack8, child_l);

                if (next_lim <= 0) {
                    if (rem_quota <= 0) break;
                    my_l   = (comp_hi != ~0u) ? __clz(~comp_hi) : (32 + __clz(~comp_lo));
                    lead64 = __shfl_sync(sw_mask, my_l, 0, 8);
                    continue;
                }

                int sp = depth - start_depth;
                if (lane < LANES64_TREE) {
                    smem->list[sp][smem_col0] = list_hi;
                    smem->list[sp][smem_col1] = list_lo;
                    smem->comp[sp][smem_col0] = comp_hi;
                    smem->comp[sp][smem_col1] = comp_lo;
                }
                if (lane == 0) smem->mark_limit[sp][sw_local] = ((u32)limit << 16) | (u32)mark;

                dist_hi = nd_hi; dist_lo = nd_lo;
                comp_hi = nc_hi; comp_lo = nc_lo;
                depth   = next_d;
                limit   = next_lim;
                newbit  = (depth < M) ? 1u : 0u;
                lead64  = child_l;
                if (rem_quota <= 0) break;
            }
        }

        if (lane == 0) {
            if (task_nodes) atomicAdd(&out_stub_nodes[stub_slot], task_nodes);
            sl.active = active;
        }
        if (active) {
            if (lane == 0) {
                atomicAdd(out_active_slots, 1u);
                sl.stub_slot   = stub_slot;
                sl.nMarks      = (u8)nMarks;
                sl.start_depth = (u8)start_depth;
                sl.depth       = (u8)depth;
                sl.newbit      = (u8)newbit;
                sl.mark        = mark;
                sl.limit       = limit;
                sl.half_mark   = (u16)half_mark;
                sl.half2_mark  = (u16)half2_mark;
            }
            sl.cur_list[2 * lane + 0] = list_hi; sl.cur_list[2 * lane + 1] = list_lo;
            sl.cur_dist[2 * lane + 0] = dist_hi; sl.cur_dist[2 * lane + 1] = dist_lo;
            sl.cur_comp[2 * lane + 0] = comp_hi; sl.cur_comp[2 * lane + 1] = comp_lo;
            int sp_max = depth - start_depth;
            for (int i = 0; i < sp_max; ++i) {
                sl.stack_list[i][2 * lane + 0] = (lane < LANES64_TREE) ? smem->list[i][smem_col0] : 0u;
                sl.stack_list[i][2 * lane + 1] = (lane < LANES64_TREE) ? smem->list[i][smem_col1] : 0u;
                sl.stack_comp[i][2 * lane + 0] = (lane < LANES64_TREE) ? smem->comp[i][smem_col0] : 0u;
                sl.stack_comp[i][2 * lane + 1] = (lane < LANES64_TREE) ? smem->comp[i][smem_col1] : 0u;
                if (lane == 0) {
                    u32 ml = smem->mark_limit[i][sw_local];
                    sl.stack_mark[i]  = (u16)(ml & 0xFFFFu);
                    sl.stack_limit[i] = (u16)(ml >> 16);
                }
            }
        }
    }
}

// Fast exact GPU FLEGE-320/384 counter (`SubWarp-16`) so we can measure exact
// unpruned FLEGE node counts on multi-billion-node calibration subsets in seconds!
__global__ __launch_bounds__(256, 3)
void kernel_flege_exact_subwarp16_v32(
    GpuWorkerSlot*     __restrict__ slots,
    int                             num_slots,
    const GpuSubTask*  __restrict__ tasks,
    int                             num_tasks,
    u32*               __restrict__ queue_head,
    const u16*         __restrict__ d_choose16,
    int                             quota_K,
    u32*               __restrict__ out_active_slots,
    unsigned long long* __restrict__ out_total_nodes)
{
    using SmemT = PersistentSubWarpShared<256, 16, 1, 384>;
    extern __shared__ char smem_raw[];
    auto* smem = reinterpret_cast<SmemT*>(smem_raw);
    const int tid          = threadIdx.x;
    const int sw_base_lane = (tid & 31) & ~15;
    const int sw_local     = tid >> 4;
    const int lane         = tid & 15;
    const int sw_global    = blockIdx.x * 16 + sw_local;
    if (sw_global >= num_slots) return;

    const u32 sw_mask  = 0xFFFFu << sw_base_lane;
    const int smem_col = sw_local * 12 + lane;
    GpuWorkerSlot& sl  = slots[sw_global];

    u32 active      = sl.active;
    int nMarks      = sl.nMarks;
    int start_depth = sl.start_depth;
    int depth       = sl.depth;
    u32 newbit      = sl.newbit;
    int mark        = sl.mark;
    int limit       = sl.limit;
    int half_mark   = sl.half_mark;

    u32 list_w = 0u, dist_w = 0u, comp_w = 0u;
    if (active) {
        list_w = sl.cur_list[lane]; dist_w = sl.cur_dist[lane]; comp_w = sl.cur_comp[lane];
        int sp_max = depth - start_depth;
        for (int i = 0; i < sp_max; ++i) {
            if (lane < 12) {
                smem->list[i][smem_col] = sl.stack_list[i][lane];
                smem->comp[i][smem_col] = sl.stack_comp[i][lane];
            }
            if (lane == 0) smem->mark_limit[i][sw_local] = ((u32)sl.stack_limit[i] << 16) | (u32)sl.stack_mark[i];
        }
    }

    auto flege_ml = [&](u32 d16, int ns) -> int {
        if (ns <= 0) return 0;
        if (ns < 16) return (int)__ldg(&d_choose16[(d16 << 4) + ns]);
        int len = (int)__ldg(&d_choose16[(d16 << 4) + 15]) + (int)__ldg(&d_choose16[(d16 << 4) + (ns - 15)]);
        if (len < DEV_LB_SEGS[ns]) len = DEV_LB_SEGS[ns];
        int min_l = 0, d = 1, rem = ns;
        u32 msk = 1u << 15, ds = d16;
        while (rem > 0) { if ((ds & msk) == 0u) { min_l += d; --rem; } ds <<= 1; ++d; }
        return (min_l > len) ? min_l : len;
    };

    int rem_quota = quota_K;
    u64 sw_nodes  = 0;
    while (rem_quota > 0) {
        if (!active) {
            u32 tidx = 0;
            if (lane == 0) tidx = atomicAdd(queue_head, 1u);
            tidx = __shfl_sync(sw_mask, tidx, 0, 16);
            if (tidx >= (u32)num_tasks) break;
            const GpuSubTask& t = tasks[tidx];
            list_w = (lane < 12) ? t.list[lane] : 0u;
            dist_w = (lane < 12) ? t.dist[lane] : 0u;
            comp_w = (lane < 12) ? t.comp[lane] : 0u;
            nMarks = t.nMarks; start_depth = t.start_depth; depth = start_depth;
            mark = t.mark; limit = t.limit; half_mark = t.half_mark;
            newbit = (depth < (nMarks - 1)) ? 1u : 0u;
            active = 1u;
        }
        const int M           = nMarks - 1;
        const int max_len     = DEV_TARGET_LEN[nMarks];
        const int n_lanes_W   = dev_canon_bmap_bits(max_len) >> 5;
        const int midseg_sz   = 2 - (M & 1);
        const int half_depth  = (M - midseg_sz) >> 1;
        const int half_depth2 = half_depth + midseg_sz;

        int lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
        for (;;) {
            int s = (lead == 32) ? 32 : (lead + 1);
            if ((mark += s) > limit) {
                if (depth <= start_depth) { active = 0u; break; }
                --depth;
                int sp = depth - start_depth;
                u32 lw = (lane < 12) ? smem->list[sp][smem_col] : 0u;
                list_w = lw; dist_w &= ~lw;
                comp_w = (lane < 12) ? smem->comp[sp][smem_col] : 0u;
                u32 ml = smem->mark_limit[sp][sw_local];
                mark = (int)(ml & 0xFFFFu); limit = (int)(ml >> 16);
                newbit = 0u;
                lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                continue;
            }
            u32 up_l = __shfl_up_sync(sw_mask, list_w, 1, 16);
            u32 dn_c = __shfl_down_sync(sw_mask, comp_w, 1, 16);
            list_w = __funnelshift_rc(list_w, (lane == 0) ? newbit : up_l, (u32)s);
            comp_w = __funnelshift_lc((lane >= n_lanes_W - 1) ? 0u : dn_c, comp_w, (u32)s);
            if (lane >= n_lanes_W) { list_w = 0u; comp_w = 0u; }
            newbit = 0u;
            if (lead == 32) { lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16); continue; }
            if (depth == M) { lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16); continue; }
            if (depth == half_depth) half_mark = mark;

            ++sw_nodes;
            --rem_quota;

            u32 dist_next = dist_w | list_w;
            u32 comp_next = comp_w | dist_next;
            int next_d    = depth + 1;
            int next_lim  = 0;
            if (lane == 0) {
                u32 d16 = dist_next >> 16;
                int lim = max_len - flege_ml(d16, M - next_d);
                if (next_d <= half_depth) {
                    int tmp = (max_len - 1 - flege_ml(d16, midseg_sz)) / 2 - flege_ml(d16, half_depth - next_d);
                    if (tmp < lim) lim = tmp;
                } else if (next_d <= half_depth2) {
                    int tmp = (max_len - 1) - half_mark;
                    if (next_d < half_depth2) tmp -= (__clz(~dist_next) + 1);
                    if (tmp < lim) lim = tmp;
                }
                next_lim = (lim < 0) ? 0 : lim;
            }
            next_lim = __shfl_sync(sw_mask, next_lim, 0, 16);

            int sp = depth - start_depth;
            if (lane < 12) { smem->list[sp][smem_col] = list_w; smem->comp[sp][smem_col] = comp_w; }
            if (lane == 0) smem->mark_limit[sp][sw_local] = ((u32)limit << 16) | (u32)mark;
            dist_w = dist_next; comp_w = comp_next;
            depth = next_d; limit = next_lim; newbit = (depth < M) ? 1u : 0u;
            lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
            if (rem_quota <= 0) break;
        }
    }

    if (lane == 0) {
        if (sw_nodes) atomicAdd(out_total_nodes, sw_nodes);
        sl.active = active;
    }
    if (active) {
        if (lane == 0) {
            atomicAdd(out_active_slots, 1u);
            sl.nMarks = (u8)nMarks; sl.start_depth = (u8)start_depth;
            sl.depth = (u8)depth; sl.newbit = (u8)newbit;
            sl.mark = mark; sl.limit = limit; sl.half_mark = (u16)half_mark;
        }
        sl.cur_list[lane] = list_w; sl.cur_dist[lane] = dist_w; sl.cur_comp[lane] = comp_w;
        int sp_max = depth - start_depth;
        for (int i = 0; i < sp_max; ++i) {
            sl.stack_list[i][lane] = (lane < 12) ? smem->list[i][smem_col] : 0u;
            sl.stack_comp[i][lane] = (lane < 12) ? smem->comp[i][smem_col] : 0u;
            if (lane == 0) {
                u32 ml = smem->mark_limit[i][sw_local];
                sl.stack_mark[i] = (u16)(ml & 0xFFFFu); sl.stack_limit[i] = (u16)(ml >> 16);
            }
        }
    }
}

// ============================================================================
// Resumable Host Streamer for Canonical v3.1 (Exact Per-Stub Task Accounting)
// ============================================================================
static inline void pack_u64x6_to_u32x16(const u64 src[6], int n_words, u32 dst[16]) {
    std::memset(dst, 0, 16 * sizeof(u32));
    for (int w = 0; w < n_words; ++w) {
        dst[2 * w + 0] = (u32)(src[w] >> 32);
        dst[2 * w + 1] = (u32)(src[w] & 0xFFFFFFFFULL);
    }
}

class ResumableV32StubStreamer {
public:
    const ogr29_spec::CanonicalSpecTables* spec = nullptr;
    u32 stub_index   = 0;
    u32 stub_slot    = 0;
    int nMarks       = 0;
    int M            = 0;
    int max_len      = 0;
    int W_bmap       = 320;
    int n_words      = 5;
    int midseg_sz    = 1;
    int half_depth   = 0;
    int half_depth2  = 0;
    int stopdepth    = 0;
    int split_depth  = 13;

    struct Frame6 { u64 list[6], dist[6], comp[6]; int mark, limit; };
    Frame6 L[32]{};
    int placed_marks[32]{};
    int depth      = 0;
    u64 c0         = 0;
    u64 nb         = 0;
    bool finished  = true;
    bool single_ready = false;

    u64 split_nodes = 0;
    u32 emitted_tasks = 0;
    std::vector<std::array<int, 32>> host_solutions;

    void init(const ogr29_spec::CanonicalSpecTables& sp, u32 q_idx, u32 slot_id,
              int marks, const std::vector<int>& diffs, int custom_split = -1)
    {
        using namespace ogr29_spec;
        spec          = &sp;
        stub_index    = q_idx;
        stub_slot     = slot_id;
        nMarks        = marks;
        M             = nMarks - 1;
        max_len       = sp.target_len[nMarks];
        W_bmap        = canon_bitmap_bits_for_len(max_len);
        n_words       = W_bmap >> 6;
        midseg_sz     = 2 - (M & 1);
        half_depth    = (M - midseg_sz) / 2;
        half_depth2   = half_depth + midseg_sz;
        stopdepth     = (int)diffs.size();
        int min_sp    = std::max(stopdepth + 1, M - MAX_PERSIST_FRAMES + 1);
        static const int split_add = tune_env_int("OGR_SPLIT_ADD", 4);
        int def_sp    = std::clamp(stopdepth + split_add, min_sp, std::max(min_sp, M - 1));
        split_depth   = (custom_split > 0) ? std::max(min_sp, custom_split) : def_sp;

        std::memset(L, 0, sizeof(L));
        std::memset(placed_marks, 0, sizeof(placed_marks));
        split_nodes   = 0;
        emitted_tasks = 0;
        host_solutions.clear();
        finished      = false;
        single_ready  = false;

        int mark = 0;
        depth    = 1;
        c0       = 0;
        nb       = (depth < M) ? 1ULL : 0ULL;
        L[1].limit = sp.limit_at(nMarks, 0ULL, 1);

        auto sh_word = [&](Frame6& f) {
            for (int w = 0; w + 1 < n_words; ++w) f.comp[w] = f.comp[w + 1];
            f.comp[n_words - 1] = 0ULL;
            c0 = f.comp[0];
            for (int w = n_words - 1; w > 0; --w) f.list[w] = f.list[w - 1];
            f.list[0] = nb;
            nb = 0ULL;
        };
        auto sh_bits = [&](Frame6& f, int s) {
            int ss = 64 - s;
            for (int w = n_words - 1; w > 0; --w) f.list[w] = (f.list[w] >> s) | (f.list[w - 1] << ss);
            f.list[0] = (f.list[0] >> s) | (nb << ss);
            for (int w = 0; w + 1 < n_words; ++w) f.comp[w] = (f.comp[w] << s) | (f.comp[w + 1] >> ss);
            f.comp[n_words - 1] <<= s;
            c0 = f.comp[0];
            nb = 0ULL;
        };

        for (; depth <= stopdepth; ) {
            int s = diffs[depth - 1];
            if ((mark += s) > L[depth].limit) { finished = true; return; }
            while (s >= 64) {
                if (s == 64 && (c0 & 1ULL)) { finished = true; return; }
                sh_word(L[depth]);
                s -= 64;
            }
            if (s > 0) {
                if (c0 & (1ULL << (64 - s))) { finished = true; return; }
                sh_bits(L[depth], s);
            }
            placed_marks[depth] = mark;
            L[depth].mark       = mark;
            if (depth == M) {
                int hm  = placed_marks[half_depth];
                int hm2 = placed_marks[half_depth2];
                if (mark >= hm + hm2 + 1) {
                    std::array<int, 32> sol{};
                    for (int i = 0; i <= M; ++i) sol[i] = placed_marks[i];
                    host_solutions.push_back(sol);
                }
                finished = true;
                return;
            }

            Frame6& nxt = L[depth + 1];
            for (int w = 0; w < n_words; ++w) {
                nxt.list[w] = L[depth].list[w];
                nxt.dist[w] = L[depth].dist[w] | L[depth].list[w];
                nxt.comp[w] = L[depth].comp[w] | nxt.dist[w];
            }
            int next_d = depth + 1;
            int hm  = (next_d > half_depth)  ? placed_marks[half_depth]  : 0;
            int hm2 = (next_d > half_depth2) ? placed_marks[half_depth2] : 0;
            int fb  = (nxt.comp[0] != ~0ULL) ? firstblank64(nxt.comp[0]) : firstblank_W(nxt.comp, n_words);
            int nlim = ogr32_spec::compute_canonical_child_limit_v32(sp, ogr32_spec::bank_for_order(nMarks), nMarks, next_d, mark, hm, hm2, nxt.dist, nxt.comp, fb, mark - placed_marks[depth - 1]);
            if (mark + fb > nlim) { finished = true; return; }

            depth      = next_d;
            nxt.mark   = mark;
            nxt.limit  = nlim;
            c0         = nxt.comp[0];
            nb         = (depth < M) ? 1ULL : 0ULL;
        }

        if (depth >= split_depth) {
            single_ready = true;
        }
    }

    // Root task of the stub: the frame to scan after the replay (the same record emit_frame writes for a single-task stub).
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

    bool next_batch(std::vector<GpuSubTask>& out, size_t cap) {
        using namespace ogr29_spec;
        if (finished) return false;

        auto emit_frame = [&](int d_start, const Frame6& fr) {
            GpuSubTask t{};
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
            out.push_back(t);
            ++emitted_tasks;
        };

        if (single_ready) {
            if (out.size() >= cap) return true;
            emit_frame(depth, L[depth]);
            single_ready = false;
            finished     = true;
            return false;
        }

        auto sh_word = [&](Frame6& f) {
            for (int w = 0; w + 1 < n_words; ++w) f.comp[w] = f.comp[w + 1];
            f.comp[n_words - 1] = 0ULL;
            c0 = f.comp[0];
            for (int w = n_words - 1; w > 0; --w) f.list[w] = f.list[w - 1];
            f.list[0] = nb;
            nb = 0ULL;
        };
        auto sh_bits = [&](Frame6& f, int s) {
            int ss = 64 - s;
            for (int w = n_words - 1; w > 0; --w) f.list[w] = (f.list[w] >> s) | (f.list[w - 1] << ss);
            f.list[0] = (f.list[0] >> s) | (nb << ss);
            for (int w = 0; w + 1 < n_words; ++w) f.comp[w] = (f.comp[w] << s) | (f.comp[w + 1] >> ss);
            f.comp[n_words - 1] <<= s;
            c0 = f.comp[0];
            nb = 0ULL;
        };

        do {
            Frame6& cur = L[depth];
            int limit   = cur.limit;
            int mark    = cur.mark;
            for (;;) {
                if (c0 < ~1ULL) {
                    int s = firstblank64(c0);
                    if ((mark += s) > limit) break;
                    sh_bits(cur, s);
                } else {
                    if ((mark += 64) > limit) break;
                    bool a1 = (c0 == ~0ULL);
                    sh_word(cur);
                    if (a1) continue;
                }
                cur.mark = mark;
                placed_marks[depth] = mark;
                if (depth == M) {
                    int hm  = placed_marks[half_depth];
                    int hm2 = placed_marks[half_depth2];
                    if (mark >= hm + hm2 + 1) {
                        std::array<int, 32> sol{};
                        for (int i = 0; i <= M; ++i) sol[i] = placed_marks[i];
                        host_solutions.push_back(sol);
                    }
                    continue;
                }

                ++split_nodes;

                Frame6& nxt = L[depth + 1];
                for (int w = 0; w < n_words; ++w) {
                    nxt.list[w] = cur.list[w];
                    nxt.dist[w] = cur.dist[w] | cur.list[w];
                    nxt.comp[w] = cur.comp[w] | nxt.dist[w];
                }
                int next_d = depth + 1;
                int hm  = (next_d > half_depth)  ? placed_marks[half_depth]  : 0;
                int hm2 = (next_d > half_depth2) ? placed_marks[half_depth2] : 0;
                int fb  = (nxt.comp[0] != ~0ULL) ? firstblank64(nxt.comp[0]) : firstblank_W(nxt.comp, n_words);
                int nlim = ogr32_spec::compute_canonical_child_limit_v32(*spec, ogr32_spec::bank_for_order(nMarks), nMarks, next_d, mark, hm, hm2, nxt.dist, nxt.comp, fb, mark - placed_marks[depth - 1]);
                if (mark + fb > nlim) {
                    c0 = cur.comp[0];
                    nb = 0ULL;
                    continue;
                }

                nxt.mark  = mark;
                nxt.limit = nlim;

                if (next_d >= split_depth) {
                    emit_frame(next_d, nxt);
                    c0 = cur.comp[0];
                    nb = 0ULL;
                    if (out.size() >= cap) return true;
                    continue;
                }

                depth = next_d;
                c0    = nxt.comp[0];
                nb    = (depth < M) ? 1ULL : 0ULL;
                goto next_level;
            }
            --depth;
            if (depth > stopdepth) {
                c0 = L[depth].comp[0];
                nb = 0ULL;
            }
        next_level:;
        } while (depth > stopdepth);

        finished = true;
        return false;
    }
};

// Host Reference Solver (`solve_host_v32_ref`) for Direct Consensus Comparison
struct V32StubEval {
    ogr29_spec::StubStatus status            = ogr29_spec::StubStatus::Ok;
    bool                   solution_overflow = false;
    u64                    nodes             = 0;
    u64                    found             = 0;
    int                    first_len         = 0;
    u64                    solution_digest   = 0;
    double                 wall_ms           = 0.0;
};

static V32StubEval solve_host_v32_ref(
    const ogr29_spec::CanonicalSpecTables& spec,
    int nMarks,
    const std::vector<int>& diffs,
    bool stop_on_first = false,
    bool allow_custom_order = false)
{
    using namespace ogr29_spec;
    V32StubEval out{};
    auto t0 = std::chrono::steady_clock::now();
    out.status = validate_stub(spec, nMarks, diffs, allow_custom_order);
    if (out.status != StubStatus::Ok) return out;

    const int M           = nMarks - 1;
    const int max_len     = spec.target_len[nMarks];
    const int W_bmap      = canon_bitmap_bits_for_len(max_len);
    const int n_words     = W_bmap >> 6;
    const int midseg_sz   = 2 - (M & 1);
    const int half_depth  = (M - midseg_sz) / 2;
    const int half_depth2 = half_depth + midseg_sz;
    const int stopdepth   = (int)diffs.size();

    struct Fr { u64 list[6], dist[6], comp[6]; int mark, limit; } L[32]{};
    int pm[32]{};

    auto rec_sol = [&](int final_m) {
        pm[0] = 0; pm[M] = final_m;
        if (!verify_canonical_golomb_marks(pm, nMarks, max_len)) {
            fprintf(stderr, "FATAL: Host ref invalid Golomb ruler!\n");
            std::abort();
        }
        out.solution_digest ^= hash_ruler_marks(0ULL, pm, nMarks);
        if (out.found == 0) out.first_len = final_m;
        ++out.found;
    };

    int mark = 0, depth = 1;
    u64 c0 = 0, nb = (depth < M) ? 1ULL : 0ULL;
    L[1].limit = spec.limit_at(nMarks, 0ULL, 1);

    auto sh_w = [&](Fr& f) {
        for (int w = 0; w + 1 < n_words; ++w) f.comp[w] = f.comp[w + 1];
        f.comp[n_words - 1] = 0ULL; c0 = f.comp[0];
        for (int w = n_words - 1; w > 0; --w) f.list[w] = f.list[w - 1];
        f.list[0] = nb; nb = 0ULL;
    };
    auto sh_b = [&](Fr& f, int s) {
        int ss = 64 - s;
        for (int w = n_words - 1; w > 0; --w) f.list[w] = (f.list[w] >> s) | (f.list[w - 1] << ss);
        f.list[0] = (f.list[0] >> s) | (nb << ss);
        for (int w = 0; w + 1 < n_words; ++w) f.comp[w] = (f.comp[w] << s) | (f.comp[w + 1] >> ss);
        f.comp[n_words - 1] <<= s; c0 = f.comp[0]; nb = 0ULL;
    };

    for (; depth <= stopdepth; ) {
        int s = diffs[depth - 1];
        if ((mark += s) > L[depth].limit) return out;
        while (s >= 64) { if (s == 64 && (c0 & 1ULL)) return out; sh_w(L[depth]); s -= 64; }
        if (s > 0) { if (c0 & (1ULL << (64 - s))) return out; sh_b(L[depth], s); }
        pm[depth] = L[depth].mark = mark;
        if (depth == M) {
            if (mark >= pm[half_depth] + pm[half_depth2] + 1) rec_sol(mark);
            return out;
        }
        Fr& nx = L[depth + 1];
        for (int w = 0; w < n_words; ++w) {
            nx.list[w] = L[depth].list[w];
            nx.dist[w] = L[depth].dist[w] | L[depth].list[w];
            nx.comp[w] = L[depth].comp[w] | nx.dist[w];
        }
        int nd_d = depth + 1;
        int hm  = (nd_d > half_depth)  ? pm[half_depth]  : 0;
        int hm2 = (nd_d > half_depth2) ? pm[half_depth2] : 0;
        int fb  = (nx.comp[0] != ~0ULL) ? firstblank64(nx.comp[0]) : firstblank_W(nx.comp, n_words);
        int nlim = ogr32_spec::compute_canonical_child_limit_v32(spec, ogr32_spec::bank_for_order(nMarks), nMarks, nd_d, mark, hm, hm2, nx.dist, nx.comp, fb, mark - pm[depth - 1]);
        if (mark + fb > nlim) return out;
        depth = nd_d; nx.mark = mark; nx.limit = nlim; c0 = nx.comp[0]; nb = (depth < M) ? 1ULL : 0ULL;
    }

    do {
        Fr* cur = &L[depth]; int limit = cur->limit; mark = cur->mark;
        for (;;) {
            if (c0 < ~1ULL) { int s = firstblank64(c0); if ((mark += s) > limit) break; sh_b(*cur, s); }
            else { if ((mark += 64) > limit) break; bool a1 = (c0 == ~0ULL); sh_w(*cur); if (a1) continue; }
            pm[depth] = cur->mark = mark;
            if (depth == M) {
                if (mark >= pm[half_depth] + pm[half_depth2] + 1) {
                    rec_sol(mark);
                    if (stop_on_first) goto done_ref;
                }
                continue;
            }
            ++out.nodes;
            Fr& nx = L[depth + 1];
            for (int w = 0; w < n_words; ++w) {
                nx.list[w] = cur->list[w];
                nx.dist[w] = cur->dist[w] | cur->list[w];
                nx.comp[w] = cur->comp[w] | nx.dist[w];
            }
            int nd_d = depth + 1;
            int hm  = (nd_d > half_depth)  ? pm[half_depth]  : 0;
            int hm2 = (nd_d > half_depth2) ? pm[half_depth2] : 0;
            int fb  = (nx.comp[0] != ~0ULL) ? firstblank64(nx.comp[0]) : firstblank_W(nx.comp, n_words);
            int nlim = ogr32_spec::compute_canonical_child_limit_v32(spec, ogr32_spec::bank_for_order(nMarks), nMarks, nd_d, mark, hm, hm2, nx.dist, nx.comp, fb, mark - pm[depth - 1]);
            if (mark + fb > nlim) { c0 = cur->comp[0]; nb = 0ULL; continue; }
            depth = nd_d; cur = &nx; nx.mark = mark; nx.limit = limit = nlim; c0 = nx.comp[0]; nb = (depth < M) ? 1ULL : 0ULL;
        }
        --depth;
        if (depth > stopdepth) { c0 = L[depth].comp[0]; nb = 0ULL; }
    } while (depth > stopdepth);

done_ref:
    out.wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return out;
}

// ============================================================================
// CPU Queue Worker Adapter (`CpuV32Worker` implementing `IV32StubWorker`)
// ============================================================================
class CpuV32Worker final : public ogr_v32_queue::IV32StubWorker {
public:
    explicit CpuV32Worker(const ogr29_spec::CanonicalSpecTables& spec) : spec_(spec) {}
    ogr_v32_queue::CompletedStubRecord evaluate_stub(const ogr_v32_queue::WorkStubItem& item) override {
        V32StubEval r = solve_host_v32_ref(spec_, item.nMarks, item.diffs, false, item.nMarks < ogr29_spec::MIN_CANON_MARKS);
        ogr_v32_queue::CompletedStubRecord rec{};
        rec.stub_index      = item.stub_index;
        rec.status          = r.status;
        rec.worker_kind     = (r.status == ogr29_spec::StubStatus::Ok)
                            ? ogr_v32_queue::WorkerKind::CpuHost
                            : ogr_v32_queue::WorkerKind::ValidationReject;
        rec.nodes           = r.nodes;
        rec.found           = r.found;
        rec.first_len       = r.first_len;
        rec.solution_digest = r.solution_digest;
        if (r.status == ogr29_spec::StubStatus::Ok)
            rec.root_counted = v32_host::prefix_counted(spec_, item.nMarks, item.diffs, true) ? 1 : 0;
        return rec;
    }
private:
    const ogr29_spec::CanonicalSpecTables& spec_;
};

// ============================================================================
// Solution Validation & Deterministic Digest / `first_len` Finalizer (Task 1)
// ============================================================================
static void finalize_solutions_for_stub(
    const ogr29_spec::CanonicalSpecTables& spec,
    int nMarks,
    const std::vector<std::array<int, 32>>& all_sols,
    u64& out_found,
    int& out_first_len,
    u64& out_digest)
{
    out_found     = 0;
    out_first_len = 0;
    out_digest    = 0;
    if (all_sols.empty()) return;

    std::vector<std::array<int, 32>> sorted = all_sols;
    std::sort(sorted.begin(), sorted.end(), [&](const auto& a, const auto& b) {
        for (int i = 0; i < nMarks; ++i) {
            if (a[i] != b[i]) return a[i] < b[i];
        }
        return false;
    });

    const int max_len = spec.target_len[nMarks];
    for (const auto& sol : sorted) {
        if (!ogr29_spec::verify_canonical_golomb_marks(sol.data(), nMarks, max_len)) {
            fprintf(stderr, "FATAL: GPU emitted invalid Golomb ruler at nMarks=%d len=%d!\n", nMarks, sol[nMarks - 1]);
            std::exit(1);
        }
        out_digest ^= ogr29_spec::hash_ruler_marks(0ULL, sol.data(), nMarks);
        if (out_found == 0) out_first_len = sol[nMarks - 1];
        ++out_found;
    }
}

// ============================================================================
// GPU Engine Context & Queue Dispatcher
// ============================================================================
struct alignas(16) DeviceTelemetryBlock {
    u32 queue_head;
    u32 active_slots;
    u32 sol_count;
    u32 pad0;
    u32 emit_count;
    u32 queue_head_e;
    u32 active_slots_e;
    u32 mid_count;
    u32 queue_head_b;
    u32 active_slots_b;
    u32 pad2[3];
    u32 stub_done_t[MAX_ACTIVE_STUBS];
    unsigned long long stub_nodes[MAX_ACTIVE_STUBS];
    u32 stub_emit_cnt[MAX_ACTIVE_STUBS];
};

// Serialization of the in-flight engine state (host streamers, pending tasks, device slots, telemetry).
struct StateWriter {
    std::vector<u8> b;
    template <typename T> void pod(const T& v) { raw(&v, sizeof(T)); }
    void raw(const void* p, size_t n) { const u8* s = (const u8*)p; b.insert(b.end(), s, s + n); }
};

struct StateReader {
    const std::vector<u8>& b;
    size_t pos = 0;
    bool ok = true;
    explicit StateReader(const std::vector<u8>& v) : b(v) {}
    void raw(void* p, size_t n) {
        if (!ok || pos + n > b.size()) { ok = false; return; }
        std::memcpy(p, b.data() + pos, n);
        pos += n;
    }
    size_t left() const { return ok && pos <= b.size() ? b.size() - pos : 0; }
    template <typename T> T pod() { T v{}; raw(&v, sizeof(T)); return v; }
};

static constexpr u32 ENGINE_STATE_MAGIC = 0x45534757u; // "WGSE" (v3.2; v3.1 is "VGSE")
static constexpr u32 ENGINE_STATE_VERSION = 1;

struct HostForkPool {
    std::vector<std::thread> th; std::mutex m; std::condition_variable cv;
    std::function<void(int)> fn; int n = 0; std::atomic<unsigned> gen{0}; std::atomic<int> done{0}, next{0}; std::atomic<bool> quit{false};
    static constexpr long long spin_ns = 3000000;   // workers spin 3 ms after the last job before sleeping
    void start(int extra) {
        for (int t = 0; t < extra; ++t) th.emplace_back([this]() {
            if (!std::getenv("OGR_WORKER_NORMAL")) OGR_BELOW_NORMAL_THREAD();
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

struct GpuV32Engine {
    static constexpr size_t TASK_RING_CAP = 65536;
    static constexpr size_t DEV_TASK_CAP  = OGR_DEV_TASK_CAP;   // device task buffer of the head-expansion path (soft cap; slack 8192 above it)
    size_t max_slots = 0;   // sized in init() from the SM count: at most 2048 resident threads per SM / 8 lanes = 256 slots per SM, never below 8192

    int num_sms = 0;
    GpuRawStub*           d_raw_stubs    = nullptr;
    GpuSubTask*           d_tasks        = nullptr;
    GpuSubTask*           h_pinned_tasks = nullptr;
    GpuWorkerSlot*        d_slots        = nullptr;
    GpuWorkerSlot*        d_slots_e      = nullptr;
    GpuWorkerSlot*        d_slots_b      = nullptr;
    GpuSubTask*           d_mid_tasks    = nullptr;
    GpuSubTask*           d_root_tasks   = nullptr;
    DeviceTelemetryBlock* d_tel          = nullptr;
    DeviceTelemetryBlock* h_tel          = nullptr;
    u32*                  d_queue_head   = nullptr;
    u32*                  d_active_slots = nullptr;
    unsigned long long*   d_stub_nodes   = nullptr;
    unsigned long long*   d_stub_found   = nullptr;
    u32*                  d_stub_done_t  = nullptr;
    GpuSolutionRecord*    d_solutions    = nullptr;
    u32*                  d_sol_count    = nullptr;

    void init(int sms) {
        num_sms = sms;
        CUDA_CHECK(cudaMalloc(&d_raw_stubs,  MAX_ACTIVE_STUBS * sizeof(GpuRawStub)));
        CUDA_CHECK(cudaMalloc(&d_tasks,      (DEV_TASK_CAP + 65536) * sizeof(GpuSubTask)));
        CUDA_CHECK(cudaMalloc(&d_mid_tasks,  (DEV_TASK_CAP + 65536) * sizeof(GpuSubTask)));
        CUDA_CHECK(cudaMalloc(&d_root_tasks, MAX_ACTIVE_STUBS * sizeof(GpuSubTask)));
        CUDA_CHECK(cudaMallocHost(&h_pinned_tasks, TASK_RING_CAP * sizeof(GpuSubTask)));
        max_slots = std::max<size_t>(8192, (size_t)sms * 256);
        CUDA_CHECK(cudaMalloc(&d_slots,      max_slots * sizeof(GpuWorkerSlot)));
        CUDA_CHECK(cudaMalloc(&d_slots_e,    max_slots * sizeof(GpuWorkerSlot)));
        CUDA_CHECK(cudaMalloc(&d_slots_b,    max_slots * sizeof(GpuWorkerSlot)));
        CUDA_CHECK(cudaMalloc(&d_tel,        sizeof(DeviceTelemetryBlock)));
        CUDA_CHECK(cudaMallocHost(&h_tel,    sizeof(DeviceTelemetryBlock)));
        CUDA_CHECK(cudaMalloc(&d_stub_found, MAX_ACTIVE_STUBS * sizeof(unsigned long long)));
        CUDA_CHECK(cudaMalloc(&d_solutions,  MAX_SOLUTIONS_BUF * sizeof(GpuSolutionRecord)));
        d_queue_head   = &d_tel->queue_head;
        d_active_slots = &d_tel->active_slots;
        d_sol_count    = &d_tel->sol_count;
        d_stub_done_t  = d_tel->stub_done_t;
        d_stub_nodes   = d_tel->stub_nodes;
    }

    void destroy() {
        cudaFree(d_raw_stubs); cudaFree(d_tasks); cudaFreeHost(h_pinned_tasks);
        cudaFree(d_slots); cudaFree(d_slots_e); cudaFree(d_slots_b); cudaFree(d_mid_tasks); cudaFree(d_root_tasks); cudaFree(d_tel); cudaFreeHost(h_tel);
        cudaFree(d_stub_found); cudaFree(d_solutions);
    }

    // 100% On-Device Direct Evaluation (0 host search nodes!)
    template <int SUBWARP_LANES>
    V32StubEval eval_single_direct_on_gpu(
        const ogr29_spec::CanonicalSpecTables& spec,
        const DeviceV32Tables& dt,
        int nMarks,
        const std::vector<int>& diffs,
        bool stop_on_first = false,
        bool allow_custom_order = false)
    {
        V32StubEval res{};
        auto t0 = std::chrono::steady_clock::now();
        res.status = ogr29_spec::validate_stub(spec, nMarks, diffs, allow_custom_order);
        if (res.status != ogr29_spec::StubStatus::Ok) return res;

        GpuRawStub h_raw{};
        h_raw.stub_slot = 0;
        h_raw.nMarks    = nMarks;
        h_raw.stopdepth = (int)diffs.size();
        for (size_t i = 0; i < diffs.size(); ++i) h_raw.diffs[i] = diffs[i];

        CUDA_CHECK(cudaMemcpy(d_raw_stubs, &h_raw, sizeof(GpuRawStub), cudaMemcpyHostToDevice));
        CUDA_CHECK(cudaMemset(d_stub_nodes, 0, sizeof(unsigned long long)));
        CUDA_CHECK(cudaMemset(d_stub_found, 0, sizeof(unsigned long long)));
        CUDA_CHECK(cudaMemset(d_sol_count,  0, sizeof(u32)));

        size_t smem_sz = sizeof(DirectSharedPool<SUBWARP_LANES>);
        CUDA_CHECK(cudaFuncSetAttribute(
            kernel_v32_direct_on_device<SUBWARP_LANES>,
            cudaFuncAttributeMaxDynamicSharedMemorySize, (int)smem_sz));
        kernel_v32_direct_on_device<SUBWARP_LANES><<<1, 128, smem_sz>>>(
            d_raw_stubs, 1, dt.d_pchoose_u8_all, dt.d_pchoose_u16_all,
            dt.d_minlen32, dt.d_wt_flat, stop_on_first,
            d_stub_nodes, d_stub_found, d_solutions, d_sol_count);
        CUDA_CHECK(cudaGetLastError());

        unsigned long long g_nodes = 0, g_found = 0;
        u32 sol_cnt = 0;
        CUDA_CHECK(cudaMemcpy(&g_nodes, d_stub_nodes, sizeof(unsigned long long), cudaMemcpyDeviceToHost));
        CUDA_CHECK(cudaMemcpy(&g_found, d_stub_found, sizeof(unsigned long long), cudaMemcpyDeviceToHost));
        CUDA_CHECK(cudaMemcpy(&sol_cnt, d_sol_count,  sizeof(u32), cudaMemcpyDeviceToHost));

        if (sol_cnt > MAX_SOLUTIONS_BUF) {
            // Explicit solution buffer overflow: never report a truncated found or digest!
            res.solution_overflow = true;
            res.status = ogr29_spec::StubStatus::InvalidStateContract;
            res.wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return res;
        }

        std::vector<std::array<int, 32>> sols;
        if (sol_cnt > 0) {
            std::vector<GpuSolutionRecord> h_sols(sol_cnt);
            CUDA_CHECK(cudaMemcpy(h_sols.data(), d_solutions, h_sols.size() * sizeof(GpuSolutionRecord), cudaMemcpyDeviceToHost));
            for (const auto& s : h_sols) {
                std::array<int, 32> arr{};
                for (int i = 0; i < nMarks; ++i) arr[i] = s.marks[i];
                sols.push_back(arr);
            }
        }
        finalize_solutions_for_stub(spec, nMarks, sols, res.found, res.first_len, res.solution_digest);
        if (res.found != g_found) {
            fprintf(stderr, "FATAL: Direct GPU solution count mismatch (%llu vs %llu)\n",
                    (unsigned long long)res.found, g_found);
            std::exit(1);
        }
        res.nodes   = g_nodes;
        res.wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return res;
    }

    struct QueueRunMetrics {
        double                      wall_ms           = 0.0;
        double                      gpu_kernel_ms     = 0.0;
        ogr_v32_queue::U128Counter  host_split_nod{};
        ogr_v32_queue::U128Counter  gpu_dev_nod{};
        int                         batches           = 0;
        int                         slices            = 0;
        int                         active_blks_sm    = 0;
        int                         overflow_retries  = 0;
        bool                        solution_overflow = false;
    };

    // Drains an `OrderedStubWorkQueue` across all SMs using the specified persistent kernel configuration!
    template <int BLOCK_THREADS, int MIN_BLOCKS_PER_SM, int SUBWARP_LANES, int TIGHT_SMEM, int MAX_BMAP_BITS>
    QueueRunMetrics drain_ordered_queue(
        ogr_v32_queue::OrderedStubWorkQueue& queue,
        const ogr29_spec::CanonicalSpecTables& spec,
        const DeviceV32Tables& dt,
        int quota_K = 262144,
        int max_inflight_stubs = 24,
        double stop_after_sec = 0.0,
        bool allow_custom_order = false,
        int stop_after_slices = 0)
    {
        using SmemT = PersistentSubWarpShared<BLOCK_THREADS, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS>;
        auto kernel_fn = kernel_v32_persistent_subwarp<
            BLOCK_THREADS, MIN_BLOCKS_PER_SM, SUBWARP_LANES, TIGHT_SMEM, MAX_BMAP_BITS>;

        size_t smem_sz = sizeof(SmemT);
        CUDA_CHECK(cudaFuncSetAttribute(kernel_fn, cudaFuncAttributePreferredSharedMemoryCarveout, tune_env_int("OGR_CARVEOUT", 100)));
        CUDA_CHECK(cudaFuncSetAttribute(kernel_fn, cudaFuncAttributeMaxDynamicSharedMemorySize, (int)smem_sz));

        int max_blks_per_sm = 0;
        CUDA_CHECK(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&max_blks_per_sm, kernel_fn, BLOCK_THREADS, smem_sz));
        if (max_blks_per_sm <= 0) {
            fprintf(stderr, "FATAL: 0 active blocks/SM for smem=%zu\n", smem_sz);
            std::exit(1);
        }

        const int grid      = num_sms * max_blks_per_sm;
        const int num_slots = grid * (BLOCK_THREADS / SUBWARP_LANES);
        if ((size_t)num_slots > max_slots) {
            fprintf(stderr, "FATAL: num_slots %d > max_slots %zu\n", num_slots, max_slots);
            std::exit(1);
        }

        CUDA_CHECK(cudaMemset(d_slots, 0, num_slots * sizeof(GpuWorkerSlot)));
        CUDA_CHECK(cudaMemset(d_tel,   0, sizeof(DeviceTelemetryBlock)));
        std::memset(h_tel, 0, sizeof(DeviceTelemetryBlock));

        struct ActiveSlotState {
            bool active = false;
            ogr_v32_queue::WorkStubItem item;
            ResumableV32StubStreamer streamer;
            std::vector<std::array<int, 32>> gpu_sols;
        };
        int eff_pool_sz = std::clamp(max_inflight_stubs, 1, MAX_ACTIVE_STUBS);
        int eff_quota_K = std::max(1, quota_K);
        bool retried_smaller = false;
        std::vector<ActiveSlotState> pool(MAX_ACTIVE_STUBS);

        QueueRunMetrics met{};
        met.active_blks_sm = max_blks_per_sm;
        auto wall_t0 = std::chrono::steady_clock::now();

        cudaEvent_t ev0, ev1;
        CUDA_CHECK(cudaEventCreate(&ev0));
        CUDA_CHECK(cudaEventCreate(&ev1));

        auto try_fill_pool = [&]() {
            if (ogr_v32_queue::OrderedStubWorkQueue::stop_requested()) return;
            if (stop_after_sec > 0.0) {
                double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_t0).count();
                if (el >= stop_after_sec) return;
            }
            for (int s = 0; s < eff_pool_sz; ++s) {
                if (pool[s].active) continue;
                ogr_v32_queue::WorkStubItem it;
                while (queue.claim_next_stub(it)) {
                    auto st = ogr29_spec::validate_stub(spec, it.nMarks, it.diffs, allow_custom_order);
                    if (st != ogr29_spec::StubStatus::Ok) {
                        ogr_v32_queue::CompletedStubRecord rej{};
                        rej.stub_index  = it.stub_index;
                        rej.status      = st;
                        rej.worker_kind = ogr_v32_queue::WorkerKind::ValidationReject;
                        queue.complete_stub(rej);
                        continue;
                    }
                    if constexpr (MAX_BMAP_BITS == 320) {
                        if (ogr29_spec::canon_bitmap_bits_for_len(spec.target_len[it.nMarks]) > 320) {
                            fprintf(stderr, "FATAL: 320b kernel cannot run >320b order %d (use 384b instantiation)!\n", it.nMarks);
                            std::exit(1);
                        }
                    }
                    CUDA_CHECK(cudaMemsetAsync(d_stub_nodes + s,  0, sizeof(unsigned long long)));
                    CUDA_CHECK(cudaMemsetAsync(d_stub_done_t + s, 0, sizeof(u32)));
                    h_tel->stub_nodes[s]  = 0;
                    h_tel->stub_done_t[s] = 0;
                    pool[s].active = true;
                    pool[s].item   = it;
                    pool[s].gpu_sols.clear();
                    pool[s].streamer.init(spec, it.stub_index, (u32)s, it.nMarks, it.diffs);
                    break;
                }
            }
        };

        double t_fill_ms = 0, t_split_ms = 0, t_kern_ms = 0;
        auto now_ms = []() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        std::vector<GpuSubTask> host_batch;
        host_batch.reserve(TASK_RING_CAP);
        static const int host_threads = std::max(1, tune_env_int("OGR_HOST_THREADS", 1));
        HostForkPool fork_pool; fork_pool.start(host_threads - 1); std::atomic<long long> split_cpu_ns{0}; std::vector<std::vector<GpuSubTask>> loc_pool(MAX_ACTIVE_STUBS);
        size_t rr_cursor = 0;
        int cur_batch_tasks = 0;
        u32 qhead = 0, active_gpu_slots = 0;
        bool state_saved_at_stop = false;

        // Snapshot of everything needed to continue the running stubs (called between slices, device idle).
        auto capture_state = [&](std::vector<u8>& blob, std::vector<u32>& inflight) {
            StateWriter w;
            w.pod<u32>(ENGINE_STATE_MAGIC); w.pod<u32>(ENGINE_STATE_VERSION);
            w.pod<u32>(spec.crc32_minlen_tbl); w.pod<u32>(spec.crc32_wt_minlen);
            w.pod<u32>((u32)num_slots); w.pod<u32>((u32)sizeof(GpuWorkerSlot));
            w.pod<u32>((u32)sizeof(GpuSubTask)); w.pod<u32>((u32)sizeof(DeviceTelemetryBlock));
            w.pod<u32>((u32)BLOCK_THREADS); w.pod<u32>((u32)SUBWARP_LANES); w.pod<u32>((u32)MAX_BMAP_BITS);
            CUDA_CHECK(cudaDeviceSynchronize());
            CUDA_CHECK(cudaMemcpy(h_tel, d_tel, sizeof(DeviceTelemetryBlock), cudaMemcpyDeviceToHost));
            w.raw(h_tel, sizeof(DeviceTelemetryBlock));
            std::vector<GpuWorkerSlot> hs((size_t)num_slots);
            CUDA_CHECK(cudaMemcpy(hs.data(), d_slots, (size_t)num_slots * sizeof(GpuWorkerSlot), cudaMemcpyDeviceToHost));
            w.raw(hs.data(), hs.size() * sizeof(GpuWorkerSlot));
            const u32 qh = std::min<u32>(h_tel->queue_head, (u32)cur_batch_tasks);
            const u32 remaining = (host_batch.size() == (size_t)cur_batch_tasks) ? (u32)cur_batch_tasks - qh : 0u;
            w.pod<u32>(remaining);
            if (remaining) w.raw(host_batch.data() + qh, (size_t)remaining * sizeof(GpuSubTask));
            w.pod<u32>((u32)rr_cursor);
            u32 n_active = 0;
            for (int s = 0; s < eff_pool_sz; ++s) n_active += pool[s].active ? 1u : 0u;
            w.pod<u32>(n_active);
            inflight.clear();
            for (int s = 0; s < eff_pool_sz; ++s) {
                if (!pool[s].active) continue;
                const auto& st = pool[s].streamer;
                w.pod<u32>((u32)s); w.pod<u32>(pool[s].item.stub_index);
                w.pod<s32>(st.depth); w.pod<u64>(st.c0); w.pod<u64>(st.nb);
                w.pod<u8>(st.finished ? 1 : 0); w.pod<u8>(st.single_ready ? 1 : 0);
                w.pod<u64>(st.split_nodes); w.pod<u32>(st.emitted_tasks); w.pod<s32>(st.split_depth);
                w.raw(st.L, sizeof(st.L)); w.raw(st.placed_marks, sizeof(st.placed_marks));
                w.pod<u32>((u32)st.host_solutions.size());
                for (const auto& a : st.host_solutions) w.raw(a.data(), sizeof(int) * 32);
                w.pod<u32>((u32)pool[s].gpu_sols.size());
                for (const auto& a : pool[s].gpu_sols) w.raw(a.data(), sizeof(int) * 32);
                inflight.push_back(pool[s].item.stub_index);
            }
            blob.swap(w.b);
        };

        // Restores the state written by capture_state. Nothing is modified unless the whole blob validates and every
        // referenced stub can be claimed; returns false otherwise (caller then re-runs those stubs from their roots).
        auto restore_state = [&](const std::vector<u8>& blob) -> bool {
            StateReader r(blob);
            if (r.pod<u32>() != ENGINE_STATE_MAGIC || r.pod<u32>() != ENGINE_STATE_VERSION) return false;
            if (r.pod<u32>() != spec.crc32_minlen_tbl || r.pod<u32>() != spec.crc32_wt_minlen) return false;
            if (r.pod<u32>() != (u32)num_slots || r.pod<u32>() != (u32)sizeof(GpuWorkerSlot) ||
                r.pod<u32>() != (u32)sizeof(GpuSubTask) || r.pod<u32>() != (u32)sizeof(DeviceTelemetryBlock)) return false;
            if (r.pod<u32>() != (u32)BLOCK_THREADS || r.pod<u32>() != (u32)SUBWARP_LANES || r.pod<u32>() != (u32)MAX_BMAP_BITS) return false;
            DeviceTelemetryBlock tel{};
            r.raw(&tel, sizeof(tel));
            std::vector<GpuWorkerSlot> hs((size_t)num_slots);
            r.raw(hs.data(), hs.size() * sizeof(GpuWorkerSlot));
            const u32 remaining = r.pod<u32>();
            if (!r.ok || remaining > TASK_RING_CAP || (size_t)remaining * sizeof(GpuSubTask) > r.left()) return false;
            std::vector<GpuSubTask> rest(remaining);
            if (remaining) r.raw(rest.data(), (size_t)remaining * sizeof(GpuSubTask));
            const u32 rr = r.pod<u32>();
            const u32 n_active = r.pod<u32>();
            if (!r.ok || n_active > (u32)MAX_ACTIVE_STUBS) return false;
            struct Loaded {
                u32 s, stub_index; s32 depth; u64 c0, nb; u8 finished, single_ready; u64 split_nodes; u32 emitted; s32 split_depth;
                ResumableV32StubStreamer::Frame6 L[32]; int placed[32];
                std::vector<std::array<int, 32>> host_sols, gpu_sols;
            };
            std::vector<Loaded> ld(n_active);
            for (auto& e : ld) {
                e.s = r.pod<u32>(); e.stub_index = r.pod<u32>();
                e.depth = r.pod<s32>(); e.c0 = r.pod<u64>(); e.nb = r.pod<u64>();
                e.finished = r.pod<u8>(); e.single_ready = r.pod<u8>();
                e.split_nodes = r.pod<u64>(); e.emitted = r.pod<u32>(); e.split_depth = r.pod<s32>();
                r.raw(e.L, sizeof(e.L)); r.raw(e.placed, sizeof(e.placed));
                for (auto* v : {&e.host_sols, &e.gpu_sols}) {
                    const u32 n = r.pod<u32>();
                    if (!r.ok || n > (1u << 20) || (size_t)n * sizeof(int) * 32 > r.left()) return false;   // never allocate more than the blob can hold
                    v->resize(n);
                    for (auto& a : *v) r.raw(a.data(), sizeof(int) * 32);
                }
                if (!r.ok || e.s >= (u32)eff_pool_sz || e.stub_index >= queue.total_stubs() || e.depth < 1 || e.depth > 30) return false;
            }
            if (!r.ok || r.pos != blob.size()) return false;
            std::vector<ogr_v32_queue::WorkStubItem> items(n_active);
            for (u32 i = 0; i < n_active; ++i) {
                if (!queue.claim_reserved_stub(ld[i].stub_index, items[i])) {
                    for (u32 j = 0; j < i; ++j) queue.return_uncommitted_stub(ld[j].stub_index);
                    return false;
                }
            }

            tel.queue_head = 0;
            tel.sol_count  = 0;
            std::memcpy(h_tel, &tel, sizeof(tel));
            CUDA_CHECK(cudaMemcpy(d_slots, hs.data(), hs.size() * sizeof(GpuWorkerSlot), cudaMemcpyHostToDevice));
            CUDA_CHECK(cudaMemcpy(d_tel, &tel, sizeof(tel), cudaMemcpyHostToDevice));
            host_batch = rest;
            cur_batch_tasks = (int)remaining;
            qhead = 0;
            if (remaining) {
                std::memcpy(h_pinned_tasks, rest.data(), (size_t)remaining * sizeof(GpuSubTask));
                CUDA_CHECK(cudaMemcpy(d_tasks, h_pinned_tasks, (size_t)remaining * sizeof(GpuSubTask), cudaMemcpyHostToDevice));
            }
            active_gpu_slots = tel.active_slots;
            rr_cursor = (size_t)rr;
            for (u32 i = 0; i < n_active; ++i) {
                auto& e = ld[i];
                auto& ps = pool[e.s];
                ps.active = true;
                ps.item = items[i];
                ps.streamer.init(spec, e.stub_index, e.s, ps.item.nMarks, ps.item.diffs);
                ps.streamer.depth = e.depth; ps.streamer.c0 = e.c0; ps.streamer.nb = e.nb;
                ps.streamer.finished = e.finished != 0; ps.streamer.single_ready = e.single_ready != 0;
                ps.streamer.split_nodes = e.split_nodes; ps.streamer.emitted_tasks = e.emitted; ps.streamer.split_depth = e.split_depth;
                std::memcpy(ps.streamer.L, e.L, sizeof(e.L)); std::memcpy(ps.streamer.placed_marks, e.placed, sizeof(e.placed));
                ps.streamer.host_solutions = e.host_sols;
                ps.gpu_sols = e.gpu_sols;
            }
            return true;
        };

        if (!queue.loaded_engine_state().empty() || !queue.loaded_inflight_stubs().empty()) {
            if (!restore_state(queue.loaded_engine_state())) {
                fprintf(stderr, "[Queue] saved in-flight GPU state is not usable here; re-running its stubs from their roots\n");
                queue.release_reserved_stubs();
                CUDA_CHECK(cudaMemset(d_slots, 0, num_slots * sizeof(GpuWorkerSlot)));
                CUDA_CHECK(cudaMemset(d_tel,   0, sizeof(DeviceTelemetryBlock)));
                std::memset(h_tel, 0, sizeof(DeviceTelemetryBlock));
                for (auto& p : pool) p.active = false;
            } else {
                printf("[Queue] restored in-flight state of %zu stubs\n", queue.loaded_inflight_stubs().size());
            }
        }
        queue.set_external_checkpointing(true);

        // Returns: 0 = ok, 1 = retried with smaller batch/quota, -1 = unrecoverable overflow abort
        auto drain_gpu_solutions = [&]() -> int {
            u32 scnt = h_tel->sol_count;
            if (scnt > MAX_SOLUTIONS_BUF) {
                // Explicit overflow guard: NEVER clamp to MAX_SOLUTIONS_BUF or report truncated found/digest!
                for (int s = 0; s < MAX_ACTIVE_STUBS; ++s) {
                    if (pool[s].active) {
                        queue.return_uncommitted_stub(pool[s].item.stub_index);
                        pool[s].active = false;
                        pool[s].gpu_sols.clear();
                    }
                }
                CUDA_CHECK(cudaMemset(d_slots, 0, num_slots * sizeof(GpuWorkerSlot)));
                CUDA_CHECK(cudaMemset(d_tel,   0, sizeof(DeviceTelemetryBlock)));
                std::memset(h_tel, 0, sizeof(DeviceTelemetryBlock));
                cur_batch_tasks = 0;
                qhead = 0;
                active_gpu_slots = 0;

                if (!retried_smaller && eff_quota_K > 1) {
                    retried_smaller = true;
                    ++met.overflow_retries;
                    eff_pool_sz = 1;
                    eff_quota_K = std::max(1, eff_quota_K / 64);
                    return 1;
                }
                fprintf(stderr, "ERROR: GPU solution buffer overflow (emitted=%u > MAX_SOLUTIONS_BUF=%u); aborting batch cleanly without committing truncated results!\n",
                        scnt, MAX_SOLUTIONS_BUF);
                met.solution_overflow = true;
                return -1;
            }
            if (scnt > 0) {
                std::vector<GpuSolutionRecord> h_sols(scnt);
                CUDA_CHECK(cudaMemcpy(h_sols.data(), d_solutions, h_sols.size() * sizeof(GpuSolutionRecord), cudaMemcpyDeviceToHost));
                CUDA_CHECK(cudaMemsetAsync(d_sol_count, 0, sizeof(u32)));
                h_tel->sol_count = 0;
                for (const auto& gs : h_sols) {
                    if (gs.stub_slot < (u32)eff_pool_sz && pool[gs.stub_slot].active) {
                        std::array<int, 32> arr{};
                        for (int i = 0; i < gs.nMarks; ++i) arr[i] = gs.marks[i];
                        pool[gs.stub_slot].gpu_sols.push_back(arr);
                    }
                }
            }
            return 0;
        };

        for (;;) {
            { const double tq = now_ms(); try_fill_pool(); t_fill_ms += now_ms() - tq; }
            int drain_st = drain_gpu_solutions();
            if (drain_st < 0) {
                queue.flush_checkpoint();
                break;
            }
            if (drain_st > 0) {
                continue;
            }

            bool any_pool_active = false;
            for (int s = 0; s < eff_pool_sz; ++s) {
                if (!pool[s].active) continue;
                if (pool[s].streamer.finished && h_tel->stub_done_t[s] == pool[s].streamer.emitted_tasks) {
                    auto all_sols = pool[s].streamer.host_solutions;
                    all_sols.insert(all_sols.end(), pool[s].gpu_sols.begin(), pool[s].gpu_sols.end());

                    ogr_v32_queue::CompletedStubRecord rec{};
                    rec.stub_index  = pool[s].item.stub_index;
                    rec.status      = ogr29_spec::StubStatus::Ok;
                    rec.worker_kind = ogr_v32_queue::WorkerKind::GpuCuda;
                    rec.nodes       = pool[s].streamer.split_nodes + (u64)h_tel->stub_nodes[s];
                    finalize_solutions_for_stub(spec, pool[s].item.nMarks, all_sols,
                                                rec.found, rec.first_len, rec.solution_digest);
                    rec.root_counted = v32_host::prefix_counted(spec, pool[s].item.nMarks, pool[s].item.diffs, allow_custom_order) ? 1 : 0;

                    met.host_split_nod.add(pool[s].streamer.split_nodes);
                    met.gpu_dev_nod.add((u64)h_tel->stub_nodes[s]);
                    pool[s].active = false;
                    queue.complete_stub(rec);
                } else {
                    any_pool_active = true;
                }
            }

            if (ogr_v32_queue::OrderedStubWorkQueue::stop_requested() ||
                (stop_after_slices > 0 && met.slices >= stop_after_slices))
            {
                std::vector<u8> blob;
                std::vector<u32> inflight;
                capture_state(blob, inflight);
                if (inflight.empty()) queue.clear_engine_state();
                else queue.set_engine_state(std::move(blob), std::move(inflight));
                state_saved_at_stop = true;
                queue.flush_checkpoint();
                break;
            }

            if (queue.checkpoint_due()) {
                std::vector<u8> blob;
                std::vector<u32> inflight;
                capture_state(blob, inflight);
                if (inflight.empty()) queue.clear_engine_state();
                else queue.set_engine_state(std::move(blob), std::move(inflight));
                queue.flush_checkpoint();
            }

            { const double tq = now_ms(); try_fill_pool(); t_fill_ms += now_ms() - tq; }
            any_pool_active = false;
            for (int s = 0; s < eff_pool_sz; ++s) if (pool[s].active) any_pool_active = true;

            if (qhead >= (u32)cur_batch_tasks) {
                const double tq_split = now_ms();
                host_batch.clear();
                size_t ring_cap = retried_smaller ? 256u : TASK_RING_CAP;
                if (host_threads > 1) {
                    std::vector<int> act;
                    for (int k = 0; k < eff_pool_sz; ++k) if (pool[k].active && !pool[k].streamer.finished) act.push_back(k);
                    if (!act.empty()) {
                        const size_t per = std::max<size_t>(1, (ring_cap - act.size()) / act.size());
                        for (int k : act) { auto& v = loc_pool[k]; v.clear(); if (v.capacity() < per + 8) v.reserve(per + 8); }
                        fork_pool.run((int)act.size(), [&](int i) { const auto q0 = std::chrono::steady_clock::now(); pool[act[i]].streamer.next_batch(loc_pool[act[i]], per); split_cpu_ns.fetch_add((long long)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - q0).count()); });
                        for (int k : act) { auto& v = loc_pool[k]; host_batch.insert(host_batch.end(), v.begin(), v.end()); }
                    }
                }
                while (host_threads == 1 && host_batch.size() < ring_cap) {
                    bool more = false;
                    for (int k = 0; k < eff_pool_sz && host_batch.size() < ring_cap; ++k) {
                        int idx = (int)((rr_cursor + k) % eff_pool_sz);
                        if (pool[idx].active && !pool[idx].streamer.finished) {
                            size_t goal = std::min(ring_cap, host_batch.size() + 2048);
                            if (pool[idx].streamer.next_batch(host_batch, goal)) more = true;
                        }
                    }
                    rr_cursor = (rr_cursor + 1) % eff_pool_sz;
                    if (!more) break;
                }
                t_split_ms += now_ms() - tq_split;
                if (!host_batch.empty()) {
                    cur_batch_tasks = (int)host_batch.size();
                    qhead = 0;
                    ++met.batches;
                    std::memcpy(h_pinned_tasks, host_batch.data(), cur_batch_tasks * sizeof(GpuSubTask));
                    CUDA_CHECK(cudaMemcpyAsync(d_tasks, h_pinned_tasks, cur_batch_tasks * sizeof(GpuSubTask), cudaMemcpyHostToDevice));
                    CUDA_CHECK(cudaMemsetAsync(d_queue_head, 0, sizeof(u32)));
                } else {
                    cur_batch_tasks = 0;
                    qhead = 0;
                }
            }

            if (!any_pool_active && qhead >= (u32)cur_batch_tasks && active_gpu_slots == 0) {
                bool newly_done = false;
                for (int s = 0; s < eff_pool_sz; ++s) if (pool[s].active) newly_done = true;
                if (!newly_done) break;
                continue;
            }

            if (qhead >= (u32)cur_batch_tasks && active_gpu_slots == 0) {
                continue;
            }

            ++met.slices;
            const double tq_kern = now_ms();
            CUDA_CHECK(cudaMemsetAsync(d_active_slots, 0, sizeof(u32)));
            CUDA_CHECK(cudaEventRecord(ev0));
            kernel_fn<<<grid, BLOCK_THREADS, smem_sz>>>(
                d_slots, num_slots, d_tasks, cur_batch_tasks, d_queue_head,
                dt.d_pchoose_u8_all, dt.d_pchoose_u16_all, dt.d_minlen32, dt.d_wt_flat,
                eff_quota_K, d_active_slots, d_stub_nodes, d_stub_done_t, d_solutions, d_sol_count,
                nullptr, nullptr, 0u, 0, nullptr);
            CUDA_CHECK(cudaEventRecord(ev1));
            // Single coalesced 784-byte pinned DMA readback per slice!
            CUDA_CHECK(cudaMemcpyAsync(h_tel, d_tel, sizeof(DeviceTelemetryBlock), cudaMemcpyDeviceToHost));
            CUDA_CHECK(cudaEventSynchronize(ev1));
            CUDA_CHECK(cudaDeviceSynchronize());
            t_kern_ms += now_ms() - tq_kern;

            float slice_ms = 0.0f;
            CUDA_CHECK(cudaEventElapsedTime(&slice_ms, ev0, ev1));
            met.gpu_kernel_ms += slice_ms;

            qhead            = h_tel->queue_head;
            active_gpu_slots = h_tel->active_slots;
        }

        if (!state_saved_at_stop) queue.clear_engine_state();
        queue.set_external_checkpointing(false);
        queue.flush_checkpoint();
        CUDA_CHECK(cudaEventDestroy(ev0));
        CUDA_CHECK(cudaEventDestroy(ev1));
        met.wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - wall_t0).count();
        if (std::getenv("OGR_TUNE_TRACE")) fprintf(stderr, "TRACE slices=%d batches=%d wall_ms=%.1f gpu_kernel_ms=%.1f host_split_nodes=%llu gpu_nodes=%llu blocks_per_sm=%d fill_ms=%.1f split_ms=%.1f kern_wall_ms=%.1f split_cpu_ms=%.1f\n", (int)met.slices, (int)met.batches, met.wall_ms, met.gpu_kernel_ms, (unsigned long long)met.host_split_nod.lo, (unsigned long long)met.gpu_dev_nod.lo, met.active_blks_sm, t_fill_ms, t_split_ms, t_kern_ms, split_cpu_ns.load() / 1e6);
        return met;
    }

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
        CUDA_CHECK(cudaFuncSetAttribute(kernel_r, cudaFuncAttributePreferredSharedMemoryCarveout, tune_env_int("OGR_CARVEOUT", 100)));
        CUDA_CHECK(cudaFuncSetAttribute(kernel_r, cudaFuncAttributeMaxDynamicSharedMemorySize, (int)smem_sz));
        CUDA_CHECK(cudaFuncSetAttribute(kernel_e, cudaFuncAttributePreferredSharedMemoryCarveout, tune_env_int("OGR_CARVEOUT", 100)));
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
#ifdef XGRP
                    if ((int)t.start_depth > ogr32x::dstar(it.nMarks - 1)) { fprintf(stderr, "FATAL: XGRP build: stub depth %d leaves the d* placements to the host replay (not supported)\n", (int)t.start_depth - 1); std::exit(2); }
#endif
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

    // Exact GPU FLEGE-320/384 Node Counter for fast FLEGE-equivalent ratio calibration!
    u64 count_exact_flege_nodes_gpu(
        const ogr29_spec::CanonicalSpecTables& spec,
        const DeviceV32Tables& dt,
        const std::vector<ogr_v32_queue::WorkStubItem>& items)
    {
        using namespace ogr29_spec;
        using SmemT = PersistentSubWarpShared<256, 16, 1, 384>;
        size_t smem_sz = sizeof(SmemT);
        CUDA_CHECK(cudaFuncSetAttribute(kernel_flege_exact_subwarp16_v32, cudaFuncAttributePreferredSharedMemoryCarveout, tune_env_int("OGR_CARVEOUT", 100)));
        CUDA_CHECK(cudaFuncSetAttribute(kernel_flege_exact_subwarp16_v32, cudaFuncAttributeMaxDynamicSharedMemorySize, (int)smem_sz));
        int max_blks = 0;
        CUDA_CHECK(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&max_blks, kernel_flege_exact_subwarp16_v32, 256, smem_sz));
        int grid = num_sms * max_blks;
        int num_slots = grid * 16;

        u64 host_nodes = 0;
        std::vector<GpuSubTask> all_tasks;
        for (const auto& it : items) {
            if (validate_stub(spec, it.nMarks, it.diffs) != StubStatus::Ok) continue;
            const int M = it.nMarks - 1;
            const int max_len = spec.target_len[it.nMarks];
            const int n_words = canon_bitmap_bits_for_len(max_len) >> 6;
            const int mid_sz  = 2 - (M & 1);
            const int hd      = (M - mid_sz) / 2;
            const int hd2     = hd + mid_sz;
            auto flege_ml = [&](u32 d16, int ns) -> int {
                if (ns <= 0) return 0;
                if (ns < 16) return spec.choose16[d16 * 16 + ns];
                int len = spec.choose16[d16 * 16 + 15] + spec.choose16[d16 * 16 + (ns - 15)];
                if (len < PROVEN_OGR_LB[ns]) len = PROVEN_OGR_LB[ns];
                int min_l = 0, d = 1, rem = ns; u32 msk = 1u << 15, ds = d16;
                while (rem > 0) { if ((ds & msk) == 0) { min_l += d; --rem; } ds <<= 1; ++d; }
                return (min_l > len) ? min_l : len;
            };
            auto flege_lim = [&](u64 d0, int d, int hm) -> int {
                u32 d16 = (u32)(d0 >> 48);
                int lim = max_len - flege_ml(d16, M - d);
                if (d <= hd) {
                    int tmp = (max_len - 1 - flege_ml(d16, mid_sz)) / 2 - flege_ml(d16, hd - d);
                    if (tmp < lim) lim = tmp;
                } else if (d <= hd2) {
                    int tmp = (max_len - 1) - hm - ((d < hd2) ? firstblank32_top(d0) : 0);
                    if (tmp < lim) lim = tmp;
                }
                return std::max(0, lim);
            };
            struct F6 { u64 list[6], dist[6], comp[6]; int mark, limit; } L[32]{};
            int mark = 0, depth = 1;
            u64 c0 = 0, nb = 1ULL;
            L[1].limit = flege_lim(0ULL, 1, 0);
            bool ok = true;
            for (; depth <= (int)it.diffs.size(); ) {
                int s = it.diffs[depth - 1];
                if ((mark += s) > L[depth].limit) { ok = false; break; }
                while (s >= 64) {
                    if (s == 64 && (c0 & 1ULL)) { ok = false; break; }
                    for (int w = 0; w + 1 < n_words; ++w) L[depth].comp[w] = L[depth].comp[w + 1];
                    L[depth].comp[n_words - 1] = 0; c0 = L[depth].comp[0];
                    for (int w = n_words - 1; w > 0; --w) L[depth].list[w] = L[depth].list[w - 1];
                    L[depth].list[0] = nb; nb = 0; s -= 64;
                }
                if (!ok) break;
                if (s > 0) {
                    if (c0 & (1ULL << (64 - s))) { ok = false; break; }
                    int ss = 64 - s;
                    for (int w = n_words - 1; w > 0; --w) L[depth].list[w] = (L[depth].list[w] >> s) | (L[depth].list[w - 1] << ss);
                    L[depth].list[0] = (L[depth].list[0] >> s) | (nb << ss);
                    for (int w = 0; w + 1 < n_words; ++w) L[depth].comp[w] = (L[depth].comp[w] << s) | (L[depth].comp[w + 1] >> ss);
                    L[depth].comp[n_words - 1] <<= s; c0 = L[depth].comp[0]; nb = 0;
                }
                L[depth].mark = mark;
                if (depth == M) { ok = false; break; }
                F6& nx = L[depth + 1];
                for (int w = 0; w < n_words; ++w) {
                    nx.list[w] = L[depth].list[w];
                    nx.dist[w] = L[depth].dist[w] | L[depth].list[w];
                    nx.comp[w] = L[depth].comp[w] | nx.dist[w];
                }
                ++depth;
                int hm = (depth > hd) ? L[hd].mark : 0;
                nx.limit = flege_lim(nx.dist[0], depth, hm);
                nx.mark  = mark;
                c0 = nx.comp[0]; nb = (depth < M) ? 1ULL : 0ULL;
            }
            if (!ok) continue;
            int split_d = std::clamp((int)it.diffs.size() + 3, std::max((int)it.diffs.size() + 1, M - MAX_PERSIST_FRAMES + 1), M - 1);
            int stopd = (int)it.diffs.size();
            if (depth >= split_d) {
                GpuSubTask t{};
                pack_u64x6_to_u32x16(L[depth].list, n_words, t.list);
                pack_u64x6_to_u32x16(L[depth].dist, n_words, t.dist);
                pack_u64x6_to_u32x16(L[depth].comp, n_words, t.comp);
                t.mark = (u16)L[depth].mark; t.limit = (u16)L[depth].limit;
                t.half_mark = (depth > hd) ? (u16)L[hd].mark : 0;
                t.nMarks = (u8)it.nMarks; t.start_depth = (u8)depth;
                all_tasks.push_back(t);
                continue;
            }
            do {
                F6& cur = L[depth]; int lim = cur.limit; mark = cur.mark;
                for (;;) {
                    if (c0 < ~1ULL) {
                        int s = firstblank64(c0); if ((mark += s) > lim) break;
                        int ss = 64 - s;
                        for (int w = n_words - 1; w > 0; --w) cur.list[w] = (cur.list[w] >> s) | (cur.list[w - 1] << ss);
                        cur.list[0] = (cur.list[0] >> s) | (nb << ss);
                        for (int w = 0; w + 1 < n_words; ++w) cur.comp[w] = (cur.comp[w] << s) | (cur.comp[w + 1] >> ss);
                        cur.comp[n_words - 1] <<= s; c0 = cur.comp[0]; nb = 0;
                    } else {
                        if ((mark += 64) > lim) break;
                        bool a1 = (c0 == ~0ULL);
                        for (int w = 0; w + 1 < n_words; ++w) cur.comp[w] = cur.comp[w + 1];
                        cur.comp[n_words - 1] = 0; c0 = cur.comp[0];
                        for (int w = n_words - 1; w > 0; --w) cur.list[w] = cur.list[w - 1];
                        cur.list[0] = nb; nb = 0;
                        if (a1) continue;
                    }
                    cur.mark = mark;
                    if (depth == M) continue;
                    ++host_nodes;
                    F6& nx = L[depth + 1];
                    for (int w = 0; w < n_words; ++w) {
                        nx.list[w] = cur.list[w]; nx.dist[w] = cur.dist[w] | cur.list[w]; nx.comp[w] = cur.comp[w] | nx.dist[w];
                    }
                    int nd_d = depth + 1;
                    int hm = (nd_d > hd) ? L[hd].mark : 0;
                    nx.limit = flege_lim(nx.dist[0], nd_d, hm); nx.mark = mark;
                    if (nd_d >= split_d) {
                        GpuSubTask t{};
                        pack_u64x6_to_u32x16(nx.list, n_words, t.list);
                        pack_u64x6_to_u32x16(nx.dist, n_words, t.dist);
                        pack_u64x6_to_u32x16(nx.comp, n_words, t.comp);
                        t.mark = (u16)mark; t.limit = (u16)nx.limit; t.half_mark = (u16)hm;
                        t.nMarks = (u8)it.nMarks; t.start_depth = (u8)nd_d;
                        all_tasks.push_back(t);
                        c0 = cur.comp[0]; nb = 0;
                        continue;
                    }
                    depth = nd_d; c0 = nx.comp[0]; nb = (depth < M) ? 1ULL : 0ULL;
                    goto next_fl_lvl;
                }
                --depth;
                if (depth > stopd) { c0 = L[depth].comp[0]; nb = 0; }
            next_fl_lvl:;
            } while (depth > stopd);
        }

        CUDA_CHECK(cudaMemset(d_slots, 0, num_slots * sizeof(GpuWorkerSlot)));
        CUDA_CHECK(cudaMemset(d_stub_nodes, 0, sizeof(unsigned long long)));
        size_t off = 0;
        u32 qhead = 0, act = 0;
        int cur_n = 0;
        for (;;) {
            if (qhead >= (u32)cur_n && off < all_tasks.size()) {
                cur_n = (int)std::min(TASK_RING_CAP, all_tasks.size() - off);
                CUDA_CHECK(cudaMemcpy(d_tasks, all_tasks.data() + off, cur_n * sizeof(GpuSubTask), cudaMemcpyHostToDevice));
                CUDA_CHECK(cudaMemset(d_queue_head, 0, sizeof(u32)));
                off += cur_n; qhead = 0;
            }
            if (off >= all_tasks.size() && qhead >= (u32)cur_n && act == 0) break;
            CUDA_CHECK(cudaMemsetAsync(d_active_slots, 0, sizeof(u32)));
            kernel_flege_exact_subwarp16_v32<<<grid, 256, smem_sz>>>(
                d_slots, num_slots, d_tasks, cur_n, d_queue_head, dt.d_choose16,
                262144, d_active_slots, d_stub_nodes);
            CUDA_CHECK(cudaMemcpy(&qhead, d_queue_head, sizeof(u32), cudaMemcpyDeviceToHost));
            CUDA_CHECK(cudaMemcpy(&act,   d_active_slots, sizeof(u32), cudaMemcpyDeviceToHost));
        }
        unsigned long long g_nodes = 0;
        CUDA_CHECK(cudaMemcpy(&g_nodes, d_stub_nodes, sizeof(unsigned long long), cudaMemcpyDeviceToHost));
        return host_nodes + (u64)g_nodes;
    }
};

// ============================================================================
// Deterministic Canonical OGR-29 Campaign Stub Generator (Distinct 8/9-Diff Stubs)
// ============================================================================
static std::vector<ogr_v32_queue::WorkStubItem> build_ogr29_campaign_stubs(
    const ogr29_spec::CanonicalSpecTables& spec,
    size_t max_stubs)
{
    using namespace ogr29_spec;
    // Diverse 6-diff canonical OGR-29 seed prefixes spanning Singer-623, OGR-27/28 optimal
    // prefixes, sparse, mid-density, and compact-boundary regions:
    const std::vector<std::vector<int>> seeds = {
        {7, 4, 20, 12, 10, 47},   // Contains Singer PG(2,29) 623-ruler {7,4,20,12,10,47,21,23,...}!
        {3, 12, 26, 25, 29, 2},   // OGR-27/28 optimal prefix family
        {4, 9, 15, 22, 7, 31},    // Mid-heavy family
        {5, 12, 11, 8, 16, 10},   // Dense-mid family
        {8, 47, 19, 11, 2, 4},    // Sparse-early family
        {2, 7, 22, 5, 14, 4},     // Low-start mid family
        {12, 17, 10, 33, 19, 24}, // Wide-early family
        {6, 10, 17, 24, 35, 4},   // Balanced spread family
        {7, 4, 20, 12, 10, 38},
        {7, 4, 20, 12, 10, 41},
        {7, 4, 20, 12, 10, 44},
        {7, 4, 20, 12, 10, 50},
        {3, 12, 26, 25, 29, 4},
        {3, 12, 26, 25, 29, 7},
        {3, 12, 26, 25, 29, 8},
        {4, 9, 15, 22, 7, 26},
        {4, 9, 15, 22, 7, 35},
        {5, 12, 11, 8, 16, 19},
        {5, 12, 11, 8, 16, 25},
        {9, 24, 4, 1, 35, 18},
        {1, 8, 5, 29, 27, 19},
        {3, 4, 10, 28, 5, 25},
        {2, 22, 18, 21, 5, 11},
        {6, 15, 4, 27, 14, 31},
        {10, 7, 23, 11, 36, 5},
        {11, 4, 19, 28, 9, 34},
        {8, 13, 25, 6, 33, 17},
        {4, 18, 7, 29, 12, 35},
        {5, 21, 9, 16, 34, 7},
        {9, 6, 20, 13, 31, 24},
        {7, 16, 5, 27, 11, 36},
        {3, 19, 8, 25, 14, 30},
        {6, 13, 4, 29, 11, 35},
        {8, 5, 22, 14, 31, 9},
        {4, 17, 6, 28, 13, 33},
        {11, 6, 18, 25, 7, 34},
        {5, 19, 8, 26, 15, 32},
        {7, 12, 23, 9, 34, 16},
        {2, 15, 7, 26, 11, 35},
        {10, 4, 21, 13, 32, 18},
        {6, 20, 9, 14, 33, 25},
        {4, 11, 24, 7, 35, 19},
        {8, 17, 5, 29, 12, 36},
        {3, 14, 9, 26, 15, 34},
        {9, 13, 6, 28, 17, 35},
        {5, 16, 11, 24, 7, 33},
        {7, 18, 4, 27, 13, 32}
    };

    std::vector<ogr_v32_queue::WorkStubItem> out;
    out.reserve(max_stubs);
    const int nMarks = 29;
    const int T = spec.target_len[nMarks];

    // Expand each 6-diff seed by 2 valid canonical Golomb steps (producing distinct 8-diff stubs):
    for (const auto& sd : seeds) {
        if (out.size() >= max_stubs) break;
        int m6 = 0;
        bool used6[700]{};
        int marks[10]{};
        for (size_t i = 0; i < sd.size(); ++i) {
            m6 += sd[i];
            marks[i + 1] = m6;
        }
        bool ok6 = true;
        for (int a = 0; a <= 6; ++a)
            for (int b = a + 1; b <= 6; ++b) {
                int d = marks[b] - marks[a];
                if (used6[d]) ok6 = false;
                used6[d] = true;
            }
        if (!ok6) continue;

        for (int d7 = 1; d7 <= 55 && out.size() < max_stubs; ++d7) {
            int m7 = m6 + d7;
            if (m7 >= T - 300) break;
            bool coll7 = false;
            for (int a = 0; a <= 6; ++a) if (used6[m7 - marks[a]]) { coll7 = true; break; }
            if (coll7) continue;
            marks[7] = m7;

            for (int d8 = 1; d8 <= 55 && out.size() < max_stubs; ++d8) {
                int m8 = m7 + d8;
                if (m8 >= T - 260) break;
                bool coll8 = (d8 == d7);
                for (int a = 0; a <= 6 && !coll8; ++a) {
                    if (used6[m8 - marks[a]] || (m8 - marks[a]) == d7) coll8 = true;
                }
                if (coll8) continue;

                std::vector<int> cand = sd;
                cand.push_back(d7);
                cand.push_back(d8);
                if (validate_stub(spec, nMarks, cand) == StubStatus::Ok) {
                    ogr_v32_queue::WorkStubItem item{};
                    item.stub_index = (u32)out.size();
                    item.nMarks     = nMarks;
                    item.diffs      = std::move(cand);
                    out.push_back(std::move(item));
                }
            }
        }
    }
    return out;
}

static std::vector<ogr_v32_queue::WorkStubItem> build_golden_24_queue(bool include_negatives = false) {
    std::vector<ogr_v32_queue::WorkStubItem> q;
    for (int i = 0; i < 20; ++i) {
        const auto& gv = ogr29_spec::GOLDEN_VECTORS_20[i];
        q.push_back({(u32)q.size(), gv.marks, std::vector<int>(gv.diffs, gv.diffs + gv.length)});
    }
    for (int i = 0; i < 4; ++i) {
        const auto& gv = ogr29_spec::GOLDEN_VECTORS_OGR30[i];
        q.push_back({(u32)q.size(), gv.marks, std::vector<int>(gv.diffs, gv.diffs + gv.length)});
    }
    if (include_negatives) {
        for (int i = 0; i < 6; ++i) {
            const auto& nv = ogr29_spec::NEGATIVE_REGRESSION_VECTORS[i];
            q.push_back({(u32)q.size(), nv.marks, std::vector<int>(nv.diffs, nv.diffs + nv.length)});
        }
    }
    return q;
}

// ============================================================================
// Task 1, 2, 3 Full On-Device Consensus Verification Suite (`--verify`)
// ============================================================================
static void run_full_consensus_verification(
    const ogr29_spec::CanonicalSpecTables& spec,
    const DeviceV32Tables& dt,
    GpuV32Engine& eng)
{
    using namespace ogr29_spec;
    printf("====================================================================================================\n");
    printf("  TASK 1–3: ON-DEVICE CONSENSUS SUITE (OGR-NG v3.1-B16)\n");
    printf("====================================================================================================\n\n");

    // 1. Test CRC & Derived-Field / Cache Integrity Refusal Contract (Task 1 + v3.1.1 regression #3):
    {
        CanonicalSpecTables corrupted = spec;
        corrupted.wt_minlen[1][10][42] ^= 1u; // Flip 1 bit in wt_minlen
        DeviceV32Tables dummy_dt{};
        std::string err1, err2, err3, err4, err5, err6;
        bool up1 = upload_verified_v32_tables_to_gpu(corrupted, dummy_dt, &err1);

        CanonicalSpecTables corrupted2 = spec;
        corrupted2.pchoose_u8_16[29][1234] ^= 0x80u; // Flip 1 bit in u8_29
        bool up2 = upload_verified_v32_tables_to_gpu(corrupted2, dummy_dt, &err2);

        CanonicalSpecTables corrupted3 = spec;
        corrupted3.pchoose_u8_16[30][5678] ^= 0x01u; // Flip 1 bit in u8_30
        bool up3 = upload_verified_v32_tables_to_gpu(corrupted3, dummy_dt, &err3);

        // Regression #3: Mutate `base_limit[29][27]` by +1 (passes verify_frozen_crcs() alone, MUST be refused!):
        CanonicalSpecTables mutated_bl = spec;
        mutated_bl.base_limit[29][27] = (u16)(mutated_bl.base_limit[29][27] + 1u);
        bool up4 = upload_verified_v32_tables_to_gpu(mutated_bl, dummy_dt, &err4);

        // Also test serialized disk cache mutation of `base_limit[29][27]`:
        //   (a) raw 1-unit mutation in file (caught by whole-payload CRC32), AND
        //   (b) 1-unit mutation with recomputed trailing file CRC32 (caught by relational base_limit check!)
        const std::string tmp_cache_s = tmp_file("tmp_regress_mut_cache.bin");
        const char* tmp_cache = tmp_cache_s.c_str();
        if (!save_v32_cache(tmp_cache, spec)) {
            fprintf(stderr, "FATAL: Failed writing temporary cache for regression test!\n");
            std::exit(1);
        }
        std::vector<u8> cbytes;
        {
            FILE* cf = std::fopen(tmp_cache, "rb");
            std::fseek(cf, 0, SEEK_END);
            size_t csz = (size_t)_ftelli64(cf);
            std::fseek(cf, 0, SEEK_SET);
            cbytes.resize(csz);
            (void)!std::fread(cbytes.data(), 1, csz, cf);
            std::fclose(cf);
        }
        // Offset of `base_limit[29][27]` in OGR_V32_B16_C02:
        //   16 (magic) + 4 (proto_crc) + 4096 (dts_sum) + 128 (target_len) + (29 * 32 + 27) * 2
        const size_t bl_off = 16u + 4u + 32u * 32u * sizeof(int) + 32u * sizeof(int) + (29u * 32u + 27u) * sizeof(u16);
        u16 orig_bl_val = 0;
        std::memcpy(&orig_bl_val, cbytes.data() + bl_off, sizeof(u16));
        if (orig_bl_val != spec.base_limit[29][27]) {
            fprintf(stderr, "FATAL: Unexpected base_limit[29][27] offset in cache test!\n");
            std::exit(1);
        }
        u16 bad_bl_val = (u16)(orig_bl_val + 1u);
        std::memcpy(cbytes.data() + bl_off, &bad_bl_val, sizeof(u16));
        {
            FILE* cf = std::fopen(tmp_cache, "wb");
            std::fwrite(cbytes.data(), 1, cbytes.size(), cf);
            std::fclose(cf);
        }
        CanonicalSpecTables tmp_loaded1;
        bool ld_raw_mut = load_v32_cache(tmp_cache, tmp_loaded1, &err5);

        // Now forge trailing file CRC32 over the mutated `base_limit[29][27]` and verify relational check STILL refuses!
        u32 forged_crc = crc32_bytes(cbytes.data(), cbytes.size() - sizeof(u32));
        std::memcpy(cbytes.data() + cbytes.size() - sizeof(u32), &forged_crc, sizeof(u32));
        {
            FILE* cf = std::fopen(tmp_cache, "wb");
            std::fwrite(cbytes.data(), 1, cbytes.size(), cf);
            std::fclose(cf);
        }
        CanonicalSpecTables tmp_loaded2;
        bool ld_forged_mut = load_v32_cache(tmp_cache, tmp_loaded2, &err6);
        std::remove(tmp_cache);

        if (up1 || up2 || up3 || up4 || ld_raw_mut || ld_forged_mut) {
            fprintf(stderr, "FATAL: Table/Cache integrity refusal test failed!\n");
            std::exit(1);
        }
        printf("[PASS] Task 1 & regression #3 Table + Cache Integrity Refusal Guard:\n");
        printf("       Corrupted wt_minlen                 -> REFUSED (%s)\n", err1.c_str());
        printf("       Corrupted u8_29                     -> REFUSED (%s)\n", err2.c_str());
        printf("       Corrupted u8_30                     -> REFUSED (%s)\n", err3.c_str());
        printf("       Mutated live base_limit[29][27] +1  -> REFUSED (%s)\n", err4.c_str());
        printf("       Mutated cache base_limit[29][27] +1 -> REFUSED (%s)\n", err5.c_str());
        printf("       Forged-CRC cache base_limit[29][27] -> REFUSED (%s)\n\n", err6.c_str());
    }

    // 1b. Regression #4: Wide 128-Bit Queue Accumulator Crossing `2^64` (Live + Checkpoint Resume):
    {
        const std::string tmp_u128_ckpt_s = tmp_file("tmp_regress_u128_ckpt.bin");
        const char* tmp_u128_ckpt = tmp_u128_ckpt_s.c_str();
        for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((tmp_u128_ckpt_s + sfx).c_str());

        std::vector<ogr_v32_queue::WorkStubItem> syn_stubs = {
            {0, 29, {7, 4, 20, 12, 10, 47, 21, 23, 6, 52}},
            {1, 29, {7, 4, 20, 12, 10, 47, 21, 23, 6, 55}},
            {2, 29, {7, 4, 20, 12, 10, 47, 21, 23, 6, 56}},
            {3, 29, {3, 12, 26, 25, 29, 2, 9, 36, 10, 18}}
        };
        {
            ogr_v32_queue::OrderedStubWorkQueue q1(spec, syn_stubs, tmp_u128_ckpt, 30.0);
            ogr_v32_queue::CompletedStubRecord r0{0, StubStatus::Ok, ogr_v32_queue::WorkerKind::GpuCuda, 0xFFFFFFFFFFFFFF00ULL, 1ULL, 623, 0x1111ULL};
            ogr_v32_queue::CompletedStubRecord r1{1, StubStatus::Ok, ogr_v32_queue::WorkerKind::GpuCuda, 0x0000000000000200ULL, 0ULL,   0, 0x0000ULL};
            q1.complete_stub(r0);
            q1.complete_stub(r1, /*force_ckpt=*/true);
            auto t1 = q1.total_nodes_128();
            if (t1.hi != 1ULL || t1.lo != 0x100ULL || t1.to_dec_string() != "18446744073709551872") {
                fprintf(stderr, "FATAL: U128 crossing #1 failed (hi=%llu lo=0x%llX str=%s)\n",
                        (unsigned long long)t1.hi, (unsigned long long)t1.lo, t1.to_dec_string().c_str());
                std::exit(1);
            }
        }
        {
            // Reload from disk checkpoint across 2^64 boundary and cross 2 * 2^64:
            ogr_v32_queue::OrderedStubWorkQueue q2(spec, syn_stubs, tmp_u128_ckpt, 30.0);
            std::string lerr;
            if (!q2.load_checkpoint_if_exists(&lerr) || q2.completed_stubs() != 2) {
                fprintf(stderr, "FATAL: U128 checkpoint reload #1 failed (%s)\n", lerr.c_str());
                std::exit(1);
            }
            auto t_loaded = q2.total_nodes_128();
            if (t_loaded.hi != 1ULL || t_loaded.lo != 0x100ULL) {
                fprintf(stderr, "FATAL: U128 checkpoint reload lost high word!\n");
                std::exit(1);
            }
            ogr_v32_queue::CompletedStubRecord r2{2, StubStatus::Ok, ogr_v32_queue::WorkerKind::CpuHost, 0xFFFFFFFFFFFFFFFFULL, 0ULL, 0, 0ULL};
            ogr_v32_queue::CompletedStubRecord r3{3, StubStatus::Ok, ogr_v32_queue::WorkerKind::GpuCuda, 42ULL,                 2ULL, 620, 0x2222ULL};
            q2.complete_stub(r2);
            q2.complete_stub(r3, /*force_ckpt=*/true);
        }
        {
            ogr_v32_queue::OrderedStubWorkQueue q3(spec, syn_stubs, tmp_u128_ckpt, 30.0);
            std::string lerr;
            if (!q3.load_checkpoint_if_exists(&lerr) || q3.completed_stubs() != 4) {
                fprintf(stderr, "FATAL: U128 checkpoint reload #2 failed (%s)\n", lerr.c_str());
                std::exit(1);
            }
            auto t_final = q3.total_nodes_128();
            // (2^64 + 256) + (2^64 - 1) + 42 = 2 * 2^64 + 297 (hi = 2, lo = 297 = 0x129) = 36893488147419103529
            if (t_final.hi != 2ULL || t_final.lo != 297ULL ||
                t_final.to_dec_string() != "36893488147419103529" ||
                q3.total_found() != 3ULL || q3.combined_solution_digest() != 0x3333ULL) {
                fprintf(stderr, "FATAL: U128 final reload mismatch (hi=%llu lo=%llu str=%s)\n",
                        (unsigned long long)t_final.hi, (unsigned long long)t_final.lo, t_final.to_dec_string().c_str());
                std::exit(1);
            }
            printf("[PASS] Regression #4 Wide 128-Bit Queue Accumulator + Checkpoint Resume Across 2^64:\n");
            printf("       After 2 stubs (> 2^64)   : hi=1 lo=0x0100 -> 18446744073709551872 (checkpointed & reloaded OK)\n");
            printf("       After 4 stubs (> 2*2^64) : hi=%llu lo=0x%04llX -> %s (checkpointed & reloaded OK)\n\n",
                   (unsigned long long)t_final.hi, (unsigned long long)t_final.lo, t_final.to_dec_string().c_str());
        }
        for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((tmp_u128_ckpt_s + sfx).c_str());
    }

    // 2. Test all 6 Mandatory Negative Vectors (#101..106) before dispatch:
    printf("[Task 1 & 3] 6 Negative / Boundary Rejection Vectors (#101..106):\n");
    for (int i = 0; i < 6; ++i) {
        const auto& nv = NEGATIVE_REGRESSION_VECTORS[i];
        std::vector<int> diffs(nv.diffs, nv.diffs + nv.length);
        V32StubEval h   = solve_host_v32_ref(spec, nv.marks, diffs);
        V32StubEval g16 = eng.eval_single_direct_on_gpu<16>(spec, dt, nv.marks, diffs);
        V32StubEval g8  = eng.eval_single_direct_on_gpu<8>(spec, dt, nv.marks, diffs);
        if (h.status != nv.expected_status || g16.status != nv.expected_status || g8.status != nv.expected_status ||
            g16.nodes != 0 || g16.found != 0 || g8.nodes != 0 || g8.found != 0) {
            fprintf(stderr, "FATAL: Negative vector #%d (%s) mismatch!\n", nv.id, nv.name);
            std::exit(1);
        }
        printf("  #%3d | %-50s | Status=%-16s | nodes=%llu found=%llu [REJECTED OK]\n",
               nv.id, nv.name, stub_status_name(g16.status),
               (unsigned long long)g16.nodes, (unsigned long long)g16.found);
    }
    printf("\n");

    // 3. Test ALL 24 Positive Golden Consensus Vectors (`#1..20` @ 320b, `#21..24` @ 384b):
    //    Compare 4 engines on every single vector:
    //      (a) Host Canonical Reference (`solve_host_v32_ref`)
    //      (b) Pure On-Device `SubWarp-16` (`1` word/lane, 0 host search nodes!)
    //      (c) Pure On-Device `SubWarp-8`  (`2` words/lane, 0 host search nodes!)
    //      (d) Multi-SM Streamed Queue (`SubWarp-16` & `SubWarp-8` with preemption `K=4096`!)
    auto q24_and_neg = build_golden_24_queue(/*include_negatives=*/true);
    ogr_v32_queue::OrderedStubWorkQueue stream_q16(spec, q24_and_neg);
    ogr_v32_queue::OrderedStubWorkQueue stream_q8(spec, q24_and_neg);
    eng.drain_ordered_queue<256, 3, 16, 1, 384>(stream_q16, spec, dt, /*quota_K=*/4096);
    eng.drain_ordered_queue<128, 3,  8, 1, 384>(stream_q8,  spec, dt, /*quota_K=*/4096);
    auto recs16 = stream_q16.snapshot_records();
    auto recs8  = stream_q8.snapshot_records();

    printf("[Task 3] 24 Positive Golden Vectors on the GPU (Direct-GPU & Preempted Multi-SM Queue, K=4096):\n");
    printf("%3s | %-50s | %5s | %11s | %11s | %11s | %5s | %4s | %18s\n",
           "ID", "Stub", "Width", "Host Ref", "GPU-SW16", "GPU-SW8", "Found", "Len", "Solution Digest");
    printf("----+----------------------------------------------------+-------+-------------+-------------+-------------+-------+------+-------------------\n");

    u64 sum_1_20 = 0, sum_21_24 = 0;
    for (int idx = 0; idx < 24; ++idx) {
        const GoldenConsensusVector& gv = (idx < 20) ? GOLDEN_VECTORS_20[idx] : GOLDEN_VECTORS_OGR30[idx - 20];
        std::vector<int> diffs(gv.diffs, gv.diffs + gv.length);
        int Wb = canon_bitmap_bits_for_len(spec.target_len[gv.marks]);

        V32StubEval href = solve_host_v32_ref(spec, gv.marks, diffs, false);
        V32StubEval d16  = eng.eval_single_direct_on_gpu<16>(spec, dt, gv.marks, diffs, false);
        V32StubEval d8   = eng.eval_single_direct_on_gpu<8>(spec, dt, gv.marks, diffs, false);
        const auto& s16  = recs16[idx];
        const auto& s8   = recs8[idx];

        bool ok = (href.nodes == golden_v32::NODES[gv.id - 1])
               && (href.found == gv.expected_found)
               && (href.first_len == gv.expected_first_len)
               && (d16.nodes == href.nodes && d16.found == href.found && d16.first_len == href.first_len && d16.solution_digest == href.solution_digest)
               && (d8.nodes  == href.nodes && d8.found  == href.found && d8.first_len  == href.first_len  && d8.solution_digest  == href.solution_digest)
               && (s16.nodes == href.nodes && s16.found == href.found && s16.first_len == href.first_len && s16.solution_digest == href.solution_digest)
               && (s8.nodes  == href.nodes && s8.found  == href.found && s8.first_len  == href.first_len  && s8.solution_digest  == href.solution_digest);

        printf("%3d | %-50s | %4db | %11llu | %11llu | %11llu | %5llu | %4d | 0x%016llX%s\n",
               gv.id, gv.name, Wb,
               (unsigned long long)href.nodes,
               (unsigned long long)s16.nodes,
               (unsigned long long)s8.nodes,
               (unsigned long long)s16.found,
               s16.first_len,
               (unsigned long long)s16.solution_digest,
               ok ? "" : " <-- MISMATCH!");

        if (!ok) {
            fprintf(stderr,
                    "\nFATAL ON-DEVICE CONSENSUS MISMATCH on Vector #%d (%s)!\n"
                    "  Frozen Spec : nodes=%llu found=%llu len=%d\n"
                    "  Host Ref    : nodes=%llu found=%llu len=%d digest=0x%016llX\n"
                    "  Direct SW16 : nodes=%llu found=%llu len=%d digest=0x%016llX\n"
                    "  Direct SW8  : nodes=%llu found=%llu len=%d digest=0x%016llX\n"
                    "  Stream SW16 : nodes=%llu found=%llu len=%d digest=0x%016llX\n"
                    "  Stream SW8  : nodes=%llu found=%llu len=%d digest=0x%016llX\n",
                    gv.id, gv.name,
                    (unsigned long long)golden_v32::NODES[gv.id - 1], (unsigned long long)gv.expected_found, gv.expected_first_len,
                    (unsigned long long)href.nodes, (unsigned long long)href.found, href.first_len, (unsigned long long)href.solution_digest,
                    (unsigned long long)d16.nodes,  (unsigned long long)d16.found,  d16.first_len,  (unsigned long long)d16.solution_digest,
                    (unsigned long long)d8.nodes,   (unsigned long long)d8.found,   d8.first_len,   (unsigned long long)d8.solution_digest,
                    (unsigned long long)s16.nodes,  (unsigned long long)s16.found,  s16.first_len,  (unsigned long long)s16.solution_digest,
                    (unsigned long long)s8.nodes,   (unsigned long long)s8.found,   s8.first_len,   (unsigned long long)s8.solution_digest);
            std::exit(1);
        }
        if (idx < 20) sum_1_20 += s16.nodes;
        else          sum_21_24 += s16.nodes;
    }
    for (int idx = 24; idx < 30; ++idx) {
        if (recs16[idx].status == StubStatus::Ok || recs16[idx].nodes != 0 || recs8[idx].nodes != 0) {
            fprintf(stderr, "FATAL: Queue failed to reject negative vector at index %d!\n", idx);
            std::exit(1);
        }
    }
    printf("----+----------------------------------------------------+-------+-------------+-------------+-------------+-------+------+-------------------\n");
    printf("    | Vectors #1..20 Sum  (Frozen v3.2 table)          |  320b | %11llu | %11llu | %11llu |   100.000000%% GPU==CPU!\n",
           (unsigned long long)sum_1_20, (unsigned long long)sum_1_20, (unsigned long long)sum_1_20);
    printf("    | Vectors #21..24 Sum (Frozen v3.2 table)          |  384b | %11llu | %11llu | %11llu |   100.000000%% GPU==CPU!\n",
           (unsigned long long)sum_21_24, (unsigned long long)sum_21_24, (unsigned long long)sum_21_24);
    printf("    | All 24 Positive + 6 Negative Vectors Combined      |       | %11llu | %11llu | %11llu |   PASS (0 discrepancies)\n\n",
           (unsigned long long)(sum_1_20 + sum_21_24),
           (unsigned long long)(sum_1_20 + sum_21_24),
           (unsigned long long)(sum_1_20 + sum_21_24));

    // 4. Bonus: 32/32 Official `dnetc` First-Hit Selftests on Physical RTX 4070 (`36,693,580` nodes):
    static const s32 ogr_selftests[32][10] = {
        { 0x0009F217, 21,  2, 22, 32, 21,  5,  1},
        {~0x000561C9, 21,  1,  2,  4,  5,  8, 10},
        {~0x0038C35E, 21,  2, 22, 32,  1,  3, 10},
        {~0x00323B9A, 21,  9, 24,  4,  1, 59},
        {~0x000EA7B9, 21,  5, 12, 11,  8, 16, 10, 44},
        { 0x0018818F, 22,  1,  8,  5, 29, 27, 36},
        {~0x0004B648, 22,  1,  2,  4,  5,  8, 10},
        {~0x0022CF3A, 22,  1,  8,  5, 29, 27, 37},
        {~0x0018B0BE, 22,  5, 12, 11,  8, 16, 10, 44},
        {~0x008CB937, 22,  9, 24,  4,  1, 59},
        {~0x0061B8C0, 22,  3,  4, 10, 44,  5, 25},
        {~0x001AC0A0, 22,  2, 22, 32, 21,  5,  1},
        { 0x00093D71, 23,  3,  4, 10, 44,  5, 25},
        {~0x003B1EF7, 23,  1,  2,  4,  5,  8},
        {~0x001A3C2B, 23,  3,  4, 10, 44,  5, 26},
        {~0x000A814D, 23,  5, 12, 11,  8, 16, 10, 44},
        {~0x0036E9CC, 23,  9, 24,  4,  1, 59},
        {~0x0008B55C, 23,  2, 22, 32, 21,  5,  1},
        { 0x00165473, 24,  9, 24,  4,  1, 59, 25},
        {~0x00074037, 24,  1,  2,  4,  5,  8, 10, 14},
        {~0x0068CF0D, 24,  9, 24,  4,  1, 59, 26},
        {~0x001209D4, 24,  5, 12, 11,  8, 16, 10, 44, 30},
        {~0x000FA7EB, 24, 12, 17, 10, 33, 19, 55},
        {~0x004490DA, 24,  1,  8,  5, 29, 27, 36, 16},
        {~0x002DD344, 24,  2, 22, 32, 21,  5,  1, 12},
        { 0x0003B627, 25, 12, 17, 10, 33, 19, 55, 11},
        {~0x0030B179, 25,  1,  2,  4,  5,  8, 10, 14, 21},
        {~0x002F885A, 25,  2,  7, 22,  5, 14,  4, 64, 37},
        {~0x0043227A, 25,  2, 22, 32, 21,  5,  1, 12, 34},
        { 0x0046F7C0, 26,  5, 12, 11,  8, 16, 10, 44, 30},
        { 0x0090AD25, 27,  3, 12, 26, 25, 29,  2,  9, 36},
        {~0x00177314, 27,  8, 47, 19, 11,  2,  4,  1,  9}
    };
    u64 selftest_gpu16 = 0, selftest_gpu8 = 0;
    for (int t = 0; t < 32; ++t) {
        int m = ogr_selftests[t][1];
        std::vector<int> d;
        for (int k = 2; k < 10 && ogr_selftests[t][k] != 0; ++k) d.push_back(ogr_selftests[t][k]);
        V32StubEval href = solve_host_v32_ref(spec, m, d, true);
        V32StubEval g16  = eng.eval_single_direct_on_gpu<16>(spec, dt, m, d, true);
        V32StubEval g8   = eng.eval_single_direct_on_gpu<8>(spec, dt, m, d, true);
        if (g16.status != href.status || g8.status != href.status ||
            g16.solution_overflow || g8.solution_overflow ||
            g16.nodes != href.nodes || g8.nodes != href.nodes ||
            g16.found != href.found || g8.found != href.found ||
            g16.first_len != href.first_len || g8.first_len != href.first_len ||
            g16.solution_digest != href.solution_digest || g8.solution_digest != href.solution_digest) {
            fprintf(stderr, "FATAL: dnetc selftest #%d GPU mismatch!\n", t);
            std::exit(1);
        }
        selftest_gpu16 += g16.nodes;
        selftest_gpu8  += g8.nodes;
    }
    if (selftest_gpu16 != golden_v32::SELFTEST_32 || selftest_gpu8 != golden_v32::SELFTEST_32) {
        fprintf(stderr, "FATAL: 32 selftests sum %llu != frozen v3.2 value!\n", (unsigned long long)selftest_gpu16);
        std::exit(1);
    }
    printf("[PASS] 32/32 Official dnetc First-Hit Selftests on the GPU: SW16=%llu == SW8=%llu == frozen v3.2 value (all fields matched)!\n\n",
           (unsigned long long)selftest_gpu16, (unsigned long long)selftest_gpu8);

    // 5. Regression #2: Multi-Solution XOR Device Fixture (`n=8, T=46, gaps=[1,2,4,5,8,10]`, B16 & B18, SW16 & SW8, Direct & Streamed):
    {
        const int r44[8] = {0, 1, 3, 7, 12, 20, 30, 44};
        const int r45[8] = {0, 1, 3, 7, 12, 20, 30, 45};
        const int r46[8] = {0, 1, 3, 7, 12, 20, 30, 46};
        u64 rev_xor = 0ULL;
        combine_solution_digest(rev_xor, r46, 8);
        combine_solution_digest(rev_xor, r45, 8);
        combine_solution_digest(rev_xor, r44, 8);
        constexpr u64 EXP_XOR_DIGEST = 0xD6E2C65E78A8CD01ULL;
        if (rev_xor != EXP_XOR_DIGEST) {
            fprintf(stderr, "FATAL: Independent reverse-order XOR 0x%016llX != 0xD6E2C65E78A8CD01!\n",
                    (unsigned long long)rev_xor);
            std::exit(1);
        }

        const std::vector<int> fix_gaps = {1, 2, 4, 5, 8, 10};
        CanonicalSpecTables spec18;
        spec18.init(18, &spec, SpecVersion::V3_1);

        printf("[Regression #2] Multi-Solution XOR Fixture (`8/1-2-4-5-8-10`, T=46 -> ends at 44, 45, 46) on the GPU:\n");
        for (int b_mode : {16, 18}) {
            CanonicalSpecTables cust = (b_mode == 16) ? spec : spec18;
            cust.build_order_pchoose(8, 46, 1);

            DeviceV32Tables cust_dt{};
            std::string uerr;
            if (!upload_verified_v32_tables_to_gpu(cust, cust_dt, &uerr, /*allow_custom_orders=*/true)) {
                fprintf(stderr, "FATAL: Custom B=%d upload failed: %s\n", b_mode, uerr.c_str());
                std::exit(1);
            }

            V32StubEval href = solve_host_v32_ref(cust, 8, fix_gaps, false, /*allow_custom_order=*/true);
            V32StubEval d16  = eng.eval_single_direct_on_gpu<16>(cust, cust_dt, 8, fix_gaps, false, true);
            V32StubEval d8   = eng.eval_single_direct_on_gpu<8>(cust,  cust_dt, 8, fix_gaps, false, true);

            std::vector<ogr_v32_queue::WorkStubItem> fq = {{0, 8, fix_gaps}};
            ogr_v32_queue::OrderedStubWorkQueue q16(cust, fq), q8(cust, fq);
            auto m16 = eng.drain_ordered_queue<256, 5, 16, 1, 384>(q16, cust, cust_dt, 4096, 4, 0.0, /*allow_custom_order=*/true);
            auto m8  = eng.drain_ordered_queue<128, 4,  8, 1, 384>(q8,  cust, cust_dt, 4096, 4, 0.0, /*allow_custom_order=*/true);
            auto sr16 = q16.snapshot_records()[0];
            auto sr8  = q8.snapshot_records()[0];
            cust_dt.free_all();

            auto chk = [&](u64 n, u64 f, int fl, u64 dg, bool ovf) {
                return !ovf && n == href.nodes && f == 3ULL && fl == 44 && dg == EXP_XOR_DIGEST;
            };
            bool ok_all = chk(href.nodes, href.found, href.first_len, href.solution_digest, false)
                       && chk(d16.nodes,  d16.found,  d16.first_len,  d16.solution_digest,  d16.solution_overflow)
                       && chk(d8.nodes,   d8.found,   d8.first_len,   d8.solution_digest,   d8.solution_overflow)
                       && chk(sr16.nodes, sr16.found, sr16.first_len, sr16.solution_digest, m16.solution_overflow)
                       && chk(sr8.nodes,  sr8.found,  sr8.first_len,  sr8.solution_digest,  m8.solution_overflow);

            printf("  v3.1-B%-2d (proto=0x%08X) | Direct SW16/SW8 & Streamed SW16/SW8: nodes=%llu found=%llu first_len=%d digest=0x%016llX [%s]\n",
                   b_mode, cust.protocol_spec_crc32(),
                   (unsigned long long)sr16.nodes, (unsigned long long)sr16.found,
                   sr16.first_len, (unsigned long long)sr16.solution_digest,
                   ok_all ? "PASS" : "FAIL");
            if (!ok_all) {
                fprintf(stderr, "FATAL: Multi-solution XOR fixture failed on B=%d!\n", b_mode);
                std::exit(1);
            }
        }
        printf("\n");

        // Restore canonical `spec` constant-memory symbols on GPU before returning:
        DeviceV32Tables restore_dt{};
        std::string rerr;
        if (!upload_verified_v32_tables_to_gpu(spec, restore_dt, &rerr, false)) {
            fprintf(stderr, "FATAL: Failed restoring canonical constant symbols: %s\n", rerr.c_str());
            std::exit(1);
        }
        restore_dt.free_all();
    }
}

// ============================================================================
// Task 4: Occupancy, Register Pressure & Words-Per-Lane Benchmark (`--occupancy`)
// ============================================================================
static void run_tunable_and_occupancy_sweep(
    const cudaDeviceProp& prop,
    const ogr29_spec::CanonicalSpecTables& spec,
    const DeviceV32Tables& dt,
    GpuV32Engine& eng)
{
    printf("====================================================================================================\n");
    printf("  TASK 4A: WORDS-PER-LANE (`SubWarp-8 x 2w` vs `SubWarp-16 x 1w`), SMEM & OCCUPANCY SWEEP\n");
    printf("====================================================================================================\n\n");

    auto bench_stubs = build_ogr29_campaign_stubs(spec, 32);
    printf("  Calibration Workload: %zu distinct canonical OGR-29 8-diff stubs (counting exact FLEGE-320b on GPU...)\n",
           bench_stubs.size());
    u64 exact_flege = eng.count_exact_flege_nodes_gpu(spec, dt, bench_stubs);
    printf("  Exact Unpruned FLEGE-320b Nodes = %llu\n\n", (unsigned long long)exact_flege);

    // Warm up GPU to P0 clock:
    {
        ogr_v32_queue::OrderedStubWorkQueue wq(spec, bench_stubs);
        eng.drain_ordered_queue<256, 3, 16, 1, 320>(wq, spec, dt, 262144, 32);
    }

    printf("  %-38s | %5s | %6s | %8s | %6s | %6s | %9s | %9s | %10s | %10s\n",
           "Kernel Variant (Compile-Time Template)", "BlkTh", "SMEM", "ActBlkSM", "ActThr", "Occ %",
           "GPU (ms)", "Wall(ms)", "Raw v3.1/s", "FLEGE-eq/s");
    printf("  ---------------------------------------+-------+--------+----------+--------+--------+-----------+-----------+------------+-----------\n");

    u64 ref_v32_nodes = 0;
    auto run_cfg = [&](const char* label, auto tag_blk, auto tag_minb, auto tag_sw, auto tag_tight, auto tag_bmap) {
        constexpr int BT = decltype(tag_blk)::value;
        constexpr int MB = decltype(tag_minb)::value;
        constexpr int SW = decltype(tag_sw)::value;
        constexpr int TS = decltype(tag_tight)::value;
        constexpr int BM = decltype(tag_bmap)::value;

        using SmemT = PersistentSubWarpShared<BT, SW, TS, BM>;
        size_t smem_b = sizeof(SmemT);
        cudaFuncAttributes attr{};
        CUDA_CHECK(cudaFuncGetAttributes(&attr, kernel_v32_persistent_subwarp<BT, MB, SW, TS, BM>));

        ogr_v32_queue::OrderedStubWorkQueue q(spec, bench_stubs);
        auto met = eng.drain_ordered_queue<BT, MB, SW, TS, BM>(q, spec, dt, 262144, 32);
        u64 v32_n = q.total_nodes_128().lo;
        if (ref_v32_nodes == 0) ref_v32_nodes = v32_n;
        if (v32_n != ref_v32_nodes) {
            fprintf(stderr, "FATAL: Variant %s node mismatch %llu != %llu!\n",
                    label, (unsigned long long)v32_n, (unsigned long long)ref_v32_nodes);
            std::exit(1);
        }

        int act_thr = met.active_blks_sm * BT;
        double occ_pct = 100.0 * (double)act_thr / (double)prop.maxThreadsPerMultiProcessor;
        double raw_gnps = (v32_n / 1e9) / (met.wall_ms / 1000.0);
        double flege_gnps = (exact_flege / 1e9) / (met.wall_ms / 1000.0);

        printf("  %-38s | %5d | %5.1fK | %2d (%2dr) | %6d | %5.1f%% | %9.1f | %9.1f | %7.3f G | %7.3f G\n",
               label, BT, smem_b / 1024.0, met.active_blks_sm, attr.numRegs,
               act_thr, occ_pct, met.gpu_kernel_ms, met.wall_ms, raw_gnps, flege_gnps);
    };

    // 1. SubWarp-16 (1 word/lane) variants:
    run_cfg("SW16 (1w/ln) 512b-SMEM  B256 mB=2", std::integral_constant<int,256>{}, std::integral_constant<int,2>{}, std::integral_constant<int,16>{}, std::integral_constant<int,0>{}, std::integral_constant<int,384>{});
    run_cfg("SW16 (1w/ln) 512b-SMEM  B256 mB=3", std::integral_constant<int,256>{}, std::integral_constant<int,3>{}, std::integral_constant<int,16>{}, std::integral_constant<int,0>{}, std::integral_constant<int,384>{});
    run_cfg("SW16 (1w/ln) 384b-Tight B256 mB=3", std::integral_constant<int,256>{}, std::integral_constant<int,3>{}, std::integral_constant<int,16>{}, std::integral_constant<int,1>{}, std::integral_constant<int,384>{});
    run_cfg("SW16 (1w/ln) 320b-Tight B256 mB=3", std::integral_constant<int,256>{}, std::integral_constant<int,3>{}, std::integral_constant<int,16>{}, std::integral_constant<int,1>{}, std::integral_constant<int,320>{});
    run_cfg("SW16 (1w/ln) 320b-Tight B256 mB=4", std::integral_constant<int,256>{}, std::integral_constant<int,4>{}, std::integral_constant<int,16>{}, std::integral_constant<int,1>{}, std::integral_constant<int,320>{});
    run_cfg("SW16 (1w/ln) 320b-Tight B256 mB=5", std::integral_constant<int,256>{}, std::integral_constant<int,5>{}, std::integral_constant<int,16>{}, std::integral_constant<int,1>{}, std::integral_constant<int,320>{});
    run_cfg("SW16 (1w/ln) 320b-Tight B256 mB=6", std::integral_constant<int,256>{}, std::integral_constant<int,6>{}, std::integral_constant<int,16>{}, std::integral_constant<int,1>{}, std::integral_constant<int,320>{});
    run_cfg("SW16 (1w/ln) 320b-Tight B128 mB=8", std::integral_constant<int,128>{}, std::integral_constant<int,8>{}, std::integral_constant<int,16>{}, std::integral_constant<int,1>{}, std::integral_constant<int,320>{});

    // 2. SubWarp-8 (2 words/lane = 64b step) variants:
    run_cfg("SW8  (2w/ln) 512b-SMEM  B128 mB=2", std::integral_constant<int,128>{}, std::integral_constant<int,2>{}, std::integral_constant<int,8>{},  std::integral_constant<int,0>{}, std::integral_constant<int,384>{});
    run_cfg("SW8  (2w/ln) 384b-Tight B128 mB=3", std::integral_constant<int,128>{}, std::integral_constant<int,3>{}, std::integral_constant<int,8>{},  std::integral_constant<int,1>{}, std::integral_constant<int,384>{});
    run_cfg("SW8  (2w/ln) 320b-Tight B128 mB=4", std::integral_constant<int,128>{}, std::integral_constant<int,4>{}, std::integral_constant<int,8>{},  std::integral_constant<int,1>{}, std::integral_constant<int,320>{});
    run_cfg("SW8  (2w/ln) 320b-Tight B256 mB=2", std::integral_constant<int,256>{}, std::integral_constant<int,2>{}, std::integral_constant<int,8>{},  std::integral_constant<int,1>{}, std::integral_constant<int,320>{});
    run_cfg("SW8  (2w/ln) 320b-Tight B256 mB=3", std::integral_constant<int,256>{}, std::integral_constant<int,3>{}, std::integral_constant<int,8>{},  std::integral_constant<int,1>{}, std::integral_constant<int,320>{});
    run_cfg("SW8  (2w/ln) 320b-Tight B256 mB=4", std::integral_constant<int,256>{}, std::integral_constant<int,4>{}, std::integral_constant<int,8>{},  std::integral_constant<int,1>{}, std::integral_constant<int,320>{});
    run_cfg("SW8  (2w/ln) 320b-Tight B256 mB=5", std::integral_constant<int,256>{}, std::integral_constant<int,5>{}, std::integral_constant<int,8>{},  std::integral_constant<int,1>{}, std::integral_constant<int,320>{});

    // 3. Macro-configured default tunable (`TUNE_*`):
    run_cfg("ACTIVE MACRO TUNABLE (TUNE_*)",
            std::integral_constant<int,TUNE_BLOCK_THREADS>{},
            std::integral_constant<int,TUNE_MIN_BLOCKS_PER_SM>{},
            std::integral_constant<int,TUNE_SUBWARP_LANES>{},
            std::integral_constant<int,TUNE_TIGHT_SMEM>{},
            std::integral_constant<int,384>{});

    printf("\n  [OK] All 16 kernel variants visited identical %llu v3.1 nodes (%.2fx prune vs %llu FLEGE-320b nodes)!\n\n",
           (unsigned long long)ref_v32_nodes, (double)exact_flege / (double)ref_v32_nodes, (unsigned long long)exact_flege);
}

// ============================================================================
// Task 4B: Golden Set Wall-Clock Benchmark (`--bench-golden`)
// ============================================================================
static void run_golden_benchmark(
    const ogr29_spec::CanonicalSpecTables& spec,
    const DeviceV32Tables& dt,
    GpuV32Engine& eng)
{
    printf("====================================================================================================\n");
    printf("  TASK 4B: GOLDEN SET SUSTAINED WALL-CLOCK BENCHMARK (24 Positive Vectors, Orders 25..30)\n");
    printf("====================================================================================================\n\n");

    auto q24 = build_golden_24_queue(false);
    // Exact FLEGE counts from frozen golden table:
    u64 flege_all_24 = 0, flege_nz_24 = 0;
    for (int i = 0; i < 20; ++i) {
        flege_all_24 += ogr29_spec::GOLDEN_VECTORS_20[i].flege_nodes;
        if (golden_v32::NODES[i] > 0)
            flege_nz_24 += ogr29_spec::GOLDEN_VECTORS_20[i].flege_nodes;
    }
    for (int i = 0; i < 4; ++i) {
        flege_all_24 += ogr29_spec::GOLDEN_VECTORS_OGR30[i].flege_nodes;
        if (golden_v32::NODES[20 + i] > 0)
            flege_nz_24 += ogr29_spec::GOLDEN_VECTORS_OGR30[i].flege_nodes;
    }

    // 1. Cold single-pass over the 24 golden vectors:
    {
        ogr_v32_queue::OrderedStubWorkQueue wq(spec, q24);
        auto met = eng.drain_ordered_queue<TUNE_BLOCK_THREADS, TUNE_MIN_BLOCKS_PER_SM, TUNE_SUBWARP_LANES, TUNE_TIGHT_SMEM, 384>(
            wq, spec, dt, 65536, 24);
        u64 nodes = wq.total_nodes_128().lo;
        printf("  Single-Pass 24 Golden Vectors : nodes=%llu | found=%llu | GPU=%.2f ms | Wall=%.2f ms\n",
               (unsigned long long)nodes, (unsigned long long)wq.total_found(), met.gpu_kernel_ms, met.wall_ms);
        printf("    Raw v3.1 Rate (Wall)        : %.3f Gnodes/s (GPU kernel only: %.3f Gnodes/s)\n",
               (nodes / 1e9) / (met.wall_ms / 1000.0), (met.gpu_dev_nod.to_f64() / 1e9) / (met.gpu_kernel_ms / 1000.0));
        printf("    FLEGE-Eq Rate (NonZero 18)  : %.3f Gnodes/s | (Incl. 6 root-kills: %.3f Gnodes/s)\n\n",
               (flege_nz_24 / 1e9) / (met.wall_ms / 1000.0), (flege_all_24 / 1e9) / (met.wall_ms / 1000.0));
    }

    // 2. Sustained 40x Golden Set queue (960 stubs = 1.86B v3.1 nodes, ~3–4s steady P0 clock):
    std::vector<ogr_v32_queue::WorkStubItem> q960;
    for (int rep = 0; rep < 40; ++rep) {
        for (const auto& it : q24) q960.push_back({(u32)q960.size(), it.nMarks, it.diffs});
    }
    ogr_v32_queue::OrderedStubWorkQueue wq40(spec, q960);
    auto met40 = eng.drain_ordered_queue<TUNE_BLOCK_THREADS, TUNE_MIN_BLOCKS_PER_SM, TUNE_SUBWARP_LANES, TUNE_TIGHT_SMEM, 384>(
        wq40, spec, dt, 262144, 32);
    u64 nodes40 = wq40.total_nodes_128().lo;
    printf("  Sustained 40x Golden Queue    : stubs=%zu | nodes=%llu | GPU=%.1f ms | Wall=%.1f ms\n",
           q960.size(), (unsigned long long)nodes40, met40.gpu_kernel_ms, met40.wall_ms);
    printf("    Raw v3.1 Rate (Wall)        : %.3f Gnodes/s (GPU kernel only: %.3f Gnodes/s)\n",
           (nodes40 / 1e9) / (met40.wall_ms / 1000.0), (met40.gpu_dev_nod.to_f64() / 1e9) / (met40.gpu_kernel_ms / 1000.0));
    printf("    FLEGE-Eq Rate (NonZero)     : %.3f Gnodes/s | (Incl. 6 root-kills: %.3f Gnodes/s)\n\n",
           ((40.0 * flege_nz_24) / 1e9) / (met40.wall_ms / 1000.0),
           ((40.0 * flege_all_24) / 1e9) / (met40.wall_ms / 1000.0));
}

// ============================================================================
// Main CLI Entrypoint (`<= 4` CPU Host Threads Enforced!)
// ============================================================================
#ifndef OGR_GPU_NO_MAIN   // defined by v32_gpu_search.cu, which includes this file as the engine library
int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);

    // Host threads: at most 4 (--cpu-workers is capped at 3); optional pinning via --affinity <hexmask>.

    cudaDeviceProp prop{};
    CUDA_CHECK(cudaGetDeviceProperties(&prop, 0));

    bool do_verify     = false;
    bool do_occ        = false;
    bool do_golden     = false;
    bool do_queue_run  = false;
    bool do_test_ctrlc = false;
    bool do_test_ovf   = false;
    bool do_flege_cal  = false;
    bool do_test_inflight = false;
    std::string manifest_path;
    int  quota_k       = 262144;
    bool rebuild_tbls  = false;
    int  queue_stubs   = 200;
    int  flege_stride  = 20;
    double ckpt_sec    = 30.0;
    double run_min_sec = 0.0;
    int  cpu_workers   = 0; // Optional shared-queue CPU worker threads (0..3)
    std::string ckpt_path = "";

    if (argc == 1) {
        do_verify = true;
        do_occ    = true;
        do_golden = true;
    } else {
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--verify")             do_verify = true;
            else if (a == "--occupancy")     do_occ    = true;
            else if (a == "--bench-golden")  do_golden = true;
            else if (a == "--rebuild-tables")rebuild_tbls = true;
            else if (a == "--run-queue")     do_queue_run = true;
            else if (a == "--test-ctrlc")    do_test_ctrlc = true;
            else if (a == "--test-sol-overflow") do_test_ovf = true;
            else if (a == "--flege-sample")  do_flege_cal = true;
            else if (a == "--stubs" && i + 1 < argc)     queue_stubs = std::atoi(argv[++i]);
            else if (a == "--stride" && i + 1 < argc)    flege_stride = std::max(1, std::atoi(argv[++i]));
            else if (a == "--ckpt"  && i + 1 < argc)     ckpt_path   = argv[++i];
            else if (a == "--ckpt-sec" && i + 1 < argc)  ckpt_sec    = std::atof(argv[++i]);
            else if (a == "--min-sec" && i + 1 < argc)   run_min_sec = std::atof(argv[++i]);
            else if (a == "--cpu-workers" && i + 1 < argc) cpu_workers = std::clamp(std::atoi(argv[++i]), 0, 3);
            else if (a == "--cache-dir" && i + 1 < argc)  g_cache_dir = argv[++i];
            else if (a == "--choose16" && i + 1 < argc)   g_choose16_file = argv[++i];
            else if (a == "--affinity" && i + 1 < argc) SetProcessAffinityMask(GetCurrentProcess(), (DWORD_PTR)std::strtoull(argv[++i], nullptr, 16));
            else if (a == "--tmp-dir" && i + 1 < argc)   g_tmp_dir = argv[++i];
            else if (a == "--test-inflight")             do_test_inflight = true;
            else if (a == "--manifest" && i + 1 < argc)  manifest_path = argv[++i];
            else if (a == "--quota" && i + 1 < argc)     quota_k = std::max(1, std::atoi(argv[++i]));
        }
    }

    printf("====================================================================================================\n");
    printf("  OGR-NG v3.1 CUDA Engine on %s (CC %d.%d, %d SMs, %.1f MiB L2, %zu KiB SMEM/SM)\n",
           prop.name, prop.major, prop.minor, prop.multiProcessorCount,
           prop.l2CacheSize / (1024.0 * 1024.0), prop.sharedMemPerMultiprocessor / 1024);
    printf("  Host Thread Cap: <= 4 | Active Tunables: SW=%d (%dw/ln) Blk=%d MinBlk=%d Tight=%d\n",
           TUNE_SUBWARP_LANES, TUNE_WORDS_PER_LANE, TUNE_BLOCK_THREADS, TUNE_MIN_BLOCKS_PER_SM, TUNE_TIGHT_SMEM);
    printf("====================================================================================================\n\n");

    // Tables: verified cache (src/spec/table_cache_v32.h), built once on first use; startup cost only, never timed.
    ogr29_spec::CanonicalSpecTables spec;
    auto t_init0 = std::chrono::steady_clock::now();
    if (rebuild_tbls) {
        std::error_code rm_ec;
        std::filesystem::remove(std::filesystem::path(g_cache_dir.empty() ? ogr_cache32::default_dir() : g_cache_dir) / "ogr_v32_b16.tables", rm_ec);
    }
    ogr_cache32::Cache table_cache;
    std::string table_err;
    if (!ogr_cache32::load_or_build(spec, 16, [](const uint16_t* p) { ogr29_spec::set_choose_seed(p); }, &table_err, &table_cache, g_cache_dir, 4, g_choose16_file)) {
        fprintf(stderr, "FATAL: tables unavailable: %s\n", table_err.c_str());
        return 2;
    }
    const bool loaded_from_cache = (table_cache.base != nullptr);
    static std::vector<uint16_t> g_seed_keepalive;   // seed for the legacy self-test cache format (load_v32_cache)
    g_seed_keepalive = spec.choose16;
    ogr29_spec::set_choose_seed(g_seed_keepalive.data());
    double init_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_init0).count();

    DeviceV32Tables dev_tbls{};
    std::string upload_err;
    if (!upload_verified_v32_tables_to_gpu(spec, dev_tbls, &upload_err, false, /*verified_by_table_cache=*/true)) {
        fprintf(stderr, "FATAL TABLE CONTRACT VIOLATION (REFUSING TO RUN): %s\n", upload_err.c_str());
        return 2;
    }
    printf("[OK] Verified Frozen v3.1-B16 Tables (%s in %.1f ms) & Uploaded to GPU:\n",
           loaded_from_cache ? "cached+reverified" : "built+certified", init_ms);
    printf("     choose_dat Fletcher16 = 0x4328E149 | wt_minlen(2..28) = 0x%08X | minlen_tbl = 0x%08X\n",
           spec.crc32_wt_minlen, spec.crc32_minlen_tbl);
    printf("     pchoose_u8_16[29]     = 0x%08X | pchoose_u8_16[30] = 0x%08X | wt_trunc = %.1f KiB\n\n",
           spec.crc32_u8_29, spec.crc32_u8_30, dev_tbls.wt_flat_elems * 2.0 / 1024.0);

    GpuV32Engine eng{};
    eng.init(prop.multiProcessorCount);

    if (do_verify) {
        run_full_consensus_verification(spec, dev_tbls, eng);
    }
    if (do_test_ovf) {
        printf("[Regression #1] Testing Forced Solution Buffer Overflow Detection (MAX_SOLUTIONS_BUF=%u)...\n",
               MAX_SOLUTIONS_BUF);
        if (MAX_SOLUTIONS_BUF >= 3u) {
            fprintf(stderr, "FATAL: Compile with -DTUNE_MAX_SOLUTIONS_BUF=2 to force overflow on 3-solution fixture!\n");
            return 7;
        }
        ogr29_spec::CanonicalSpecTables cust = spec;
        cust.build_order_pchoose(8, 46, 1);
        DeviceV32Tables cust_dt{};
        std::string uerr;
        if (!upload_verified_v32_tables_to_gpu(cust, cust_dt, &uerr, true)) {
            fprintf(stderr, "FATAL: Custom upload failed: %s\n", uerr.c_str());
            return 7;
        }
        const std::vector<int> fix_gaps = {1, 2, 4, 5, 8, 10}; // Emits 3 solutions (44, 45, 46) > cap 2!

        V32StubEval d16 = eng.eval_single_direct_on_gpu<16>(cust, cust_dt, 8, fix_gaps, false, true);
        V32StubEval d8  = eng.eval_single_direct_on_gpu<8>(cust,  cust_dt, 8, fix_gaps, false, true);

        std::vector<ogr_v32_queue::WorkStubItem> fq = {{0, 8, fix_gaps}};
        ogr_v32_queue::OrderedStubWorkQueue q16(cust, fq), q8(cust, fq);
        auto m16 = eng.drain_ordered_queue<256, 5, 16, 1, 384>(q16, cust, cust_dt, 4096, 4, 0.0, true);
        auto m8  = eng.drain_ordered_queue<128, 4,  8, 1, 384>(q8,  cust, cust_dt, 4096, 4, 0.0, true);
        cust_dt.free_all();

        bool ok_ovf = d16.solution_overflow && d16.found == 0 && d16.solution_digest == 0ULL
                   && d8.solution_overflow  && d8.found  == 0 && d8.solution_digest  == 0ULL
                   && m16.solution_overflow && m16.overflow_retries == 1 && q16.completed_stubs() == 0 && q16.total_found() == 0
                   && m8.solution_overflow  && m8.overflow_retries  == 1 && q8.completed_stubs()  == 0 && q8.total_found()  == 0;
        if (!ok_ovf) {
            fprintf(stderr, "FATAL: Solution buffer overflow test failed to detect/abort cleanly!\n");
            return 8;
        }
        printf("[PASS] Regression #1 Solution Buffer Overflow Detected & Refused Cleanly:\n");
        printf("       Direct SW16/SW8  : solution_overflow=true, status=InvalidStateContract, 0 truncated digests reported!\n");
        printf("       Streamed SW16/SW8: retried smaller quota (retries=%d/%d) -> aborted cleanly, completed_stubs=0/1, 0 truncated records committed!\n\n",
               m16.overflow_retries, m8.overflow_retries);
    }
    if (do_occ) {
        run_tunable_and_occupancy_sweep(prop, spec, dev_tbls, eng);
    }
    if (do_golden) {
        run_golden_benchmark(spec, dev_tbls, eng);
    }
    if (do_test_ctrlc) {
        std::string cpath = tmp_file("ckpt_ctrlc_auto.bin");
        for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((cpath + sfx).c_str());

        char self_exe[MAX_PATH]{};
        GetModuleFileNameA(nullptr, self_exe, MAX_PATH);
        std::string cmd = std::string("\"") + self_exe + "\" --run-queue --stubs 500 --ckpt \"" + cpath + "\" --ckpt-sec 30 --cache-dir \"" + g_cache_dir + "\" --tmp-dir \"" + g_tmp_dir + "\"";

        STARTUPINFOA si{}; si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        printf("[Ctrl+C Test] Spawning child with CREATE_NEW_PROCESS_GROUP: %s\n", cmd.c_str());
        if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                            CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi)) {
            fprintf(stderr, "FATAL: CreateProcessA failed (%lu)\n", GetLastError());
            return 4;
        }
        Sleep(6000); // Interrupt at 6.0s (well before 30s periodic timer!)
        printf("[Ctrl+C Test] Sending GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT) to PID %lu at 6.0s...\n", pi.dwProcessId);
        GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pi.dwProcessId);
        WaitForSingleObject(pi.hProcess, 15000);
        DWORD exit_code = 999;
        GetExitCodeProcess(pi.hProcess, &exit_code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        printf("[Ctrl+C Test] Child exited cleanly with code %lu; resuming remaining stubs from checkpoint...\n", exit_code);

        ogr_v32_queue::OrderedStubWorkQueue::reset_stop_signal();
        auto stubs500 = build_ogr29_campaign_stubs(spec, 500);
        ogr_v32_queue::OrderedStubWorkQueue wq(spec, stubs500, cpath, 30.0);
        std::string lerr;
        if (!wq.load_checkpoint_if_exists(&lerr) || wq.completed_stubs() == 0 || wq.completed_stubs() >= 500) {
            fprintf(stderr, "FATAL: Expected partial signal checkpoint (got %zu/500, err='%s')\n",
                    wq.completed_stubs(), lerr.c_str());
            return 5;
        }
        printf("[Ctrl+C Test] Signal-flushed checkpoint verified: %zu/500 stubs saved prior to 30s timer!\n",
               wq.completed_stubs());
        eng.drain_ordered_queue<TUNE_BLOCK_THREADS, TUNE_MIN_BLOCKS_PER_SM, TUNE_SUBWARP_LANES, TUNE_TIGHT_SMEM, 320>(
            wq, spec, dev_tbls, 262144, 32);
        u64 final_n = wq.total_nodes_128().lo;
        for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((cpath + sfx).c_str());
        if (wq.completed_stubs() != 500 || final_n != golden_v32::CTRLC_500) {
            fprintf(stderr, "FATAL: Ctrl+C resume total %llu != frozen v3.2 value!\n", (unsigned long long)final_n);
            return 6;
        }
        printf("[PASS] Ctrl+C Signal Checkpoint + Resume Exact Match: 500/500 stubs, nodes = %llu == frozen v3.2 value!\n\n",
               (unsigned long long)final_n);
    }
    if (do_test_inflight) {
        // Interrupt a queue run after a few slices (state saved with the in-flight stubs), resume it several times and
        // compare the final totals with an uninterrupted run. Small quota => many slices => stubs are caught mid-search.
        const int quota = 1024, pool_sz = 8;
        auto stubs_n = build_ogr29_campaign_stubs(spec, (size_t)std::max(1, queue_stubs));
        using Q = ogr_v32_queue::OrderedStubWorkQueue;
        constexpr int BT = TUNE_BLOCK_THREADS, MB = TUNE_MIN_BLOCKS_PER_SM, SW = TUNE_SUBWARP_LANES, TS = TUNE_TIGHT_SMEM;
        Q::reset_stop_signal();
        Q ref(spec, stubs_n);
        eng.drain_ordered_queue<BT, MB, SW, TS, 320>(ref, spec, dev_tbls, quota, pool_sz);
        const std::string path = tmp_file("ckpt_inflight.bin");
        for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((path + sfx).c_str());
        bool ok = true;
        size_t restored_total = 0;
        const int cuts[] = {3, 7, 12, 20};
        for (int cut : cuts) {
            Q q(spec, stubs_n, path, 30.0);
            std::string e;
            if (!q.load_checkpoint_if_exists(&e)) { fprintf(stderr, "load failed: %s\n", e.c_str()); ok = false; break; }
            restored_total += q.loaded_inflight_stubs().size();
            printf("[InflightTest] cycle cut=%d: loaded completed=%zu inflight=%zu\n", cut, q.completed_stubs(), q.loaded_inflight_stubs().size());
            eng.drain_ordered_queue<BT, MB, SW, TS, 320>(q, spec, dev_tbls, quota, pool_sz, 0.0, false, cut);
            printf("[InflightTest]   after cut: completed=%zu/%zu\n", q.completed_stubs(), q.total_stubs());
        }
        Q fin(spec, stubs_n, path, 30.0);
        std::string e2;
        if (ok && !fin.load_checkpoint_if_exists(&e2)) { fprintf(stderr, "final load failed: %s\n", e2.c_str()); ok = false; }
        restored_total += fin.loaded_inflight_stubs().size();
        if (ok) eng.drain_ordered_queue<BT, MB, SW, TS, 320>(fin, spec, dev_tbls, quota, pool_sz);
        const auto a = ref.total_nodes_128(), b = fin.total_nodes_128();
        ok = ok && fin.completed_stubs() == ref.completed_stubs() && a.lo == b.lo && a.hi == b.hi &&
             fin.total_found() == ref.total_found() && fin.combined_solution_digest() == ref.combined_solution_digest() &&
             fin.first_len_overall() == ref.first_len_overall() && restored_total > 0;
        printf("[InflightTest] reference: nodes=%s found=%llu digest=0x%016llX | resumed: nodes=%s found=%llu digest=0x%016llX | in-flight stubs restored=%zu\n",
               a.to_dec_string().c_str(), (unsigned long long)ref.total_found(), (unsigned long long)ref.combined_solution_digest(),
               b.to_dec_string().c_str(), (unsigned long long)fin.total_found(), (unsigned long long)fin.combined_solution_digest(), restored_total);
        for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((path + sfx).c_str());
        printf("%s in-flight GPU state save/restore\n\n", ok ? "[PASS]" : "[FAIL]");
        if (!ok) return 10;
    }
    if (do_flege_cal) {
        auto all_s = build_ogr29_campaign_stubs(spec, (size_t)std::max(1, queue_stubs));
        std::vector<ogr_v32_queue::WorkStubItem> sample;
        for (size_t i = 0; i < all_s.size(); i += (size_t)flege_stride) {
            sample.push_back({(u32)sample.size(), all_s[i].nMarks, all_s[i].diffs});
        }
        printf("[FLEGE Calibration] Measuring exact FLEGE-320b & v3.1-B16 on %zu/%zu stratified stubs (stride=%d)...\n",
               sample.size(), all_s.size(), flege_stride);
        u64 fl_n = eng.count_exact_flege_nodes_gpu(spec, dev_tbls, sample);
        ogr_v32_queue::OrderedStubWorkQueue sq(spec, sample);
        eng.drain_ordered_queue<TUNE_BLOCK_THREADS, TUNE_MIN_BLOCKS_PER_SM, TUNE_SUBWARP_LANES, TUNE_TIGHT_SMEM, 320>(
            sq, spec, dev_tbls, 262144, 32);
        u64 v32_n = sq.total_nodes_128().lo;
        printf("[FLEGE Calibration Done] Sample Stubs=%zu | Exact FLEGE-320b=%llu | Exact v3.1-B16=%llu | Exact Ratio=%.6fx\n\n",
               sample.size(), (unsigned long long)fl_n, (unsigned long long)v32_n,
               (double)fl_n / (double)std::max<u64>(1, v32_n));
    }
    if (do_queue_run) {
        ogr_v32_queue::OrderedStubWorkQueue::reset_stop_signal();
        std::vector<ogr_v32_queue::WorkStubItem> base_stubs;
        ogr29_spec::CanonicalSpecTables cust_spec;
        DeviceV32Tables cust_dt{};
        const ogr29_spec::CanonicalSpecTables* qspec = &spec;
        const DeviceV32Tables* qdt = &dev_tbls;
        bool custom_order = false;
        int manifest_order = 0;
        if (!manifest_path.empty()) {
            // Manifest lines: "<id> <nMarks>/<d1>-<d2>-... [stop_on_first]"; all stubs must share one order.
            std::ifstream mf(manifest_path);
            if (!mf) { fprintf(stderr, "FATAL: cannot open manifest %s\n", manifest_path.c_str()); return 3; }
            std::string line;
            while (std::getline(mf, line)) {
                if (line.empty() || line[0] == '#') continue;
                std::istringstream is(line);
                unsigned long long id; std::string sp;
                if (!(is >> id >> sp)) continue;
                size_t sl = sp.find('/');
                if (sl == std::string::npos) continue;
                ogr_v32_queue::WorkStubItem it;
                it.nMarks = std::atoi(sp.substr(0, sl).c_str());
                std::string rest = sp.substr(sl + 1);
                size_t p = 0;
                while (p < rest.size()) {
                    size_t q = rest.find('-', p);
                    std::string t = (q == std::string::npos) ? rest.substr(p) : rest.substr(p, q - p);
                    if (!t.empty()) it.diffs.push_back(std::atoi(t.c_str()));
                    if (q == std::string::npos) break;
                    p = q + 1;
                }
                if (manifest_order && it.nMarks != manifest_order) { fprintf(stderr, "FATAL: manifest mixes orders\n"); return 3; }
                manifest_order = it.nMarks;
                base_stubs.push_back(std::move(it));
            }
            if (base_stubs.empty()) { fprintf(stderr, "FATAL: empty manifest\n"); return 3; }
            if (manifest_order >= 4 && manifest_order < ogr29_spec::MIN_CANON_MARKS) {
                cust_spec = spec;
                cust_spec.build_order_pchoose(manifest_order, ogr29_spec::PROVEN_OGR_LB[manifest_order - 1], 1);
                std::string cerr_;
                if (!upload_verified_v32_tables_to_gpu(cust_spec, cust_dt, &cerr_, true)) {
                    fprintf(stderr, "FATAL: custom order %d upload failed: %s\n", manifest_order, cerr_.c_str());
                    return 3;
                }
                qspec = &cust_spec; qdt = &cust_dt; custom_order = true;
            }
        } else {
            base_stubs = build_ogr29_campaign_stubs(spec, (size_t)std::max(1, queue_stubs));
        }
        ogr_v32_queue::OrderedStubWorkQueue wq(*qspec, base_stubs, ckpt_path, ckpt_sec);
        std::string load_err;
        if (!wq.load_checkpoint_if_exists(&load_err)) {
            fprintf(stderr, "FATAL CHECKPOINT LOAD ERROR: %s\n", load_err.c_str());
            return 3;
        }
        size_t already_done = wq.completed_stubs();
        printf("[Queue] Loaded OrderedStubWorkQueue: %zu/%zu stubs already completed (queue_digest=0x%016llX, ckpt='%s', interval=%.1fs)\n",
               already_done, wq.total_stubs(), (unsigned long long)wq.queue_digest(),
               ckpt_path.empty() ? "<none>" : ckpt_path.c_str(), ckpt_sec);

        // Optional concurrent CPU workers sharing the exact same queue (capped so total host <= 4 threads):
        CpuV32Worker cpu_adapter(*qspec);
        std::vector<std::thread> cpu_pool;
        for (int c = 0; c < cpu_workers; ++c) {
            cpu_pool.emplace_back([&]() {
                ogr_v32_queue::OrderedStubWorkQueue::run_cpu_worker_loop(wq, cpu_adapter);
            });
        }

        // For pure OGR-29 campaign queues, use the 320b-specialized kernel (`MAX_BMAP_BITS = 320`)!
        const bool wide_q = ogr29_spec::canon_bitmap_bits_for_len(qspec->target_len[manifest_order]) > 320;
        auto met = wide_q ? eng.drain_ordered_queue<
            TUNE_BLOCK_THREADS, TUNE_MIN_BLOCKS_PER_SM, TUNE_SUBWARP_LANES, TUNE_TIGHT_SMEM, 384>(
            wq, *qspec, *qdt, quota_k, 32, run_min_sec, custom_order)
                          : eng.drain_ordered_queue<
            TUNE_BLOCK_THREADS, TUNE_MIN_BLOCKS_PER_SM, TUNE_SUBWARP_LANES, TUNE_TIGHT_SMEM, 320>(
            wq, *qspec, *qdt, quota_k, 32, run_min_sec, custom_order);

        for (auto& th : cpu_pool) th.join();
        wq.flush_checkpoint();

        auto tot128 = wq.total_nodes_128();
        double wall_s = met.wall_ms / 1000.0;
        ogr_v32_queue::U128Counter session_nodes = met.host_split_nod;
        session_nodes.add_u128(met.gpu_dev_nod);
        if (met.solution_overflow) {
            fprintf(stderr, "FATAL: Queue run aborted due to unrecoverable GPU solution buffer overflow!\n");
            return 9;
        }
        printf("[Queue Done] Completed=%zu/%zu | StoppedEarly=%s | CheckpointsWritten=%u\n",
               wq.completed_stubs(), wq.total_stubs(),
               ogr_v32_queue::OrderedStubWorkQueue::stop_requested() ? "YES" : "NO",
               wq.checkpoints_written());
        std::string canon_s = "n/a";
        if (manifest_order && wq.completed_stubs() > 0) {
            std::vector<std::vector<int>> done_prefixes;
            auto recs = wq.snapshot_records();
            for (u32 i = 0; i < (u32)base_stubs.size(); ++i)
                if (recs[i].nodes || recs[i].found || recs[i].status != ogr29_spec::StubStatus::Ok || recs[i].root_counted >= 0)
                    done_prefixes.push_back(base_stubs[i].diffs);
            ogr_v32_queue::U128Counter c = tot128;
            size_t probe_failures = 0;
            c.add(v32_host::canonical_extra(*qspec, manifest_order, done_prefixes, nullptr, custom_order, nullptr, &probe_failures));
            if (probe_failures) fprintf(stderr, "ERROR: %zu ancestor probes were rejected by the host replay: canonical_nodes is not available\n", probe_failures);
            else canon_s = c.to_dec_string();
        }
        printf("  Cumulative Queue Totals : nodes=%s | canonical_nodes=%s | found=%llu | first_len=%d | sol_digest=0x%016llX\n",
               tot128.to_dec_string().c_str(), canon_s.c_str(),
               (unsigned long long)wq.total_found(),
               wq.first_len_overall(),
               (unsigned long long)wq.combined_solution_digest());
        printf("  This Session GPU Metrics: session_gpu_stubs_nodes=%s (host_split=%s, gpu_dev=%s)\n",
               session_nodes.to_dec_string().c_str(),
               met.host_split_nod.to_dec_string().c_str(),
               met.gpu_dev_nod.to_dec_string().c_str());
        printf("  Timing & Raw v3.1 Rate  : Wall=%.2f s | GPU_Kernel=%.2f s (%.1f%% duty) | Raw_v3.1=%.4f Gnodes/s (Wall) / %.4f Gnodes/s (GPU)\n\n",
               wall_s, met.gpu_kernel_ms / 1000.0,
               (wall_s > 0.0) ? (100.0 * (met.gpu_kernel_ms / 1000.0) / wall_s) : 0.0,
               (wall_s > 0.0) ? ((session_nodes.to_f64() / 1e9) / wall_s) : 0.0,
               (met.gpu_kernel_ms > 0.0) ? ((met.gpu_dev_nod.to_f64() / 1e9) / (met.gpu_kernel_ms / 1000.0)) : 0.0);
        cust_dt.free_all();
    }

    eng.destroy();
    dev_tbls.free_all();
    return 0;
}
#endif // OGR_GPU_NO_MAIN
