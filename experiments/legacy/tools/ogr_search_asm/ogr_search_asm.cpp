// ogr_search_asm: exhaustive OGR search over a selected part of the stub space with the production FLEGE-pruning assembly
// cores (src/asm). Same work selection, checkpoint/resume and output conventions as ogr_search; see README.md.
// Node counts are the RAW per-stub FLEGE counts: they depend on how the space is cut into stubs (unlike ogr_search's canonical_nodes).
#include "../../src/asm/cj1_core.h"
#include "../../src/spec/ogr29_canonical_spec.h"
#include "../../src/spec/table_cache.h"
#include "../ogr_search/work_select.h"
#include "../ogr_search/out_guard.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#else
#include <cpuid.h>
#include <unistd.h>
#endif

using cj1::State;
using cj1::u8;
using cj1::u16;
using cj1::u32;
using cj1::u64;
using Clock = std::chrono::steady_clock;

namespace {

const u32 SPEC_TAG = 0x434A3141u;   // 'CJ1A': value of the spec_crc32 field of --out records (this engine has no table protocol CRC)

struct Args {
    int order = 0, depth = 0, threads = 0, slice = 1 << 23, priority = 1;
    std::string manifest, ranges, range_ids, from, to, write_manifest, core = "auto";
    std::string checkpoint, out, cache_dir, choose16, stop_file;
    double ckpt_sec = 30.0, stop_after = 0.0;
    bool fresh = false, quiet = false, list_only = false, cleanup = false, allow_overlap = false;
};

void usage() {
    fprintf(stderr,
"ogr_search_asm --order N  <work>  [core] [checkpoint] [output]      (FLEGE-pruning assembly cores, CPU only)\n"
"  work (one of):\n"
"    --depth K                          all legal depth-K stubs of the order\n"
"    --manifest FILE                    stub list '<id> <marks>/<d1>-<d2>-... <stop_on_first>'\n"
"    --ranges FILE --range ID[,ID...]   ranges written by ogr_ranges / ogr_dist (prefix keyed)\n"
"    --from PREFIX [--to PREFIX]        depth-K stubs in [PREFIX, TO) in DFS order; PREFIX = '1-2-3' or 'N/1-2-3'\n"
"  core:        --core auto|generic|sse2|sse2-lzcnt (auto: fastest of sse2 / sse2-lzcnt on this CPU, short timing)  --threads N (all cores)\n"
"  checkpoint:  --checkpoint FILE  --checkpoint-sec S (30)  --fresh  --cleanup;  a STOP file (--stop-file FILE, default <checkpoint>.stop)\n"
"               or Ctrl+C saves the in-flight state of every stub and exits with 130\n"
"  output:      --out FILE (per-stub results, OGR_V31_CHECKPOINT_V1 text read by ogr_dist)  --write-manifest FILE  --list  --quiet\n"
"  work list:   stubs must be disjoint with unique ids; --allow-overlap runs overlapping stubs anyway (e.g. golden vectors)\n"
"  merge:       ogr_search_asm --merge OUT1 OUT2 ...   sums of the --out files of disjoint ranges\n"
"  table:       --cache-dir DIR ($OGR_CACHE_DIR or ./cache next to the executable; needs choose16.bin or ogr_v31_b16.tables)  --choose16 FILE\n"
"  priority:    --idle | --normal (default: below normal)\n");
}

// ---------------------------------------------------------------- platform
std::atomic<bool> g_stop{false};
#ifdef _WIN32
BOOL WINAPI console_handler(DWORD t) {
    if (t == CTRL_C_EVENT || t == CTRL_BREAK_EVENT || t == CTRL_CLOSE_EVENT || t == CTRL_SHUTDOWN_EVENT) { g_stop.store(true); return TRUE; }
    return FALSE;
}
#endif
void sig_handler(int) { g_stop.store(true); }
void install_handlers() {
#ifdef _WIN32
    SetConsoleCtrlHandler(console_handler, TRUE);
#endif
    std::signal(SIGINT, sig_handler);
    std::signal(SIGTERM, sig_handler);
}
void set_priority(int p) {
#ifdef _WIN32
    SetPriorityClass(GetCurrentProcess(), p == 0 ? IDLE_PRIORITY_CLASS : p == 1 ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
#else
    (void)!nice(p == 0 ? 19 : p == 1 ? 10 : 0);
#endif
}
bool cpu_has_lzcnt() {
#ifdef _WIN32
    int r[4]; __cpuid(r, 0x80000000);
    if ((unsigned)r[0] < 0x80000001u) return false;
    __cpuid(r, 0x80000001);
    return (r[2] >> 5) & 1;
#else
    unsigned a, b, c, d;
    return __get_cpuid(0x80000001u, &a, &b, &c, &d) && ((c >> 5) & 1);
#endif
}
void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
bool file_exists(const std::string& p) { FILE* f = std::fopen(p.c_str(), "rb"); if (f) std::fclose(f); return f != nullptr; }
bool commit_file(FILE* f) {
#ifdef _WIN32
    return _commit(_fileno(f)) == 0;
#else
    return fsync(fileno(f)) == 0;
#endif
}
bool replace_file(const std::string& from, const std::string& to) {
#ifdef _WIN32
    return MoveFileExA(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}
// whole-file read for checkpoints / result files; refuses anything above 1 GiB (no unbounded allocation from an untrusted file)
bool read_text_limited(const std::string& p, std::string& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    const std::streamoff sz = in.tellg();
    if (sz < 0 || sz > ((std::streamoff)1 << 30)) return false;
    in.seekg(0, std::ios::beg);
    out.resize((size_t)sz);
    if (sz) in.read(&out[0], sz);
    return in.gcount() == sz;
}
double secs(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

// ---------------------------------------------------------------- stubs and results
struct Stub { u64 id = 0; std::vector<int> diffs; bool stop1 = false; };

struct Rec {
    u64 id = 0, nodes = 0, found = 0, digest = 0;
    unsigned status = 0;
    int first_len = 0;
};

std::string format_spec(int order, const std::vector<int>& d) {
    std::string s = std::to_string(order) + "/";
    if (d.empty()) return s + "empty";
    for (size_t i = 0; i < d.size(); ++i) s += (i ? "-" : "") + std::to_string(d[i]);
    return s;
}

bool read_manifest(const std::string& path, std::vector<Stub>& out, int& order, std::string& err) {
    std::ifstream mf(path);
    if (!mf) { err = "cannot open manifest file " + path; return false; }
    std::string line;
    while (std::getline(mf, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line);
        unsigned long long id; std::string spec; int stop = 0;
        if (!(is >> id >> spec)) { if (line.find_first_not_of(" \t") == std::string::npos) continue; err = "malformed manifest line: " + line; return false; }
        is >> stop;
        const size_t sl = spec.find('/');
        if (sl == std::string::npos) { err = "malformed manifest line: " + line; return false; }
        const int o = atoi(spec.substr(0, sl).c_str());
        if (order && o != order) { err = "manifest mixes orders (" + std::to_string(order) + " and " + std::to_string(o) + ")"; return false; }
        order = o;
        Stub s; s.id = id; s.stop1 = stop != 0;
        const std::string rest = spec.substr(sl + 1);
        if (rest != "empty") {
            size_t p = 0;
            while (p < rest.size()) {
                size_t d = rest.find('-', p);
                const std::string t = rest.substr(p, d == std::string::npos ? std::string::npos : d - p);
                if (!t.empty()) s.diffs.push_back(atoi(t.c_str()));
                if (d == std::string::npos) break;
                p = d + 1;
            }
        }
        out.push_back(std::move(s));
    }
    return true;
}

u64 manifest_fingerprint(int order, const std::vector<Stub>& m) {
    u64 h = 0xCBF29CE484222325ULL;
    auto mix = [&](u64 v) { for (int b = 0; b < 8; ++b) { h ^= (v >> (8 * b)) & 0xFF; h *= 0x100000001B3ULL; } };
    mix((u64)order); mix(m.size());
    for (const auto& s : m) { mix(s.id); mix(s.stop1); mix(s.diffs.size()); for (int d : s.diffs) mix((u64)(u32)d); }
    return h;
}

bool verify_ruler(const int* marks, int n, int max_len) {
    if (marks[0] != 0 || marks[n - 1] > max_len) return false;
    std::vector<char> seen((size_t)max_len + 1, 0);
    for (int i = 0; i < n; ++i) {
        if (i && marks[i] <= marks[i - 1]) return false;
        for (int j = 0; j < i; ++j) { const int d = marks[i] - marks[j]; if (d > max_len || seen[d]) return false; seen[d] = 1; }
    }
    return true;
}

// ---------------------------------------------------------------- checkpoint (text, CRC-32 footer)
//   OGR_ASM_CHECKPOINT_V1
//   HEADER order=N manifest=0x.. gen=N core=NAME completed=N inflight=N nodes_dec=D found=N xor_digest=0x..     (totals of the REC lines)
//   REC <id> <status> <nodes> <found> <first_len> 0x<digest> 0x<tag> -1                                           (completed stubs)
//   INFL <id> <nodes> <found> <first_len> 0x<digest> <depth> <hex>                                               (running stubs: counters so far
//        and the first 32 + 112 * (depth + 1) bytes of cj1::State, little endian, see src/asm/cj1_core.h)
//   FOOTER_CRC32 0x..                                                                                           (CRC-32 of everything before)
struct Infl { Rec acc; int depth = 0; std::vector<u8> st; };
struct Ckpt { std::unordered_map<u64, Rec> done; std::unordered_map<u64, Infl> infl; u64 gen = 0, fnv = 0; };

std::string to_hex(const u8* p, size_t n) {
    static const char* H = "0123456789ABCDEF";
    std::string s; s.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) { s.push_back(H[p[i] >> 4]); s.push_back(H[p[i] & 15]); }
    return s;
}
bool from_hex(const char* s, std::vector<u8>& out) {
    const size_t n = std::strlen(s);
    if (n % 2) return false;
    out.resize(n / 2);
    auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (size_t i = 0; i < out.size(); ++i) { const int a = nib(s[2 * i]), b = nib(s[2 * i + 1]); if (a < 0 || b < 0) return false; out[i] = (u8)(a * 16 + b); }
    return true;
}

std::string rec_line(const Rec& r) {
    char b[256];
    std::snprintf(b, sizeof b, "REC %llu %u %llu %llu %d 0x%016llX 0x%08X -1\n", (unsigned long long)r.id, r.status, (unsigned long long)r.nodes,
                  (unsigned long long)r.found, r.first_len, (unsigned long long)r.digest, SPEC_TAG);
    return b;
}

bool write_atomic(const std::string& path, const std::string& payload, bool keep_prev) {
    char ftr[64];
    std::snprintf(ftr, sizeof ftr, "FOOTER_CRC32 0x%08X\n", ogr29_spec::crc32_bytes(payload.data(), payload.size()));
    const std::string text = payload + ftr, tmp = path + ".tmp", prev = path + ".prev";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    if (std::fwrite(text.data(), 1, text.size(), f) != text.size() || std::fflush(f) != 0 || !commit_file(f)) { std::fclose(f); return false; }
    std::fclose(f);
    if (keep_prev && file_exists(path) && !replace_file(path, prev)) return false;
    return replace_file(tmp, path);
}

bool save_checkpoint(const std::string& path, int order, const char* core, const Ckpt& c) {
    std::vector<u64> ids, iids;
    for (auto& kv : c.done) ids.push_back(kv.first);
    for (auto& kv : c.infl) iids.push_back(kv.first);
    std::sort(ids.begin(), ids.end()); std::sort(iids.begin(), iids.end());
    u64 nodes = 0, found = 0, dig = 0;
    for (u64 id : ids) { const Rec& r = c.done.at(id); nodes += r.nodes; found += r.found; dig ^= r.digest; }
    std::string s = "OGR_ASM_CHECKPOINT_V1\n";
    char h[400];
    std::snprintf(h, sizeof h, "HEADER order=%d manifest=0x%016llX gen=%llu core=%s completed=%zu inflight=%zu nodes_dec=%llu found=%llu xor_digest=0x%016llX\n",
                  order, (unsigned long long)c.fnv, (unsigned long long)c.gen, core, ids.size(), iids.size(), (unsigned long long)nodes,
                  (unsigned long long)found, (unsigned long long)dig);
    s += h;
    for (u64 id : ids) s += rec_line(c.done.at(id));
    for (u64 id : iids) {
        const Infl& f = c.infl.at(id);
        char b[200];
        std::snprintf(b, sizeof b, "INFL %llu %llu %llu %d 0x%016llX %d ", (unsigned long long)id, (unsigned long long)f.acc.nodes, (unsigned long long)f.acc.found,
                      f.acc.first_len, (unsigned long long)f.acc.digest, f.depth);
        s += b + to_hex(f.st.data(), f.st.size()) + "\n";
    }
    return write_atomic(path, s, true);
}

// 1 ok, 0 absent, -1 invalid
int load_checkpoint_file(const std::string& path, int order, Ckpt& out, std::string& err) {
    out = Ckpt{};
    { std::ifstream probe_in(path, std::ios::binary); if (!probe_in) return 0; }
    std::string c;
    if (!read_text_limited(path, c)) { err = "cannot read file or file implausibly large"; return -1; }
    const size_t p = c.rfind("FOOTER_CRC32 ");
    unsigned crc = 0;
    if (p == std::string::npos || std::sscanf(c.c_str() + p, "FOOTER_CRC32 0x%x", &crc) != 1) { err = "missing footer"; return -1; }
    if (ogr29_spec::crc32_bytes(c.data(), p) != crc) { err = "CRC mismatch"; return -1; }
    std::istringstream is(c.substr(0, p));
    std::string line;
    if (!std::getline(is, line) || line != "OGR_ASM_CHECKPOINT_V1") { err = "not an ogr_search_asm checkpoint"; return -1; }
    if (!std::getline(is, line)) { err = "missing header"; return -1; }
    int ho = 0; unsigned long long hm = 0, hg = 0; size_t hc = 0, hi = 0;
    if (std::sscanf(line.c_str(), "HEADER order=%d manifest=0x%llx gen=%llu core=%*s completed=%zu inflight=%zu", &ho, &hm, &hg, &hc, &hi) != 5) { err = "malformed header"; return -1; }
    if (ho != order) { err = "checkpoint is of order " + std::to_string(ho); return -1; }
    out.gen = hg; out.fnv = hm;
    while (std::getline(is, line)) {
        if (line.compare(0, 4, "REC ") == 0) {
            Rec r; unsigned long long id, n, f, d; unsigned st, tag; int fl, rc;
            if (std::sscanf(line.c_str(), "REC %llu %u %llu %llu %d 0x%llx 0x%x %d", &id, &st, &n, &f, &fl, &d, &tag, &rc) != 8) { err = "malformed REC"; return -1; }
            r.id = id; r.status = st; r.nodes = n; r.found = f; r.first_len = fl; r.digest = d;
            out.done[id] = r;
        } else if (line.compare(0, 5, "INFL ") == 0) {
            Infl f; unsigned long long id, n, fo, d; int fl, depth; int off = 0;
            if (std::sscanf(line.c_str(), "INFL %llu %llu %llu %d 0x%llx %d %n", &id, &n, &fo, &fl, &d, &depth, &off) < 6 || off == 0 ||
                !from_hex(line.c_str() + off, f.st)) { err = "malformed INFL"; return -1; }
            f.acc.id = id; f.acc.nodes = n; f.acc.found = fo; f.acc.first_len = fl; f.acc.digest = d; f.depth = depth;
            if (depth < 1 || depth >= cj1::MAX_LEVELS || f.st.size() != sizeof(State) - sizeof(cj1::Level) * (cj1::MAX_LEVELS - 1 - depth)) { err = "bad INFL state size"; return -1; }
            {   // the assembly indexes its level array and limit table by these fields: refuse states that are not of this order
                State t; std::memset(&t, 0, sizeof t); std::memcpy(&t, f.st.data(), f.st.size());
                const int mid = 2 - ((order - 1) & 1);
                bool ok = t.maxdepth == order && t.maxdepthm1 == order - 1 && t.half_depth == (order - 1 - mid) / 2 && t.half_depth2 == t.half_depth + mid &&
                          t.max >= 1 && t.max <= 1024 && t.depth == depth && depth <= t.maxdepthm1 && t.stopdepth >= 0 && t.stopdepth < depth && t.startdepth == t.stopdepth;
                for (int l = 1; ok && l <= depth; ++l) ok = t.levels[l].mark >= 0 && t.levels[l].mark <= t.max && t.levels[l].limit >= -1024 && t.levels[l].limit <= 1024;
                if (!ok) { err = "INFL state is inconsistent with the order"; return -1; }
            }
            out.infl[id] = std::move(f);
        }
    }
    if (out.done.size() != hc || out.infl.size() != hi) { err = "record counts do not match header"; return -1; }
    for (auto& kv : out.infl) if (out.done.count(kv.first)) { err = "stub both completed and in flight"; return -1; }
    return 1;
}

bool load_checkpoint(const std::string& path, int order, Ckpt& out, std::string& err) {
    out = Ckpt{};
    bool any = false, have = false;
    std::string last;
    for (const char* sfx : {"", ".tmp", ".prev"}) {
        Ckpt c; std::string e;
        const int rc = load_checkpoint_file(path + sfx, order, c, e);
        if (rc == 0) continue;
        any = true;
        if (rc < 0) { last = path + sfx + ": " + e; fprintf(stderr, "[Checkpoint] ignoring %s%s: %s\n", path.c_str(), sfx, e.c_str()); continue; }
        if (!have || c.gen > out.gen) { out = std::move(c); have = true; }
    }
    if (any && !have) { err = last; return false; }
    return true;
}

// V1 text like ogr_search's --out file; the additional CANON 0 / ORDER / PFX lines (ignored by older readers) let --merge refuse
// stubs that are covered twice; this engine has no canonical (cut independent) count.
bool write_out_file(const std::string& path, const std::unordered_map<u64, Rec>& done, const std::vector<Stub>& stubs, int order) {
    std::vector<u64> ids;
    for (auto& kv : done) ids.push_back(kv.first);
    std::sort(ids.begin(), ids.end());
    u64 nodes = 0, found = 0, dig = 0;
    for (u64 id : ids) { const Rec& r = done.at(id); nodes += r.nodes; found += r.found; dig ^= r.digest; }
    char h[320];
    std::snprintf(h, sizeof h, "HEADER crc_enc=u32x6_le spec_crc32_le=0x%08X completed=%zu nodes_hi=0x%016llX nodes_lo=0x%016llX nodes_dec=%llu found=%llu xor_digest=0x%016llX\n",
                  SPEC_TAG, ids.size(), 0ULL, (unsigned long long)nodes, (unsigned long long)nodes, (unsigned long long)found, (unsigned long long)dig);
    std::string s = std::string("OGR_V31_CHECKPOINT_V1\n") + h;
    for (u64 id : ids) s += rec_line(done.at(id));
    s += "CANON 0\nORDER " + std::to_string(order) + "\n";
    for (const auto& st : stubs) if (done.count(st.id)) s += "PFX " + std::to_string((unsigned long long)st.id) + " " + format_spec(order, st.diffs) + "\n";
    return write_atomic(path, s, false);
}

// Sums the --out files of disjoint ranges. Refuses (exit 3) files of another engine/profile (spec_crc32 field != 'CJ1A'), different orders and stubs
// covered twice (identical files, overlapping ranges); files without PFX lines (older versions) cannot be checked and only produce a warning.
int merge_files(const std::vector<std::string>& files) {
    if (files.empty()) { fprintf(stderr, "--merge needs at least one --out file\n"); return 1; }
    u64 nodes = 0, found = 0, dig = 0, stubs = 0;
    int first_len = 0;
    std::vector<std::vector<int>> pfx;
    std::unordered_set<int> orders;
    for (const auto& path : files) {
        std::string c;
        if (!read_text_limited(path, c)) { fprintf(stderr, "cannot read %s (missing, unreadable or implausibly large)\n", path.c_str()); return 2; }
        const size_t p = c.rfind("FOOTER_CRC32 ");
        unsigned crc = 0;
        if (p == std::string::npos || std::sscanf(c.c_str() + p, "FOOTER_CRC32 0x%x", &crc) != 1 || ogr29_spec::crc32_bytes(c.data(), p) != crc) {
            fprintf(stderr, "%s: missing or bad CRC footer\n", path.c_str());
            return 2;
        }
        std::istringstream is(c.substr(0, p));
        std::string line;
        if (!std::getline(is, line) || line != "OGR_V31_CHECKPOINT_V1") { fprintf(stderr, "%s: not an ogr_search_asm result file\n", path.c_str()); return 2; }
        size_t file_recs = 0, file_pfx = 0;
        while (std::getline(is, line)) {
            if (line.compare(0, 7, "HEADER ") == 0) {
                unsigned v = 0;
                const char* q = std::strstr(line.c_str(), "spec_crc32_le=0x");
                if (!q || std::sscanf(q + 16, "%x", &v) != 1) { fprintf(stderr, "%s: malformed HEADER\n", path.c_str()); return 2; }
                if (v != SPEC_TAG) { fprintf(stderr, "ERROR: %s: written by another engine/profile (spec_crc32 0x%08X, this engine 0x%08X): refusing to merge\n", path.c_str(), v, SPEC_TAG); return 3; }
                continue;
            }
            if (line.compare(0, 6, "ORDER ") == 0) { orders.insert(std::atoi(line.c_str() + 6)); continue; }
            if (line.compare(0, 4, "PFX ") == 0) {
                unsigned long long id; int o = 0; std::vector<int> d; char* e = nullptr;
                id = std::strtoull(line.c_str() + 4, &e, 10);
                if (e == line.c_str() + 4 || *e != ' ' || !outguard::parse_prefix_strict(e + 1, o, d)) { fprintf(stderr, "%s: bad PFX line\n", path.c_str()); return 2; }
                orders.insert(o); pfx.push_back(std::move(d)); ++file_pfx;
                continue;
            }
            unsigned long long id, n, f, d; unsigned st, tag; int fl;
            if (std::sscanf(line.c_str(), "REC %llu %u %llu %llu %d 0x%llx 0x%x", &id, &st, &n, &f, &fl, &d, &tag) != 7) continue;
            if (tag != SPEC_TAG) { fprintf(stderr, "ERROR: %s: REC of another engine/profile (0x%08X): refusing to merge\n", path.c_str(), tag); return 3; }
            nodes += n; found += f; dig ^= d; ++stubs; ++file_recs;
            if (f && (first_len == 0 || fl < first_len)) first_len = fl;
        }
        if (file_pfx != file_recs) fprintf(stderr, "[merge] warning: %s has %zu records but %zu PFX lines (older version?): coverage of this file is not verified\n", path.c_str(), file_recs, file_pfx);
    }
    if (orders.size() > 1) { fprintf(stderr, "ERROR: files are of different orders\n"); return 3; }
    {
        std::string what;
        if (outguard::overlaps(pfx, what)) { fprintf(stderr, "ERROR: stub prefix %s: the inputs overlap (same file twice, overlapping ranges, or an ancestor and its descendant)\n", what.c_str()); return 3; }
    }
    printf("RESULT merged files=%zu stubs=%llu canonical_nodes=n/a stub_nodes=%llu found=%llu first_len=%d digest=0x%016llX\n", files.size(),
           (unsigned long long)stubs, (unsigned long long)nodes, (unsigned long long)found, first_len, (unsigned long long)dig);
    return 0;
}

// ---------------------------------------------------------------- the search
struct Slot {
    bool active = false;
    Rec acc;
    int depth = 0;
    std::vector<u8> st;
};

struct Job { size_t stub; const Infl* infl; };

struct Run {
    const std::vector<Stub>* stubs = nullptr;
    const cj1::LimitTable* table = nullptr;
    cj1::CycleFn fn = nullptr;
    int slice = 1 << 23;
    std::vector<Job> jobs;
    std::atomic<size_t> next{0};
    std::atomic<int> alive{0};
    std::atomic<u64> session_nodes{0};
    std::mutex mu;                                  // guards done and slots
    std::unordered_map<u64, Rec> done;
    std::vector<Slot> slots;
};

size_t state_bytes(const State& st) { return sizeof(State) - sizeof(cj1::Level) * (cj1::MAX_LEVELS - 1 - st.depth); }

void worker(Run& R, int tid) {
    State* st = new State;
    Slot& slot = R.slots[tid];
    auto publish = [&](const Rec& acc) {
        std::lock_guard<std::mutex> lk(R.mu);
        slot.active = true; slot.acc = acc; slot.depth = st->depth;
        slot.st.assign((const u8*)st, (const u8*)st + state_bytes(*st));
    };
    auto finish = [&](const Rec& acc) {
        std::lock_guard<std::mutex> lk(R.mu);
        R.done[acc.id] = acc;
        slot.active = false;
    };
    for (;;) {
        if (g_stop.load()) break;
        const size_t j = R.next.fetch_add(1);
        if (j >= R.jobs.size()) break;
        const Stub& stub = (*R.stubs)[R.jobs[j].stub];
        Rec acc; acc.id = stub.id;
        if (const Infl* f = R.jobs[j].infl) {
            std::memset(st, 0, sizeof(State));
            std::memcpy(st, f->st.data(), f->st.size());
            acc = f->acc;
        } else if (!cj1::make_state(*st, *R.table, stub.diffs.data(), (int)stub.diffs.size())) {
            finish(acc);                    // pruned by the stub's own limits: nothing to search
            continue;
        }
        publish(acc);
        for (;;) {
            int nodes = R.slice;
            st->depth = R.fn(st, &nodes, R.table->lim.data());
            acc.nodes += (u64)nodes;
            R.session_nodes.fetch_add((u64)nodes, std::memory_order_relaxed);
            bool stop_stub = false;
            if (st->depth == st->maxdepthm1 && nodes != R.slice) {          // complete ruler
                int marks[32];
                marks[0] = 0;
                for (int i = 1; i <= st->maxdepthm1; ++i) marks[i] = st->levels[i].mark;
                if (verify_ruler(marks, st->maxdepth, st->max)) {
                    if (acc.found == 0) acc.first_len = marks[st->maxdepthm1];
                    ++acc.found;
                    acc.digest ^= ogr29_spec::hash_ruler_marks(0ULL, marks, st->maxdepth);
                    stop_stub = stub.stop1;
                }
            } else if (st->depth <= st->stopdepth) {
                stop_stub = true;
            }
            if (stop_stub) { finish(acc); break; }
            publish(acc);
            if (g_stop.load()) { R.alive.fetch_sub(1); delete st; return; }   // slot keeps the published state
        }
    }
    R.alive.fetch_sub(1);
    delete st;
}

// quick throughput probe: nodes/s of a core on a copy of `start` (budget `n` nodes)
double probe(cj1::CycleFn fn, const State& start, const u16* lim, int n, u64* used) {
    State* s = new State(start);
    int nodes = n;
    const auto t0 = Clock::now();
    fn(s, &nodes, lim);
    const double dt = secs(t0, Clock::now());
    delete s;
    *used = (u64)nodes;
    return dt;
}

bool load_seed(const Args& a, std::vector<u16>& seed, int& cols, std::string& err) {
    const std::string dir = a.cache_dir.empty() ? ogr_cache::default_dir() : a.cache_dir;
    const std::string f = a.choose16.empty() ? (std::filesystem::path(dir) / "choose16.bin").string() : a.choose16;
    u32 c = 0;
    std::string e1;
    if (ogr_cache::load_choose16(f, seed, c, &e1)) {
        cols = (int)c;
        if (cols >= 15 && ogr_cache::fletcher16(seed.data(), seed.size()) != ogr_cache::FLETCHER16_CHOOSE) { err = "choose16 Fletcher-16 mismatch: " + f; return false; }
        return true;
    }
    if (a.choose16.empty()) {
        ogr_cache::Cache cache;
        std::string e2;
        const std::string tf = (std::filesystem::path(dir) / "ogr_v31_b16.tables").string();
        if (ogr_cache::load(tf.c_str(), 16, cache, &e2, 1, 4)) { seed.assign(cache.choose16, cache.choose16 + 65536 * 16); cols = 15; return true; }
        err = e1 + "; " + tf + ": " + e2;
    } else err = e1;
    return false;
}

struct Totals { u64 nodes = 0, found = 0, digest = 0; int first_len = 0; size_t completed = 0; };
Totals totals_of(const std::unordered_map<u64, Rec>& done) {
    Totals t;
    for (auto& kv : done) {
        t.nodes += kv.second.nodes; t.found += kv.second.found; t.digest ^= kv.second.digest;
        if (kv.second.found && (t.first_len == 0 || kv.second.first_len < t.first_len)) t.first_len = kv.second.first_len;
    }
    t.completed = done.size();
    return t;
}

}  // namespace

int main(int argc, char** argv) {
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
        else if (o == "--core") a.core = val();
        else if (o == "--engine") { if (std::string(val()) != "cpu") { fprintf(stderr, "this tool has only the CPU assembly engine\n"); return 1; } }
        else if (o == "--threads") a.threads = std::max(1, atoi(val()));
        else if (o == "--checkpoint") a.checkpoint = val();
        else if (o == "--checkpoint-sec") a.ckpt_sec = std::max(0.2, atof(val()));
        else if (o == "--fresh") a.fresh = true;
        else if (o == "--cleanup") a.cleanup = true;
        else if (o == "--stop-file") a.stop_file = val();
        else if (o == "--out") a.out = val();
        else if (o == "--allow-overlap") a.allow_overlap = true;
        else if (o == "--cache-dir") a.cache_dir = val();
        else if (o == "--choose16") a.choose16 = val();
        else if (o == "--idle") a.priority = 0;
        else if (o == "--normal") a.priority = 2;
        else if (o == "--quiet") a.quiet = true;
        else if (o == "--list") a.list_only = true;
        else if (o == "--slice") a.slice = std::max(1 << 10, atoi(val()));
        else if (o == "--stop-after-sec") a.stop_after = atof(val());
        else if (o == "--merge") { std::vector<std::string> fl; while (i + 1 < argc && argv[i + 1][0] != '-') fl.push_back(argv[++i]); return merge_files(fl); }
        else if (o == "-h" || o == "--help") { usage(); return 0; }
        else { fprintf(stderr, "unknown option %s\n", o.c_str()); usage(); return 1; }
    }
    if (a.core != "auto" && a.core != "generic" && a.core != "sse2" && a.core != "sse2-lzcnt") { fprintf(stderr, "--core must be auto, generic, sse2 or sse2-lzcnt\n"); return 1; }
    if (!a.range_ids.empty() && a.ranges.empty()) { fprintf(stderr, "--range needs --ranges FILE\n"); return 1; }
    if (a.threads <= 0) a.threads = (int)std::max(1u, std::thread::hardware_concurrency());
    if (a.stop_file.empty() && !a.checkpoint.empty()) a.stop_file = a.checkpoint + ".stop";

    // ---- work selection (no tables needed)
    std::vector<Stub> stubs;
    std::string err, work_desc;
    int order = a.order;
    if (!a.manifest.empty()) {
        if (!a.ranges.empty() || !a.from.empty() || !a.to.empty() || a.depth) { fprintf(stderr, "--manifest cannot be combined with --depth/--ranges/--from/--to\n"); return 1; }
        if (!read_manifest(a.manifest, stubs, order, err)) { fprintf(stderr, "FATAL: %s\n", err.c_str()); return 1; }
        if (stubs.empty()) { fprintf(stderr, "FATAL: empty manifest\n"); return 1; }
        work_desc = "manifest " + a.manifest;
    } else {
        wsel::Request rq;
        rq.order = a.order; rq.depth = a.depth; rq.ranges_file = a.ranges; rq.range_ids = a.range_ids; rq.from = a.from; rq.to = a.to;
        wsel::Selection sel;
        if (!wsel::select(rq, sel, err)) { fprintf(stderr, "FATAL: %s\n", err.c_str()); usage(); return 1; }
        order = sel.order; work_desc = sel.description;
        u64 id = 1;
        for (auto& p : sel.stubs) { Stub s; s.id = id++; s.diffs = p; stubs.push_back(std::move(s)); }
        if (stubs.empty()) { fprintf(stderr, "FATAL: the selection contains no stubs\n"); return 1; }
    }
    if (a.order && a.order != order) { fprintf(stderr, "FATAL: --order %d does not match the work (order %d)\n", a.order, order); return 1; }
    if (order < 4 || order > 29) { fprintf(stderr, "FATAL: the assembly cores support orders 4..29\n"); return 1; }
    for (auto& s : stubs) if ((int)s.diffs.size() + 1 > order - 1) { fprintf(stderr, "FATAL: stub %llu has too many gaps for order %d\n", (unsigned long long)s.id, order); return 1; }
    {   // unique ids, disjoint stubs: a stub listed twice (or under its ancestor) would silently count its nodes twice
        std::unordered_set<u64> ids;
        std::vector<std::vector<int>> pf;
        for (auto& s : stubs) {
            if (!ids.insert(s.id).second) { fprintf(stderr, "FATAL: stub id %llu appears twice in the work list\n", (unsigned long long)s.id); return 1; }
            pf.push_back(s.diffs);
        }
        std::string what;
        if (outguard::overlaps(pf, what)) {
            if (!a.allow_overlap) { fprintf(stderr, "FATAL: the work list is not disjoint: stub prefix %s is listed twice or is an ancestor of another stub (--allow-overlap to run it anyway: overlapping work is then counted twice in the raw sums)\n", what.c_str()); return 1; }
            if (!a.quiet) fprintf(stderr, "[ogr_search_asm] note: overlapping stubs (%s): the raw sums count overlapping work twice\n", what.c_str());
        }
    }
    if (!a.write_manifest.empty()) {
        FILE* f = std::fopen(a.write_manifest.c_str(), "wb");
        if (!f) { fprintf(stderr, "FATAL: cannot write %s\n", a.write_manifest.c_str()); return 1; }
        fprintf(f, "# ogr_search_asm selection: order %d, %s, %zu stubs\n", order, work_desc.c_str(), stubs.size());
        for (auto& s : stubs) fprintf(f, "%llu %s %d\n", (unsigned long long)s.id, format_spec(order, s.diffs).c_str(), s.stop1 ? 1 : 0);
        std::fclose(f);
    }
    printf("[ogr_search_asm] order=%d work=\"%s\" stubs=%zu\n", order, work_desc.c_str(), stubs.size());
    if (a.list_only) return 0;

    set_priority(a.priority);
    install_handlers();
    if (a.fresh && !a.checkpoint.empty()) for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((a.checkpoint + sfx).c_str());
    if (a.checkpoint.empty() && !a.quiet) fprintf(stderr, "[ogr_search_asm] note: no --checkpoint; an interruption loses all progress\n");

    // ---- tables
    const auto t_tab = Clock::now();
    std::vector<u16> seed;
    int cols = 0;
    if (!load_seed(a, seed, cols, err)) { fprintf(stderr, "FATAL: choose16 seed table: %s\n(run: ogr_tables choose-gen / build, or give --choose16 FILE or --cache-dir DIR)\n", err.c_str()); return 2; }
    cj1::LimitTable table;
    if (!table.build(order, seed.data(), cols, ogr_cache::PROVEN_LB, ogr_cache::TARGET_LEN)) {
        fprintf(stderr, "FATAL: choose16 has only %d of the %d columns needed for order %d\n", cols, cj1::LimitTable::columns_needed(order), order);
        return 2;
    }
    if (cols < 15 && !a.quiet) fprintf(stderr, "[ogr_search_asm] note: choose16 incomplete (%d of 15 columns); enough for order %d, but not Fletcher-16 verified\n", cols, order);

    // ---- checkpoint / resume
    const u64 fnv = manifest_fingerprint(order, stubs);
    Ckpt resumed;
    if (!a.checkpoint.empty()) {
        if (!load_checkpoint(a.checkpoint, order, resumed, err)) { fprintf(stderr, "FATAL: checkpoint: %s\n", err.c_str()); return 2; }
        if (!resumed.done.empty() || !resumed.infl.empty()) {
            if (resumed.fnv != fnv) { fprintf(stderr, "FATAL: %s was made for another selection of stubs (use --fresh to discard it)\n", a.checkpoint.c_str()); return 2; }
            std::unordered_map<u64, size_t> byid;
            for (size_t i = 0; i < stubs.size(); ++i) byid[stubs[i].id] = i;
            for (auto& kv : resumed.done) if (!byid.count(kv.first)) { fprintf(stderr, "FATAL: checkpoint stub id %llu not in the selection\n", (unsigned long long)kv.first); return 2; }
            for (auto& kv : resumed.infl) {
                if (!byid.count(kv.first)) { fprintf(stderr, "FATAL: checkpoint stub id %llu not in the selection\n", (unsigned long long)kv.first); return 2; }
                int stopdepth = -1;
                std::memcpy(&stopdepth, kv.second.st.data() + offsetof(State, stopdepth), sizeof stopdepth);
                if (stopdepth != (int)stubs[byid[kv.first]].diffs.size()) { fprintf(stderr, "FATAL: in-flight state of stub %llu does not belong to that stub\n", (unsigned long long)kv.first); return 2; }
            }
        }
    }
    Run R;
    R.stubs = &stubs; R.table = &table; R.slice = a.slice;
    R.done = resumed.done;
    for (size_t i = 0; i < stubs.size(); ++i) {                      // in-flight stubs first, then the rest in selection order
        auto it = resumed.infl.find(stubs[i].id);
        if (it != resumed.infl.end()) R.jobs.push_back({i, &it->second});
    }
    for (size_t i = 0; i < stubs.size(); ++i)
        if (!resumed.done.count(stubs[i].id) && !resumed.infl.count(stubs[i].id)) R.jobs.push_back({i, nullptr});

    // ---- core
    cj1::Core core = cj1::Core::Sse2;
    const bool lz = cpu_has_lzcnt();
    if (a.core == "generic") core = cj1::Core::Generic;
    else if (a.core == "sse2") core = cj1::Core::Sse2;
    else if (a.core == "sse2-lzcnt") {
        if (!lz) { fprintf(stderr, "FATAL: this CPU has no LZCNT; the sse2-lzcnt core would silently compute wrong shifts\n"); return 2; }
        core = cj1::Core::Sse2Lzcnt;
    } else if (lz) {                                               // auto: time both on the first stub with enough work
        for (size_t k = 0; k < R.jobs.size() && k < 16; ++k) {
            const Stub& s = stubs[R.jobs[k].stub];
            State* st = new State;
            bool ok = true;
            if (R.jobs[k].infl) { std::memset(st, 0, sizeof(State)); std::memcpy(st, R.jobs[k].infl->st.data(), R.jobs[k].infl->st.size()); }
            else ok = cj1::make_state(*st, table, s.diffs.data(), (int)s.diffs.size());
            u64 used = 0;
            if (ok) probe(cj1::core_fn(cj1::Core::Sse2), *st, table.lim.data(), 1 << 24, &used);
            if (ok && used >= (1u << 24)) {
                double t[2] = {0, 0};
                for (int round = 0; round < 2; ++round)
                    for (int c = 0; c < 2; ++c) t[c] += probe(cj1::core_fn(c ? cj1::Core::Sse2Lzcnt : cj1::Core::Sse2), *st, table.lim.data(), 1 << 24, &used);
                core = t[1] < t[0] ? cj1::Core::Sse2Lzcnt : cj1::Core::Sse2;
                delete st;
                break;
            }
            delete st;
        }
    }
    R.fn = cj1::core_fn(core);
    const double tables_sec = secs(t_tab, Clock::now());
    if (!a.quiet) printf("[Tables] limit table for order %d (max length %d) ready in %.3f s, core %s (excluded from the search time)\n", order, table.max_len, tables_sec, cj1::core_name(core));
    if (!resumed.done.empty() || !resumed.infl.empty())
        printf("[ogr_search_asm] resumed from checkpoint: %zu completed stubs, %zu in-flight stubs restored\n", resumed.done.size(), resumed.infl.size());

    // ---- run
    const int nthreads = (int)std::max<size_t>(1, std::min<size_t>((size_t)a.threads, R.jobs.size()));
    R.slots.resize(nthreads);
    R.alive = nthreads;
    u64 gen = resumed.gen;
    auto snapshot = [&]() {
        Ckpt c;
        c.fnv = fnv; c.gen = ++gen;
        std::lock_guard<std::mutex> lk(R.mu);
        c.done = R.done;
        for (auto& s : R.slots) if (s.active) { Infl f; f.acc = s.acc; f.depth = s.depth; f.st = s.st; c.infl[s.acc.id] = std::move(f); }
        return c;
    };
    auto save = [&]() {
        if (a.checkpoint.empty()) return true;
        return save_checkpoint(a.checkpoint, order, cj1::core_name(core), snapshot());
    };
    const auto t_run = Clock::now();
    std::vector<std::thread> pool;
    for (int t = 0; t < nthreads; ++t) pool.emplace_back(worker, std::ref(R), t);
    auto last_ckpt = Clock::now(), last_prog = last_ckpt;
    while (R.alive.load() > 0) {
        sleep_ms(50);
        const auto now = Clock::now();
        if (!a.stop_file.empty() && file_exists(a.stop_file)) { std::remove(a.stop_file.c_str()); g_stop = true; }
        if (a.stop_after > 0 && secs(t_run, now) >= a.stop_after) g_stop = true;
        if (secs(last_ckpt, now) >= a.ckpt_sec) { if (!save()) fprintf(stderr, "[Checkpoint] write failed\n"); last_ckpt = Clock::now(); }
        if (!a.quiet && secs(last_prog, now) >= 10.0) {
            size_t nd; { std::lock_guard<std::mutex> lk(R.mu); nd = R.done.size(); }
            const double w = secs(t_run, now);
            printf("[progress] stubs %zu/%zu  nodes this session %llu  %.1f Mnodes/s\n", nd, stubs.size(), (unsigned long long)R.session_nodes.load(), R.session_nodes.load() / w / 1e6);
            last_prog = now;
        }
    }
    for (auto& t : pool) t.join();
    const double search_sec = secs(t_run, Clock::now());
    bool interrupted = false;
    { std::lock_guard<std::mutex> lk(R.mu); interrupted = R.done.size() != stubs.size(); }
    if (!save()) { fprintf(stderr, "FATAL: cannot write checkpoint %s\n", a.checkpoint.c_str()); return 4; }

    const Totals t = totals_of(R.done);
    if (!a.out.empty() && !write_out_file(a.out, R.done, stubs, order)) { fprintf(stderr, "FATAL: cannot write %s\n", a.out.c_str()); return 4; }
    const double rate = search_sec > 0 ? (double)R.session_nodes.load() / search_sec : 0.0;
    printf("[ogr_search_asm %s] engine=asm core=%s threads=%d | order %d | stubs %zu/%zu%s\n", interrupted ? "INTERRUPTED (state saved)" : "COMPLETE", cj1::core_name(core),
           nthreads, order, t.completed, stubs.size(), interrupted ? " (partial: totals cover the completed stubs only)" : "");
    printf("  stub_nodes      : %llu   (RAW per-stub FLEGE count: depends on how the space is cut into stubs; NOT comparable with ogr_search canonical_nodes)\n", (unsigned long long)t.nodes);
    printf("  found           : %llu   first_len=%d   digest=0x%016llX\n", (unsigned long long)t.found, t.first_len, (unsigned long long)t.digest);
    printf("  tables ready    : %.3f s (excluded)   search wall: %.3f s   rate: %.1f Mnodes/s (nodes searched in this session / search wall)\n", tables_sec, search_sec, rate / 1e6);
    printf("RESULT engine=asm core=%s order=%d stubs=%zu completed=%zu canonical_nodes=n/a stub_nodes=%llu found=%llu first_len=%d digest=0x%016llX wall_sec=%.3f tables_sec=%.3f nodes_per_sec=%.0f status=%s\n",
           cj1::core_name(core), order, stubs.size(), t.completed, (unsigned long long)t.nodes, (unsigned long long)t.found, t.first_len,
           (unsigned long long)t.digest, search_sec, tables_sec, rate, interrupted ? "interrupted" : "complete");
    if (!interrupted && a.cleanup && !a.checkpoint.empty()) for (const char* sfx : {"", ".tmp", ".prev"}) std::remove((a.checkpoint + sfx).c_str());
    return interrupted ? 130 : 0;
}
