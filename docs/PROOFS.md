# What is proved, and what is not

This covers the search specified in [SPEC.md](SPEC.md). "Lean" means machine-checked in [../lean](../lean) (Lean 4.37.0-rc1, Mathlib `903b0b6f`; only the axioms `propext`, `Classical.choice`,
`Quot.sound`; `lean/AXIOMS.txt`). "Paper" is a written proof that nobody has formalised. "Tested" is a deterministic computation that checks the claim on a finite set of cases.
Nothing below says the C++ or CUDA code is verified: no code was formally verified. COMP and DIST are the forward-exclusion and used-distance bitmaps of SPEC.md section 4.

## Per rule

| Claim | Status | Where | Premise / gap |
|---|---|---|---|
| Reflection: exactly one of a ruler and its mirror is canonical (`m_p + m_q <= m_M - 1`) | **Lean** | `Reflection.lean` | none |
| Bitmap width: truncating COMP/DIST to W >= floor(T/2) changes nothing for the active offsets; high bits vanish | **Lean** | `Collision.lean` | dynamic horizon shrinking (CPU) is paper only |
| Rules (a) outer / midpoint / pre-midpoint limits, (b) ExactRem1, (c) Lookahead1, (d) active span and k-th zero slot | **Lean**, relative to `H_minlen` | `Rules.lean`, `Search.lean` (`ruleLimit_admissible`) | `H_minlen`: the `minlen_tbl` / `choose16` bounds are true (assumption A1 and A5, checked by independent rebuild, not by Lean) |
| Search completeness: if every per-node limit is admissible, every canonical Golomb ruler of length <= ceiling is visited; the minimum of admissible limits is admissible | **Lean** | `Search.lean` (`search_complete`, `search_complete_up_to_reflection`, `admissible_min`) | abstract search over a Golomb-legality predicate; the bitmap legality test is not formalised |
| **Late price rule** (Lemma 1 hinge capacity, Lemma 2 combination and next-gap limit, the integer arithmetic, admissibility of the per-node limit for any valid bank) | **Lean** | `Late.lean` (`family_ineq`, `cut_ineq`, `steps_ge`, `admissible_late`) | the model takes the bank as any family of valid cuts (so it covers the embedded bank); the parsing of the bank text and the 32-bit range checks of the loader are not in the model. Premise: A1 only through the tables. Also tested: all rulers up to optimum + 15 of 8..16 marks in both orientations (1,080,274 prefix states, 0 lost continuations; a bank 4 units too strong is caught), `ogr_verify rules`, AVX2 gate == scalar gate on 12,000,000 random states |
| **G1 central pair test**: a canonical ruler within the ceiling always has the pair of next marks it looks for (free landings, new distance, canonical bound) | **Lean** | `G1.lean` (`g1_pair_exists`, `g1Pair_of_golomb`, `g1_bound`) | exact, no table premise |
| G1 as implemented on 64-bit words (`g1_partners`, `g1_pair_reject`) rejects only states with no such pair (the hypothesis `rej` of the composition) | **Tested** | `ogr_verify rules`, `tests/engine/rule_tests` | not formalised: an attempt to close it with `bv_decide` failed on the variable shifts. Evidence: 3,000,000 random word states (40,000,000 with `--full`): 730,291 rejections, 0 with a candidate pair present; all rulers of 9..11 marks (both orientations, three ceilings) never rejected, and the test does reject when the ceiling is lowered; the exhaustive pair oracle on random prefixes at d*; engine = reference node for node |
| Composition: rules (a) to (d), the late rule and G1 in one search; every canonical Golomb ruler within the ceiling is visited | **Lean** | `Profile.lean` (`search_complete_profile`) | relative to `H_minlen`, to valid bank cuts, and to the G1 predicate `rej` rejecting only states without the pair (the next row) |

## What no proof here covers

- **The tables.** `H_minlen` is a hypothesis. The tables are derived from `choose16` by code; `ogr_tables verify` rebuilds every per-order table independently and compares it bit for bit, and
  fixed checksums pin them. That is checking, not proof. The seed itself: A3 (columns for up to 14 marks regenerated; the 15- and 16-mark columns: see `data/tables/VERIFICATION.md`).
- **Published optima** up to 28 marks (A1).
- **The implementation**: bitmap and shift-register code, lanes, leaf batching, node counting, the CPU, CUDA and assembly engines, the stop policy, the distributed protocol. Evidence is
  differential: the CPU engine equals the scalar reference node for node (golden vectors, 85 fixed cases, panels of 384 and 622 stubs, whole trees at orders 12 to 14), the GPU equals the CPU,
  the solution sets equal an independent reference implementation and, for FLEGE, the published rulers; see [../tests/STATUS.md](../tests/STATUS.md).
- **Counting.** The node-count rule is tested against an independent brute-force walk; it is not proved.
- **Lower bounds** on ruler length (the other Lean project, [../lean/bounds](../lean/bounds)) are unrelated to the pruning proofs.

## Reproducing the Lean check

    cd lean && lake exe cache get && sh chk.sh        # "LEAN CHECK PASSED" (details in lean/README.md)

`G1.lean`, `Late.lean` and `Profile.lean` are part of the same library: a full `lake build` and `chk.sh` of this tree pass ("LEAN CHECK PASSED: 55 headline declarations"), and `AXIOMS.txt` lists every headline theorem with only the three standard axioms.

## Known weak points, in order of concern

1. The bit-parallel G1 (and every other piece of C++ and CUDA) is tested against references, not proved. The Lean model proves what the code is meant to compute.
2. `choose16`: the 15- and 16-mark columns are verified by recomputation only as far as `data/tables/VERIFICATION.md` says (A3).
3. A1 (published optima) is an assumption inherited from distributed.net's searches.
4. The Lean statement about the late rule is for any valid family of cuts; whether the embedded bank text parses into valid cuts is checked by the loader (and its range checks) at run time, not by Lean.
