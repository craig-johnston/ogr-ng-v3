// adds the group-3 counting hook (C1 caps, C3 long gaps) to the reference generator: every outer-stage node count calls X3_HOOK
const fs = require('fs');
const f = __dirname + '/derive_ref_x.js';
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
const marker = "fs.writeFileSync(root + 'tools/ogr_verify/ref_engines_v32x.h', s);";
if (!d.includes(marker)) throw new Error('marker');
const add = [
"// group 3 (table-derived) counting hook: cap = per-rank gap caps (cap[1..M]), thr: gap*(n-1) > 4T means long; statistics only, never changes the search",
"s = s.replace('static X32Stats g_x32_stats;', 'static X32Stats g_x32_stats;\nstruct X3Cfg { const int* cap = nullptr; int T = 0; int nm1 = 0; };\nstatic X3Cfg g_x3;\nstruct X3Stats { unsigned long long nodes = 0, c1 = 0, c3 = 0, uni = 0, self1[40] = {}, first1[40] = {}, self3[40] = {}; };\nstatic X3Stats g_x3s;\nstatic inline void x3_visit(const int* pm, int depth) {\n    ++g_x3s.nodes;\n    int first1 = 0, nlong = 0; bool adj = false, prev_long = false, v3 = false, self1 = false, self3 = false;\n    for (int dd = 1; dd <= depth; ++dd) {\n        const int gp = pm[dd] - pm[dd - 1];\n        if (!first1 && gp > g_x3.cap[dd]) first1 = dd;\n        const bool lg = (long long)gp * g_x3.nm1 > 4LL * g_x3.T;\n        if (lg) { ++nlong; if (prev_long) adj = true; }\n        if (!v3 && (nlong > 2 || adj)) { v3 = true; if (dd == depth) self3 = true; }\n        prev_long = lg;\n    }\n    if (first1) { ++g_x3s.c1; ++g_x3s.first1[first1]; if (pm[depth] - pm[depth - 1] > g_x3.cap[depth]) ++g_x3s.self1[depth]; }\n    if (v3) { ++g_x3s.c3; ++g_x3s.self3[depth]; }\n    if (first1 || v3) ++g_x3s.uni;\n}\n#define X3_HOOK(dep) do { if (g_x3.cap) x3_visit(placed_marks, (dep)); } while (0)');",
"{ const parts = s.split('\n'); let cnt = 0; for (let i = 0; i < parts.length; ++i) if (parts[i] === '            ++res.nodes;') { parts[i] = '            X3_HOOK(depth);\n' + parts[i]; ++cnt; } if (cnt !== 4) throw new Error('x3 hook sites ' + cnt); s = parts.join('\n'); }",
""].join(lf);
d = d.replace(marker, add + marker);
fs.writeFileSync(f, d);
console.log('ok');
