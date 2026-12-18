// group 3 on the GPU: -DXCAP (C1 caps in the device limit, host splitter and host replay) and -DXC2 (C2 screen in the host replay)
const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const f = __dirname + '/derive_gpu_x.js';
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
if (d.includes('XCAP')) { console.log('already'); process.exit(0); }
const marker = "s = s.replace('// Derived from src/gpu/v31_cuda_engine.cu'";
const i = d.indexOf(marker);
if (i < 0) throw new Error('marker');
const N = 'String.fromCharCode(10)';
const code = [
"// ---- group 3: XCAP / XC2 ----",
"function srep(from, to, n) { let c = 0, idx = 0, out = ''; while (true) { const p = s.indexOf(from, idx); if (p < 0) break; out += s.slice(idx, p) + to; idx = p + from.length; ++c; } if (c !== n) throw new Error('XCAP anchor count ' + c + ' for ' + from.slice(0, 60)); s = out + s.slice(idx); }",
"srep('#include \"../spec/ogr32x_rules.h\"', '#include \"../spec/ogr32x_rules.h\"' + " + N + " + '#include \"../spec/ogr32x_spec.h\"', 1);",
"srep('__constant__ int DEV_CHOOSE_BITS;', '__constant__ int DEV_CHOOSE_BITS;' + " + N + " + '__constant__ int DEV_XCAP[32][32];   // C1 caps per order (1000 = none); used with -DXCAP', 1);",
"srep('    CUDA_CHECK(cudaMemcpyToSymbol(DEV_TARGET_LEN,  spec.target_len,  sizeof(spec.target_len)));', '    CUDA_CHECK(cudaMemcpyToSymbol(DEV_TARGET_LEN,  spec.target_len,  sizeof(spec.target_len)));' + " + N + " + '    { static int xcap[32][32]; for (int a = 0; a < 32; ++a) for (int b = 0; b < 32; ++b) xcap[a][b] = 1000; for (int nm = 29; nm <= 30; ++nm) for (int b = 1; b < nm; ++b) xcap[nm][b] = ogr32x::caps_for(nm)[b]; CUDA_CHECK(cudaMemcpyToSymbol(DEV_XCAP, xcap, sizeof(xcap))); }', 1);",
"srep('        if (next_d < half_depth2) temp -= (__clz(~d0_top) + 1); // Exact 1..33 sentinel!' + " + N + " + '        if (temp < next_limit) next_limit = temp;' + " + N + " + '    }' + " + N + ", '        if (next_d < half_depth2) temp -= (__clz(~d0_top) + 1); // Exact 1..33 sentinel!' + " + N + " + '        if (temp < next_limit) next_limit = temp;' + " + N + " + '    }' + " + N + " + '#ifdef XCAP' + " + N + " + '    { const int cc = mark + DEV_XCAP[nMarks][next_d]; if (cc < next_limit) next_limit = cc; }' + " + N + " + '#endif' + " + N + ", 1);",
"srep('ogr32_spec::compute_canonical_child_limit_v32(', 'ogr32x::compute_child_limit_x(0, ', 4);",
"srep('        L[1].limit = sp.limit_at(nMarks, 0ULL, 1);', '        L[1].limit = sp.limit_at(nMarks, 0ULL, 1);' + " + N + " + '#ifdef XCAP' + " + N + " + '        ogr32x::g_xcap = ogr32x::caps_for(nMarks); L[1].limit = std::min(L[1].limit, ogr32x::g_xcap[1]);' + " + N + " + '#endif' + " + N + ", 1);",
"srep('            if ((mark += s) > L[depth].limit) { finished = true; return; }' + " + N + " + '            while (s >= 64) {', '            if ((mark += s) > L[depth].limit) { finished = true; return; }' + " + N + " + '#ifdef XC2' + " + N + " + '            if (ogr32x::c2_violated(M, depth, mark, max_len)) { finished = true; return; }' + " + N + " + '#endif' + " + N + " + '            while (s >= 64) {', 1);",
"",
""].join(lf);
d = d.slice(0, i) + code + d.slice(i);
fs.writeFileSync(f, d);
console.log('ok');
