// xinv / xresume: mode-1/2 instantiations with XC
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const f = '<repo>/_internal/work/v32r3/studies/xtests_part.inc';
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
function rep(a, b) { if (!d.includes(a)) throw new Error('missing: ' + a.slice(0, 80)); d = d.replace(a, b); }
if (!d.includes('RM(G, K, F, C)')) {
  rep('#define RM(G, K, F) case (G) * 4 + (K) * 2 + (F): if (wide) ogr_v32_cpu::execute_champion_v32x_kernel<6, 16, MODE, G, K, F>(s, hot, u, r, rs, probe); else ogr_v32_cpu::execute_champion_v32x_kernel<5, 16, MODE, G, K, F>(s, hot, u, r, rs, probe); break;',
      '#define RM(G, K, F, C) case (G) * 4 + (K) * 2 + (F) + 1000 * (C): if (wide) ogr_v32_cpu::execute_champion_v32x_kernel<6, 16, MODE, G, K, F, C>(s, hot, u, r, rs, probe); else ogr_v32_cpu::execute_champion_v32x_kernel<5, 16, MODE, G, K, F, C>(s, hot, u, r, rs, probe); break;');
  rep('switch (code) { RM(0, 0, 0) RM(1, 0, 0) RM(2, 0, 0) RM(5, 0, 0) RM(6, 0, 0) RM(0, 1, 0) RM(0, 0, 1) RM(6, 0, 1) default:',
      'switch (code % 100000) { RM(0, 0, 0, 0) RM(1, 0, 0, 0) RM(2, 0, 0, 0) RM(5, 0, 0, 0) RM(6, 0, 0, 0) RM(0, 1, 0, 0) RM(0, 0, 1, 0) RM(6, 0, 1, 0) RM(0, 0, 0, 1) RM(0, 0, 0, 2) RM(0, 0, 0, 3) RM(0, 0, 0, 4) RM(0, 0, 0, 7) RM(2, 0, 0, 3) RM(2, 0, 0, 4) default:');
  // set the globals for these runs too
  rep('    ogr_v32_cpu::V32StubResultRecord r;\n    const auto& s = engine32.spec();\n    r.status = validate_stub(s, n, u.diffs, n < 20);', '    ogr_v32_cpu::V32StubResultRecord r;\n    const auto& s = engine32.spec();\n    xglob(code, n);\n    r.status = validate_stub(s, n, u.diffs, n < 20);');
}
fs.writeFileSync(f, d);
console.log('ok');
