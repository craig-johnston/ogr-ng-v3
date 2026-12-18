// Builds per-order GPU panel manifests with solutions: golden vectors (orders 25..30), witness suffixes (21..30), and prefixes of the optimal
// rulers of the custom orders 16..19 (ceiling = optimum, canonical orientation). Output: cases_n<order>.txt  (id n d1 d2 ...)
const fs = require('fs'), path = require('path');
const root = path.resolve(__dirname, '../../../..');
const spec = fs.readFileSync(path.join(root, 'src/spec/ogr29_canonical_spec.h'), 'utf8');
const by = {};
const add = (n, d) => { (by[n] = by[n] || []).push(d); };
for (const m of spec.matchAll(/\{\s*(\d+),\s*"[^"]*",\s*(\d+),\s*(\d+),\s*\{([0-9,\s]+)\},/g)) add(+m[2], m[4].split(',').map(s => s.trim()).filter(s => s !== '').map(Number));
const rulers = fs.readFileSync(path.join(root, 'data/v32/optimal_rulers.txt'), 'utf8').split('\n').filter(l => l && l[0] !== '#').map(l => l.trim().split(/\s+/).map(Number));
for (let r of rulers) {
    const n = r.length, M = n - 1, mid = 2 - (M & 1), p = (M - mid) / 2, q = p + mid;
    if (n < 16) continue;
    if (r[p] + r[q] > r[M] - 1) { const L = r[M]; r = r.slice().reverse().map(v => L - v); }
    const gaps = []; for (let i = 1; i <= M; i++) gaps.push(r[i] - r[i - 1]);
    if (n >= 21) { add(n, gaps.slice(0, n === 30 ? 18 : n - 11)); if (n < 29) add(n, gaps.slice(0, n - 14)); }
    else for (let d = 5; d <= M - 5; d++) add(n, gaps.slice(0, d));
}
for (const n of Object.keys(by)) {
    const lines = by[n].filter(d => d.length > 0).map((d, i) => `${i} ${n} ${d.join(' ')}`);
    fs.writeFileSync(path.join(__dirname, `cases_n${n}.txt`), lines.join('\n') + '\n');
    console.log('order', n, lines.length, 'stubs');
}
