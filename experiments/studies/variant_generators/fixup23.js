// C4 hole budget, count-only instrument: header (path bits 22..30 = windows, bit 31 = any ancestor violates), budgets loader in x3_load_caps, reporting in x3count
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
function edit(file, fn) { let d = fs.readFileSync(file, 'utf8').split(crlf).join(lf); d = fn(d); fs.writeFileSync(file, d); }
function rep(d, a, b) { if (!d.includes(a)) throw new Error('missing: ' + a.slice(0, 80)); return d.replace(a, b); }

edit('<repo>/src/spec/ogr32x_count.h', d => {
  if (d.includes('hp_valid')) return d;
  d = rep(d, '    unsigned pairmask = ~0u;', '    unsigned pairmask = ~0u;\n    bool holes = false; int hb[9] = {};   // C4: budgets of missing distances in 1..W for the windows below');
  d = rep(d, 'struct X3Stats {', `static const int X3_HW[9] = { 16, 27, 32, 37, 64, 96, 128, 160, 192 };
// C4 hole state along the current path: distance bitset (bits 1..192) and violation mask per depth, valid while the stored prefix matches
static int hp_pm[40]; static unsigned long long hp_bits[40][4]; static unsigned hp_viol[40]; static int hp_valid = 0;
static inline void x3_reset() { hp_valid = 0; }
static inline unsigned x3_hole_mask(int k, const int* pm) {   // violation of window w at the node of depth k (state test)
    int pc[9] = {};
    for (int w = 0; w < 9; ++w) {
        const int W = X3_HW[w]; int present = 0;
        for (int b = 0; b < 4; ++b) { unsigned long long m = hp_bits[k][b]; const int lo = b * 64, hi = lo + 63; if (hi < 1 || lo > W) continue; if (lo == 0) m &= ~1ULL; if (hi > W) m &= (W - lo >= 63) ? ~0ULL : ((1ULL << (W - lo + 1)) - 1ULL); present += (int)__popcnt64(m); }
        pc[w] = present;
    }
    const int r = g_x3.nm1 - k;   // marks still to place (indices k+1 .. n-1)
    unsigned v = 0;
    for (int w = 0; w < 9; ++w) {
        const int W = X3_HW[w]; int q = 0;
        for (int i = 0; i <= k; ++i) if (pm[k] - pm[i] <= W) ++q;
        const int missing = W - pc[w], allow = r * (r - 1) / 2 + r * q;
        if (missing - allow > g_x3.hb[w]) v |= 1u << w;
    }
    return v;
}
struct X3Stats {`);
  d = rep(d, '    ++g_x3s.nodes;\n    unsigned path = 0;', `    ++g_x3s.nodes;
    unsigned hole_any = 0, hole_anc = 0;
    if (g_x3.holes) {
        int j = 0; while (j < hp_valid && j < depth && hp_pm[j + 1] == pm[j + 1]) ++j;   // longest valid prefix (depth j)
        if (j > hp_valid) j = hp_valid;
        hp_pm[0] = 0; hp_bits[0][0] = hp_bits[0][1] = hp_bits[0][2] = hp_bits[0][3] = 0; hp_viol[0] = 0;
        for (int k = j + 1; k <= depth; ++k) {
            for (int b = 0; b < 4; ++b) hp_bits[k][b] = hp_bits[k - 1][b];
            for (int i = 0; i < k; ++i) { const int dd = pm[k] - pm[i]; if (dd >= 1 && dd <= 192) hp_bits[k][dd >> 6] |= 1ULL << (dd & 63); }
            hp_pm[k] = pm[k];
            hp_viol[k] = x3_hole_mask(k, pm);
        }
        hp_valid = depth;
        for (int k = 1; k <= depth; ++k) { hole_any |= hp_viol[k]; if (k < depth) hole_anc |= hp_viol[k]; }
    }
    unsigned path = 0;`);
  d = rep(d, '    ++g_x3s.hist[path];', '    path |= hole_any << 22; if (hole_anc) path |= 1u << 31;\n    ++g_x3s.hist[path];');
  return d;
});
edit('<repo>/_internal/work/v32r3/studies/xtests_part.inc', d => {
  if (d.includes('C4 budgets')) return d;
  // budgets: row max over t <= T of holesW, window 192 capped by the signed7 statement (at least 157 / 155 of the first 192 distances occur)
  d = rep(d, '    g_x3.cap = x3_caps.data(); g_x3.T = T; g_x3.nm1 = n - 1;', `    { // C4 budgets
        static const char* hn[9] = {"holes16", "holes27", "holes32", "holes37", "holes64", "holes96", "holes128", "holes160", "holes192"};
        for (int w = 0; w < 9; ++w) { const int c = col(hn[w]); int mx = 0; for (auto& r : rows) mx = std::max(mx, r[c]); g_x3.hb[w] = mx; }
        g_x3.hb[8] = std::min(g_x3.hb[8], n == 29 ? 192 - 157 : 192 - 155);
        int bad = 0; for (auto& r : read_rulers()) if ((int)r.size() == n && r.back() == T) for (int w = 0; w < 9; ++w) { std::vector<char> pr(200, 0); for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) if (r[j] - r[i] <= 192) pr[r[j] - r[i]] = 1; int miss = 0; for (int dd = 1; dd <= X3_HW[w]; ++dd) miss += !pr[dd]; if (miss > g_x3.hb[w]) ++bad; }
        check(bad == 0, "C4 budgets: witness exceeds a budget (stop and report)");
        g_x3.holes = true;
        char b2[200]; snprintf(b2, sizeof(b2), " C4 budgets (16,27,32,37,64,96,128,160,192): %d %d %d %d %d %d %d %d %d, witness inside", g_x3.hb[0], g_x3.hb[1], g_x3.hb[2], g_x3.hb[3], g_x3.hb[4], g_x3.hb[5], g_x3.hb[6], g_x3.hb[7], g_x3.hb[8]); report += b2;
    }
    g_x3.cap = x3_caps.data(); g_x3.T = T; g_x3.nm1 = n - 1;`);
  d = rep(d, '    char b[512];\n    snprintf(b, sizeof(b), "n=%d T=%d:', '    char b[512]; // report is extended by the C4 block below\n    snprintf(b, sizeof(b), "n=%d T=%d:');
  d = rep(d, '        g_x3s = X3Stats();\n        auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, 0, 0);\n        check(r.valid(), "x3 stub");', '        g_x3s = X3Stats(); x3_reset();\n        auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, 0, 0);\n        check(r.valid(), "x3 stub");');
  d = rep(d, '    printf("  by class (hi / lo alone, %%) and greedy', `    { printf("  C4 hole budget, share of v3.2 nodes removed (self included | strict descendants only):");
      for (int w = 0; w < 9; ++w) printf(" W%d %.4f", X3_HW[w], frac(1u << (22 + w)));
      printf(" | any window %.4f | strict descendants %.4f\\n", frac(0x7FC00000u), frac(1u << 31)); }
    printf("  by class (hi / lo alone, %%) and greedy`);
  return d;
});
console.log('ok');
