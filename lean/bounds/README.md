# Lower bounds on the length of Golomb rulers: Lean certificates

This is **separate from the search** and is not used by it. It holds the material of Lean 4 proofs that every Golomb ruler with n marks has two marks at least L apart (the statement
`LeapsInBounds.Golomb.LowerBound n L` of the Leaps-in-Bounds registry), obtained by checking a proof tree produced by an integer search over shifted-rank relaxations.

| Marks n | Length bound L | Lean theorem |
|---:|---:|---|
| 20 | 259 | `Pure20L259.lower_20` |
| 29 | 586 | `Pure29L586.lower_29` (does not use the published optimum for 28 marks) |
| 30 | 631 | `Pure30L631.lower_30` |

Each theorem has no hypothesis, depends only on the axioms `propext`, `Classical.choice` and `Quot.sound`, and was checked with Lean 4.37.0-rc1 and Mathlib `903b0b6f`. For n = 30 the 242 modules
of its import closure were also rebuilt from source in a clean directory and replayed one by one with `leanchecker` (all passed). The same kind of certificate, for smaller cases, exists for
n = 11 to 19, 23, 25, 26 and 27, each with a clean rebuild and replay; for n = 16 and 17 the bound is one more than the value verified in the registry.

## How it works

The search tree of the integer relaxation is exported as a Lean proof, one theorem per node, and the nodes are grouped into modules that can be compiled in parallel (a few hundred modules,
2 to 11 CPU-hours in all for the large cases, about 1.5 GB of memory per module). The method and the shifted-rank checker are K. Hashimoto's (Leaps-in-Bounds, MIT licence); what is new
here is generating the proof trees and cutting them into checkable modules.

## Contents

- `certificates/*.dag.json`: the dependency graphs of the generated proof trees (0.5 MB in all).
- `scripts/`: generators and drivers (`emit_pure.js`, `regroup.js`, `run_dag.js`, `run_clean.js`, `summarize.js`, and compile drivers for Windows). They need the proof-tree generator and the
  integer proof trees, which are **not part of this repository**, so the modules cannot be regenerated from here alone.
- `manifests/`: SHA-256 of every generated module and the import closure of each final theorem, so a regenerated or downloaded set of modules can be checked against them.

The generated Lean modules (hundreds of MB) are not tracked.

## Limits

- For 21, 22, 24 and 28 marks only weaker bounds, or bounds conditional on a stated hypothesis, are checked in Lean; the full proof trees for those cases were not closed.
- A pilot of a more compact checker (15 marks, L = 136) evaluates correctly in the kernel, but its soundness is not proved and it does not establish `LowerBound 15 137`.
