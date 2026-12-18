// Generates src/gpu/v32x_cuda_engine.cu and src/gpu/v32x_gpu_search.cu from the frozen v3.2 GPU engine (src/gpu/v32_cuda_engine.cu and
// v32_gpu_search.cu, not edited). The production SubWarp-16 persistent kernel gets the round-3 group-1 hooks (positions / pair test, before or
// after the node count) compiled in by -DXGRP=<GRP> (src/spec/ogr32x_rules.h bit layout; the mate filter is not ported: it lost on the CPU).
// Without -DXGRP the file is the v3.2 engine. A guard refuses stubs whose host split depth would leave the d* placements to the host splitter.
const fs = require('fs');
const root = '<repo>/';
let s = fs.readFileSync(root + 'src/gpu/v32_cuda_engine.cu', 'utf8');
function rep(from, to, n = 1) {
  let c = 0, idx = 0, out = '';
  while (true) { const p = s.indexOf(from, idx); if (p < 0) break; out += s.slice(idx, p) + to; idx = p + from.length; if (++c === n) break; }
  if (c !== n) throw new Error('anchor count ' + c + ' for: ' + from.slice(0, 70));
  s = out + s.slice(idx);
}
rep('#define NOMINMAX\n#include <windows.h>', '#define NOMINMAX\n#include <windows.h>\n#include "../spec/ogr32x_rules.h"');
// host split guard
rep('        split_depth   = (custom_split > 0) ? std::max(min_sp, custom_split) : def_sp;\n',
    '        split_depth   = (custom_split > 0) ? std::max(min_sp, custom_split) : def_sp;\n#ifdef XGRP\n        if (min_sp > ogr32x::dstar(M)) { fprintf(stderr, "FATAL: XGRP build: stub depth %d leaves the d* placements to the host splitter (not supported)\\n", stopdepth); std::exit(2); }\n        split_depth = std::min(split_depth, ogr32x::dstar(M));\n#endif\n');
// kernel hook, SubWarp-16 branch (first occurrence of the node count with the dist_next/comp_next/child_l0 context)
const anchor = '                ++task_nodes;\n                --rem_quota;\n\n                u32 dist_next = dist_w | list_w;\n                u32 comp_next = comp_w | dist_next;\n                int next_d    = depth + 1;\n                int child_l0  = 0;\n';
const hook = `#ifdef XGRP
                bool xrj = false;
                if constexpr (ogr32x::g1_mode(XGRP) != 0) {
                    if (depth == ogr32x::dstar(M) && max_len - 2 * mark - 1 <= (ogr32x::is_even_type(M) ? 65 : 129)) {   // uniform early-out: every window is incomplete above these bounds
                        const u32 xdn = dist_w | list_w, xcn = comp_w | xdn;
                        const u64 xnc0 = ((u64)__shfl_sync(sw_mask, xcn, 0, 16) << 32) | __shfl_sync(sw_mask, xcn, 1, 16);
                        u64 xnd0 = 0, xl0 = 0;
                        if constexpr (ogr32x::g1_mode(XGRP) == ogr32x::G1_PAIR) {
                            xnd0 = ((u64)__shfl_sync(sw_mask, xdn, 0, 16) << 32) | __shfl_sync(sw_mask, xdn, 1, 16);
                            xl0  = ((u64)__shfl_sync(sw_mask, list_w, 0, 16) << 32) | __shfl_sync(sw_mask, list_w, 1, 16);
                        }
                        xrj = ogr32x::g1_node_reject(XGRP, ogr32x::is_even_type(M), max_len, mark, xnd0, xnc0, xl0);
                        if (!ogr32x::g1_post(XGRP) && xrj) { lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16); continue; }
                    }
                }
#endif
`;
const post = `#ifdef XGRP
                if (xrj && ogr32x::g1_post(XGRP)) {
                    if (rem_quota <= 0) break;
                    lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16);
                    continue;
                }
#endif
`;
{
  const p = s.indexOf(anchor);
  if (p < 0) throw new Error('kernel anchor');
  const cnt = s.split(anchor).length - 1;
  if (cnt < 1) throw new Error('anchor count');
  const nodeLines = '                ++task_nodes;\n                --rem_quota;\n';
  const rest = anchor.slice(nodeLines.length);
  s = s.slice(0, p) + hook + nodeLines + post + rest + s.slice(p + anchor.length);
}
// ---- group 3: XCAP / XC2 ----
function srep(from, to, n) { let c = 0, idx = 0, out = ''; while (true) { const p = s.indexOf(from, idx); if (p < 0) break; out += s.slice(idx, p) + to; idx = p + from.length; ++c; } if (c !== n) throw new Error('XCAP anchor count ' + c + ' for ' + from.slice(0, 60)); s = out + s.slice(idx); }
srep('#include "../spec/ogr32x_rules.h"', '#include "../spec/ogr32x_rules.h"' + String.fromCharCode(10) + '#include "../spec/ogr32x_spec.h"', 1);
srep('__constant__ int DEV_CHOOSE_BITS;', '__constant__ int DEV_CHOOSE_BITS;' + String.fromCharCode(10) + '__constant__ int DEV_XCAP[32][32];   // C1 caps per order (1000 = none); used with -DXCAP', 1);
srep('    CUDA_CHECK(cudaMemcpyToSymbol(DEV_TARGET_LEN,  spec.target_len,  sizeof(spec.target_len)));', '    CUDA_CHECK(cudaMemcpyToSymbol(DEV_TARGET_LEN,  spec.target_len,  sizeof(spec.target_len)));' + String.fromCharCode(10) + '    { static int xcap[32][32]; for (int a = 0; a < 32; ++a) for (int b = 0; b < 32; ++b) xcap[a][b] = 1000; for (int nm = 29; nm <= 30; ++nm) for (int b = 1; b < nm; ++b) xcap[nm][b] = ogr32x::caps_for(nm)[b]; CUDA_CHECK(cudaMemcpyToSymbol(DEV_XCAP, xcap, sizeof(xcap))); }', 1);
srep('        if (next_d < half_depth2) temp -= (__clz(~d0_top) + 1); // Exact 1..33 sentinel!' + String.fromCharCode(10) + '        if (temp < next_limit) next_limit = temp;' + String.fromCharCode(10) + '    }' + String.fromCharCode(10), '        if (next_d < half_depth2) temp -= (__clz(~d0_top) + 1); // Exact 1..33 sentinel!' + String.fromCharCode(10) + '        if (temp < next_limit) next_limit = temp;' + String.fromCharCode(10) + '    }' + String.fromCharCode(10) + '#ifdef XCAP' + String.fromCharCode(10) + '    { const int cc = mark + DEV_XCAP[nMarks][next_d]; if (cc < next_limit) next_limit = cc; }' + String.fromCharCode(10) + '#endif' + String.fromCharCode(10), 1);
srep('ogr32_spec::compute_canonical_child_limit_v32(', 'ogr32x::compute_child_limit_x(0, ', 4);
srep('        L[1].limit = sp.limit_at(nMarks, 0ULL, 1);', '        L[1].limit = sp.limit_at(nMarks, 0ULL, 1);' + String.fromCharCode(10) + '#ifdef XCAP' + String.fromCharCode(10) + '        ogr32x::g_xcap = ogr32x::caps_for(nMarks); L[1].limit = std::min(L[1].limit, ogr32x::g_xcap[1]);' + String.fromCharCode(10) + '#endif' + String.fromCharCode(10), 1);
srep('            if ((mark += s) > L[depth].limit) { finished = true; return; }' + String.fromCharCode(10) + '            while (s >= 64) {', '            if ((mark += s) > L[depth].limit) { finished = true; return; }' + String.fromCharCode(10) + '#ifdef XC2' + String.fromCharCode(10) + '            if (ogr32x::c2_violated(M, depth, mark, max_len)) { finished = true; return; }' + String.fromCharCode(10) + '#endif' + String.fromCharCode(10) + '            while (s >= 64) {', 1);

s = s.replace('// Derived from src/gpu/v31_cuda_engine.cu', '// ROUND-3 EXPERIMENTAL copy of src/gpu/v32_cuda_engine.cu with group-1 hooks (-DXGRP). Derived from src/gpu/v31_cuda_engine.cu');
fs.writeFileSync(root + 'src/gpu/v32x_cuda_engine.cu', s);
let e = fs.readFileSync(root + 'src/gpu/v32_gpu_search.cu', 'utf8');
e = e.replace('#include "v32_cuda_engine.cu"', '#include "v32x_cuda_engine.cu"');
fs.writeFileSync(root + 'src/gpu/v32x_gpu_search.cu', e);
console.log('written');
