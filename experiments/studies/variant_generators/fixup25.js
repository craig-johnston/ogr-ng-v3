const fs = require('fs');
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
const lab = '<repo>/_internal/work/v32r3/studies/';
let d = fs.readFileSync(lab + 'xtests_part.inc', 'utf8').split(crlf).join(lf);
if (!d.includes('static void xholes')) {
  d += lf + `// xholes n: the C4 test along the prefixes of the witness (both orientations) must never fire (soundness); with the budgets lowered by 3 it must fire (the instrument is alive)
static void xholes(int n) {
    std::string rep; x3_load_caps(n, rep);
    g_x3.cap = nullptr;
    const int T = g_x3.T; int fired0 = 0, firedLow = 0, prefixes = 0;
    for (auto& r : read_rulers()) if ((int)r.size() == n && r.back() == T) for (int rev = 0; rev < 2; ++rev) {
        std::vector<int> pm(n);
        for (int i = 0; i < n; ++i) pm[i] = rev ? T - r[n - 1 - i] : r[i];
        for (int pass = 0; pass < 2; ++pass) {
            int save[9]; for (int w = 0; w < 9; ++w) { save[w] = g_x3.hb[w]; if (pass) g_x3.hb[w] = std::max(0, g_x3.hb[w] - 3); }
            g_x3s = X3Stats(); x3_reset();
            for (int k = 1; k <= n - 2; ++k) x3_visit(pm.data(), k);
            for (auto& kv : g_x3s.hist) if (kv.first & 0xFFC00000u) (pass ? firedLow : fired0) += (int)kv.second;
            if (!pass) prefixes += n - 2;
            for (int w = 0; w < 9; ++w) g_x3.hb[w] = save[w];
        }
    }
    printf("xholes n=%d: witness prefixes %d, C4 fires %d times with the budgets (must be 0), %d times with the budgets lowered by 3\\n", n, prefixes, fired0, firedLow);
    check(fired0 == 0, "C4 fires on the witness (stop and report)");
}
`;
  fs.writeFileSync(lab + 'xtests_part.inc', d);
}
let p = fs.readFileSync(lab + 'ph0.cpp', 'utf8');
if (!p.includes('"xholes"')) p = p.replace('    else if (mode == "xgate"', '    else if (mode == "xholes" && argc >= 3) xholes(atoi(argv[2]));' + lf + '    else if (mode == "xgate"');
fs.writeFileSync(lab + 'ph0.cpp', p);
console.log('ok');
