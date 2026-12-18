// node summ_lot.js <dir>: families = arm name without the _dN suffix; per run: family mean time over its instantiations relative to the x0 family mean; then mean over runs
const fs = require('fs'), dir = process.argv[2];
const res = {};
for (const f of fs.readdirSync(dir).filter(x => x.endsWith('.txt'))) {
  const txt = fs.readFileSync(dir + '/' + f, 'utf8');
  const n = /timemix n=(\d+)/.exec(txt)[1];
  const a = txt.indexOf('three parts against x0 ');
  if (a < 0) continue;
  const rows = {};
  for (const l of txt.slice(a).split('\n').slice(2)) { const m = /^(\S+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)/.exec(l); if (!m) break; rows[m[1]] = { p: +m[2], t: +m[4] }; }
  const fam = {};
  for (const [k, v] of Object.entries(rows)) { if (!/^x/.test(k)) continue; const fk = k.replace(/_d\d$/, ''); (fam[fk] ||= []).push(v); }
  const base = fam['x0'].reduce((s, v) => s + v.t, 0) / fam['x0'].length;
  for (const [fk, v] of Object.entries(fam)) {
    const mean = v.reduce((s, x) => s + x.t, 0) / v.length / base;
    (res[n + ' ' + fk] ||= []).push({ mean, lo: Math.min(...v.map(x => x.t)) / base, hi: Math.max(...v.map(x => x.t)) / base, p: v[0].p, k: v.length });
  }
}
for (const n of ['29', '30']) {
  console.log('order ' + n + ': family time relative to the x0 family (mean of its instantiations), per-run instantiation spread, pruning');
  console.log('family   runs inst  time mean  [run-mean min..max]   instantiation spread (min..max over runs)  pruning');
  for (const k of Object.keys(res).filter(x => x.startsWith(n + ' '))) {
    const v = res[k], m = v.map(x => x.mean);
    console.log(k.split(' ')[1].padEnd(8), String(v.length).padStart(3), String(v[0].k).padStart(4), (m.reduce((s, x) => s + x, 0) / m.length).toFixed(4).padStart(10), `[${Math.min(...m).toFixed(3)}..${Math.max(...m).toFixed(3)}]`.padStart(18), `${Math.min(...v.map(x => x.lo)).toFixed(3)}..${Math.max(...v.map(x => x.hi)).toFixed(3)}`.padStart(18), v[0].p.toFixed(4).padStart(10));
  }
}
