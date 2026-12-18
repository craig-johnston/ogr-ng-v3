const fs = require('fs');
const f = __dirname + '/derive_cpu_x.js';
let d = fs.readFileSync(f, 'utf8');
const a = d.indexOf("ker = ker.replace('    u64 nodes = 0;");
const b = d.indexOf('const header = `');
if (a < 0 || b < 0) throw new Error('markers');
const rep = "ker = ker.replace('    u64 nodes = 0;\\n', '    u64 nodes = 0;\\n    [[maybe_unused]] u64 xacc = 0;\\n');\nker = ker.replace('done:\\n    res.nodes = nodes;', 'done:\\n    res.nodes = nodes;\\n    if constexpr (GRP != 0 && ogr32x::g1_noop(GRP)) g_xsink = xacc;');\n\n";
fs.writeFileSync(f, d.slice(0, a) + rep + d.slice(b));
console.log('fixed');
