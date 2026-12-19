// Rebuilds and checks one lower-bound bundle (an archive of the import closure of a theorem `PureNLT.lower_N`).
//   node check.js <lake project with Mathlib already built> [--bundle DIR] [--workers N] [--memory MB]
// DIR is a bundle directory (it holds src/, FinalCheck.lean and SHA256SUMS); the default is the directory of this script, so a bundle can be checked in place. Every module of src/ is compiled with the
// project's Lean toolchain, in dependency order and in parallel, into out/; then FinalCheck.lean is run and the axioms of the theorem are printed.
// With --platform <root of a leaps-in-bounds checkout> the unchanged platform checker scripts/check_lean.lean is also run on the compiled theorem (the project must be <root>/formal),
// together with two negative controls (the same theorem against `LowerBound n (L+1)` and `LowerBound (n+1) L`, both of which must be rejected).
// The project must provide Lean 4.37.0-rc1 and Mathlib 903b0b6f8adcb9254cd914395f1e1c7902548c2b (the project in lean/ of the repository does).
'use strict';
const fs = require('node:fs'), path = require('node:path'), cp = require('node:child_process'), os = require('node:os');
const args = process.argv.slice(2);
if (!args.length) { console.error('usage: node check.js <lake project dir> [--bundle DIR] [--workers N] [--memory MB]'); process.exit(2); }
const project = path.resolve(args[0]);
let workers = Math.max(1, Math.min(8, os.cpus().length >> 1));
if (args.includes('--workers')) workers = +args[args.indexOf('--workers') + 1];
const opt = (name, dflt) => (args.includes(name) ? args[args.indexOf(name) + 1] : dflt);
const here = path.resolve(opt('--bundle', __dirname)), memory = +opt('--memory', 16000), src = path.join(here, 'src'), out = path.join(here, 'out');
fs.mkdirSync(out, { recursive: true });

const r = cp.spawnSync('lake', ['env', 'node', path.join(__dirname, 'envpath.js')], { cwd: project, encoding: 'utf8' });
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
    lean(['-M', String(memory), '-R', src, '-o', olean, j.f], (code, o) => {
      --running;
      if (code !== 0) { failed = true; console.error(`FAILED ${m} (exit code ${code})\n${o}`); return; }
      j.state = 'done'; if (++done % 50 === 0 || done === info.size) console.log(`${done}/${info.size}`);
      if (done === info.size) finish(); else pump();
    });
  }
}
function finish() {
  lean(['-M', String(memory), path.join(here, 'FinalCheck.lean')], (code, o) => {
    console.log(o.trim());
    if (code !== 0 || /sorry|error/i.test(o)) { console.error('FINAL CHECK FAILED'); process.exit(1); }
    console.log('BOUND CHECKED');
    if (platform) platformCheck();
  });
}
const platform = opt('--platform', null);
function platformCheck() {
  const fc = fs.readFileSync(path.join(here, 'FinalCheck.lean'), 'utf8');
  const entry = /^import (S+)/m.exec(fc)[1], theorem = /#print axioms (S+)/.exec(fc)[1], [, n, L] = /LowerBound (d+) (d+)/.exec(fc).map(Number);
  const e = (id, a, b) => ({ id, statementModule: 'LeapsInBounds.Statements.Golomb', statement: 'LeapsInBounds.Golomb.LowerBound', args: [a, b], proofModule: entry, theorem });
  const input = path.join(out, 'platform_check.json');
  fs.writeFileSync(input, JSON.stringify([e('claimed', n, L), e('control-longer', n, L + 1), e('control-more-marks', n + 1, L)]));
  const p = cp.spawnSync('lake', ['env', 'lean', '-M', String(memory), '--run', path.join(path.resolve(platform), 'scripts', 'check_lean.lean'), input], { cwd: project, env: { ...process.env, LEAN_PATH: leanPath }, encoding: 'utf8' });
  let failures = null;
  try { failures = p.status === 0 ? JSON.parse(p.stdout) : null; } catch (err) { /* reported below */ }
  if (!failures) { console.error('PLATFORM CHECK FAILED TO RUN: ' + p.stdout + p.stderr); process.exit(1); }
  const ok = !('claimed' in failures) && 'control-longer' in failures && 'control-more-marks' in failures;
  console.log('platform checker: claimed bound ' + ('claimed' in failures ? 'REJECTED: ' + failures.claimed : 'accepted') + '; control with L+1 ' + ('control-longer' in failures ? 'rejected' : 'ACCEPTED') + '; control with n+1 ' + ('control-more-marks' in failures ? 'rejected' : 'ACCEPTED'));
  if (!ok) process.exit(1);
  console.log('PLATFORM CHECK PASSED');
}
pump();
process.on('exit', c => { if (failed && !c) process.exitCode = 1; });
