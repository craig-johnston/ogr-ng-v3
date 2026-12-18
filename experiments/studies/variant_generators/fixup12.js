// layout-lottery control: a dummy template parameter XD (no effect on the code) gives identical kernels different instantiations
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
function edit(file, fn) { let d = fs.readFileSync(file, 'utf8').split(crlf).join(lf); d = fn(d); fs.writeFileSync(file, d); }
function rep(d, a, b) { if (!d.includes(a)) throw new Error('missing: ' + a.slice(0, 70)); return d.replace(a, b); }
const lab = '<repo>/_internal/work/v32r3/studies/';
edit(__dirname + '/derive_cpu_x.js', d => d.includes('XD') ? d : rep(d, "'int MODE = 0, int GRP = 0, int XK = 0, int XF = 0, int XC = 0>');", "'int MODE = 0, int GRP = 0, int XK = 0, int XF = 0, int XC = 0, int XD = 0>');"));
edit(lab + 'xref_part.inc', d => {
  if (d.includes('% 10) & 1')) return d;
  return rep(d, 'ogr32x::g_xcap = ((code / 1000) & 1) ? ogr32x::caps_for(n) : nullptr; ogr32x::g_xc2 = ((code / 1000) >> 1) & 1;', 'ogr32x::g_xcap = (((code / 1000) % 10) & 1) ? ogr32x::caps_for(n) : nullptr; ogr32x::g_xc2 = (((code / 1000) % 10) >> 1) & 1;');
});
edit(lab + 'xarms_part.inc', d => {
  if (d.includes('RXD(')) return d;
  d = rep(d, '#define RX(G, K, F, C) case (G) * 4 + (K) * 2 + (F) + 1000 * (C): if (wide) ogr_v32_cpu::execute_champion_v32x_kernel<6, 16, 0, G, K, F, C>(s, hot, u, r); else ogr_v32_cpu::execute_champion_v32x_kernel<5, 16, 0, G, K, F, C>(s, hot, u, r); break;',
    '#define RXD(G, K, F, C, D) case (G) * 4 + (K) * 2 + (F) + 1000 * (C) + 10000 * (D): if (wide) ogr_v32_cpu::execute_champion_v32x_kernel<6, 16, 0, G, K, F, C, D>(s, hot, u, r); else ogr_v32_cpu::execute_champion_v32x_kernel<5, 16, 0, G, K, F, C, D>(s, hot, u, r); break;\n#define RX(G, K, F, C) RXD(G, K, F, C, 0)');
  let lot = '';
  for (const g of [0, 2]) for (const c of [0, 3]) for (const dd of [1, 2, 3]) lot += 'RXD(' + g + ', 0, 0, ' + c + ', ' + dd + ') ';
  for (const c of [1, 2]) for (const dd of [1, 2, 3]) lot += 'RXD(0, 0, 0, ' + c + ', ' + dd + ') ';
  d = rep(d, '        default: check(false, "x arm not instantiated: " + std::to_string(xcode));', '        ' + lot + '\n        default: check(false, "x arm not instantiated: " + std::to_string(xcode));');
  d = rep(d, "else if (*e == 'v') cc |= 2; else return false; }", "else if (*e == 'v') cc |= 2; else if (*e == '_' && e[1] == 'd' && isdigit((unsigned char)e[2])) { dd = e[2] - '0'; e += 2; } else return false; }");
  d = rep(d, 'int kk = 0, ff = 0, cc = 0;', 'int kk = 0, ff = 0, cc = 0, dd = 0;');
  d = rep(d, 'a.cfg.budget = g * 4 + kk * 2 + ff + 1000 * cc;', 'a.cfg.budget = g * 4 + kk * 2 + ff + 1000 * cc + 10000 * dd;');
  return d;
});
console.log('ok');
