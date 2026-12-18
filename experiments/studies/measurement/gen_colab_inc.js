// Generates colab_inc.cpp from ../../v32/studies/colab.cpp (not edited): renames main and adds the round-3 arm kind 10 ("x<GRP>[k]", see ph0.cpp runx).
const fs = require('fs');
let s = fs.readFileSync(__dirname + '/../../v32/studies/colab.cpp', 'utf8');
s = s.replace('int main(int argc, char** argv) {', 'int colab_main(int argc, char** argv) {');
s = s.replace('struct Arm {', 'static V31StubResultRecord runx(int xcode, int n, const std::vector<int>& g);   // round 3 (ph0.cpp)\nstruct Arm {');
s = s.replace('    const Arm& a = arms[ai];\n    if constexpr (Count) {', '    const Arm& a = arms[ai];\n    if (a.kind == 10) return runx((int)a.cfg.budget, n, g);\n    if constexpr (Count) {');
if (!s.includes('runx((int)')) throw new Error('solve_arm patch');
// round 3, phase 4: arm kind 11 = the v3.3 core kernel (runf in xarms_part.inc)
s = s.replace('struct Arm {', 'static V31StubResultRecord runf(int mode, int n, const std::vector<int>& g);   // phase 4 (ph0.cpp)\nstruct Arm {');
s = s.replace('    if (a.kind == 10) return runx((int)a.cfg.budget, n, g);\n', '    if (a.kind == 10) return runx((int)a.cfg.budget, n, g);\n    if (a.kind == 11) return runf((int)a.cfg.budget, n, g);\n');
if (!s.includes('a.kind == 11')) throw new Error('kind 11 patch');
fs.writeFileSync(__dirname + '/colab_inc.cpp', s);
