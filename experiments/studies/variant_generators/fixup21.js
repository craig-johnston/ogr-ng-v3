const fs = require('fs');
const f = '<repo>/_internal/work/v32r3/studies/xtests_part.inc';
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
const a = '            XCmp c; const int code = (int)a.cfg.budget;' + lf + '            xcmp_stub(c, n, gaps_of(r, ds - sback, rev), code);';
if (!d.includes(a)) throw new Error('anchor');
if (!d.includes('table-derived arms apply to orders 29 and 30 only')) d = d.replace(a, '            XCmp c; const int code = (int)a.cfg.budget;' + lf + '            if (((code / 1000) % 10) != 0 && n < 29) continue;   // table-derived arms apply to orders 29 and 30 only' + lf + '            xcmp_stub(c, n, gaps_of(r, ds - sback, rev), code);');
fs.writeFileSync(f, d);
console.log('ok');
