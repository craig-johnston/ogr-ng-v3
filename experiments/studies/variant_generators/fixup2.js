const fs = require('fs');
// ---- ref generator: xfl parameter and the x limit function ----
let f = __dirname + '/derive_ref_x.js';
let d = fs.readFileSync(f, 'utf8');
d = d.replace("    int xgrp = 0)');", "    int xgrp = 0,\n    int xfl = 0)');");
d = d.replace("'#include \"../../src/spec/ogr32_spec.h\"\n#include \"../../src/spec/ogr32x_rules.h\"\n'", "'#include \"../../src/spec/ogr32_spec.h\"\n#include \"../../src/spec/ogr32x_rules.h\"\n#include \"../../src/spec/ogr32x_spec.h\"\n'");
d = d.replace("fs.writeFileSync(root + 'tools/ogr_verify/ref_engines_v32x.h', s);", "s = s.split('ogr32_spec::compute_canonical_child_limit_v32(').join('ogr32x::compute_child_limit_x(xfl, ');\nfs.writeFileSync(root + 'tools/ogr_verify/ref_engines_v32x.h', s);");
fs.writeFileSync(f, d);
console.log(d.includes('int xfl = 0') , d.includes('ogr32x_spec.h'), d.includes('compute_child_limit_x'));
