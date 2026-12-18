# Prior work, reuse and licences

Dependencies and prior formalisations were checked against the pinned Mathlib commit (by searching its source) and the public repositories named below.

| # | Item | What it provides | Licence | Used? |
|---|---|---|---|---|
| 1 | **Mathlib** `903b0b6f8adcb9254cd914395f1e1c7902548c2b` (2026-11-27) | No Sidon-set or Golomb-ruler definitions at this commit. Useful existing API: `Finset.card_product_filter_lt`, `Nat.choose_two_right`, `Nat.choose_succ_succ`, `Finset.sum_image`, `Finset.sum_sdiff`, `Finset.induction_on_max`, `Int.card_Icc`. | Apache-2.0 | yes |
| 2 | **add-combi** `d66459ce4e109313a49af3d99ae77405467e84a6` (2026-11-28) | `IsMulSidon` / `IsAddSidon` with the basic lemmas (author David B. Hulak). No Golomb ruler or difference lemma. | Apache-2.0 | imported (`IsAddSidon`) |
| 3 | **Alexeev, `Erdos707.lean`** | An `IsSidon` predicate equal to `IsAddSidon`, and the equivalence with difference injectivity. No licence is stated. | none stated | not used; the equivalent lemma is proved independently (`IsAddSidon.injOn_sub`) |
| 4 | **Leaps in Bounds registry** (`proving-ground-registry-bounds`, commit `816e7b967e5f08a7edf35bfa16b75c64d22adc1c`, 2026-12-04), `LeapsInBounds/Statements/Golomb.lean` | `IsGolomb`, `LowerBound n L` (some two marks are at least L apart), `UpperBound n L`; a copy of Daniel Munro's definitions. | MIT | copied verbatim with attribution into `Registry.lean` |
| 5 | **DeepMind formal-conjectures** (Golomb, Sidon and difference-set formalisations) | Statements of conjectures about disjoint Golomb rulers and sparse rulers only; no pruning or lower-bound proofs. | Apache-2.0 | no |
| 6 | **Literature** | The mathematics of the integer-budget sharpness, the window-energy identity, reflection, the collision-witness length, the soundness of the pruning rules relative to tables, and the completeness of an abstract depth-first search is elementary; no earlier Lean formalisation of it was found. | n/a | new here |

Summary: `IsAddSidon` is imported, the registry definitions are copied with attribution, the difference-injectivity lemma is proved independently, Mathlib lemmas are used as listed, and
everything else is new.
