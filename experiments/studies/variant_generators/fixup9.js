// group 3 in the CPU generator: template parameter XC (bit0 = C1 gap caps, bit1 = C2 stub screen)
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const f = __dirname + '/derive_cpu_x.js';
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
if (d.includes('XC')) { console.log('already'); process.exit(0); }
const marker = 'const header = `';
const i = d.indexOf(marker);
if (i < 0) throw new Error('marker');
const NL = 'String.fromCharCode(10)';
const code = [
"// ---- group 3: XC ----",
"function xrep(from, to, all) { if (!ker.includes(from)) throw new Error('XC anchor: ' + from.slice(0, 60)); ker = all ? ker.split(from).join(to) : ker.replace(from, to); }",
"xrep('int MODE = 0, int GRP = 0, int XK = 0, int XF = 0>', 'int MODE = 0, int GRP = 0, int XK = 0, int XF = 0, int XC = 0>');",
"xrep('    [[maybe_unused]] const int xdstar = ogr32x::dstar(M);', '    [[maybe_unused]] const int* const xcap = (XC & 1) ? ogr32x::caps_for(nMarks) : nullptr;' + " + NL + " + '    if constexpr (XC & 1) if (!xcap) { res.status = StubStatus::InvalidTables; return; }' + " + NL + " + '    if constexpr (XC & 2) if (stopdepth < 6) { res.status = StubStatus::InvalidTables; return; }   // the C2 screen lives in the stub replay' + " + NL + " + '    [[maybe_unused]] const int xdstar = ogr32x::dstar(M);');",
"xrep('    L[1].limit = limit_any(0ULL, 1);', '    L[1].limit = limit_any(0ULL, 1);' + " + NL + " + '    if constexpr (XC & 1) L[1].limit = std::min(L[1].limit, xcap[1]);');",
"xrep('ogr32_spec::compute_canonical_child_limit_v32(spec, ctx->late_exact[nMarks], nMarks,', 'ogr32x::compute_child_limit_x(0, spec, ctx->late_exact[nMarks], nMarks,');",
"xrep('        L[depth].mark = mark;' + " + NL + " + '        if (depth == half_depth)  half_mark  = mark;', '        L[depth].mark = mark;' + " + NL + " + '        if constexpr (XC & 2) if (ogr32x::c2_violated(M, depth, mark, max_len)) return;' + " + NL + " + '        if (depth == half_depth)  half_mark  = mark;');",
"{ const a = '                if (temp < next_lim) next_lim = temp;' + " + NL + " + '            }' + " + NL + "; let cnt = 0, idx = 0, out2 = ''; while (true) { const p = ker.indexOf(a, idx); if (p < 0) { out2 += ker.slice(idx); break; } out2 += ker.slice(idx, p) + a + '            if constexpr (XC & 1) { const int cc = mark + xcap[next_d]; if (cc < next_lim) next_lim = cc; }' + " + NL + "; idx = p + a.length; ++cnt; } if (cnt !== 2) throw new Error('XC midpoint sites ' + cnt); ker = out2; }",
"xrep('            int next_lim = (next_d == M) ? max_len : limit_s2(nd0, next_d);' + " + NL + ", '            int next_lim = (next_d == M) ? max_len : limit_s2(nd0, next_d);' + " + NL + " + '            if constexpr (XC & 1) { const int cc = mark + xcap[next_d]; if (cc < next_lim) next_lim = cc; }' + " + NL + ", true);",
"",
""].join(lf);
d = d.slice(0, i) + code + d.slice(i);
fs.writeFileSync(f, d);
console.log('ok');
