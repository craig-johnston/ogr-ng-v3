// group 3 plumbing: C1 gap caps and C2 stub screen in the spec / reference / CPU generators
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
function edit(file, fn) { let d = fs.readFileSync(file, 'utf8').split(crlf).join(lf); d = fn(d); fs.writeFileSync(file, d); }
function must(d, a) { if (!d.includes(a)) throw new Error('missing: ' + a.slice(0, 70)); }
const T = __dirname;
// ---- spec generator ----
edit(T + '/derive_spec_x.js', d => {
  if (d.includes('g_xcap')) return d;
  const a = "const old = 'return late_gate(";
  must(d, a);
  d = d.replace(a, "const ruleb = '    // Rule (b): ExactRem1 when';\nif (!fn.includes(ruleb)) throw new Error('rule b anchor');\nfn = fn.replace(ruleb, '    if (g_xcap) { const int cc = mark + g_xcap[next_d]; if (cc < next_limit) next_limit = cc; }   // C1: per-rank gap cap (round 3, group 3)\\n' + ruleb);\n" + a);
  d = d.replace('namespace ogr32x {\nusing namespace ogr32_spec;', 'namespace ogr32x {\nusing namespace ogr32_spec;\n#include "ogr32x_caps.h"\n// C1 caps for the running order (nullptr: off) and the C2 stub screen switch; read-only during a search\ninline const int* g_xcap = nullptr;\ninline int g_xc2 = 0;\nstatic inline const int* caps_for(int nMarks) { return nMarks == 29 ? CAP29 : nMarks == 30 ? CAP30 : nullptr; }\n// C2: true when the placed mark x[d] (d marks placed after x[0]) leaves a suffix of M - d + 1 marks (24..28) shorter than allowed\nstatic inline bool c2_violated(int M, int d, int mark, int T) { const int km = M - d + 1; return km >= 24 && km <= 28 && T - mark < C2_SPAN[km - 24]; }');
  return d;
});
console.log('spec gen ok');
// ---- reference generator ----
edit(T + '/derive_ref_x.js', d => {
  if (d.includes('c2_violated')) return d;
  const marker = "fs.writeFileSync(root + 'tools/ogr_verify/ref_engines_v32x.h', s);";
  must(d, marker);
  const add = [
    "{ const a1 = '    L[1].limit = spec.limit_at(nMarks, 0ULL, 1);'; if (!s.includes(a1)) throw new Error('L1'); s = s.replace(a1, a1 + String.fromCharCode(10) + '    if (ogr32x::g_xcap) L[1].limit = std::min(L[1].limit, ogr32x::g_xcap[1]);'); }",
    "{ const a2 = '        placed_marks[depth] = mark;' + String.fromCharCode(10) + '        L[depth].mark = mark;'; if (!s.includes(a2)) throw new Error('replay'); s = s.replace(a2, a2 + String.fromCharCode(10) + '        if (ogr32x::g_xc2 && ogr32x::c2_violated(M, depth, mark, max_len)) { res.ms = 0; return res; }'); }",
    "{ const a3 = '    const int xdstar      = ogr32x::dstar(M);'; if (!s.includes(a3)) throw new Error('guard'); s = s.replace(a3, a3 + String.fromCharCode(10) + '    if (ogr32x::g_xc2 && stopdepth < 6) { res.status = StubStatus::InvalidTables; return res; }   // C2 is applied by the stub replay only (suffixes of 24..28 marks lie at depths <= 6)'); }",
    ""].join(lf);
  return d.replace(marker, add + marker);
});
console.log('ref gen ok');
