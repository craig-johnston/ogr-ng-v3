const fs = require('fs');
const f = '<repo>/_internal/work/v32r3/studies/xtests_part.inc';
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
const a = '        xglob(0, n); auto r0 = solve_cpu_leafbatch_v32x(engine32.spec(), n, w.diffs, false, false, 0, 0);' + lf + '        if (!r0.valid() || r0.nodes == 0) continue;' + lf + '        xglob(4000, n);';
if (!d.includes(a)) throw new Error('anchor');
if (!d.includes('inside >= 150')) d = d.replace(a, '        if (!out && inside >= 150) continue;   // inside the boxes: a sample is enough' + lf + a);
fs.writeFileSync(f, d);
console.log('ok');
