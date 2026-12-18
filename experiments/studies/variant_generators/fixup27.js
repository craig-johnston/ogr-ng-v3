const fs = require('fs');
const base = '<repo>/_internal/work/v32r3/';
const crlf = String.fromCharCode(13, 10), lf = String.fromCharCode(10);
function edit(f, fn) { let d = fs.readFileSync(base + f, 'utf8').split(crlf).join(lf); d = fn(d); fs.writeFileSync(base + f, d); }
function rep(d, a, b) { if (!d.includes(a)) throw new Error('missing: ' + a.slice(0, 70)); return d.replace(a, b); }
edit('DECISIONS.md', d => {
  const a = d.indexOf('## D45. C4 hole budget');
  const b = d.indexOf('## D46.');
  if (a < 0 || b < 0) throw new Error('D45');
  const neu = `## D45. C4 hole budget - MEASURED (count only): 0 removed at both orders; DEFER

**Premises (label).** Budgets of missing distances in 1..W for W = 16, 27, 32, 37, 64, 96, 128, 160, 192 from \`signed6/shape-29.csv\` / \`shape-30.csv\` (the \`holes*\` columns of the ceiling row, which are also the maximum over all rows: 0 non-monotone cells): 29/623: 4, 5, 5, 5, 8, 12, 18, 28, 44; 30/680: 5, 6, 6, 7, 9, 14, 20, 31, 48. Window 192 tightened by the signed7 statement (at least 157 of the first 192 distances occur at 29, 155 at 30): 35 and 37. Computer-assisted (same status as C1), not replicated. Both witnesses (both orientations) satisfy every budget (checked in the loader; stop-and-report otherwise).
**Rule as measured.** At a node with k+1 marks placed, r = n - 1 - k marks to place, q = old marks within W of the frontier: missing(W) - (C(r,2) + r*q) > budget(W) is a violation (future marks create at most C(r,2) new-new distances and r*q new-old distances up to W). State-based, so I report both the node itself and its strict descendants.
**Count only (M, \`x3count\`, hole state kept incrementally along the path).** Share of v3.2 nodes at or below a violating node: 0.0000% in every window and in the union, self included and strict descendants, on all four panels (29a 855 stubs, 29b 900, 30a 690, 30b 687 distinct stubs). Instrument check (\`xholes\`): along the witness prefixes (both orientations, 54 / 56 prefixes) the test never fires (sound), and it fires once every budget is lowered by 5 (29) / 6 (30), so the plumbing is alive; the allowance C(r,2) + r*q is too generous for the rule to bind inside the v3.2 tree.
**Decision.** DEFER with the number 0 (below the 0.1% rule); not built. A tighter allowance (only distances that the remaining marks can still create given the ceiling) is the way to make it bite; that is a math-session item.

`;
  return d.slice(0, a) + neu + d.slice(b);
});
edit('PHASE1.md', d => {
  d = rep(d, '| C4 hole budget | - | - | - | - | - | - | UNTESTED |', '| C4 hole budget | not built | 1.0000 (0.0000% removed) | - | - | - | - | DEFER |');
  d = rep(d, '| C4 hole budget | - | - | - | - | UNTESTED |', '| C4 hole budget | 1.0000 (0.0000% removed) | - | not built | - | DEFER |');
  d = rep(d, '| C4 | UNTESTED | UNTESTED | - |', '| C4 | DEFER (0.0000%) | DEFER (0.0000%) | computer-assisted budgets (as C1), allowance rule as measured in D45 |');
  d = rep(d, 'C4 hole budget (instrument missing); GPU for D23', 'GPU for D23');
  d = rep(d, '5. Clarify `unproved_positions`', '5. A tighter allowance for the hole budget (the distances the remaining marks can still create given the ceiling, not C(r,2) + r*q): with the loose allowance C4 removes nothing (D45).\n6. Clarify `unproved_positions`');
  return d;
});
console.log('ok');
