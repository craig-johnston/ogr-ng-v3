// Adds the late gap floors (XF, D24) to the CPU derive script and moves the lab plumbing to codes grp*4 + xk*2 + xf.
const fs = require('fs');
const here = __dirname;
let d = fs.readFileSync(here + '/derive_cpu_x.js', 'utf8');
function rep(from, to) { if (!d.includes(from)) throw new Error('missing: ' + from.slice(0, 60)); d = d.replace(from, to); }

// 1. extract the outer refiner and the gate
rep("let ker = cut('template <int OUTER_WORDS, int CHOOSE_BITS = 16, int MODE = 0>",
    "let outer = cut('template <int OUTER_WORDS, int CHOOSE_BITS = 16>\\nstatic __forceinline int eval_outer_child_v32_cold(', '// Inline Stage-2 register child refiner');\nlet gate = cut('static __declspec(noinline) bool late_gate_avx2(', '// Cold out-of-line WT evaluator for Stage 2');\nlet ker = cut('template <int OUTER_WORDS, int CHOOSE_BITS = 16, int MODE = 0>");
// 2. transformations
rep("// ---- kernel ----",
`// ---- gate with the floors ----
gate = gate.replace('static __declspec(noinline) bool late_gate_avx2(const V32HotContext* __restrict ctx, const LateBundle& q, int h,', 'template <int XF>\\nstatic __declspec(noinline) bool late_gate_avx2x(const V32HotContext* __restrict ctx, const LateBundle& q, const __m256i& fx, int h,');
gate = gate.replace('const __m256i right = ', '__m256i right = ');
gate = gate.replace('    const __m256i z = _mm256_max_epi32(', '    if constexpr (XF) { int f, f2; ogr32x::floor_offsets(d0, f, f2); right = _mm256_sub_epi32(right, _mm256_madd_epi16(fx, _mm256_set1_epi32((f - 1) | ((f2 - 1) << 16)))); }\\n    const __m256i z = _mm256_max_epi32(');
if (!gate.includes('late_gate_avx2x') || !gate.includes('if constexpr (XF)')) throw new Error('gate patch');
// ---- outer refiner ----
outer = outer.replace('template <int OUTER_WORDS, int CHOOSE_BITS = 16>\\nstatic __forceinline int eval_outer_child_v32_cold(', 'template <int OUTER_WORDS, int CHOOSE_BITS = 16, int XF = 0>\\nstatic __forceinline int eval_outer_child_v32x(');
outer = outer.replace('late_gate_avx2(ctx, ctx->late[LATE_BANK_INDEX][k], ', 'late_gate_avx2x<XF>(ctx, ctx->late[LATE_BANK_INDEX][k], g_late_fx[k], ');
if (!outer.includes('late_gate_avx2x<XF>')) throw new Error('outer patch');
// ---- kernel ----`);
rep("template <bool IS_128, int CHOOSE_BITS = 16, int XK = 0>\\nstatic __forceinline bool refine_stage2_reg_v32x(", "template <bool IS_128, int CHOOSE_BITS = 16, int XK = 0, int XF = 0>\\nstatic __forceinline bool refine_stage2_reg_v32x(");
rep("if (nrep !== 6)", "ref = ref.replace('late_gate_avx2(ctx, ctx->late[LATE_BANK_INDEX][k], ', 'late_gate_avx2x<XF>(ctx, ctx->late[LATE_BANK_INDEX][k], g_late_fx[k], ');\nif (!ref.includes('late_gate_avx2x<XF>')) throw new Error('refiner gate patch');\nif (nrep !== 6)");
rep("int MODE = 0, int GRP = 0, int XK = 0>\\nstatic __declspec(noinline) void execute_champion_v32x_kernel(", "int MODE = 0, int GRP = 0, int XK = 0, int XF = 0>\\nstatic __declspec(noinline) void execute_champion_v32x_kernel(");
rep("ker = ker.replace(/refine_stage2_reg_v32<(false|true), CHOOSE_BITS>/g, 'refine_stage2_reg_v32x<$1, CHOOSE_BITS, XK>');",
    "ker = ker.replace(/refine_stage2_reg_v32<(false|true), CHOOSE_BITS>/g, 'refine_stage2_reg_v32x<$1, CHOOSE_BITS, XK, XF>');\nker = ker.replace(/eval_outer_child_v32_cold<OUTER_WORDS, CHOOSE_BITS>/g, 'eval_outer_child_v32x<OUTER_WORDS, CHOOSE_BITS, XF>');\nif (!ker.includes('eval_outer_child_v32x<')) throw new Error('outer call patch');");
rep("fs.writeFileSync(root + 'src/cpu/ogr_v32x_champion.h', header + ref + '\\n' + ker",
    "fs.writeFileSync(root + 'src/cpu/ogr_v32x_champion.h', header + gate + '\\n' + outer + '\\n' + ref + '\\n' + ker");
rep('#include "../spec/ogr32x_rules.h"\n', '#include "../spec/ogr32x_rules.h"\n#include "../spec/ogr32x_spec.h"\n');
rep("inline volatile u64 g_xsink = 0;", `inline volatile u64 g_xsink = 0;
// per-level packed floor coefficients (B1 | B2 << 16 per lane) for the late gap floors; call x_init_floors() once before using XF = 1
alignas(32) inline __m256i g_late_fx[ogr32_spec::LATE_KMAX + 1];
static inline void x_init_floors() {
    const ogr32x::FloorBank& fb = ogr32x::floor_bank();
    for (int k = ogr32_spec::LATE_KMIN; k <= ogr32_spec::LATE_KMAX; ++k) {
        alignas(32) int lanes[8];
        for (int l = 0; l < 8; ++l) lanes[l] = fb.f[k][l].b1 | (fb.f[k][l].b2 << 16);
        g_late_fx[k] = _mm256_load_si256((const __m256i*)lanes);
    }
}`);
fs.writeFileSync(here + '/derive_cpu_x.js', d);

// lab plumbing
const lab = '<repo>/_internal/work/v32r3/studies/';
let x = fs.readFileSync(lab + 'xarms_part.inc', 'utf8');
x = x.replace(/#define RX\(G, K\)[^\n]*\n/, '#define RX(G, K, F) case (G) * 4 + (K) * 2 + (F): if (wide) ogr_v32_cpu::execute_champion_v32x_kernel<6, 16, 0, G, K, F>(s, hot, u, r); else ogr_v32_cpu::execute_champion_v32x_kernel<5, 16, 0, G, K, F>(s, hot, u, r); break;\n');
x = x.replace(/    switch \(xcode\) \{\n[\s\S]*?        default:/, '    switch (xcode) {\n        RX(0, 0, 0) RX(1, 0, 0) RX(2, 0, 0) RX(5, 0, 0) RX(6, 0, 0) RX(8, 0, 0) RX(9, 0, 0) RX(10, 0, 0)\n        RX(0, 1, 0) RX(10, 1, 0) RX(17, 0, 0) RX(18, 0, 0) RX(24, 0, 0) RX(26, 0, 0)\n        RX(0, 0, 1) RX(1, 0, 1) RX(5, 0, 1) RX(10, 0, 1) RX(6, 0, 1)\n        default:');
x = x.replace("a.name = spec; a.kind = 10; a.cfg.budget = g * 2 + (*e == 'k' ? 1 : 0);", "int kk = 0, ff = 0; for (; *e; ++e) { if (*e == 'k') kk = 1; else if (*e == 'f') ff = 1; else return false; }\n    a.name = spec; a.kind = 10; a.cfg.budget = g * 4 + kk * 2 + ff;");
x = x.replace("const int code = (int)arms[ai].cfg.budget, grp = code / 2;", "const int code = (int)arms[ai].cfg.budget, grp = code / 4, xf = code & 1;");
x = x.replace("auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, *g, false, n < 20, grp);", "auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, *g, false, n < 20, grp, xf);");
x = x.replace("static V31StubResultRecord runx(int xcode, int n, const std::vector<int>& gaps) {\n", "static V31StubResultRecord runx(int xcode, int n, const std::vector<int>& gaps) {\n    static const bool init_floors = (ogr_v32_cpu::x_init_floors(), true); (void)init_floors;\n");
fs.writeFileSync(lab + 'xarms_part.inc', x);
let t = fs.readFileSync(lab + 'xtests_part.inc', 'utf8');
t = t.replace("const int grp = code / 2;", "const int grp = code / 4, xf = code & 1;");
t = t.replace("auto r0 = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, 0);", "auto r0 = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, 0, 0);");
t = t.replace("auto rx = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, grp);", "auto rx = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, grp, xf);");
fs.writeFileSync(lab + 'xtests_part.inc', t);
let r = fs.readFileSync(lab + 'xref_part.inc', 'utf8');
r = r.replace("static XRes xrun(int n, const std::vector<int>& g, int grp) {\n    auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, grp);", "static XRes xrun(int n, const std::vector<int>& g, int code) {\n    auto r = solve_cpu_leafbatch_v32x(engine32.spec(), n, g, false, n < 20, code / 4, code & 1);");
r = r.replace(/std::string nm = [^\n]*\n/, 'std::string nm = std::string(ogr32x::g1_mode(grp / 4) == 1 ? "pos" : ogr32x::g1_mode(grp / 4) == 2 ? "pair" : "") + (ogr32x::g1_mode(grp / 4) ? (ogr32x::g1_post(grp / 4) ? "-post" : "-pre") : "") + (ogr32x::g1_mate(grp / 4) ? "+mate" : "") + ((grp & 1) ? "+floors" : "");\n');
fs.writeFileSync(lab + 'xref_part.inc', r);
console.log('ok');
