const fs = require('fs');
const f = '<repo>/_internal/work/v32r3/studies/xtests_part.inc';
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
const a = 'if (r1.nodes == 0 && r1.found == 0) ++zero; else ++bad; }';
if (!d.includes(a)) throw new Error('anchor');
if (!d.includes('XNEG5DBG')) d = d.replace(a, 'if (r1.nodes == 0 && r1.found == 0) ++zero; else { ++bad; static int dbg = 0; if (dbg++ < 4) { printf("XNEG5DBG nodes %llu found %llu stub:", (unsigned long long)r1.nodes, (unsigned long long)r1.found); for (int s : w.diffs) printf(" %d", s); printf(" | violations:"); for (int k = 1; k < (int)pm.size() && k <= 17; ++k) for (int i = 0; i < k; ++i) { const int c = x3_class(i, k), wd = pm[k] - pm[i]; if ((c == 0 || c == 1 || c == 2) && wd > g_x3.hi[i][k]) printf(" hi(%d,%d) %d>%d", i, k, wd, g_x3.hi[i][k]); if (c == 5 && i >= 1 && wd < g_x3.lo[i][k]) printf(" lo(%d,%d) %d<%d", i, k, wd, g_x3.lo[i][k]); } printf("\\n"); } } }');
fs.writeFileSync(f, d);
console.log('ok');
