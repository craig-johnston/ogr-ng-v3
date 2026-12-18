// group-3 counting hook for the reference generator: include src/spec/ogr32x_count.h and call X3_HOOK before the four outer-stage node counts
const fs = require('fs');
const f = __dirname + '/derive_ref_x.js';
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
const marker = "fs.writeFileSync(root + 'tools/ogr_verify/ref_engines_v32x.h', s);";
if (!d.includes(marker)) throw new Error('marker');
if (d.includes('X3_HOOK')) { console.log('already'); process.exit(0); }
const add = [
"s = s.replace('#include \"../../src/spec/ogr32x_spec.h\"', '#include \"../../src/spec/ogr32x_spec.h\"\\n#include \"../../src/spec/ogr32x_count.h\"');",
"{ const parts = s.split(String.fromCharCode(10)); let cnt = 0; for (let i = 0; i < parts.length; ++i) if (parts[i] === '            ++res.nodes;') { parts[i] = '            X3_HOOK(depth);' + String.fromCharCode(10) + parts[i]; ++cnt; } if (cnt !== 4) throw new Error('x3 hook sites ' + cnt); s = parts.join(String.fromCharCode(10)); }",
""].join(lf);
d = d.replace(marker, add + marker);
fs.writeFileSync(f, d);
console.log('ok');
