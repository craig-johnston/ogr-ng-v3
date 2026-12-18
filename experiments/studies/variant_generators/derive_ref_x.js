// Generates tools/ogr_verify/ref_engines_v32x.h from the frozen v3.2 reference (tools/ogr_verify/ref_engines_v32.h, not edited).
// Adds the round-3 group-1 hooks (src/spec/ogr32x_rules.h) before and after the node count at depth d* and the mate filter at d*+1,
// in the 384-bit and 320-bit outer loops only (d* = 13 is always below the 192-bit stage), plus an exact oracle used to audit every rejection.
const fs = require('fs');
const root = '<repo>/';
let s = fs.readFileSync(root + 'tools/ogr_verify/ref_engines_v32.h', 'utf8');
const fn = 'solve_cpu_leafbatch_v32(';
if (!s.includes(fn)) throw new Error('signature');
s = s.replace('static ConsensusResult solve_cpu_leafbatch_v32(', 'static ConsensusResult solve_cpu_leafbatch_v32x(');
s = s.replace('    bool stop_on_first = false,\n    bool allow_custom_order = false)', '    bool stop_on_first = false,\n    bool allow_custom_order = false,\n    int xgrp = 0,\n    int xfl = 0)');
s = s.replace('#include "../../src/spec/ogr32_spec.h"\n', '#include "../../src/spec/ogr32_spec.h"\n#include "../../src/spec/ogr32x_rules.h"\n#include "../../src/spec/ogr32x_spec.h"\n' + `
struct X32Stats { unsigned long long n_d1 = 0, rej_d1 = 0, n_mate = 0, rej_mate = 0, oracle_checks = 0, oracle_violations = 0, oracle_feasible_pass = 0, oracle_infeasible_pass = 0, oracle_samples = 0; };
static X32Stats g_x32_stats;
static int g_x32_oracle = 0;   // 1: audit every rejection against the exhaustive oracle, plus a 1/16 sample of the kept nodes

// Exhaustive oracle: with marks x[0..d] placed (P = x[d]), do two more marks P+u < P+v exist that keep all distances distinct, with the canonical
// midpoint bound (even type: v <= B; odd type: u + v <= B) and ceiling T? If u_fixed > 0 only that first position is examined.
static bool x32_oracle_pair(const int* x, int d, int T, bool even_type, int u_fixed) {
    const int P = x[d], B = T - 2 * P - 1;
    auto golomb_ok = [&](int m1, int m2) {
        int mk[40]; int c = 0;
        for (int i = 0; i <= d; ++i) mk[c++] = x[i];
        mk[c++] = m1; mk[c++] = m2;
        static thread_local unsigned char seen[1600];
        std::memset(seen, 0, sizeof(seen));
        for (int j = 0; j < c; ++j) for (int i = 0; i < j; ++i) { const int df = mk[j] - mk[i]; if (seen[df]) return false; seen[df] = 1; }
        return true;
    };
    for (int u = (u_fixed ? u_fixed : 1); u <= (u_fixed ? u_fixed : B); ++u) {
        if (P + u > T) break;
        const int vmax = even_type ? B : B - u;
        for (int v = u + 1; v <= vmax && P + v <= T; ++v) if (golomb_ok(P + u, P + v)) return true;
    }
    return false;
}
`);

const preCode = `
            bool xrj = false;
            if (xgrp) {
                if (depth == xdstar) {
                    ++g_x32_stats.n_d1;
                    if (ogr32x::g1_mode(xgrp)) {
                        const u64 gnd0 = d0 | l0, gnc0 = c0 | gnd0;
                        xrj = ogr32x::g1_node_reject(xgrp, xeven, max_len, mark, gnd0, gnc0, l0);
                        if (g_x32_oracle) {
                            const bool smp = xrj || ((++g_x32_stats.oracle_samples & 15) == 0 && max_len - 2 * mark - 1 <= 150);
                            if (smp) {
                            const bool feas = x32_oracle_pair(placed_marks, depth, max_len, xeven, 0);
                            ++g_x32_stats.oracle_checks;
                            if (xrj && feas) { ++g_x32_stats.oracle_violations; fprintf(stderr, "G1 VIOLATION: rejected a feasible node (grp %d, depth %d, mark %d)\\n", xgrp, depth, mark); }
                            if (!xrj && !feas) ++g_x32_stats.oracle_infeasible_pass;
                            if (!xrj && feas) ++g_x32_stats.oracle_feasible_pass;
                            }
                        }
                        if (xrj) ++g_x32_stats.rej_d1;
                        if (xrj && !ogr32x::g1_post(xgrp)) continue;
                    }
                } else if (depth == xdstar + 1 && ogr32x::g1_mate(xgrp)) {
                    const int P = placed_marks[depth - 1], u = mark - P;
                    ++g_x32_stats.n_mate;
                    const u64 pd = d0, pc = L[depth - 1].comp[0] | d0, pl = L[depth - 1].list[0];
                    if (ogr32x::g1_mate_reject(xeven, max_len - 2 * P - 1, u, ~pc, pd, pl)) {
                        ++g_x32_stats.rej_mate;
                        if (g_x32_oracle) {
                            ++g_x32_stats.oracle_checks;
                            if (x32_oracle_pair(placed_marks, depth - 1, max_len, xeven, u)) { ++g_x32_stats.oracle_violations; fprintf(stderr, "G1 VIOLATION: mate filter rejected a feasible mark (depth %d, mark %d)\\n", depth, mark); }
                        }
                        continue;
                    }
                }
            }
`;
const postCode = `            if (xrj && ogr32x::g1_post(xgrp)) continue;\n`;

// insert hooks in the first two node counts (s0_384, s1_320)
let idx = 0, n = 0, out = '';
const needle = '            ++res.nodes;\n';
while (true) {
  const p = s.indexOf(needle, idx);
  if (p < 0 || n === 2) { out += s.slice(idx); break; }
  out += s.slice(idx, p) + preCode.replace(/^\n/, '') + needle + postCode;
  idx = p + needle.length; ++n;
}
if (n !== 2) throw new Error('hook count ' + n);
s = out;
// declare d*, parity after half_depth2
s = s.replace('    const int stopdepth   = (int)stub_diffs.size();\n', '    const int stopdepth   = (int)stub_diffs.size();\n    const int xdstar      = ogr32x::dstar(M);\n    const bool xeven      = ogr32x::is_even_type(M);\n    if (xgrp && stopdepth >= xdstar) { res.status = StubStatus::InvalidTables; return res; }   // the replay does not apply the group-1 tests\n');
s = s.replace('v3.2 reference engines. Derived from', 'v3.2 reference engines WITH the round-3 group-1 hooks (experimental, xgrp = 0 is node-for-node the frozen v3.2 reference). Derived from');
s = s.split('ogr32_spec::compute_canonical_child_limit_v32(').join('ogr32x::compute_child_limit_x(xfl, ');
s = s.replace('#include "../../src/spec/ogr32x_spec.h"', '#include "../../src/spec/ogr32x_spec.h"\n#include "../../src/spec/ogr32x_count.h"');
{ const parts = s.split(String.fromCharCode(10)); let cnt = 0; for (let i = 0; i < parts.length; ++i) if (parts[i] === '            ++res.nodes;') { parts[i] = '            X3_HOOK(depth);' + String.fromCharCode(10) + parts[i]; ++cnt; } if (cnt !== 4) throw new Error('x3 hook sites ' + cnt); s = parts.join(String.fromCharCode(10)); }
{ const a1 = '    L[1].limit = spec.limit_at(nMarks, 0ULL, 1);'; if (!s.includes(a1)) throw new Error('L1'); s = s.replace(a1, a1 + String.fromCharCode(10) + '    if (ogr32x::g_xcap) L[1].limit = std::min(L[1].limit, ogr32x::g_xcap[1]);'); }
{ const a2 = '        placed_marks[depth] = mark;' + String.fromCharCode(10) + '        L[depth].mark = mark;'; if (!s.includes(a2)) throw new Error('replay'); s = s.replace(a2, a2 + String.fromCharCode(10) + '        if (ogr32x::g_xc2 && ogr32x::c2_violated(M, depth, mark, max_len)) { res.ms = 0; return res; }'); }
{ const a3 = '    const int xdstar      = ogr32x::dstar(M);'; if (!s.includes(a3)) throw new Error('guard'); s = s.replace(a3, a3 + String.fromCharCode(10) + '    if (ogr32x::g_xc2 && stopdepth < 6) { res.status = StubStatus::InvalidTables; return res; }   // C2 is applied by the stub replay only (suffixes of 24..28 marks lie at depths <= 6)'); }
{ const a4 = '    int placed_marks[32]{};'; if (!s.includes(a4)) throw new Error('pm anchor'); s = s.replace(a4, a4 + String.fromCharCode(10) + '    ogr32x::g_xpm = placed_marks;'); }
{ const parts = s.split(String.fromCharCode(10)); let cnt = 0; for (let i = 0; i < parts.length; ++i) if (parts[i] === '            X3_HOOK(depth);') { parts[i] = '            if ((ogr32x::g_xbox & 2) && depth <= ogr32x::BOX_DMAX && ogr32x::box_lo_violated(depth, mark, placed_marks)) continue;' + String.fromCharCode(10) + parts[i]; ++cnt; } if (cnt !== 4) throw new Error('box lo sites ' + cnt); s = parts.join(String.fromCharCode(10)); }
{ const a5 = 'if (ogr32x::g_xc2 && ogr32x::c2_violated(M, depth, mark, max_len)) { res.ms = 0; return res; }'; if (!s.includes(a5)) throw new Error('replay lo anchor'); s = s.replace(a5, a5 + String.fromCharCode(10) + '        if ((ogr32x::g_xbox & 2) && depth <= ogr32x::BOX_DMAX && ogr32x::box_lo_violated(depth, mark, placed_marks)) { res.ms = 0; return res; }   // replay lo'); }
{ const a6 = '    if (ogr32x::g_xcap) L[1].limit = std::min(L[1].limit, ogr32x::g_xcap[1]);'; if (!s.includes(a6)) throw new Error('L1 box'); s = s.replace(a6, a6 + String.fromCharCode(10) + '    if (ogr32x::g_xbox & 1) L[1].limit = std::min(L[1].limit, ogr32x::g_boxhi[0][1]);'); }
fs.writeFileSync(root + 'tools/ogr_verify/ref_engines_v32x.h', s);
