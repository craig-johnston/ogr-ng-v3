// null-data controls: the same instantiation with caps = 1000 and C2 span = 0 (code path identical, nothing prunes), arm suffix 'n' (code + 100000)
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
function edit(file, fn) { let d = fs.readFileSync(file, 'utf8').split(crlf).join(lf); d = fn(d); fs.writeFileSync(file, d); }
function rep(d, a, b) { if (!d.includes(a)) throw new Error('missing: ' + a.slice(0, 80)); return d.replace(a, b); }
const lab = '<repo>/_internal/work/v32r3/studies/';
edit(__dirname + '/derive_spec_x.js', d => {
  if (d.includes('NULLCAP')) return d;
  d = rep(d, 'inline int g_xc2 = 0;', 'inline int g_xc2 = 0;\\nstatic constexpr int NULLCAP[32] = { 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000 };\\nstatic constexpr int NULLSPAN[5] = { 0, 0, 0, 0, 0 };\\ninline const int* g_c2span = C2_SPAN;');
  d = rep(d, 'T - mark < C2_SPAN[km - 24]', 'T - mark < g_c2span[km - 24]');
  return d;
});
edit(__dirname + '/derive_cpu_x.js', d => {
  if (d.includes('g_xcap : nullptr')) return d;
  return rep(d, 'ogr32x::caps_for(nMarks) : nullptr', 'ogr32x::g_xcap : nullptr');
});
edit(lab + 'xref_part.inc', d => {
  if (d.includes('NULLCAP')) return d;
  return rep(d, 'ogr32x::g_xcap = (((code / 1000) % 10) & 1) ? ogr32x::caps_for(n) : nullptr; ogr32x::g_xc2 = (((code / 1000) % 10) >> 1) & 1;',
    'const bool xnull = ((code / 100000) & 1) != 0; ogr32x::g_xcap = (((code / 1000) % 10) & 1) ? (xnull ? ogr32x::NULLCAP : ogr32x::caps_for(n)) : nullptr; ogr32x::g_xc2 = (((code / 1000) % 10) >> 1) & 1; ogr32x::g_c2span = xnull ? ogr32x::NULLSPAN : ogr32x::C2_SPAN;');
});
edit(lab + 'xarms_part.inc', d => {
  if (d.includes('xcode % 100000')) return d;
  d = rep(d, '    switch (xcode) {', '    switch (xcode % 100000) {');
  d = rep(d, "else if (*e == '_' && e[1] == 'd'", "else if (*e == 'n') nn = 1; else if (*e == '_' && e[1] == 'd'");
  d = rep(d, 'int kk = 0, ff = 0, cc = 0, dd = 0;', 'int kk = 0, ff = 0, cc = 0, dd = 0, nn = 0;');
  d = rep(d, '1000 * cc + 10000 * dd;', '1000 * cc + 10000 * dd + 100000 * nn;');
  return d;
});
console.log('ok');
