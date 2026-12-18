// Generates src/cpu/ogr_v32x_champion.h from the frozen v3.2 CPU core (src/cpu/ogr_v32_champion.h, not edited):
//   execute_champion_v32x_kernel<OUTER_WORDS, CHOOSE_BITS, MODE, GRP, XK>  (copy of the kernel with the round-3 hooks)
//   refine_stage2_reg_v32x<IS_128, CHOOSE_BITS, XK>                        (copy of the stage-2 refiner with the K-th shortcut)
// GRP: group-1 variant (src/spec/ogr32x_rules.h); XK bit0: skip the K-th free-slot selection when it cannot narrow the limit (count preserving).
const fs = require('fs');
const root = '<repo>/';
const s = fs.readFileSync(root + 'src/cpu/ogr_v32_champion.h', 'utf8');
function cut(startMarker, endMarker) {
  const a = s.indexOf(startMarker); if (a < 0) throw new Error('start ' + startMarker);
  const b = s.indexOf(endMarker, a); if (b < 0) throw new Error('end ' + endMarker);
  return s.slice(a, b);
}
let ref = cut('template <bool IS_128, int CHOOSE_BITS = 16>\nstatic __forceinline bool refine_stage2_reg_v32(', '// ============================================================================\n// Compile-Time Width-Specialized');
let outer = cut('template <int OUTER_WORDS, int CHOOSE_BITS = 16>\nstatic __forceinline int eval_outer_child_v32_cold(', '// Inline Stage-2 register child refiner');
let gate = cut('static __declspec(noinline) bool late_gate_avx2(', '// Cold out-of-line WT evaluator for Stage 2');
let ker = cut('template <int OUTER_WORDS, int CHOOSE_BITS = 16, int MODE = 0>\nstatic __declspec(noinline) void execute_champion_v32_kernel(', '// ============================================================================\n// V32ChampionEngine');

// ---- refiner with the K-th shortcut ----
ref = ref.replace('template <bool IS_128, int CHOOSE_BITS = 16>\nstatic __forceinline bool refine_stage2_reg_v32(', 'template <bool IS_128, int CHOOSE_BITS = 16, int XK = 0, int XF = 0>\nstatic __forceinline bool refine_stage2_reg_v32x(');
const NOSKIP = '0x7fffffff';
let nrep = 0;
// single word: b0 = pdep(k-th), reject if missing, max_pos
ref = ref.replace(/( *)u64 b0 = _pdep_u64\(1ULL << \(k - 1\), z0\);\n *if \(!b0\) return false;\n *max_pos = cur_mark \+ 64 - ctz64_hw\(b0\);/g, (m, ind) => {
  ++nrep;
  return `${ind}if (XK && xk_ge(next_lim - cur_mark, z0) >= k) max_pos = ${NOSKIP};\n${ind}else {\n${ind}    u64 b0 = _pdep_u64(1ULL << (k - 1), z0);\n${ind}    if (!b0) return false;\n${ind}    max_pos = cur_mark + 64 - ctz64_hw(b0);\n${ind}}`;
});
// two words (z1 crossing, z0 crossing) with pc1 known
ref = ref.replace(/( *)if \(k <= pc1\) \{\n *max_pos = cur_mark \+ 128 - ctz64_hw\(_pdep_u64\(1ULL << \(k - 1\), z1\)\);\n *\} else \{\n *u64 b0 = _pdep_u64\(1ULL << \(k - pc1 - 1\), z0\);\n *if \(!b0\) return false;\n *max_pos = cur_mark \+ 64 - ctz64_hw\(b0\);\n *\}/g, (m, ind) => {
  ++nrep;
  return `${ind}if (k <= pc1) {\n${ind}    if (XK && next_lim - cur_mark <= 65) max_pos = ${NOSKIP};\n${ind}    else max_pos = cur_mark + 128 - ctz64_hw(_pdep_u64(1ULL << (k - 1), z1));\n${ind}} else {\n${ind}    if (XK && next_lim - cur_mark <= 65 && pc1 + xk_ge(next_lim - cur_mark, z0) >= k) max_pos = ${NOSKIP};\n${ind}    else {\n${ind}        u64 b0 = _pdep_u64(1ULL << (k - pc1 - 1), z0);\n${ind}        if (!b0) return false;\n${ind}        max_pos = cur_mark + 64 - ctz64_hw(b0);\n${ind}    }\n${ind}}`;
});
// three words
ref = ref.replace(/( *)if \(k <= pc2\) \{\n *max_pos = cur_mark \+ 192 - ctz64_hw\(_pdep_u64\(1ULL << \(k - 1\), z2\)\);\n *\} else \{\n *int rem = k - pc2;\n *int pc1 = popcnt64_hw\(z1\);\n *if \(rem <= pc1\) \{\n *max_pos = cur_mark \+ 128 - ctz64_hw\(_pdep_u64\(1ULL << \(rem - 1\), z1\)\);\n *\} else \{\n *u64 b0 = _pdep_u64\(1ULL << \(rem - pc1 - 1\), z0\);\n *if \(!b0\) return false;\n *max_pos = cur_mark \+ 64 - ctz64_hw\(b0\);\n *\}\n *\}/g, (m, ind) => {
  ++nrep;
  return `${ind}if (k <= pc2) {\n${ind}    if (XK && next_lim - cur_mark <= 129) max_pos = ${NOSKIP};\n${ind}    else max_pos = cur_mark + 192 - ctz64_hw(_pdep_u64(1ULL << (k - 1), z2));\n${ind}} else {\n${ind}    int rem = k - pc2;\n${ind}    int pc1 = popcnt64_hw(z1);\n${ind}    if (rem <= pc1) {\n${ind}        if (XK && next_lim - cur_mark <= 65) max_pos = ${NOSKIP};\n${ind}        else max_pos = cur_mark + 128 - ctz64_hw(_pdep_u64(1ULL << (rem - 1), z1));\n${ind}    } else {\n${ind}        if (XK && next_lim - cur_mark <= 65 && pc1 + xk_ge(next_lim - cur_mark, z0) >= rem) max_pos = ${NOSKIP};\n${ind}        else {\n${ind}            u64 b0 = _pdep_u64(1ULL << (rem - pc1 - 1), z0);\n${ind}            if (!b0) return false;\n${ind}            max_pos = cur_mark + 64 - ctz64_hw(b0);\n${ind}        }\n${ind}    }\n${ind}}`;
});
ref = ref.replace('late_gate_avx2(ctx, ctx->late[LATE_BANK_INDEX][k], ', 'late_gate_avx2x<XF>(ctx, ctx->late[LATE_BANK_INDEX][k], g_late_fx[k], ');
if (!ref.includes('late_gate_avx2x<XF>')) throw new Error('refiner gate patch');
if (nrep !== 6) throw new Error('refiner patterns replaced ' + nrep + ' (expected 6: 3 single-word, 2 two-word, 1 three-word)');

// ---- gate with the floors ----
gate = gate.replace('static __declspec(noinline) bool late_gate_avx2(const V32HotContext* __restrict ctx, const LateBundle& q, int h,', 'template <int XF>\nstatic __declspec(noinline) bool late_gate_avx2x(const V32HotContext* __restrict ctx, const LateBundle& q, const __m256i& fx, int h,');
gate = gate.replace('const __m256i right = ', '__m256i right = ');
gate = gate.replace('    const __m256i z = _mm256_max_epi32(', '    if constexpr (XF) { int f, f2; ogr32x::floor_offsets(d0, f, f2); right = _mm256_sub_epi32(right, _mm256_madd_epi16(fx, _mm256_set1_epi32((f - 1) | ((f2 - 1) << 16)))); }\n    const __m256i z = _mm256_max_epi32(');
if (!gate.includes('late_gate_avx2x') || !gate.includes('if constexpr (XF)')) throw new Error('gate patch');
// ---- outer refiner ----
outer = outer.replace('template <int OUTER_WORDS, int CHOOSE_BITS = 16>\nstatic __forceinline int eval_outer_child_v32_cold(', 'template <int OUTER_WORDS, int CHOOSE_BITS = 16, int XF = 0>\nstatic __forceinline int eval_outer_child_v32x(');
outer = outer.replace('late_gate_avx2(ctx, ctx->late[LATE_BANK_INDEX][k], ', 'late_gate_avx2x<XF>(ctx, ctx->late[LATE_BANK_INDEX][k], g_late_fx[k], ');
if (!outer.includes('late_gate_avx2x<XF>')) throw new Error('outer patch');
// ---- kernel ----
ker = ker.replace('template <int OUTER_WORDS, int CHOOSE_BITS = 16, int MODE = 0>\nstatic __declspec(noinline) void execute_champion_v32_kernel(', 'template <int OUTER_WORDS, int CHOOSE_BITS = 16, int MODE = 0, int GRP = 0, int XK = 0, int XF = 0>\nstatic __declspec(noinline) void execute_champion_v32x_kernel(');
ker = ker.replace(/refine_stage2_reg_v32<(false|true), CHOOSE_BITS>/g, 'refine_stage2_reg_v32x<$1, CHOOSE_BITS, XK, XF>');
ker = ker.replace(/eval_outer_child_v32_cold<(OUTER_WORDS|6), CHOOSE_BITS>/g, "eval_outer_child_v32x<$1, CHOOSE_BITS, XF>");
if (!ker.includes('eval_outer_child_v32x<')) throw new Error('outer call patch');
ker = ker.replace('    const int stopdepth    = (int)wu.diffs.size();\n', '    const int stopdepth    = (int)wu.diffs.size();\n    [[maybe_unused]] const int xdstar = ogr32x::dstar(M);\n    [[maybe_unused]] const bool xeven = ogr32x::is_even_type(M);\n    if constexpr (GRP != 0) if (stopdepth >= xdstar) { res.status = StubStatus::InvalidTables; return; }   // the stub replay does not apply the group-1 tests\n');
const needle = '            ++nodes;\n            if constexpr (MODE == 2) { probe_marks[mark] = 1; continue; }\n';
const pre = `            [[maybe_unused]] bool xrj = false;
            if constexpr (GRP != 0) {
                if (depth == xdstar) {
                    if constexpr (ogr32x::g1_mode(GRP) != 0) {
                        const u64 gnd0 = d0 | l0, gnc0 = c0 | gnd0;
                        xrj = ogr32x::g1_node_reject(GRP, xeven, max_len, mark, gnd0, gnc0, l0);
                        if constexpr (ogr32x::g1_noop(GRP)) xacc += xrj; else if constexpr (!ogr32x::g1_post(GRP)) if (xrj) continue;
                    }
                } else if constexpr (ogr32x::g1_mate(GRP)) {
                    if (depth == xdstar + 1) {
                        const int P = L[depth - 1].mark;
                        if (ogr32x::g1_mate_reject(xeven, max_len - 2 * P - 1, mark - P, ~(L[depth - 1].comp[0] | d0), d0, L[depth - 1].list[0])) { if constexpr (ogr32x::g1_noop(GRP)) ++xacc; else continue; }
                    }
                }
            }
`;
const post = '            if constexpr (GRP != 0 && ogr32x::g1_mode(GRP) != 0 && ogr32x::g1_post(GRP) && !ogr32x::g1_noop(GRP)) if (xrj) continue;\n';
let idx = 0, n = 0, out = '';
while (true) {
  const p = ker.indexOf(needle, idx);
  if (p < 0) { out += ker.slice(idx); break; }
  // only the outer loops: the half_depth update precedes the count
  const before = ker.slice(Math.max(0, p - 260), p);
  if (before.includes('half_mark = mark')) { out += ker.slice(idx, p) + pre + '            ++nodes;\n' + post + '            if constexpr (MODE == 2) { probe_marks[mark] = 1; continue; }\n'; ++n; }
  else out += ker.slice(idx, p) + needle;
  idx = p + needle.length;
}
if (n !== 2) throw new Error('kernel hooks ' + n);
ker = out;
ker = ker.replace('    u64 nodes = 0;\n', '    u64 nodes = 0;\n    [[maybe_unused]] u64 xacc = 0;\n');
ker = ker.replace('done:\n    res.nodes = nodes;', 'done:\n    res.nodes = nodes;\n    if constexpr (GRP != 0 && ogr32x::g1_noop(GRP)) g_xsink = xacc;');

// ---- group 3: XC ----
function xrep(from, to, all) { if (!ker.includes(from)) throw new Error('XC anchor: ' + from.slice(0, 60)); ker = all ? ker.split(from).join(to) : ker.replace(from, to); }
xrep('int MODE = 0, int GRP = 0, int XK = 0, int XF = 0>', 'int MODE = 0, int GRP = 0, int XK = 0, int XF = 0, int XC = 0, int XD = 0>');
xrep('    [[maybe_unused]] const int xdstar = ogr32x::dstar(M);', '    [[maybe_unused]] const int* const xcap = (XC & 1) ? ogr32x::g_xcap : nullptr;' + String.fromCharCode(10) + '    if constexpr (XC & 1) if (!xcap) { res.status = StubStatus::InvalidTables; return; }' + String.fromCharCode(10) + '    if constexpr (XC & 2) if (stopdepth < 6) { res.status = StubStatus::InvalidTables; return; }   // the C2 screen lives in the stub replay' + String.fromCharCode(10) + '    [[maybe_unused]] const int xdstar = ogr32x::dstar(M);');
xrep('    L[1].limit = limit_any(0ULL, 1);', '    L[1].limit = limit_any(0ULL, 1);' + String.fromCharCode(10) + '    if constexpr (XC & 1) L[1].limit = std::min(L[1].limit, xcap[1]);');
xrep('ogr32_spec::compute_canonical_child_limit_v32(spec, ctx->late_exact[nMarks], nMarks,', 'ogr32x::compute_child_limit_x(0, spec, ctx->late_exact[nMarks], nMarks,');
xrep('        L[depth].mark = mark;' + String.fromCharCode(10) + '        if (depth == half_depth)  half_mark  = mark;', '        L[depth].mark = mark;' + String.fromCharCode(10) + '        if constexpr (XC & 2) if (ogr32x::c2_violated(M, depth, mark, max_len)) return;' + String.fromCharCode(10) + '        if (depth == half_depth)  half_mark  = mark;');
{ const a = '                if (temp < next_lim) next_lim = temp;' + String.fromCharCode(10) + '            }' + String.fromCharCode(10); let cnt = 0, idx = 0, out2 = ''; while (true) { const p = ker.indexOf(a, idx); if (p < 0) { out2 += ker.slice(idx); break; } out2 += ker.slice(idx, p) + a + '            if constexpr (XC & 1) { const int cc = mark + xcap[next_d]; if (cc < next_lim) next_lim = cc; }' + String.fromCharCode(10); idx = p + a.length; ++cnt; } if (cnt !== 2) throw new Error('XC midpoint sites ' + cnt); ker = out2; }
xrep('            int next_lim = (next_d == M) ? max_len : limit_s2(nd0, next_d);' + String.fromCharCode(10), '            int next_lim = (next_d == M) ? max_len : limit_s2(nd0, next_d);' + String.fromCharCode(10) + '            if constexpr (XC & 1) { const int cc = mark + xcap[next_d]; if (cc < next_lim) next_lim = cc; }' + String.fromCharCode(10), true);

// ---- C5: XC bit 4 ----
{
  const NL = String.fromCharCode(10);
  const hiOuter = '            if constexpr (XC & 1) { const int cc = mark + xcap[next_d]; if (cc < next_lim) next_lim = cc; }';
  const hiBox = '            if constexpr (XC & 4) if (next_d <= ogr32x::BOX_DMAX) { int cc = mark + ogr32x::g_boxhi[next_d - 1][next_d]; if (next_d >= 3) { const int c2 = L[next_d - 2].mark + ogr32x::g_boxhi[next_d - 2][next_d]; if (c2 < cc) cc = c2; } if (next_d >= 2) { const int c3 = ogr32x::g_boxhi[0][next_d]; if (c3 < cc) cc = c3; } if (cc < next_lim) next_lim = cc; }';
  const n1 = ker.split(hiOuter).length - 1;
  if (n1 !== 4) throw new Error('C5 hi sites ' + n1);
  ker = ker.split(hiOuter).join(hiOuter + NL + hiBox);
  const site = NL + '            ++nodes;' + NL;
  const loBox = '            if constexpr (XC & 4) if (depth <= ogr32x::BOX_DMAX) { bool bv_ = false; for (int s_ = 6; s_ <= 9; ++s_) { const int i_ = depth - s_; if (i_ >= 1 && mark - L[i_].mark < ogr32x::g_boxlo[i_][depth]) bv_ = true; } if (bv_) continue; }';
  const n2 = ker.split(site).length - 1;
  if (n2 !== 4) throw new Error('C5 lo sites ' + n2);
  ker = ker.split(site).join(NL + loBox + NL + '            ++nodes;' + NL);
}
// ---- C5 replay ----
{
  const NL = String.fromCharCode(10);
  const a = '        if constexpr (XC & 2) if (ogr32x::c2_violated(M, depth, mark, max_len)) return;';
  if (ker.split(a).length - 1 !== 1) throw new Error('C5 replay anchor');
  ker = ker.replace(a, a + NL + '        if constexpr (XC & 4) { xpm_[depth] = mark; if (depth <= ogr32x::BOX_DMAX) { bool bv_ = false; for (int s_ = 6; s_ <= 9; ++s_) { const int i_ = depth - s_; if (i_ >= 1 && mark - xpm_[i_] < ogr32x::g_boxlo[i_][depth]) bv_ = true; } if (bv_) return; } }');
  const b = '    [[maybe_unused]] const int xdstar = ogr32x::dstar(M);';
  if (!ker.includes(b)) throw new Error('C5 xpm anchor');
  ker = ker.replace(b, '    [[maybe_unused]] int xpm_[32] = {0};' + NL + '    if constexpr (XC & 4) ogr32x::g_xpm = xpm_;' + NL + b);
}
// ---- C5 root ----
{ const a = '    if constexpr (XC & 1) L[1].limit = std::min(L[1].limit, xcap[1]);'; if (!ker.includes(a)) throw new Error('C5 root anchor'); ker = ker.replace(a, a + String.fromCharCode(10) + '    if constexpr (XC & 4) L[1].limit = std::min(L[1].limit, ogr32x::g_boxhi[0][1]);'); }
const header = `// Round-3 experimental CPU core. Generated by _internal/work/v32r3/tools/derive_cpu_x.js from src/cpu/ogr_v32_champion.h (frozen, not edited).
// GRP = 0, XK = 0 reproduces the v3.2 kernel instruction for instruction (checked by node equality on the panels). GRP != 0 changes counting
// (new candidate, experimental profile id, never a v3.2 result); XK = 1 is count preserving (K-th shortcut, round 2 section 3).
#pragma once
#include "ogr_v32_champion.h"
#include "../spec/ogr32x_rules.h"
#include "../spec/ogr32x_spec.h"

namespace ogr_v32_cpu {

inline volatile u64 g_xsink = 0;
// per-level packed floor coefficients (B1 | B2 << 16 per lane) for the late gap floors; call x_init_floors() once before using XF = 1
alignas(32) inline __m256i g_late_fx[ogr32_spec::LATE_KMAX + 1];
static inline void x_init_floors() {
    const ogr32x::FloorBank& fb = ogr32x::floor_bank();
    for (int k = ogr32_spec::LATE_KMIN; k <= ogr32_spec::LATE_KMAX; ++k) {
        alignas(32) int lanes[8];
        for (int l = 0; l < 8; ++l) lanes[l] = fb.f[k][l].b1 | (fb.f[k][l].b2 << 16);
        g_late_fx[k] = _mm256_load_si256((const __m256i*)lanes);
    }
}
// number of free offsets >= U among the set bits of z (offset t = bit 64 - t); U in 1..64, otherwise 0 (never claims a shortcut)
static __forceinline int xk_ge(int U, u64 z) {
    if (U < 1 || U > 64) return 0;
    const u64 m = (U == 1) ? ~0ULL : ((2ULL << (64 - U)) - 1ULL);
    return popcnt64_hw(z & m);
}

`;
fs.writeFileSync(root + 'src/cpu/ogr_v32x_champion.h', header + gate + '\n' + outer + '\n' + ref + '\n' + ker + '\n}  // namespace ogr_v32_cpu\n');
console.log('written');
