// Usage: node gpu_est.js plan.csv results.txt [armA armB ...]   (first arm is the reference, default gp31w gp32)
// Whole-tree GPU estimate from per-bin batch times: tree_s(arm) = sum over bins scale * (T_bin/r) * c/summ  (proportional-size estimator),
// nodes estimated both exactly (scale*nw) and through the same proportional form (to show the approximation error).
const fs = require('fs');
const [plan, res, ...arms0] = process.argv.slice(2);
const arms = arms0.length ? arms0 : ['gp31w', 'gp32'];
const rows = fs.readFileSync(plan, 'utf8').trim().split('\n').slice(1).map(l => {
  const f = l.split(','); return { man: f[0], s: f[1], bin: +f[2], c: +f[3], r: +f[4], summ: +f[5], nw31: +f[6], nw32: +f[7], n31: +f[8], n32: +f[9], scale: +f[10] };
});
const runs = {};
let refused = 0;
for (const l of fs.readFileSync(res, 'utf8').trim().split('\n')) {
  if (l.startsWith('REFUSED')) { ++refused; continue; }
  const m = /round=(\d+) manifest=(\S+) arm=(\S+).*stubs_done=(\d+)\/(\d+) nodes=(\d+) found=(\d+) search_sec=([\d.]+)/.exec(l);
  if (!m) { console.log('unparsed:', l.slice(0, 120)); continue; }
  (runs[m[2] + '|' + m[3]] ||= []).push({ round: +m[1], done: m[4] === m[5], nodes: +m[6], found: +m[7], t: +m[8] });
}
const med = v => { v = [...v].sort((a, b) => a - b); const k = v.length; return (v[(k - 1) >> 1] + v[k >> 1]) / 2; };
let bad = 0;
const nrounds = Math.max(...Object.values(runs).map(v => v.length));
const out = {};
for (const a of arms) out[a] = { P: 0, Z: 0, O: 0, rounds: Array(nrounds).fill(0), nodesExact: 0, nodesProp: 0 };
for (const b of rows) {
  for (let ai = 0; ai < arms.length; ++ai) {
    const a = arms[ai], rs = runs[b.man + '|' + a];
    if (!rs) { console.log('missing', b.man, a); bad++; continue; }
    const exact = a === 'gp31w' || a === 'gp32' || a === 'gx0' || a === 'gpd1' || a === 'gdx0' || a === 'f33x' || a === 'h0' || a === 'h1' || a === 'm1' || a === 'm2' || a === 'm4' || a === 'gpc1m' || a === 'gpc4m' || a === 'h0' || a === 'h1' || a === 'm1' || a === 'm2' || a === 'm4' || a === 'gpc1m' || a === 'gpc4m';
    const per = (a.includes('31') ? b.n31 : b.n32) * b.r;
    for (const x of rs) { if (!x.done || (exact && x.nodes !== per)) { console.log('NODE/DONE MISMATCH', b.man, a, x.nodes, per, x.done); bad++; } }
    const T1 = med(rs.map(x => x.t)) / b.r;
    const contrib = b.scale * T1 * b.c / b.summ;
    out[a][b.s] += contrib;
    rs.forEach((x, i) => { out[a].rounds[i] += b.scale * (x.t / b.r) * b.c / b.summ; });
    const nbatch = med(rs.map(x => x.nodes)) / b.r;
    const nProp = b.scale * nbatch / b.summ * b.c;
    const nExact = exact ? b.scale * (a.includes('31') ? b.nw31 : b.nw32) : nProp;
    out[a].nodesExact += nExact; out[a].nodesProp += nProp;
  }
}
console.log(`plan ${plan}: ${rows.length} manifests, rounds ${nrounds}, refused ${refused}, mismatches ${bad}`);
const ref = out[arms[0]]; const tot = o => o.P + o.Z + o.O;
console.log('arm      time/ref(total)  rounds min..max       P-only    Z share  O share    nodes/ref(exact)  prop-vs-exact nodes   tree seconds (P, Z, O)');
for (const a of arms) {
  const o = out[a];
  const rr = o.rounds.map((t, i) => t / ref.rounds[i]);
  console.log(a.padEnd(8), (tot(o) / tot(ref)).toFixed(4).padStart(10), '   ', Math.min(...rr).toFixed(4) + '..' + Math.max(...rr).toFixed(4), '   ',
    (o.P / ref.P).toFixed(4).padStart(8), (100 * o.Z / tot(o)).toFixed(3).padStart(8) + '%', (100 * o.O / tot(o)).toFixed(3).padStart(8) + '%', '  ',
    (o.nodesExact / ref.nodesExact).toFixed(4).padStart(8), '   ', (o.nodesProp / o.nodesExact).toFixed(4).padStart(8), '   ',
    [o.P, o.Z, o.O].map(x => x.toExponential(3)).join(' '));
}
// per stratum rates (ns per placement) and per-stub overhead
for (const a of arms) {
  const o = out[a]; const isv31 = a.includes('31');
  let nP = 0, nZ = 0, cO = 0;
  for (const b of rows) { const n = b.scale * (isv31 ? b.nw31 : b.nw32); if (b.s === 'P') nP += n; if (b.s === 'Z') nZ += n; if (b.s === 'O') cO += b.scale * b.c; }
  console.log(a.padEnd(8), 'ns/placement P', (o.P / nP * 1e9).toFixed(2), 'Z', nZ ? (o.Z / nZ * 1e9).toFixed(2) : '-', ' ns/stub O', cO ? (o.O / cO * 1e9).toFixed(0) : '-');
}
if (process.env.BINS) {
  console.log('\nper bin: manifest, stratum, draws c, copies r, stubs/batch, work share (v31|v32) %, batch s (ref|b), Mnodes/s (ref|b), v32/v31 time per copy');
  const share = {}; for (const a of arms) share[a] = rows.reduce((s, b) => s + b.scale * (a.includes('31') ? b.nw31 : b.nw32), 0);
  for (const b of rows) {
    const t = arms.map(a => med(runs[b.man + '|' + a].map(x => x.t))), nn = arms.map(a => (a.includes('31') ? b.n31 : b.n32) * b.r);
    const ws = arms.map(a => 100 * b.scale * (a.includes('31') ? b.nw31 : b.nw32) / share[a]);
    console.log(b.man.replace(/.*\//, '').padEnd(14), b.s, String(b.c).padStart(4), String(b.r).padStart(6), String(b.c * b.r).padStart(6), ws.map(x => x.toFixed(2).padStart(6)).join('|'),
      t.map(x => x.toFixed(2).padStart(7)).join('|'), nn.map((n, i) => (n / t[i] / 1e6).toFixed(0).padStart(5)).join('|'), (t[1] / t[0]).toFixed(3));
  }
}
