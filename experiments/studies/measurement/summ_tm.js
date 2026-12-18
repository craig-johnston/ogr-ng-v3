// node summ_tm.js <ref: x0|v32> <dir>... : per order and arm, pruning (nodes), rate, time over all runs of the listed directories (mean, min..max)
const fs = require('fs');
const ref = process.argv[2], dirs = process.argv.slice(3);
const res = {};
for (const d of dirs) for (const f of fs.readdirSync(d).filter(x => x.endsWith('.txt'))) {
  const txt = fs.readFileSync(d + '/' + f, 'utf8');
  const n = /timemix n=(\d+)/.exec(txt)[1];
  const a = txt.indexOf('three parts against ' + ref + ' ');
  if (a < 0) continue;
  for (const l of txt.slice(a).split('\n').slice(2)) {
    const m = /^(\S+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)/.exec(l);
    if (!m) break;
    const k = n + ' ' + m[1];
    (res[k] ||= []).push({ p: +m[2], r: +m[3], t: +m[4], se: +m[5] });
  }
}
const arms = [...new Set(Object.keys(res).map(k => k.split(' ')[1]))];
for (const n of ['29', '30']) {
  console.log(`order ${n}, reference ${ref} (${dirs.join(', ')})`);
  console.log('arm      runs  pruning(nodes)  rate    time mean [min..max]');
  for (const a of arms) {
    const v = res[n + ' ' + a]; if (!v) continue;
    const mean = x => x.reduce((s, y) => s + y, 0) / x.length;
    console.log(a.padEnd(8), String(v.length).padStart(3), mean(v.map(x => x.p)).toFixed(4).padStart(12), mean(v.map(x => x.r)).toFixed(4).padStart(8), mean(v.map(x => x.t)).toFixed(4).padStart(9), `[${Math.min(...v.map(x => x.t)).toFixed(3)}..${Math.max(...v.map(x => x.t)).toFixed(3)}]`);
  }
}
