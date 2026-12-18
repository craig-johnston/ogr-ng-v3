# Generator: from an integer proof tree to Lean modules

A lower bound `LowerBound n L` (every Golomb set with `n` elements has two elements at distance at least `L`) is proved by an **integer proof tree**: a finite tree of case splits on the
positions of shifted ranks, each leaf closed by an integer inequality. The tools here replay such a tree without any solver and write it out as chunked Lean modules; Lean's kernel then checks
every node (`decide +kernel`). Nothing outside Lean supplies a premise: `trees/check.js` replays the tree first and the emitters refuse a tree that does not replay as complete.

The trees are the inputs, and they are **not in git**: they are in the release asset `bounds-trees.tar.gz` (17 files, about 5 MB, `SHA256SUMS` inside). Unpack it here so that the files appear in `generator/trees/`.
The search that discovered the trees (it asks an LP solver for integer edge weights) is not part of this repository. It is not needed: the trees are replayed, and the generated modules are checked, independently of how the trees were found.

| File | Purpose |
|---|---|
| `trees/check.js`, `check-join.js`, `top.js`, `verify.js` | tree reader and replay checkers |
| `trees/shape.js`, `emit.js` | emitters of the Lean text (`render`, `leaf`) |
| `emit_pure.js` | emits a pure shifted tree as a linear chain of modules into `work/chain/` |
| `regroup.js` | regroups the chain into modules that form a dependency graph (so they compile in parallel) into `work/src/`, and writes `work/<Name>.dag.json` |
| `emit_cert.js` | emitter for trees with omitted-label or symmetric branches (11 and 12 marks), in the upstream `CertTree` format |
| `support/SignedFrontier.lean`, `support/CertHelpers.lean` | the two support modules that every bundle imports |
| `trees/LICENSE` | licence of the upstream files these emitters are based on (MIT, K. Hashimoto) |

## Commands

    mkdir -p work/chain work/src
    node --max-old-space-size=12000 emit_pure.js --emit Pure30L631.tree.json     # work/chain/Pure30L631C*.lean
    node regroup.js Pure30L631 48                                               # work/src/Pure30L631C*.lean (B = 48 dual leaves per unit module)

The family name is derived from the tree (`Pure<n>L<T+1>`). `work/src` is then byte for byte the set of generated modules in the bundle of the same name (compare with `manifests/<Name>.sha256`).
To compile and check them, put `support/*.lean` and the five upstream files (taken from any bundle) next to them, or simply use the bundle: `check/check.js`.

| Bound | Tree | Command | `B` | Reproduced |
|---|---|---|---:|---|
| 13 marks, 101 | `Pure13L101.tree.json` | `emit_pure.js` + `regroup.js` | 96 | byte for byte |
| 14, 118 | `Pure14L118.tree.json` | same | 96 | byte for byte |
| 15, 137 | `Pure15L137.tree.json` | same | 96 | byte for byte |
| 16, 158 | `Pure16L158.tree.json` | same | 96 | byte for byte |
| 17, 181 | `Pure17L181.tree.json` | same | 96 | byte for byte |
| 18, 205 | `Pure18L205.tree.json` | same | 96 | byte for byte |
| 19, 231 | `Pure19L231.tree.json` | same | 96 | byte for byte |
| 20, 259 | `Pure20L259.tree.json` | same | 48 | byte for byte |
| 23, 352 | `Pure23L352.tree.json` | same | 96 (72 or more gives the same modules) | byte for byte |
| 25, 423 | `Pure25L423.tree.json` | same | 96 | byte for byte |
| 26, 461 | `Pure26L461.tree.json` | same | 96 | byte for byte |
| 27, 501 | `Pure27L501.tree.json` | same | 96 | byte for byte |
| 29, 586 | `Pure29L586.tree.json` | same | 48 | byte for byte |
| 30, 631 | `Pure30L631.tree.json` | same | 48 | byte for byte |
| 11, 69 | `Pure11L69.tree.json` | `emit_cert.js --emit T 48`, then again with `--lemma-spine` (both write `work/src`) | 48 | byte for byte |
| 11, 72 | `Pure11L72.tree.json` | `emit_cert.js` as above | not found | **not reproduced** (B = 96 gives 971 modules, the bundle has 939) |
| 12, 85 | `Pure12L85.tree.json` | `emit_cert.js` as above | not found | **not reproduced** |

"Reproduced" means that the modules produced from the tree on a clean checkout have the same SHA-256 as the modules of the bundle, so the bundle is exactly what these tools write. The bundles for 11 marks
(72) and 12 marks (85) can be checked in Lean like all the others; only their generation from the tree has not been re-established.
