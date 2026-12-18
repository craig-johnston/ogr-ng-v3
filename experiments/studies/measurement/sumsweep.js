// node sumsweep.js file: min search_sec per (manifest, quota, pool) and Mnodes/s
const fs = require('fs'); const R = {};
for (const l of fs.readFileSync(process.argv[2], 'utf8').trim().split('\n')) {
  const m = /manifest=\S*_(\w+)\.txt quota=(\d+) pool=(\d+).*stubs_done=(\d+)\/(\d+) nodes=(\d+).*search_sec=([\d.]+)/.exec(l); if (!m) continue;
  const k = m[1] + ' q' + m[2] + ' p' + m[3]; (R[k] ||= { n: +m[6], t: [], done: m[4] === m[5] }).t.push(+m[7]);
}
const bins = [...new Set(Object.keys(R).map(k => k.split(' ')[0]))];
for (const b of bins) { console.log(b); for (const k of Object.keys(R).filter(x => x.startsWith(b + ' '))) { const r = R[k], t = Math.min(...r.t); console.log('  ', k.slice(b.length + 1).padEnd(12), t.toFixed(3).padStart(7), 's', (r.n / t / 1e6).toFixed(0).padStart(5), 'Mn/s', r.t.length, r.done ? '' : 'INCOMPLETE'); } }
