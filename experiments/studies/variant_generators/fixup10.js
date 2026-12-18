// lab plumbing for group 3: arm suffixes c (C1 caps) and v (C2 screen); code = 1000 * XC + (GRP * 4 + XK * 2 + XF)
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const lab = '<repo>/_internal/work/v32r3/studies/';
function edit(file, fn) { let d = fs.readFileSync(lab + file, 'utf8').split(crlf).join(lf); d = fn(d); fs.writeFileSync(lab + file, d); }
function rep(d, a, b, all) { if (!d.includes(a)) throw new Error('missing: ' + a.slice(0, 70)); return all ? d.split(a).join(b) : d.replace(a, b); }
edit('xarms_part.inc', d => {
  if (d.includes('xglob')) return d;
  d = rep(d, 'static V31StubResultRecord runx(int xcode, int n, const std::vector<int>& gaps) {',
    'static void xglob(int code, int n) { ogr32x::g_xcap = ((code / 1000) & 1) ? ogr32x::caps_for(n) : nullptr; ogr32x::g_xc2 = ((code / 1000) >> 1) & 1; }\nstatic V31StubResultRecord runx(int xcode, int n, const std::vector<int>& gaps) {\n    xglob(xcode, n);');
  d = rep(d, '#define RX(G, K, F) case (G) * 4 + (K) * 2 + (F): if (wide) ogr_v32_cpu::execute_champion_v32x_kernel<6, 16, 0, G, K, F>(s, hot, u, r); else ogr_v32_cpu::execute_champion_v32x_kernel<5, 16, 0, G, K, F>(s, hot, u, r); break;',
    '#define RX(G, K, F, C) case (G) * 4 + (K) * 2 + (F) + 1000 * (C): if (wide) ogr_v32_cpu::execute_champion_v32x_kernel<6, 16, 0, G, K, F, C>(s, hot, u, r); else ogr_v32_cpu::execute_champion_v32x_kernel<5, 16, 0, G, K, F, C>(s, hot, u, r); break;');
  // old (G,K,F) entries become (G,K,F,0)
  d = d.replace(/RX\((\d+), (\d+), (\d+)\)/g, 'RX($1, $2, $3, 0)');
  d = rep(d, "        default: check(false, \"x arm not instantiated: \" + std::to_string(xcode));",
    "        RX(0, 0, 0, 1) RX(0, 0, 0, 2) RX(0, 0, 0, 3) RX(2, 0, 0, 1) RX(2, 0, 0, 3) RX(6, 0, 0, 3)\n        default: check(false, \"x arm not instantiated: \" + std::to_string(xcode));");
  d = rep(d, "int kk = 0, ff = 0; for (; *e; ++e) { if (*e == 'k') kk = 1; else if (*e == 'f') ff = 1; else return false; }\n    a.name = spec; a.kind = 10; a.cfg.budget = g * 4 + kk * 2 + ff;",
    "int kk = 0, ff = 0, cc = 0; for (; *e; ++e) { if (*e == 'k') kk = 1; else if (*e == 'f') ff = 1; else if (*e == 'c') cc |= 1; else if (*e == 'v') cc |= 2; else return false; }\n    a.name = spec; a.kind = 10; a.cfg.budget = g * 4 + kk * 2 + ff + 1000 * cc;");
  d = rep(d, 'const int code = (int)arms[ai].cfg.budget, grp = code / 4, xf = code & 1;', 'const int code = (int)arms[ai].cfg.budget, base = code % 1000, grp = base / 4, xf = base & 1;');
  d = rep(d, 'auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, *g, false, n < 20, grp, xf);', 'xglob(code, n); auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, *g, false, n < 20, grp, xf);');
  return d;
});
edit('xtests_part.inc', d => {
  if (d.includes('xglob(0, n)')) return d;
  d = rep(d, 'const int grp = code / 4, xf = code & 1;', 'const int base = code % 1000, grp = base / 4, xf = base & 1;');
  d = rep(d, 'auto r0 = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, 0, 0);', 'xglob(0, n); auto r0 = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, 0, 0);');
  d = rep(d, 'auto rx = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, grp, xf);', 'xglob(code, n); auto rx = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, grp, xf);');
  d = rep(d, 'auto r = solve_cpu_leafbatch_v32x(engine32.spec(), nn, g, false, nn < 20, code / 4, code & 1);', 'xglob(code, nn); auto r = solve_cpu_leafbatch_v32x(engine32.spec(), nn, g, false, nn < 20, (code % 1000) / 4, code & 1);');
  // C1/C3 counting must run with the instruments only (no limits): globals off
  d = rep(d, 'std::string rep; x3_load_caps(n, rep);', 'xglob(0, n); std::string rep; x3_load_caps(n, rep);');
  return d;
});
edit('xref_part.inc', d => {
  if (d.includes('xglob')) return d;
  d = rep(d, 'auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, code / 4, code & 1);', 'xglob(code, n); auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, (code % 1000) / 4, code & 1);');
  return d;
});
console.log('ok');
