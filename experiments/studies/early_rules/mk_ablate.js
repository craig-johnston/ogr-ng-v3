// Builds studies/k2/abl: a copy of the current v3.2 scalar spec with environment switches for rule ablation (node counts only, scalar reference).
// ABL bits: 1 K-th zero-slot, 2 trim_outer, 4 midpoint bounds, 8 min_hk floor, 16 hk tail trim, 32 late gate (all k), 64 rule (c) lookahead gates
const fs = require('fs'), path = require('path');
const root = path.resolve(__dirname, '../../../..');
const dst = path.join(__dirname, 'k2/abl');
fs.mkdirSync(path.join(dst, 'src/spec'), { recursive: true });
fs.mkdirSync(path.join(dst, 'tools/ogr_verify'), { recursive: true });
for (const f of ['ogr29_canonical_spec.h', 'table_cache.h', 'ogr32_spec.h', 'ogr32_late_bank_0.inc']) fs.copyFileSync(path.join(root, 'src/spec', f), path.join(dst, 'src/spec', f));
for (const f of ['ref_engines.h', 'ref_engines_v32.h']) fs.copyFileSync(path.join(root, 'tools/ogr_verify', f), path.join(dst, 'tools/ogr_verify', f));
fs.copyFileSync(path.join(__dirname, 'refnodes.cpp'), path.join(dst, 'refnodes.cpp'));
fs.copyFileSync(path.join(__dirname, 'k2/orig/b.cmd'), path.join(dst, 'b.cmd'));
const p = path.join(dst, 'src/spec/ogr32_spec.h');
let s = fs.readFileSync(p, 'utf8');
function sub(a, b) { if (!s.includes(a)) throw new Error('missing: ' + a.slice(0, 80)); s = s.replace(a, () => b); }
sub('static inline int compute_canonical_child_limit_v32(', 'static inline int abl_bits() { static int v = getenv("ABL") ? atoi(getenv("ABL")) : 0; return v; }\nstatic inline int compute_canonical_child_limit_v32(');
sub('if (mark + fb_nc > next_limit) return 0;\n\n    // Rule (d)', 'if (!(abl_bits() & 64) && mark + fb_nc > next_limit) return 0;\n\n    // Rule (d)');
sub('hk = prev_avail_W(nc, r_max, W_bmap);', 'hk = (abl_bits() & 16) ? r_max : prev_avail_W(nc, r_max, W_bmap);');
sub('if (hk < min_hk) return 0;', 'if (!(abl_bits() & 8) && hk < min_hk) return 0;');
sub('int trim_outer = eff_max - spec.minlen(nd[0], k - 1);\n            if (trim_outer < next_limit) next_limit = trim_outer;', 'int trim_outer = eff_max - spec.minlen(nd[0], k - 1);\n            if (!(abl_bits() & 2) && trim_outer < next_limit) next_limit = trim_outer;');
sub('if (next_d > half_depth && next_d <= half_depth2) {\n                int tmp = eff_max - 1 - half_mark', 'if (abl_bits() & 4) {\n            } else if (next_d > half_depth && next_d <= half_depth2) {\n                int tmp = eff_max - 1 - half_mark');
sub('        // K-th Zero-Slot from `hk` downwards across `[1 .. hk]`:\n        int rem_q = k;', '        // K-th Zero-Slot from `hk` downwards across `[1 .. hk]`:\n        if (abl_bits() & 1) goto after_kth;\n        {\n        int rem_q = k;');
sub('        if (mark + r_kth < next_limit) {\n            next_limit = mark + r_kth;\n            if (mark + fb_nc > next_limit) return 0;\n        }\n    }', '        if (mark + r_kth < next_limit) {\n            next_limit = mark + r_kth;\n            if (mark + fb_nc > next_limit) return 0;\n        }\n        }\n        after_kth:;\n    }');
sub('if (bank && late_applies(next_d, half_depth2, k)) {', 'if (bank && !(abl_bits() & 32) && late_applies(next_d, half_depth2, k)) {');
fs.writeFileSync(p, s);
console.log('ok');
