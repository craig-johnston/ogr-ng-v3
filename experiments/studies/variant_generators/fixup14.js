// replace x3count in xtests_part.inc by the box-aware version (x3count_new.inc); x3_load_caps stays
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const lab = '<repo>/_internal/work/v32r3/studies/';
let d = fs.readFileSync(lab + 'xtests_part.inc', 'utf8').split(crlf).join(lf);
const a = d.indexOf('static void x3count(int n, u64 seed, int pool, const std::string& tag) {');
const b = d.indexOf('// xneg n:');
if (a < 0 || b < 0) throw new Error('markers ' + a + ' ' + b);
const neu = fs.readFileSync(lab + 'x3count_new.inc', 'utf8').split(crlf).join(lf);
d = d.slice(0, a) + neu + d.slice(b);
fs.writeFileSync(lab + 'xtests_part.inc', d);
console.log('ok');
