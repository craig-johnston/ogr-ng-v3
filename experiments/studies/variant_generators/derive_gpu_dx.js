// Group 1 on the device-head path: src/gpu/v32d_cuda_engine.cu (+ the group-1 hook of v32x, -DXGRP) -> src/gpu/v32dx_cuda_engine.cu + v32dx_gpu_search.cu.
// The hook text is taken from the generated v32x engine so that both paths carry the same code. Without -DXGRP the file is the v32d engine.
const fs = require('fs');
const root = '<repo>/';
const NL = String.fromCharCode(10), CRLF = String.fromCharCode(13, 10);
const rd = f => fs.readFileSync(root + f, 'utf8').split(CRLF).join(NL);
let d = rd('src/gpu/v32d_cuda_engine.cu');
const x = rd('src/gpu/v32x_cuda_engine.cu');
function block(src, startMarker) {
  const a = src.indexOf(startMarker);
  if (a < 0) throw new Error('marker ' + startMarker);
  const b = src.indexOf('#endif' + NL, a) + '#endif'.length + 1;
  return src.slice(a, b);
}
const hook = block(x, '#ifdef XGRP' + NL + '                bool xrj = false;');
const post = block(x, '#ifdef XGRP' + NL + '                if (xrj && ogr32x::g1_post(XGRP))');
const nodeLines = '                ++task_nodes;' + NL + '                --rem_quota;' + NL;
const anchor = nodeLines + NL + '                u32 dist_next = dist_w | list_w;' + NL + '                u32 comp_next = comp_w | dist_next;' + NL + '                int next_d    = depth + 1;' + NL + '                int child_l0  = 0;' + NL;
const k = d.indexOf('void kernel_v32_persistent_subwarp(');
const p = d.indexOf(anchor, k);
if (k < 0 || p < 0) throw new Error('kernel anchor');
d = d.slice(0, p) + hook + nodeLines + post + anchor.slice(nodeLines.length) + d.slice(p + anchor.length);
// the rules header; the stub depth guard of the root tasks (the d* placements must be made by the kernel, not by the host replay)
const inc = '#define OGR_PORT_SHIM 1';
if (!d.includes(inc)) throw new Error('include anchor');
d = d.replace(inc, inc + NL + '#include "../spec/ogr32x_rules.h"');
const rootAnchor = '                    ent[s].active = true; ent[s].item = it; order_M = it.nMarks - 1;';
if (!d.includes(rootAnchor)) throw new Error('root anchor');
d = d.replace(rootAnchor, '#ifdef XGRP' + NL + '                    if ((int)t.start_depth > ogr32x::dstar(it.nMarks - 1)) { fprintf(stderr, "FATAL: XGRP build: stub depth %d leaves the d* placements to the host replay (not supported)\\n", (int)t.start_depth - 1); std::exit(2); }' + NL + '#endif' + NL + rootAnchor);
d = d.replace('// PHASE-2 D60 COPY', '// GROUP-1 ON D60 (-DXGRP) PHASE-2 D60 COPY');
fs.writeFileSync(root + 'src/gpu/v32dx_cuda_engine.cu', d);
let e = rd('src/gpu/v32d_gpu_search.cu');
e = e.replace('#include "v32d_cuda_engine.cu"', '#include "v32dx_cuda_engine.cu"');
fs.writeFileSync(root + 'src/gpu/v32dx_gpu_search.cu', e);
console.log('written');
