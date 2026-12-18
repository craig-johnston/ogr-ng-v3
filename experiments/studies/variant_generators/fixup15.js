// C5 (signed7 position boxes), built part: XC bit 4. hi limits for the classes gap, span 2 and prefix (0, k); lo skip for spans 6..9; applied for ranks <= BOX_DMAX.
// (measurement chose these classes: count-only greedy order at 29 was hi gap, hi span 2, lo span 6-9, hi prefix.)
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
function edit(file, fn) { let d = fs.readFileSync(file, 'utf8').split(crlf).join(lf); d = fn(d); fs.writeFileSync(file, d); }
function rep(d, a, b) { if (!d.includes(a)) throw new Error('missing: ' + a.slice(0, 80)); return d.replace(a, b); }
const T = __dirname;

// ---- spec generator ----
edit(T + '/derive_spec_x.js', d => {
  if (d.includes('g_xbox')) return d;
  d = rep(d, '#include "ogr32x_caps.h"', '#include "ogr32x_caps.h"\n#include "ogr32x_box.h"');
  d = rep(d, 'inline const int* g_c2span = C2_SPAN;', `inline const int* g_c2span = C2_SPAN;
// C5 (signed7 boxes), built part: bit0 = hi limits (gap, span 2, prefix), bit1 = lo skip (spans 6..9); only for ranks <= BOX_DMAX. Tables as ints, filled by box_init(n, null).
static constexpr int BOX_DMAX = 17;
inline int g_xbox = 0;
inline const int* g_xpm = nullptr;        // reference solver: placed marks of the current path (pm[0] = 0)
inline int g_boxlo[32][32], g_boxhi[32][32];
static inline void box_init(int n, bool null) {
    for (int i = 0; i < 32; ++i) for (int j = 0; j < 32; ++j) { g_boxlo[i][j] = 0; g_boxhi[i][j] = 100000; }
    if (null) return;
    for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) { g_boxlo[i][j] = n == 29 ? BOX29_LO[i][j] : BOX30_LO[i][j]; g_boxhi[i][j] = n == 29 ? BOX29_HI[i][j] : BOX30_HI[i][j]; }
}
// lo skip for the mark x[k] = mark just placed: some earlier mark i = k-9..k-6 (i >= 1) is closer than the box allows
static inline bool box_lo_violated(int k, int mark, const int* pm) {
    for (int s = 6; s <= 9; ++s) { const int i = k - s; if (i >= 1 && mark - pm[i] < g_boxlo[i][k]) return true; }
    return false;
}`);
  d = rep(d, "next_limit = cc; }   // C1: per-rank gap cap (round 3, group 3)\\n' + ruleb);",
    "next_limit = cc; }   // C1: per-rank gap cap (round 3, group 3)\\n' + '    if ((g_xbox & 1) && g_xpm && next_d <= BOX_DMAX) { int cc = mark + g_boxhi[next_d - 1][next_d]; if (next_d >= 3) { const int c2 = g_xpm[next_d - 2] + g_boxhi[next_d - 2][next_d]; if (c2 < cc) cc = c2; } if (next_d >= 2) { const int c3 = g_boxhi[0][next_d]; if (c3 < cc) cc = c3; } if (cc < next_limit) next_limit = cc; }   // C5 hi limits\\n' + ruleb);");
  return d;
});

// ---- reference generator ----
edit(T + '/derive_ref_x.js', d => {
  if (d.includes('box_lo_violated')) return d;
  const marker = "fs.writeFileSync(root + 'tools/ogr_verify/ref_engines_v32x.h', s);";
  const add = `{ const a4 = '    int placed_marks[32]{};'; if (!s.includes(a4)) throw new Error('pm anchor'); s = s.replace(a4, a4 + String.fromCharCode(10) + '    ogr32x::g_xpm = placed_marks;'); }
{ const parts = s.split(String.fromCharCode(10)); let cnt = 0; for (let i = 0; i < parts.length; ++i) if (parts[i] === '            X3_HOOK(depth);') { parts[i] = '            if ((ogr32x::g_xbox & 2) && depth <= ogr32x::BOX_DMAX && ogr32x::box_lo_violated(depth, mark, placed_marks)) continue;' + String.fromCharCode(10) + parts[i]; ++cnt; } if (cnt !== 4) throw new Error('box lo sites ' + cnt); s = parts.join(String.fromCharCode(10)); }
`;
  return d.replace(marker, add + marker);
});

// ---- CPU generator ----
edit(T + '/derive_cpu_x.js', d => {
  if (d.includes('XC & 4')) return d;
  const marker = 'const header = `';
  const i = d.indexOf(marker);
  const code = `// ---- C5: XC bit 4 ----
{
  const NL = String.fromCharCode(10);
  const hiOuter = '            if constexpr (XC & 1) { const int cc = mark + xcap[next_d]; if (cc < next_lim) next_lim = cc; }';
  const hiBox = '            if constexpr (XC & 4) if (next_d <= ogr32x::BOX_DMAX) { int cc = mark + ogr32x::g_boxhi[next_d - 1][next_d]; if (next_d >= 3) { const int c2 = L[next_d - 2].mark + ogr32x::g_boxhi[next_d - 2][next_d]; if (c2 < cc) cc = c2; } if (next_d >= 2) { const int c3 = ogr32x::g_boxhi[0][next_d]; if (c3 < cc) cc = c3; } if (cc < next_lim) next_lim = cc; }';
  const n1 = ker.split(hiOuter).length - 1;
  if (n1 !== 4) throw new Error('C5 hi sites ' + n1);
  ker = ker.split(hiOuter).join(hiOuter + NL + hiBox);
  const site = NL + '            ++nodes;' + NL;
  const loBox = '            if constexpr (XC & 4) if (depth <= ogr32x::BOX_DMAX) { bool bv_ = false; for (int s_ = 6; s_ <= 9; ++s_) { const int i_ = depth - s_; if (i_ >= 1 && mark - L[i_].mark < ogr32x::g_boxlo[i_][depth]) bv_ = true; } if (bv_) continue; }';
  const n2 = ker.split(site).length - 1;
  if (n2 !== 4) throw new Error('C5 lo sites ' + n2);
  ker = ker.split(site).join(NL + loBox + NL + '            ++nodes;' + NL);
}
`;
  return d.slice(0, i) + code + d.slice(i);
});
console.log('generators patched');
