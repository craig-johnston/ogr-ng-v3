// node summ_null.js <dir>: for every arm X with a null-data twin Xn (same instantiation, nothing prunes): pruning effect = t(X)/t(Xn), carried code cost = t(Xn)/t(x0), total = t(X)/t(x0); mean over runs [min..max]
const fs = require('fs'), dir = process.argv[2];
const acc = {};
for (const f of fs.readdirSync(dir).filter(x => x.endsWith('.txt'))) {
  const txt = fs.readFileSync(dir + '/' + f, 'utf8');
  const n = /timemix n=(\d+)/.exec(txt)[1];
  const a = txt.indexOf('three parts against x0 '); if (a < 0) continue;
  const rows = {};
  for (const l of txt.slice(a).split('\n').slice(2)) { const m = /^(\S+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)/.exec(l); if (!m) break; rows[m[1]] = { p: +m[2], r: +m[3], t: +m[4] }; }
  for (const k of Object.keys(rows)) {
    const tw = rows[k + 'n']; if (!tw && !/n$/.test(k)) { (acc[n + ' ' + k] ||= { tot: [], p: rows[k].p, eff: [], cost: [] }).tot.push(rows[k].t); }
    if (tw) { const e = (acc[n + ' ' + k] ||= { tot: [], p: rows[k].p, eff: [], cost: [] }); e.eff.push(rows[k].t / tw.t); e.cost.push(tw.t); e.tot.push(rows[k].t); }
  }
}
const mm = v => v.length ? `${(v.reduce((s, x) => s + x, 0) / v.length).toFixed(4)} [${Math.min(...v).toFixed(3)}..${Math.max(...v).toFixed(3)}]` : '-';
for (const n of ['29', '30']) {
  console.log('order ' + n + ': arm, runs, pruning(nodes), pruning-effect t(X)/t(Xn), carried cost t(Xn)/t(x0), total t(X)/t(x0)');
  for (const k of Object.keys(acc).filter(x => x.startsWith(n + ' '))) { const e = acc[k]; console.log(k.split(' ')[1].padEnd(7), String(e.tot.length).padStart(2), e.p.toFixed(4).padStart(8), mm(e.eff).padStart(24), mm(e.cost).padStart(24), mm(e.tot).padStart(24)); }
}
