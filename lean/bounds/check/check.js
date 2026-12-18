// Rebuilds and checks one lower-bound bundle (an archive of the import closure of a theorem `PureNLT.lower_N`).
//   node check.js <lake project with Mathlib already built> [--workers N]
// Run it in the unpacked bundle directory (it holds src/, FinalCheck.lean and SHA256SUMS). Every module of src/ is compiled with the
// project's Lean toolchain, in dependency order and in parallel, into out/; then FinalCheck.lean is run and the axioms of the theorem are printed.
// The project must provide Lean 4.37.0-rc1 and Mathlib 903b0b6f8adcb9254cd914395f1e1c7902548c2b (the project in lean/ of the repository does).
'use strict';
const fs = require('node:fs'), path = require('node:path'), cp = require('node:child_process'), os = require('node:os');
const args = process.argv.slice(2);
if (!args.length) { console.error('usage: node check.js <lake project dir> [--workers N]'); process.exit(2); }
const project = path.resolve(args[0]);
let workers = Math.max(1, Math.min(8, os.cpus().length >> 1));
if (args.includes('--workers')) workers = +args[args.indexOf('--workers') + 1];
const here = __dirname, src = path.join(here, 'src'), out = path.join(here, 'out');
fs.mkdirSync(out, { recursive: true });

const r = cp.spawnSync('lake', ['env', 'node', path.join(here, 'envpath.js')], { cwd: project, encoding: 'utf8' });
if (r.status !== 0) { console.error('cannot run `lake env` in ' + project + '\n' + (r.stderr || '')); process.exit(2); }
const leanPath = [r.stdout.trim(), out].filter(Boolean).join(path.delimiter);

const mods = new Map();
(function scan(dir, prefix) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    if (e.isDirectory()) scan(path.join(dir, e.name), prefix ? prefix + '.' + e.name : e.name);
    else if (e.name.endsWith('.lean')) mods.set((prefix ? prefix + '.' : '') + e.name.slice(0, -5), path.join(dir, e.name));
  }
})(src, '');
const info = new Map();
for (const [m, f] of mods) info.set(m, { f, deps: [...fs.readFileSync(f, 'utf8').matchAll(/^(?:public\s+|meta\s+)*import(?:\s+all)?\s+(\S+)/gm)].map(x => x[1]).filter(d => mods.has(d)), state: 'wait' });
console.log(`${info.size} modules, ${workers} workers`);

let running = 0, failed = false, done = 0;
function lean(argv, cb) {
  const p = cp.spawn('lean', argv, { cwd: project, env: { ...process.env, LEAN_PATH: leanPath } });
  let o = ''; p.stdout.on('data', d => o += d); p.stderr.on('data', d => o += d);
  p.on('close', code => cb(code, o));
}
function pump() {
  if (failed) return;
  for (const [m, j] of info) {
    if (running >= workers) break;
    if (j.state !== 'wait' || !j.deps.every(d => info.get(d).state === 'done')) continue;
    j.state = 'run'; ++running;
    const olean = path.join(out, ...m.split('.')) + '.olean';
    fs.mkdirSync(path.dirname(olean), { recursive: true });
    lean(['-R', src, '-o', olean, j.f], (code, o) => {
      --running;
      if (code !== 0) { failed = true; console.error(`FAILED ${m}\n${o}`); return; }
      j.state = 'done'; if (++done % 50 === 0 || done === info.size) console.log(`${done}/${info.size}`);
      if (done === info.size) finish(); else pump();
    });
  }
}
function finish() {
  lean([path.join(here, 'FinalCheck.lean')], (code, o) => {
    console.log(o.trim());
    if (code !== 0 || /sorry|error/i.test(o)) { console.error('FINAL CHECK FAILED'); process.exit(1); }
    console.log('BOUND CHECKED');
  });
}
pump();
process.on('exit', c => { if (failed && !c) process.exitCode = 1; });
