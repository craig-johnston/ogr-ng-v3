// C5: the box bound on the first mark (0, 1) at the root limit
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const T = __dirname;
function edit(file, fn) { let d = fs.readFileSync(file, 'utf8').split(crlf).join(lf); d = fn(d); fs.writeFileSync(file, d); }
edit(T + '/derive_ref_x.js', d => {
  if (d.includes('g_boxhi[0][1]')) return d;
  const marker = "fs.writeFileSync(root + 'tools/ogr_verify/ref_engines_v32x.h', s);";
  const add = "{ const a6 = '    if (ogr32x::g_xcap) L[1].limit = std::min(L[1].limit, ogr32x::g_xcap[1]);'; if (!s.includes(a6)) throw new Error('L1 box'); s = s.replace(a6, a6 + String.fromCharCode(10) + '    if (ogr32x::g_xbox & 1) L[1].limit = std::min(L[1].limit, ogr32x::g_boxhi[0][1]);'); }" + lf;
  return d.replace(marker, add + marker);
});
edit(T + '/derive_cpu_x.js', d => {
  if (d.includes('g_boxhi[0][1]')) return d;
  const marker = 'const header = `';
  const i = d.indexOf(marker);
  const code = "// ---- C5 root ----" + lf + "{ const a = '    if constexpr (XC & 1) L[1].limit = std::min(L[1].limit, xcap[1]);'; if (!ker.includes(a)) throw new Error('C5 root anchor'); ker = ker.replace(a, a + String.fromCharCode(10) + '    if constexpr (XC & 4) L[1].limit = std::min(L[1].limit, ogr32x::g_boxhi[0][1]);'); }" + lf;
  return d.slice(0, i) + code + d.slice(i);
});
console.log('ok');
