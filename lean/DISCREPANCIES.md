# Informal statements versus what Lean proves

No informal statement had to be weakened and none was found false. Points where the Lean version differs from, or is more precise than, the informal text:

1. **`C` must be an integer (sharpness).**  The informal statement reads "`C` integer (for real `C`
   replace by `⌊C⌋`)".  Lean: `C : ℕ` throughout; `real_C_counterexample` proves the counter-example:
   with `C = 1/2, m = 2, W = 4` the formula gives `17/2` but every 3-mark Golomb ruler with `F_4 ≤ 0`
   (equivalently `≤ 1/2`, energies are integers) has span `≥ 9`, and span `9` is attained.
   Corrected statement (proved): `sharpness`, `sharpness_attain`, `sharpness_lower`.
2. **Sharpness needs no `m ≥ 2`.**  The Lean theorems hold for all natural `m` under
   `C ≤ C(m+1,2)` and `W ≥ ⌊(m+2)²/4⌋` (this forces `W ≥ m+1` and `W ≥ 2m`, which are the only
   consequences used).  The lower bound (`sharpness_lower`) needs no hypothesis on `W` or `C`.
   Stated additively (`span + C = mW + C(m-q,2)`) to avoid truncated subtraction.
3. **Pivot exception.**  The informal statement reads "`1 ≤ p ≤ q = M-p` for all `M ≥ 3`
   (small-order exception at `M = 2`)".  Lean confirms the corrected statement: `pivot_pos` (`M ≥ 3`),
   `pivot_two` (`p = 0, q = 2` at `M = 2`), and `not_canonical_pivot_zero` (with `p = 0, q = M` the
   canonical condition is unsatisfiable).  `GolombRuler.sum_ne` / `canonical_xor` need only
   `1 ≤ p ≤ q`, `p + q = M` (so they hold at `M = 2` for the *choice* `p = q = 1`, not for the
   prescribed formula).  No order handled by the search (`M ≥ 19`) is affected.
4. **Canonical comparison uses the actual length.**  `Canonical M p q m := m p + m q + 1 ≤ m M`
   with `m M` the ruler's actual length (not the ceiling); `search_complete` is stated for
   `x M ≤ T`, so rulers strictly shorter than the ceiling are covered.
5. **Window-energy identity needs no `W ≥ 2`** (`windowEnergy_identity`); it holds for every `W`.
6. **Width rule (collision exactness).**  Lean's `mem_compW_iff` makes the side conditions explicit:
   `⌊T/2⌋ ≤ W`, `1 ≤ r ≤ W`, `P + r ≤ T`.  Also, `high_bits_vanish` needs both `T - P > W` and
   `T ≤ 2W`.  These match `W_bmap ≥ ⌈L/2⌉`, `L ≤ 2W_bmap`; no change to the claim.
   (Odd `T = 641`: `⌊T/2⌋ = 320 ≤ W = 320` suffices; 384 is a choice of the implementation — the Lean statement
   uses `⌊T/2⌋ ≤ W`.)
7. **Weaker-than-code quantities (sound).**  The implementation's `firstblank32_top` is `≤ firstblank`
   (sentinel 33); the code uses `hk = T-P` when `T-P > W_bmap`, whereas Lean uses the true largest
   zero slot (`≤ T-P`).  Both code values are weaker, hence sound; Lean proves the sharper
   set-level facts.
8. **Truncated division in the pre-midpoint rule.**  The code divides a possibly negative numerator
   by 2 (C++ truncation toward 0) and then prunes via `mark + fb_nc > next_limit`; in Lean the
   corresponding fact is `2·m_d + ml + ml + 1 ≤ U` (`pre_midpoint`), from which the natural-number
   floor form `pre_midpoint_floor` follows; a negative numerator corresponds to "no completion".
9. **What the Lean search checks that the code checks differently.**  Legality of a landing in the
   abstract search is the Golomb predicate on the extended mark set; the code tests the COMP bit.
   `lookahead1`, `not_collides_of_golomb`, `mem_compW_iff` prove the directions that are used for
   soundness (a legal landing is never in COMP, truncation does not change COMP membership); the
   converse (every non-COMP landing within `[1,T-P]` is Golomb-legal) is *not* needed for soundness
   and is not claimed.

No theorem contradicts a rule of the implementation.
