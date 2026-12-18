// Regenerates the headline tables of the top-level README from the recorded measurements in tests/bench/results.
//   node tests/bench/readme_tables.js [machine-id]
// Inputs: survey_o28/29/30.txt (whole-tree node counts of one pass, from `ogr_survey --order N`) and one ogr_bench --json file per (machine, panel).
// Time = nodes / rate. Nothing is typed in by hand.
'use strict';
const fs = require('fs'), path = require('path');
const dir = path.join(__dirname, 'results');
const YEAR = 365.25 * 86400;
const machines = {
  'win_i5-13500_rtx4070': { name: 'i5-13500 (18 threads) + RTX 4070', gpu: 'RTX 4070', cpu: 'all 18 threads of the i5-13500' },
  'linux_xeon8592_h200': { name: 'Xeon Platinum 8592+ (22 threads) + H200', gpu: 'H200', cpu: 'all 22 threads of the Xeon Platinum 8592+' },
};
const id = process.argv[2] || 'win_i5-13500_rtx4070';
const m = machines[id];
if (!m) { console.error('unknown machine id'); process.exit(1); }

function survey(order) {
  const t = fs.readFileSync(path.join(dir, `survey_o${order}.txt`), 'utf8');
  const g = (re) => { const x = re.exec(t); if (!x) throw new Error('survey_o' + order + ': pattern not found'); return parseFloat(x[1]) / 1e18; };
  return { flege: g(/FLEGE-limit total nodes, one pass\s*:\s*([0-9.e+]+) nodes/), ours: g(/(?:OGR-NG v3|v3\.3) total nodes, one pass\s*:\s*([0-9.e+]+) nodes/) };
}
function bench(order) {
  const j = JSON.parse(fs.readFileSync(path.join(dir, `${id}_panel${order}.json`), 'utf8'));
  const e = {};
  for (const x of j.engines) e[x.engine] = x.nodes_per_sec;
  return e;
}
const S = { 28: survey(28), 29: survey(29), 30: survey(30) };
const B29 = bench(29), B30 = bench(30);
// OGR-28 has no panel of its own: it uses the rates measured on the OGR-29 panel. FLEGE's assembly core stops at order 29, so its OGR-29 rate is used for OGR-30 too.
const rate = { 28: { fl: B29.flege, cpu: B29.cpu, gpu: B29.gpu }, 29: { fl: B29.flege, cpu: B29.cpu, gpu: B29.gpu }, 30: { fl: B29.flege, cpu: B30.cpu, gpu: B30.gpu } };

const fmtY = (v) => { const r = v >= 1e4 ? Math.round(v / 100) * 100 : v >= 1e3 ? Math.round(v / 10) * 10 : v >= 100 ? Math.round(v / 5) * 5 : Math.round(v); return r.toString().replace(/\B(?=(\d{3})+(?!\d))/g, ','); };
const years = (exa, r) => exa * 1e18 / r / YEAR;
const T = {};
for (const o of [28, 29, 30]) T[o] = { fl: years(S[o].flege, rate[o].fl), cpu: years(S[o].ours, rate[o].cpu), gpu: years(S[o].ours, rate[o].gpu) };
const vs = (a, b, what) => { if (a / b >= 2) return `${(a / b).toFixed(1)} times as long as ${what}`; const p = (1 - a / b) * 100; return p >= 0 ? `${p.toFixed(0)}% less time than ${what}` : `${(-p).toFixed(0)}% more time than ${what}`; };

console.log(`Machine: ${m.name}\n`);
console.log('Search space (nodes in one complete pass, Exa = 10^18):\n');
console.log('| | FLEGE | OGR-NG v3 | Fewer nodes |');
console.log('|---|---:|---:|---:|');
for (const o of [28, 29, 30]) console.log(`| OGR-${o} | ${S[o].flege.toFixed(1)} Exa | ${S[o].ours.toFixed(1)} Exa | **${((1 - S[o].ours / S[o].flege) * 100).toFixed(1)}%** fewer |`);
console.log(`\nTime for one complete pass, in years of continuous running. "CPU" is ${m.cpu}; "GPU" is one ${m.gpu}:\n`);
console.log(`| | FLEGE (CPU) | OGR-NG v3 (CPU) | OGR-NG v3 (${m.gpu}) |`);
console.log('|---|---:|---:|---:|');
for (const o of [28, 29, 30]) console.log(`| OGR-${o} | ${fmtY(T[o].fl)} years | ${fmtY(T[o].cpu)} years (${vs(T[o].cpu, T[o].fl, 'FLEGE')}) | **${fmtY(T[o].gpu)} years** (${vs(T[o].gpu, T[o].fl, 'FLEGE')}) |`);
console.log(`\nOGR-29 and OGR-30 against the OGR-28 pass that FLEGE did (${fmtY(T[28].fl)} years on the CPU):\n`);
for (const o of [29, 30]) for (const [k, n] of [['cpu', 'CPU'], ['gpu', m.gpu]]) console.log(`- OGR-${o} on the ${n}: ${fmtY(T[o][k])} years, ${vs(T[o][k], T[28].fl, 'FLEGE needed for OGR-28')}`);
console.log(`\nRates used (Mnodes/s): FLEGE ${(rate[29].fl / 1e6).toFixed(0)}, OGR-NG v3 CPU ${(B29.cpu / 1e6).toFixed(0)} (OGR-29 and OGR-28) / ${(B30.cpu / 1e6).toFixed(0)} (OGR-30), GPU ${(B29.gpu / 1e6).toFixed(0)} / ${(B30.gpu / 1e6).toFixed(0)}`);
