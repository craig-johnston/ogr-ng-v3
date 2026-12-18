const fs = require('fs');
const lab = '<repo>/_internal/work/v32r3/studies/';
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
let d = fs.readFileSync(lab + 'xtests_part.inc', 'utf8').split(crlf).join(lf);
const a = d.indexOf('static void xholes(int n) {');
if (a < 0) throw new Error('xholes');
const neu = `static void xholes(int n) {
    std::string rep; x3_load_caps(n, rep);
    g_x3.cap = nullptr;
    const int T = g_x3.T; int fired0 = 0, prefixes = 0, margin = 1000;
    for (auto& r : read_rulers()) if ((int)r.size() == n && r.back() == T) for (int rev = 0; rev < 2; ++rev) {
        std::vector<int> pm(n);
        for (int i = 0; i < n; ++i) pm[i] = rev ? T - r[n - 1 - i] : r[i];
        int save[9]; for (int w = 0; w < 9; ++w) save[w] = g_x3.hb[w];
        for (int delta = 0; delta <= 400; ++delta) {   // smallest uniform lowering of all budgets that makes the test fire somewhere on the witness path
            for (int w = 0; w < 9; ++w) g_x3.hb[w] = save[w] - delta;
            g_x3s = X3Stats(); x3_reset();
            for (int k = 1; k <= n - 2; ++k) x3_visit(pm.data(), k);
            int fired = 0; for (auto& kv : g_x3s.hist) if (kv.first & 0xFFC00000u) fired += (int)kv.second;
            if (delta == 0) { fired0 += fired; prefixes += n - 2; }
            if (fired) { margin = std::min(margin, delta); break; }
        }
        for (int w = 0; w < 9; ++w) g_x3.hb[w] = save[w];
    }
    printf("xholes n=%d: witness prefixes %d, C4 fires %d times with the budgets (must be 0); smallest uniform lowering of all nine budgets that fires on the witness path: %d (sound by this margin; the budgets are not tight for the allowance model)\\n", n, prefixes, fired0, margin);
    check(fired0 == 0, "C4 fires on the witness (stop and report)");
}
`;
d = d.slice(0, a) + neu;
fs.writeFileSync(lab + 'xtests_part.inc', d);
console.log('ok');
