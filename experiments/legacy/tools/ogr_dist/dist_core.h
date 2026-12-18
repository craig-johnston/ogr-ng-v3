// dist_core.h - weights, result files, config, merge/coverage for ogr_dist.
#pragma once
#include "dist_common.h"

// ================= weight proxy =================
// weight(p) is in units of "legal depth-P prefixes below p" (additive: weight(parent) = sum weight(children), for len<=P).
// For len(p) > P: conditional share  weight(parent) * cnt_delta(p) / sum_siblings cnt_delta  (still additive).
struct WeightCache {
    int N = 0, P = 5, delta = 2; double alpha = 0, gamma = 0; int mode = 0; std::vector<double> pwt; Str path;
    void init_pw() { pwt.clear(); if (gamma != 0) { pwt.resize(1200); for (int i = 0; i < 1200; ++i) pwt[i] = std::exp(gamma * i); } else if (alpha != 0) { pwt.resize(1200); for (int i = 0; i < 1200; ++i) pwt[i] = std::pow(i + 1.0, alpha); } }
    const double* pw() const { return pwt.empty() ? nullptr : pwt.data(); } std::unordered_map<Str, double> m; std::mutex mu; std::vector<Str> fresh;
    void load() {
        Str c; if (path.empty() || !read_all(path, c)) return; std::istringstream is(c); Str l;
        while (std::getline(is, l)) { size_t sp = l.find(' '); if (sp == Str::npos) continue; m[l.substr(0, sp)] = atof(l.c_str() + sp + 1); }
    }
    void save_new() {
        if (path.empty() || fresh.empty()) return; Str s; for (auto& k : fresh) s += k + fmt(" %.17g\n", m[k]);
        FILE* f = fopen(path.c_str(), "ab"); if (f) { fwrite(s.data(), 1, s.size(), f); fclose(f); } fresh.clear();
    }
    double get(const Pfx& p) {
        Str key = pfx_str(N, p);
        { std::lock_guard<std::mutex> lk(mu); auto it = m.find(key); if (it != m.end()) return it->second; }
        double v = compute(p);
        { std::lock_guard<std::mutex> lk(mu); if (m.emplace(key, v).second) fresh.push_back(key); }
        return v;
    }
    double compute(const Pfx& p) {
        Walk w; w.init(N); if (!w.push_all(p)) return 0;
        if ((int)p.size() <= P) { if (mode == 0) return wcount(w, P - (int)p.size(), pw()); double cn[64] = {0}; int dl = P - (int)p.size(); if (dl <= 0) return 1; level_counts(w, dl, cn); return level_weight(cn, dl, mode); }
        Pfx par(p.begin(), p.end() - 1); double wp = get(par);
        Walk q; q.init(N); q.push_all(par); double tot = 0, mine = 0; int ns = 0;
        for (int d = 1, mx = q.maxd(); d <= mx; ++d) if (q.push(d)) { ++ns; double c = wcount(q, delta, pw()); tot += c; if (d == p.back()) mine = c; q.pop(); }
        return tot > 0 ? wp * mine / tot : (ns ? wp / ns : 0);
    }
    void batch(const std::vector<Pfx>& v, int threads) {
        parallel_for(v.size(), threads, [&](size_t i) { get(v[i]); }); save_new();
    }
};

// ================= results =================
struct Row { Pfx p; bool has = false; U128 nodes; u64 found = 0; int fl = 0; u64 dig = 0; int rc = -1; };   // rc: 1 = the parent search counts this stub's root, 0 = not, -1 = unknown (no ancestor info)
struct Res {
    Str path; std::map<Str, Str> h; std::vector<Row> rows; bool agg = false, canon = false; std::vector<Pfx> anc; U128 tn; u64 tf = 0, td = 0; int tfl = 0; bool ok = false; Str err;
    Str g(const Str& k) const { auto it = h.find(k); return it == h.end() ? "" : it->second; }
    Str family() const { Str e = g("engine"); return e == "oldcore" ? "old" : "new"; }
};
static const char* RES_KEYS[] = {"kind", "order", "id", "plan_manifest_sha256", "source", "source_sha256", "engine", "engine_detail", "binary_sha256",
                                 "machine", "host_info", "start_utc", "end_utc", "wall_sec", "list_hash", "profile", "screened", "screen_kind", "screen_ceiling", nullptr};
inline void res_totals(Res& r) {
    if (r.agg) return; r.tn = U128(); r.tf = r.td = 0; r.tfl = 0;
    for (auto& x : r.rows) { r.tn += x.nodes; r.tf += x.found; r.td ^= x.dig; if (x.fl && (!r.tfl || x.fl < r.tfl)) r.tfl = x.fl; }
}
// OGRDIST_RES_3: node counts are decimal 128-bit (RES_1/_2 held 64-bit counts; an older reader rejects the new magic instead of misreading a count). Still read: RES_1, RES_2.
inline Str res_serialize(Res& r) {
    res_totals(r); int N = atoi(r.g("order").c_str());
    Str s = "OGRDIST_RES_3\n";
    for (int i = 0; RES_KEYS[i]; ++i) { Str v = r.g(RES_KEYS[i]); if (!v.empty()) s += Str(RES_KEYS[i]) + " " + v + "\n"; }
    s += "stubs " + std::to_string(r.rows.size()) + "\naggregate " + (r.agg ? "1" : "0") + "\ncanonical " + (r.canon ? "1" : "0") + "\n";
    s += "totals nodes=" + r.tn.dec() + fmt(" found=%llu first_len=%d digest=0x%016llX\n", (unsigned long long)r.tf, r.tfl, (unsigned long long)r.td);
    for (auto& x : r.rows) {
        if (x.has) s += "S " + pfx_str(N, x.p) + " " + x.nodes.dec() + fmt(" %llu %d %016llX %d\n", (unsigned long long)x.found, x.fl, (unsigned long long)x.dig, x.rc);
        else s += "S " + pfx_str(N, x.p) + " - - - -\n";
    }
    for (auto& a : r.anc) s += "A " + pfx_str(N, a) + "\n";
    s += fmt("CRC32 0x%08X\n", crc32s(s)); return s;
}
inline bool parse_hex64(const Str& t, u64& v) {
    if (t.empty() || t.size() > 16) return false; v = 0;
    for (char ch : t) { int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1; if (d < 0) return false; v = v << 4 | (u64)d; }
    return true;
}
inline bool parse_int_range(const Str& t, int lo, int hi, int& v) {   // optional '-', decimal digits only
    size_t i = t.size() && t[0] == '-' ? 1 : 0; if (i >= t.size() || t.size() - i > 9) return false; long long x = 0;
    for (; i < t.size(); ++i) { if (t[i] < '0' || t[i] > '9') return false; x = x * 10 + (t[i] - '0'); }
    if (t[0] == '-') x = -x; if (x < lo || x > hi) return false; v = (int)x; return true;
}
inline bool res_parse(const Str& c, Res& r) {
    r = Res{}; size_t p = c.rfind("CRC32 ");
    if (p == Str::npos || (p && c[p - 1] != '\n')) { r.err = "no CRC32 footer (truncated?)"; return false; }
    unsigned crc = 0; if (sscanf(c.c_str() + p, "CRC32 0x%x", &crc) != 1 || crc32s(c.substr(0, p)) != crc) { r.err = "CRC32 mismatch (corrupt)"; return false; }
    std::istringstream is(c.substr(0, p)); Str l; if (!std::getline(is, l) || (l != "OGRDIST_RES_1" && l != "OGRDIST_RES_2" && l != "OGRDIST_RES_3")) { r.err = "bad magic"; return false; }
    int N = 0; U128 tn; u64 tf = 0, td = 0; int tfl = 0; bool haveTot = false; size_t nst = 0;
    while (std::getline(is, l)) {
        if (l.rfind("S ", 0) == 0) {
            auto t = split(l); Row x; int n; if ((t.size() != 6 && t.size() != 7) || !parse_pfx(t[1], n, x.p) || n != N) { r.err = "bad S row: " + l.substr(0, 80); return false; }
            if (t.size() == 7 && !parse_int_range(t[6], -1, 1, x.rc)) { r.err = "bad S row (root flag): " + l.substr(0, 80); return false; }
            if (t[2] != "-") {
                x.has = true;
                if (!U128::parse(t[2], x.nodes) || !parse_u64(t[3], x.found) || !parse_int_range(t[4], 0, 4000, x.fl) || !parse_hex64(t[5], x.dig)) { r.err = "bad S row (values): " + l.substr(0, 80); return false; }
            }
            r.rows.push_back(x);
        } else if (l.rfind("A ", 0) == 0) {
            Pfx a; int n; if (!parse_pfx(l.substr(2), n, a) || n != N) { r.err = "bad A row: " + l.substr(0, 80); return false; } r.anc.push_back(a);
        } else if (l.rfind("totals ", 0) == 0) {
            auto t = split(l); bool ok = t.size() == 5; std::map<Str, Str> kv; for (size_t i = 1; ok && i < t.size(); ++i) { size_t e = t[i].find('='); if (e == Str::npos) ok = false; else kv[t[i].substr(0, e)] = t[i].substr(e + 1); }
            Str d = ok ? kv["digest"] : ""; if (d.rfind("0x", 0) == 0) d = d.substr(2); else ok = false;
            if (!ok || !U128::parse(kv["nodes"], tn) || !parse_u64(kv["found"], tf) || !parse_int_range(kv["first_len"], 0, 4000, tfl) || !parse_hex64(d, td)) { r.err = "bad totals"; return false; } haveTot = true;
        } else { size_t sp = l.find(' '); if (sp == Str::npos) continue; r.h[l.substr(0, sp)] = l.substr(sp + 1); if (l.rfind("order ", 0) == 0) { if (!parse_int_range(l.substr(6), 3, OGR_MAX_ORDER, N)) { r.err = "bad order"; return false; } } }
    }
    r.agg = r.g("aggregate") == "1"; r.canon = r.g("canonical") == "1"; { u64 q = 0; if (!parse_u64(r.g("stubs"), q)) { r.err = "bad stub count"; return false; } nst = (size_t)q; if ((u64)nst != q) nst = (size_t)-1; }
    if (!haveTot || nst != r.rows.size() || N < 3) { r.err = "missing totals / stub count mismatch"; return false; }
    if (r.agg) { r.tn = tn; r.tf = tf; r.td = td; r.tfl = tfl; for (auto& x : r.rows) if (x.has) { r.err = "aggregate file with per-stub values"; return false; } }
    else {
        for (auto& x : r.rows) if (!x.has) { r.err = "per-stub file with missing values"; return false; }
        res_totals(r); if (r.tn.ovf) { r.err = "node total exceeds 128 bits"; return false; } if (r.tn != tn || r.tf != tf || r.td != td || r.tfl != tfl) { r.err = "totals do not match rows"; return false; }
    }
    if (r.canon) {   // ancestor info: every row has its root flag, every listed ancestor lies strictly above some stub of this file
        if (r.agg) { r.err = "aggregate file with ancestor info"; return false; }
        std::set<Pfx> up; for (auto& x : r.rows) { if (x.rc != 0 && x.rc != 1) { r.err = "canonical file with a row without root flag"; return false; } for (size_t j = 2; j < x.p.size(); ++j) up.insert(Pfx(x.p.begin(), x.p.begin() + j)); }
        for (auto& a : r.anc) if (!up.count(a)) { r.err = "ancestor " + pfx_str(N, a) + " is not above any stub of the file"; return false; }
    } else {
        for (auto& x : r.rows) if (x.rc != -1) { r.err = "root flag in a file without canonical info"; return false; }
        if (!r.anc.empty()) { r.err = "ancestor lines in a file without canonical info"; return false; }
    }
    r.ok = true; return true;
}
inline bool res_load(const Str& path, Res& r) { Str c; if (!read_all(path, c)) { r = Res{}; r.err = "cannot read"; return false; } bool ok = res_parse(c, r); r.path = path; return ok; }

// ================= profile =================
// 31 (default): the v3.1 behaviour, unchanged. 32: the work folder is a v3.2 campaign: only OGR_V32_CHECKPOINT text files carrying the v3.2
// profile fingerprint are read, v3.1 files (text, binary or old-core) are refused, and the other way round (a v3.1 folder refuses v3.2 files by magic).
inline int g_profile = 31;
static const unsigned PROFILE_V32_FINGERPRINT = 0xD6D3B319u;   // ogr32_spec::EXPECTED_V32_B16_SPEC_CRC32

// ================= engine checkpoint readers =================
#pragma pack(push, 1)
struct V31Hdr { char magic[16]; u32 spec, bits, c1, c2, c3, c4; u64 qdig; u32 total, completed; u64 nlo, nhi, found, dig; };
struct V31Ent { u32 idx; unsigned char status, kind; unsigned short res; u64 nodes, found; int32_t fl; u32 pad; u64 dig; };
#pragma pack(pop)
static_assert(sizeof(V31Hdr) == 88 && sizeof(V31Ent) == 40, "checkpoint layout");
struct CkRec { size_t idx; Row r; unsigned status; };
// kind: 0=newgpu binary (OGR_V31_CKPT_01)  1=newcpu text (OGR_V31_CHECKPOINT_V1 / _V2, keyed by manifest id)  2=oldcore bitmap (OLDCKPT_V1)
// canon (kind 1): a V1 file written by `ogr_search --out`: every REC carries root_counted (0/1) and the ANC lines are the counted ancestors. V2 (the engine's own
// resumable checkpoint) has root_counted but no ANC list, so it is read for its per-stub results only (canon false).
// tn/tf/td: totals of the file (kind 0/1: recomputed from the records and cross-checked against the 128-bit totals of the header; kind 2: the header values).
struct CkInfo { int kind = -1; std::vector<CkRec> recs; std::vector<char> bitmap; u64 qdig = 0, mfnv = 0; size_t total = 0, completed = 0; U128 tn; u64 tf = 0, td = 0; int tfl = 0; Str err; bool canon = false; int ancN = 0; std::vector<Pfx> anc; };
static bool hdr_hex(const Str& l, const char* key, u64& v) {   // "key=0x<hex>" inside a header line
    size_t p = l.find(key); if (p == Str::npos) return false; p += strlen(key); size_t e = p; while (e < l.size() && l[e] != ' ') ++e; return parse_hex64(l.substr(p, e - p), v);
}
inline bool ck_read(const Str& c, CkInfo& k) {
    k = CkInfo{};
    if (g_profile == 32 && (c.compare(0, 15, "OGR_V31_CKPT_01") == 0 || c.compare(0, 11, "OLDCKPT_V1\n") == 0 || c.compare(0, 18, "OGR_V31_CHECKPOINT") == 0)) { k.err = "not a v3.2 result (v3.1 and old-core files are refused in a v3.2 work folder)"; return false; }
    if (c.size() >= 16 && memcmp(c.data(), "OGR_V31_CKPT_01", 15) == 0) {
        k.kind = 0; if (c.size() < sizeof(V31Hdr) + 4) { k.err = "truncated"; return false; }
        u32 sc; memcpy(&sc, c.data() + c.size() - 4, 4); if (crc32s(c.substr(0, c.size() - 4)) != sc) { k.err = "CRC32 mismatch"; return false; }
        V31Hdr h; memcpy(&h, c.data(), sizeof h); if (h.completed > c.size() / sizeof(V31Ent) || c.size() != sizeof h + (size_t)h.completed * sizeof(V31Ent) + 4) { k.err = "size mismatch"; return false; }
        k.qdig = h.qdig; k.total = h.total; k.completed = h.completed;
        for (u32 i = 0; i < h.completed; ++i) {
            V31Ent e; memcpy(&e, c.data() + sizeof h + (size_t)i * sizeof e, sizeof e); CkRec r; r.idx = e.idx; r.status = e.status;
            r.r.has = true; r.r.nodes = U128(e.nodes); r.r.found = e.found; r.r.fl = e.fl; r.r.dig = e.dig; k.recs.push_back(r);
            k.tn += r.r.nodes; k.tf += e.found; k.td ^= e.dig;
        }
        U128 hn; hn.lo = h.nlo; hn.hi = h.nhi;
        if (k.tn != hn || k.tf != h.found) { k.err = "header totals (nodes " + hn.dec() + ", found " + std::to_string((unsigned long long)h.found) + ") do not match the records (nodes " + k.tn.dec() + ")"; return false; }
        return true;
    }
    if (c.compare(0, 22, g_profile == 32 ? "OGR_V32_CHECKPOINT_V1\n" : "OGR_V31_CHECKPOINT_V1\n") == 0 || c.compare(0, 22, g_profile == 32 ? "OGR_V32_CHECKPOINT_V2\n" : "OGR_V31_CHECKPOINT_V2\n") == 0 || c.compare(0, 11, "OLDCKPT_V1\n") == 0) {
        bool old = c[0] == 'O' && c[3] == 'C'; k.kind = old ? 2 : 1; bool v1 = !old && c[20] == '1';
        size_t p = c.rfind("FOOTER_CRC32 "); unsigned crc = 0;
        if (p == Str::npos || sscanf(c.c_str() + p, "FOOTER_CRC32 0x%x", &crc) != 1 || crc32s(c.substr(0, p)) != crc) { k.err = "CRC32 mismatch"; return false; }
        std::istringstream is(c.substr(0, p)); Str l; std::getline(is, l);
        if (old) {
            if (!std::getline(is, l)) { k.err = "bad header"; return false; }
            unsigned long long fn, found, dig; size_t total, comp; int fl; char dec[48] = {0};
            if (sscanf(l.c_str(), "HEADER manifest_fnv=0x%llx total=%zu completed=%zu nodes_dec=%39s found=%llu first_len=%d xor_digest=0x%llx", &fn, &total, &comp, dec, &found, &fl, &dig) != 7 || !U128::parse(dec, k.tn)) { k.err = "bad header"; return false; }
            k.mfnv = fn; k.total = total; k.completed = comp; k.tf = found; k.tfl = fl; k.td = dig;
            if (!std::getline(is, l) || l.rfind("BITMAP ", 0) != 0) { k.err = "no bitmap"; return false; }
            if (total > (l.size() - 7) * 4) { k.err = "bitmap shorter than the stub count"; return false; }
            k.bitmap.assign(total, 0); size_t cnt = 0;
            for (size_t i = 0; i < total; i += 4) {
                char ch = l[7 + i / 4]; int v = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
                if (v < 0) { k.err = "bad bitmap digit"; return false; }
                for (int b = 0; b < 4 && i + b < total; ++b) { k.bitmap[i + b] = (v >> b) & 1; cnt += k.bitmap[i + b]; }
            }
            if (cnt != comp) { k.err = "bitmap count mismatch"; return false; }
            return true;
        }
        Str hdr; std::getline(is, hdr); bool allrc = true;
        if (g_profile == 32) { u64 fp = 0; if (!hdr_hex(hdr, "spec_crc32_le=0x", fp) || fp != PROFILE_V32_FINGERPRINT) { k.err = "profile fingerprint of the file differs from v3.2 (0xD6D3B319)"; return false; } }
        while (std::getline(is, l)) {
            if (l.compare(0, 4, "ANC ") == 0) { Pfx a; int n; if (!parse_pfx(l.substr(4), n, a)) { k.err = "bad ANC line"; return false; } if (k.ancN && n != k.ancN) { k.err = "ANC lines of different orders"; return false; } k.ancN = n; k.anc.push_back(a); continue; }
            unsigned long long sid, nodes, found, dig; unsigned st, scrc; int fl, rc = -1;
            int nf = sscanf(l.c_str(), "REC %llu %u %llu %llu %d 0x%llx 0x%x %d", &sid, &st, &nodes, &found, &fl, &dig, &scrc, &rc); if (nf < 7) continue; if (nf == 7) rc = -1;
            if (g_profile == 32 && scrc != PROFILE_V32_FINGERPRINT) { k.err = "REC fingerprint differs from v3.2"; return false; }
            CkRec r; r.idx = (size_t)sid; r.status = st; r.r.has = true; r.r.nodes = U128(nodes); r.r.found = found; r.r.fl = fl; r.r.dig = dig; r.r.rc = rc; if (rc != 0 && rc != 1) allrc = false; k.recs.push_back(r);
            k.tn += r.r.nodes; k.tf += found; k.td ^= dig;
        }
        { u64 hi, lo; if (hdr_hex(hdr, "nodes_hi=0x", hi) && hdr_hex(hdr, "nodes_lo=0x", lo)) { U128 hn; hn.hi = hi; hn.lo = lo; if (hn != k.tn) { k.err = "header totals (nodes " + hn.dec() + ") do not match the REC lines (nodes " + k.tn.dec() + "); a REC line is missing or damaged"; return false; } } }
        k.completed = k.recs.size(); k.canon = v1 && allrc; if (!k.canon) k.anc.clear(); return true;
    }
    k.err = "unknown checkpoint format"; return false;
}
inline u64 manifest_file_fnv(const Str& text) {   // = old_core_resumable manifest_fnv (every line + '\n', raw bytes)
    u64 h = 0xCBF29CE484222325ULL; std::istringstream is(text); Str l;
    while (std::getline(is, l)) { h = fnv64(l.data(), l.size(), h); h ^= '\n'; h *= 0x100000001B3ULL; } return h;
}

// Moves the ancestor information of an engine file (CkInfo::anc) into the result `r` (rows already filled): r.canon, r.anc = counted STRICT ancestors, row.rc = 1 for stub
// roots listed in ANC (the engine's ANC set is {stub roots the parent search counts} U {counted strict ancestors}). The REC root_counted field is only cross-checked (1 => listed).
inline bool canon_attach(Res& r, const CkInfo& k, int N, Str& err) {
    r.canon = false; r.anc.clear();
    if (!k.canon) { for (auto& x : r.rows) x.rc = -1; return true; }
    if (k.ancN && k.ancN != N) { err = "ANC lines are for another order"; return false; }
    std::set<Pfx> as(k.anc.begin(), k.anc.end()), roots, up;
    for (auto& x : r.rows) {
        roots.insert(x.p); bool in = as.count(x.p) > 0; if (x.rc == 1 && !in) { err = "stub " + pfx_str(N, x.p) + " has root_counted=1 but is not in the ANC list"; return false; }
        x.rc = in ? 1 : 0; for (size_t j = 2; j < x.p.size(); ++j) up.insert(Pfx(x.p.begin(), x.p.begin() + j));
    }
    for (auto& a : as) if (!roots.count(a)) { if (!up.count(a)) { err = "ANC prefix " + pfx_str(N, a) + " is not above any stub"; return false; } r.anc.push_back(a); }
    r.canon = true; return true;
}

// ================= config =================
struct Machine { Str name; std::map<Str, Str> kv; Str g(const Str& k, const Str& d = "") const { auto i = kv.find(k); return i == kv.end() ? d : i->second; } double rate() const { return atof(g("rate_mnps", "0").c_str()); } };
struct RangeCfg { Str name, machine, s, e; Pfx lo, hi; bool hasLo = false, hasHi = false; };
struct Config {
    int profile = 31; Str dir; int N = 0, K = 3, P = 0, delta = 2; double alpha = 0, gamma = 0; int mode = 0; double target_sec = 1500, npw = 0, default_rate = 0; Str plan_manifest;
    std::vector<std::pair<Str, Str>> manifests; std::vector<Machine> machines; std::vector<RangeCfg> ranges; std::map<Str, Str> templates; bool Kset = false;
    const Machine* machine(const Str& n) const { for (auto& m : machines) if (m.name == n) return &m; return nullptr; }
    int Pp() const { return P ? P : K + 2; }
    Str abs(const Str& p) const { fs::path q(p); return q.is_absolute() ? p : (fs::path(dir) / q).string(); }
};
// The config file is TRUSTED input: it names the engine binaries and command templates that `run` executes. Values are only checked for shape (numbers, names), not for intent.
inline bool safe_name(const Str& s) { if (s.empty() || s.size() > 64) return false; for (char ch : s) if (!(isalnum((unsigned char)ch) || ch == '_' || ch == '-' || ch == '.')) return false; return s[0] != '.'; }
inline bool is_hex_str(const Str& s) { for (char ch : s) if (!isxdigit((unsigned char)ch)) return false; return !s.empty(); }
inline bool cfg_load(const Str& dir, const Str& file, Config& c, Str& err, int depth = 0) {
    c = Config{}; c.dir = dir; if (depth > 4) { err = "ranges_file nesting too deep: " + file; return false; }
    Str t; if (!read_all(file, t)) { err = "cannot read config " + file; return false; }
    std::istringstream is(t); Str l; int lineno = 0;
    auto num = [&](const Str& s, double& v, double lo, double hi, const char* what) { char* e = nullptr; v = strtod(s.c_str(), &e); if (s.empty() || *e || !(v >= lo && v <= hi)) { err = Str("bad value for ") + what + ": " + s; return false; } return true; };
    auto inum = [&](const Str& s, int& v, int lo, int hi, const char* what) { double d; if (!num(s, d, lo, hi, what)) return false; v = (int)d; return true; };
    while (std::getline(is, l)) {
        ++lineno; size_t h = l.find('#'); if (h != Str::npos) l.resize(h); auto tk = split(l); if (tk.empty()) continue;
        std::map<Str, Str> kv; for (size_t i = 2; i < tk.size(); ++i) { size_t e = tk[i].find('='); if (e != Str::npos) kv[tk[i].substr(0, e)] = tk[i].substr(e + 1); }
        const Str& k = tk[0];
        if (tk.size() < 2) { err = "config line " + std::to_string(lineno) + ": key '" + k + "' without a value"; return false; }

        if (k == "order") { if (!inum(tk[1], c.N, 3, OGR_MAX_ORDER, "order")) return false; }
        else if (k == "space_depth") { if (!inum(tk[1], c.K, 1, OGR_MAX_ORDER, "space_depth")) return false; c.Kset = true; }
        else if (k == "weight_p") { if (!inum(tk[1], c.P, 0, OGR_MAX_ORDER, "weight_p")) return false; } else if (k == "weight_delta") { if (!inum(tk[1], c.delta, 0, 12, "weight_delta")) return false; }
        else if (k == "weight_alpha") { if (!num(tk[1], c.alpha, -50, 50, "weight_alpha")) return false; } else if (k == "weight_mode") { if (!inum(tk[1], c.mode, 0, 2, "weight_mode")) return false; } else if (k == "weight_gamma") { if (!num(tk[1], c.gamma, -0.5, 0.5, "weight_gamma")) return false; }
        else if (k == "chunk_target_sec") { if (!num(tk[1], c.target_sec, 0, 1e12, "chunk_target_sec")) return false; } else if (k == "nodes_per_weight") { if (!num(tk[1], c.npw, 0, 1e300, "nodes_per_weight")) return false; }
        else if (k == "default_rate_mnps") { if (!num(tk[1], c.default_rate, 0, 1e12, "default_rate_mnps")) return false; }
        else if (k == "plan_manifest") c.plan_manifest = tk[1];
        else if (k == "profile") { if (tk[1] == "v3.1") c.profile = 31; else if (tk[1] == "v3.2") c.profile = 32; else { err = "profile must be v3.1 or v3.2"; return false; } }
        else if (k == "manifest" && tk.size() >= 3) {
            Str s = tk[1]; std::transform(s.begin(), s.end(), s.begin(), ::tolower);
            if (s.size() < 8 || s.size() > 64 || !is_hex_str(s)) { err = "manifest hash '" + tk[1] + "' must be 8..64 hex characters"; return false; }
            c.manifests.push_back({s, tk[2]});
        }
        else if (k == "machine") { if (!safe_name(tk[1])) { err = "machine name '" + tk[1] + "' must be letters, digits, _ - . only"; return false; } Machine m; m.name = tk[1]; m.kv = kv; c.machines.push_back(m); }
        else if (k == "template" && tk.size() >= 3) { size_t p = l.find(tk[1], l.find("template") + 8) + tk[1].size(); while (p < l.size() && l[p] == ' ') ++p; c.templates[tk[1]] = l.substr(p); }
        else if (k == "ranges_file") {   // pull range/order/depth/gamma lines from a file written by ogr_ranges (or `gaps`)
            Config t; Str e2; Str f = fs::path(tk[1]).is_absolute() ? tk[1] : (fs::path(dir) / tk[1]).string(); if (!cfg_load(dir, f, t, e2, depth + 1)) { err = e2; return false; }
            if (t.N && c.N && t.N != c.N) { err = "ranges_file order differs from config"; return false; }
            if (!c.N) c.N = t.N; if (t.Kset && !c.Kset) { c.K = t.K; c.Kset = true; } if (t.gamma != 0 && c.gamma == 0) c.gamma = t.gamma; if (t.P && !c.P) c.P = t.P; if (t.npw > 0 && c.npw <= 0) c.npw = t.npw;
            for (auto& r : t.ranges) c.ranges.push_back(r);
        }
        else if (k == "range") { RangeCfg r; r.name = tk[1]; r.s = kv["start"]; r.e = kv["end"]; r.machine = kv["machine"]; c.ranges.push_back(r); }
        else { err = "unknown config key: " + k; return false; }
       
    }
    return true;
}
// `idx:NNN@<sha>` bounds: the sha needs >= 8 hex characters, a configured manifest line (sha >= 8 hex chars, enforced at load) must match it unambiguously, and the file's real hash is always re-checked.
inline bool manifest_by_sha(const Config& c, const Str& shaPrefix, Manifest& m, Str& err) {
    Str b = shaPrefix; std::transform(b.begin(), b.end(), b.begin(), ::tolower);
    if (b.size() < 8 || b.size() > 64 || !is_hex_str(b)) { err = "manifest hash '" + shaPrefix + "' must be 8..64 hex characters"; return false; }
    const std::pair<Str, Str>* hit = nullptr;
    for (auto& e : c.manifests) {
        const Str& a = e.first; if (a.rfind(b, 0) != 0 && b.rfind(a, 0) != 0) continue;
        if (hit && (hit->first != a || hit->second != e.second)) { err = "manifest hash prefix " + shaPrefix + " is ambiguous in config (" + hit->first.substr(0, 12) + " and " + a.substr(0, 12) + ")"; return false; }
        hit = &e;
    }
    if (!hit) { err = "no manifest with hash " + shaPrefix + " in config"; return false; }
    if (!read_manifest(c.abs(hit->second), m, err)) return false;
    if (m.sha.rfind(hit->first, 0) != 0 || m.sha.rfind(b, 0) != 0) { err = "manifest hash mismatch for " + hit->second + ": file is " + m.sha; return false; }
    return true;
}
// start/end forms: "-" (open), "N/1-2-3" prefix, "idx:NNN@<sha>" (index into a registered manifest; an index past the end = open)
inline bool resolve_bound(const Config& c, const Str& s, Pfx& p, bool& has, Str& err) {
    has = false; if (s.empty() || s == "-") return true; has = true;
    if (s.rfind("idx:", 0) == 0) {
        size_t at = s.find('@'); if (at == Str::npos) { err = "idx: needs @manifest-sha"; return false; }
        u64 i = 0; if (!parse_u64(s.substr(4, at - 4), i)) { err = "bad index in range bound " + s; return false; }
        Manifest m; if (!manifest_by_sha(c, s.substr(at + 1), m, err)) return false;
        if (i >= m.st.size()) { has = false; return true; } p = m.st[(size_t)i]; return true;
    }
    int n; if (!parse_pfx(s, n, p) || n != c.N) { err = "bad range bound " + s; return false; } return true;
}
inline bool resolve_ranges(Config& c, Str& err) {
    for (auto& r : c.ranges) if (!resolve_bound(c, r.s, r.lo, r.hasLo, err) || !resolve_bound(c, r.e, r.hi, r.hasHi, err)) return false; return true;
}
inline bool in_range(const RangeCfg& r, const Pfx& p) { return (!r.hasLo || !(p < r.lo)) && (!r.hasHi || p < r.hi); }

// ================= merge =================
struct Finding { Str lvl, msg; };
struct Merge {
    int N = 0; std::vector<Res> srcs; std::vector<Finding> f; bool fatal = false, error = false;
    std::vector<Pfx> D; std::vector<Row> prim; std::vector<int> psrc;   // unique prefixes (sorted), primary row, its source
    U128 tn; u64 tf = 0, td = 0; int tfl = 0; bool totals_complete = true; size_t dup_ident = 0, dup_overlap_agg = 0;
    bool canon_ok = false; U128 tc; u64 canon_anc = 0, canon_missing = 0; size_t dead_ends = 0;   // exact cut-independent total: tc = tn + canon_anc (distinct counted ancestors); canon_missing = stubs without ancestor info
    std::map<Str, int> src_counted;   // per source: 1 = counts in totals
    void add(const Str& lvl, const Str& msg) { f.push_back({lvl, msg}); if (lvl == "FATAL") fatal = true; if (lvl == "ERROR") error = true; }
};
inline std::set<Str> registry_load(const Str& dir) {
    std::set<Str> s; Str c; if (read_all((fs::path(dir) / "manifests.txt").string(), c)) { std::istringstream is(c); Str l; while (std::getline(is, l)) { auto t = split(l); if (!t.empty()) s.insert(t[0]); } } return s;
}
inline void registry_add(const Str& dir, const Str& sha, const Str& path, const Str& role) {
    if (registry_load(dir).count(sha)) return; append_line((fs::path(dir) / "manifests.txt").string(), sha + " " + path + " " + role);
}
inline void merge_load(const Config& cfg, Merge& M, const std::vector<Str>& extra_dirs = {}) {
    M.N = cfg.N; std::set<Str> allowed = registry_load(cfg.dir); for (auto& e : cfg.manifests) allowed.insert(e.first);   // config entries may be 8..64-char prefixes
    auto sha_ok = [&](const Str& s) { if (allowed.count(s)) return true; for (auto& a : allowed) if (a.size() < 64 && a.size() >= 8 && s.rfind(a, 0) == 0) return true; return false; };
    std::vector<Str> files;
    std::vector<Str> dirs = {(fs::path(cfg.dir) / "results").string()}; for (auto& d : extra_dirs) dirs.push_back(d);
    for (auto& d : dirs) if (fs::exists(d)) for (auto& e : fs::directory_iterator(d)) if (e.path().extension() == ".res") files.push_back(e.path().string());
    std::sort(files.begin(), files.end());
    struct Ent { Pfx p; Row r; int src; };
    std::vector<Ent> ents;
    for (auto& fp : files) {
        Res r; res_load(fp, r); Str nm = fs::path(fp).filename().string();
        if (!r.ok) { M.add("ERROR", "corrupt/invalid result file " + nm + ": " + r.err + " (ignored; its stubs are NOT counted)"); continue; }
        { const int rp = r.g("profile") == "v3.2" ? 32 : 31; if (rp != g_profile) { M.add("ERROR", "file " + nm + " belongs to profile v3." + std::to_string(rp == 32 ? 2 : 1) + ", this work folder is v3." + std::to_string(g_profile == 32 ? 2 : 1) + " (ignored; v3.1 and v3.2 results never merge)"); continue; } }
        int n = atoi(r.g("order").c_str());
        if (cfg.N && n != cfg.N) { M.add("ERROR", "file " + nm + " is for order " + std::to_string(n) + ", expected " + std::to_string(cfg.N)); continue; }
        if (!M.N) M.N = n;
        if (!allowed.empty() && !sha_ok(r.g("plan_manifest_sha256"))) { M.add("ERROR", "manifest-hash mismatch in " + nm + ": manifest " + r.g("plan_manifest_sha256").substr(0, 16) + "... is not registered for this order (rows ignored)"); continue; }
        int si = (int)M.srcs.size(); M.srcs.push_back(r);
        if (r.g("screened") == "1") M.add("NOTE", std::to_string(r.rows.size()) + " stub(s) of the space were rejected by the host-side screen (" + r.g("screen_kind") + ", certified length bound above the ceiling " + r.g("screen_ceiling") + ") and are covered by " + nm + "; they carry no node counts, so canonical nodes are n/a for this campaign (found, first length and digest are exact)");
        for (auto& x : r.rows) {
            if (!legal_prefix(n, x.p)) { M.add("FATAL", "invalid prefix " + pfx_str(n, x.p) + " in " + nm); continue; }
            ents.push_back({x.p, x, si});
        }
    }
    std::stable_sort(ents.begin(), ents.end(), [](const Ent& a, const Ent& b) { return a.p < b.p; });
    std::vector<size_t> aggOv(M.srcs.size(), 0), aggRows(M.srcs.size(), 0);
    for (auto& e : ents) if (M.srcs[e.src].agg) ++aggRows[e.src];
    auto nm = [&](int s) { return fs::path(M.srcs[s].path).filename().string(); };
    for (size_t i = 0; i < ents.size();) {
        size_t j = i; while (j < ents.size() && ents[j].p == ents[i].p) ++j;
        size_t pri = i; for (size_t k = i; k < j; ++k) if (ents[k].r.has && ents[k].r.rc >= 0) { pri = k; break; } if (!ents[pri].r.has) for (size_t k = i; k < j; ++k) if (ents[k].r.has) { pri = k; break; }
        for (size_t k = i; k < j; ++k) {
            if (k == pri) continue; const Row& a = ents[pri].r; const Row& b = ents[k].r;
            if (ents[k].src == ents[pri].src) { M.add("FATAL", "duplicate prefix " + pfx_str(M.N, ents[i].p) + " twice inside " + nm(ents[k].src)); continue; }
            if (!b.has || !a.has) { if (!b.has && M.srcs[ents[k].src].agg) ++aggOv[ents[k].src]; if (!a.has && M.srcs[ents[pri].src].agg) ++aggOv[ents[pri].src]; ++M.dup_overlap_agg; continue; }
            bool sameResult = a.found == b.found && a.fl == b.fl && a.dig == b.dig;
            bool nodesMustMatch = M.srcs[ents[k].src].family() == M.srcs[ents[pri].src].family();
            if (!sameResult || (nodesMustMatch && a.nodes != b.nodes))
                M.add("FATAL", fmt("MISMATCH for duplicate stub %s: %s (found=%llu fl=%d dig=%016llX nodes=%s) vs %s (found=%llu fl=%d dig=%016llX nodes=%s)", pfx_str(M.N, ents[i].p).c_str(),
                      nm(ents[pri].src).c_str(), (unsigned long long)a.found, a.fl, (unsigned long long)a.dig, a.nodes.dec().c_str(), nm(ents[k].src).c_str(), (unsigned long long)b.found, b.fl, (unsigned long long)b.dig, b.nodes.dec().c_str()));
            else ++M.dup_ident;
        }
        M.D.push_back(ents[i].p); M.prim.push_back(ents[pri].r); M.psrc.push_back(ents[pri].src); i = j;
    }
    for (size_t i = 0; i + 1 < M.D.size(); ++i)
        if (is_prefix_of(M.D[i], M.D[i + 1])) M.add("FATAL", "OVERLAP: " + pfx_str(M.N, M.D[i]) + " (" + nm(M.psrc[i]) + ") is an ancestor of " + pfx_str(M.N, M.D[i + 1]) + " (" + nm(M.psrc[i + 1]) + ")");
    if (M.dup_ident) M.add("INFO", std::to_string(M.dup_ident) + " duplicate stub(s) with identical results (one kept)");
    // totals: per-stub primaries + aggregate groups that are not overlapped at all; overlapped aggregate groups are dropped (totals lose their unique stubs)
    std::vector<char> counted(M.srcs.size(), 0);
    for (size_t s = 0; s < M.srcs.size(); ++s) if (M.srcs[s].agg) {
        if (aggOv[s] == 0) counted[s] = 1;
        else if (aggOv[s] >= aggRows[s]) M.add("INFO", "aggregate source " + nm((int)s) + " fully overlapped by per-stub results; excluded from totals (kept for coverage)");
        else { M.totals_complete = false; M.add("WARN", fmt("aggregate source %s partially overlapped (%zu/%zu stubs); excluded from totals => totals miss its %zu unique stubs", nm((int)s).c_str(), aggOv[s], aggRows[s], aggRows[s] - aggOv[s])); }
    } else counted[s] = 1;
    for (size_t i = 0; i < M.D.size(); ++i) if (M.prim[i].has && counted[M.psrc[i]]) { auto& r = M.prim[i]; M.tn += r.nodes; M.tf += r.found; M.td ^= r.dig; if (r.fl && (!M.tfl || r.fl < M.tfl)) M.tfl = r.fl; }
    for (size_t s = 0; s < M.srcs.size(); ++s) if (M.srcs[s].agg && counted[s]) { auto& r = M.srcs[s]; M.tn += r.tn; M.tf += r.tf; M.td ^= r.td; if (r.tfl && (!M.tfl || r.tfl < M.tfl)) M.tfl = r.tfl; }
    {   // canonical total = raw sum + distinct counted prefixes (stub roots with root flag 1, and the strict ancestors listed by the sources), each prefix once
        std::set<Pfx> anc; M.canon_missing = 0;
        for (size_t i = 0; i < M.D.size(); ++i) if (M.prim[i].has && counted[M.psrc[i]]) { if (M.prim[i].rc < 0) ++M.canon_missing; else if (M.prim[i].rc == 1) anc.insert(M.D[i]); }
        for (size_t s = 0; s < M.srcs.size(); ++s) if (counted[s] && M.srcs[s].canon) for (auto& a : M.srcs[s].anc) anc.insert(a);
        for (size_t s = 0; s < M.srcs.size(); ++s) if (counted[s] && M.srcs[s].agg) M.canon_missing += M.srcs[s].rows.size();
        M.canon_anc = anc.size(); M.tc = M.tn + U128(M.canon_anc); M.canon_ok = M.canon_missing == 0 && M.totals_complete && !M.D.empty();
    }
    if (M.tn.ovf || M.tc.ovf) { M.add("FATAL", "node total exceeds 128 bits (2^128-1 = 340282366920938463463374607431768211455): the sums are saturated and wrong"); M.canon_ok = false; }
    for (size_t s = 0; s < M.srcs.size(); ++s) M.src_counted[M.srcs[s].path] = counted[s];
}

// ================= coverage over the legal tree =================
enum { C_NONE = 0, C_PART = 1, C_FULL = 2, C_EMPTY = 3 };
struct Cov {
    int N, K; const std::vector<Pfx>& D; Walk w; Pfx cur; std::vector<Pfx> gaps;
    Cov(int n, int k, const std::vector<Pfx>& d) : N(n), K(k), D(d) { w.init(n); }
    int rec(size_t lo, size_t hi) {
        if (lo < hi && D[lo].size() == cur.size()) return C_FULL;
        if (lo == hi) { int m = w.maxd(); bool any = false; for (int d = 1; d <= m && !any; ++d) any = w.legal(d); return (!any && (int)cur.size() < K) ? C_EMPTY : C_NONE; }
        std::vector<std::pair<int, int>> st; size_t pos = lo; int m = w.maxd(); int nfull = 0, nnone = 0, npart = 0;
        for (int d = 1; d <= m; ++d) {
            if (!w.push(d)) continue; cur.push_back(d); size_t a = pos; while (pos < hi && D[pos][cur.size() - 1] == d) ++pos;
            int s = rec(a, pos); st.push_back({d, s}); cur.pop_back(); w.pop();
            nfull += s == C_FULL; nnone += s == C_NONE; npart += s == C_PART;
        }
        if (nnone + nfull + npart == 0) return (int)cur.size() < K ? C_EMPTY : C_NONE;
        if (nnone && !nfull && !npart) return C_NONE;
        // PART or FULL: report NONE children as maximal gaps
        if (nnone) for (auto& x : st) if (x.second == C_NONE) { Pfx g = cur; g.push_back(x.first); gaps.push_back(g); }
        return (nnone || npart) ? C_PART : C_FULL;
    }
    int run() { int s = rec(0, D.size()); if (s == C_NONE) gaps.push_back(Pfx()); return s; }
};

// ================= range splitting =================
struct Slice { size_t i, j; double w; };
static std::vector<Slice> split_equal(const std::vector<double>& w, const std::vector<double>& share) {   // contiguous slices, weight proportional to share
    std::vector<Slice> v; double tot = 0, ss = 0; for (double x : w) tot += x; for (double s : share) ss += s;
    size_t i = 0; double acc = 0, target = 0;
    for (size_t k = 0; k < share.size(); ++k) {
        target += tot * share[k] / ss; size_t j = i; double a = 0; if (k + 1 == share.size()) { while (j < w.size()) a += w[j++]; }
        else while (j < w.size() && acc + w[j] / 2 < target) { acc += w[j]; a += w[j]; ++j; }
        v.push_back({i, j, a}); i = j;
    }
    return v;
}
