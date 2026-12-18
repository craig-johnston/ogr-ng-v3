// adds the 'xcheck' mode (v32 core vs scalar v3.2 reference vs lab swap vs v3.1 solution sets) and a 'plus' arm to colab.cpp
const fs = require('fs');
let s = fs.readFileSync(__dirname + '/colab.cpp', 'utf8');
const sub = (a, b) => { if (s.split(a).length !== 2) throw new Error('pattern ' + a.slice(0, 60)); s = s.replace(a, () => b); };
sub('#include "tests.inc"\n', `#include "tests.inc"
#include "../../../../tools/ogr_verify/ref_engines_v32.h"

// xcheck n seed pool tag count : on the panel draws, the production v3.2 core must equal (node for node, solutions, digest) the scalar v3.2
// reference solver and the lab's swap arm; the solution set must equal the frozen v3.1 core's.
static void xcheck(int n, u64 seed, int pool, const std::string& tag, int count) {
    auto P = load_panel(n, seed, pool, tag, count);
    const int J = (int)P.jobs.size();
    u64 sum31 = 0, sum32 = 0, bad = 0; int nonempty = 0;
    for (int j = 0; j < J; ++j) {
        const auto& g = P.jobs[j].diffs;
        Native p31; auto r31 = run(p31, n, g);
        auto r32 = run32(n, g);
        Gen<Base<true, false>> ps; ps.cfg = RuleCfg(); auto rs = run(ps, n, g);
        auto ref = solve_cpu_leafbatch_v32(engine32.spec(), n, g, false, n < 20);
        const bool ok = r32.nodes == ref.nodes && r32.nodes == rs.nodes && same(r32, ref, n) && same(r32, r31, n);
        if (!ok) { if (bad++ < 5) printf("MISMATCH draw %d: v32 %llu ref %llu swap %llu v31 %llu\\n", j, r32.nodes, ref.nodes, rs.nodes, r31.nodes); }
        sum31 += r31.nodes; sum32 += r32.nodes; nonempty += r32.nodes > 0;
    }
    printf("xcheck n=%d tag=%s draws=%d: v32 == reference == lab swap node for node and solution for solution on %d of %d draws (v3.1 nodes %llu, v3.2 %llu = %.4f)\\n",
           n, tag.c_str(), J, J - (int)bad, J, sum31, sum32, (double)sum32 / (double)sum31);
    if (bad) exit(1);
}
`);
sub('    } else if (mode == "verify") {', `    } else if (mode == "xcheck" && argc >= 7) {
        xcheck(atoi(argv[2]), parse_seed(argv[3]), atoi(argv[4]), argv[5], atoi(argv[6]));
    } else if (mode == "verify") {`);
// plus arm: WT then the late cuts (a strict subset of the v3.1 search); kind 2 with swap=false but pricing on
sub('    bool swap = false;\n', '    bool swap = false;\n    bool plus = false;\n');
sub('    if (spec == "v32") { a.kind = 3; return a; }', '    if (spec == "v32") { a.kind = 3; return a; }\n    if (spec == "plus") { a.kind = 4; return a; }');
sub('    if (a.kind == 3) return run32(n, g);\n    if (a.kind == 0)', '    if (a.kind == 3) return run32(n, g);\n    if (a.kind == 4) { Base<false, false> p0; (void)p0; Priced<false> pp; return run(pp, n, g); }\n    if (a.kind == 0)');
sub('        if (a.kind == 3) return run32(n, g);\n        if (a.kind < 2)', '        if (a.kind == 3) return run32(n, g);\n        if (a.kind == 4) { Priced<false> pp; return run(pp, n, g); }\n        if (a.kind < 2)');
fs.writeFileSync(__dirname + '/colab.cpp', s);
