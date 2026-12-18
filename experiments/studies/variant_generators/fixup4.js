const fs = require('fs');
const f = __dirname + '/derive_gpu_x.js';
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
let d = fs.readFileSync(f, 'utf8').split(crlf).join(lf);
const a = d.indexOf('const hook = `#ifdef XGRP');
const b = d.indexOf('const post = `');
if (a < 0 || b < 0) throw new Error('markers');
const hook = [
'const hook = `#ifdef XGRP',
'                bool xrj = false;',
'                if constexpr (ogr32x::g1_mode(XGRP) != 0) {',
'                    if (depth == ogr32x::dstar(M) && max_len - 2 * mark - 1 <= (ogr32x::is_even_type(M) ? 65 : 129)) {   // uniform early-out: every window is incomplete above these bounds',
'                        const u32 xdn = dist_w | list_w, xcn = comp_w | xdn;',
'                        const u64 xnc0 = ((u64)__shfl_sync(sw_mask, xcn, 0, 16) << 32) | __shfl_sync(sw_mask, xcn, 1, 16);',
'                        u64 xnd0 = 0, xl0 = 0;',
'                        if constexpr (ogr32x::g1_mode(XGRP) == ogr32x::G1_PAIR) {',
'                            xnd0 = ((u64)__shfl_sync(sw_mask, xdn, 0, 16) << 32) | __shfl_sync(sw_mask, xdn, 1, 16);',
'                            xl0  = ((u64)__shfl_sync(sw_mask, list_w, 0, 16) << 32) | __shfl_sync(sw_mask, list_w, 1, 16);',
'                        }',
'                        xrj = ogr32x::g1_node_reject(XGRP, ogr32x::is_even_type(M), max_len, mark, xnd0, xnc0, xl0);',
'                        if (!ogr32x::g1_post(XGRP) && xrj) { lead = __shfl_sync(sw_mask, __clz(~comp_w), 0, 16); continue; }',
'                    }',
'                }',
'#endif',
'`;',
''].join(lf);
d = d.slice(0, a) + hook + d.slice(b);
fs.writeFileSync(f, d);
console.log('ok');
