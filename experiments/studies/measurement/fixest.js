const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
let s = fs.readFileSync(__dirname + '/gpu_est.js', 'utf8').split(crlf).join(lf);
const r = (a, b) => { if (!s.includes(a)) throw new Error('missing ' + a.slice(0, 50)); s = s.replace(a, b); };
r("    const per = (a.includes('31') ? b.n31 : b.n32) * b.r;\n    for (const x of rs) { if (!x.done || x.nodes !== per) {",
  "    const exact = a === 'gp31w' || a === 'gp32' || a === 'gx0';\n    const per = (a.includes('31') ? b.n31 : b.n32) * b.r;\n    for (const x of rs) { if (!x.done || (exact && x.nodes !== per)) {");
r("    const nExact = b.scale * (a.includes('31') ? b.nw31 : b.nw32);\n    const nProp = b.scale * (a.includes('31') ? b.n31 : b.n32) / b.summ * b.c;",
  "    const nbatch = med(rs.map(x => x.nodes)) / b.r;\n    const nProp = b.scale * nbatch / b.summ * b.c;\n    const nExact = exact ? b.scale * (a.includes('31') ? b.nw31 : b.nw32) : nProp;");
fs.writeFileSync(__dirname + '/gpu_est.js', s);
console.log('ok');
