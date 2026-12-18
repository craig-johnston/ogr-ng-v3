const fs = require('fs');
const f = '<repo>/_internal/work/v32r3/PHASE1_RESULTS.md';
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
function rep(a, b) { if (!d.includes(a)) throw new Error('missing ' + a); d = d.replace(a, b); }
rep('| 0.963 [0.945..0.995] | 0.899 |', '| 0.963 [0.945..0.995] | 0.894 |');
rep('| 0.958 [0.951..0.969] | 0.976 |', '| 0.958 [0.951..0.969] | 0.975 |');
rep('| **0.948** [0.944..0.949] | 0.853 |', '| **0.948** [0.944..0.949] | 0.848 |');
rep('| 0.956 [0.951..0.962] | 0.947 |', '| 0.956 [0.951..0.962] | 0.946 |');
rep('| 0.944 [0.940..0.957] | 0.930 |', '| 0.944 [0.940..0.957] | 0.929 |');
rep('| 0.983 | 0.987 / 0.997 | 0.986 [0.981..0.990] / 0.997 |', '| 0.983 | 0.997 / 0.987 | 0.986 [0.981..0.990] / 0.997 |');
rep('within noise (0.990) | optional |', 'within noise (+2.5% against a control whose rounds span 0.954-0.994) (0.990) | optional |');
fs.writeFileSync(f, d);
console.log('ok');
