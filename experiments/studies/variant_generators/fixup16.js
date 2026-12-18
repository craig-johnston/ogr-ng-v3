// C5 plumbing: replay (reference and CPU kernel), lab globals and arms
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
function edit(file, fn) { let d = fs.readFileSync(file, 'utf8').split(crlf).join(lf); d = fn(d); fs.writeFileSync(file, d); }
function rep(d, a, b) { if (!d.includes(a)) throw new Error('missing: ' + a.slice(0, 80)); return d.replace(a, b); }
const T = __dirname, lab = '<repo>/_internal/work/v32r3/studies/';
edit(T + '/derive_ref_x.js', d => {
  if (d.includes('replay lo')) return d;
  const marker = "fs.writeFileSync(root + 'tools/ogr_verify/ref_engines_v32x.h', s);";
  const add = `{ const a5 = 'if (ogr32x::g_xc2 && ogr32x::c2_violated(M, depth, mark, max_len)) { res.ms = 0; return res; }'; if (!s.includes(a5)) throw new Error('replay lo anchor'); s = s.replace(a5, a5 + String.fromCharCode(10) + '        if ((ogr32x::g_xbox & 2) && depth <= ogr32x::BOX_DMAX && ogr32x::box_lo_violated(depth, mark, placed_marks)) { res.ms = 0; return res; }   // replay lo'); }
`;
  return d.replace(marker, add + marker);
});
edit(T + '/derive_cpu_x.js', d => {
  if (d.includes('xpm_')) return d;
  const marker = 'const header = `';
  const i = d.indexOf(marker);
  const code = `// ---- C5 replay ----
{
  const NL = String.fromCharCode(10);
  const a = '        if constexpr (XC & 2) if (ogr32x::c2_violated(M, depth, mark, max_len)) return;';
  if (ker.split(a).length - 1 !== 1) throw new Error('C5 replay anchor');
  ker = ker.replace(a, a + NL + '        if constexpr (XC & 4) { xpm_[depth] = mark; if (depth <= ogr32x::BOX_DMAX) { bool bv_ = false; for (int s_ = 6; s_ <= 9; ++s_) { const int i_ = depth - s_; if (i_ >= 1 && mark - xpm_[i_] < ogr32x::g_boxlo[i_][depth]) bv_ = true; } if (bv_) return; } }');
  const b = '    [[maybe_unused]] const int xdstar = ogr32x::dstar(M);';
  if (!ker.includes(b)) throw new Error('C5 xpm anchor');
  ker = ker.replace(b, '    [[maybe_unused]] int xpm_[32] = {0};' + NL + '    if constexpr (XC & 4) ogr32x::g_xpm = xpm_;' + NL + b);
}
`;
  return d.slice(0, i) + code + d.slice(i);
});
edit(lab + 'xref_part.inc', d => {
  if (d.includes('box_init')) return d;
  return rep(d, 'ogr32x::g_c2span = xnull ? ogr32x::NULLSPAN : ogr32x::C2_SPAN;', 'ogr32x::g_c2span = xnull ? ogr32x::NULLSPAN : ogr32x::C2_SPAN; ogr32x::g_xbox = ((((code / 1000) % 10) >> 2) & 1) ? 3 : 0; if (ogr32x::g_xbox) ogr32x::box_init(n, xnull);');
});
edit(lab + 'xarms_part.inc', d => {
  if (d.includes("*e == 'b'")) return d;
  d = rep(d, "else if (*e == 'n') nn = 1;", "else if (*e == 'b') cc |= 4; else if (*e == 'n') nn = 1;");
  d = rep(d, '        default: check(false, "x arm not instantiated: " + std::to_string(xcode));', '        RX(0, 0, 0, 4) RX(0, 0, 0, 6) RX(0, 0, 0, 7) RX(2, 0, 0, 4) RX(2, 0, 0, 7)\n        default: check(false, "x arm not instantiated: " + std::to_string(xcode));');
  return d;
});
console.log('ok');
