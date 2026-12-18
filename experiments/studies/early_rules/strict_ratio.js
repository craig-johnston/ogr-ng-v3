// usage: node strict_ratio.js N PANEL.ids INCL.csv STRICT.csv  -> inclusive/strict cost ratio, equal-work weighting, with a draw-bootstrap interval
const fs = require('fs');
const [n, panel, incl, strict] = process.argv.slice(2);
const b = fs.readFileSync(panel, 'utf8').trim().split('\n').slice(1).map(l => +l.split(' ')[4]);
const rd = f => fs.readFileSync(f, 'utf8').trim().split('\n').map(l => +l.split(' ')[1]);
const a = rd(incl), s = rd(strict);
if (a.length !== b.length || s.length !== b.length) throw new Error('sizes');
const N = b.length;
const A = a.map((x, i) => x / b[i]), S = s.map((x, i) => x / b[i]);
const sum = v => v.reduce((x, y) => x + y, 0);
const ratio = idx => sum(idx.map(i => A[i])) / sum(idx.map(i => S[i]));
const all = [...Array(N).keys()];
const point = ratio(all);
let seed = 12345; const rnd = () => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) / 0x7fffffff;
const boots = [];
for (let r = 0; r < 400; r++) { const idx = []; for (let i = 0; i < N; i++) idx.push(Math.floor(rnd() * N)); boots.push(ratio(idx)); }
boots.sort((x, y) => x - y);
console.log(`n=${n}: inclusive/strict cost ${point.toFixed(4)}  (95% bootstrap over draws ${boots[10].toFixed(4)}..${boots[389].toFixed(4)}); strict saves ${(100 * (1 - 1 / point)).toFixed(2)}% of the inclusive cost; mean work ratio incl ${(sum(A) / N).toFixed(4)} strict ${(sum(S) / N).toFixed(4)} of v3.1 inclusive`);
