# Lean theorems, their statements and status

Files are in `OgrLean/`.  Status vocabulary: **PROVED** (no hypothesis beyond the stated
premises), **PROVED-RELATIVE-TO** *(named hypotheses)*, **STATED-ONLY**.  All entries below are PROVED
or PROVED-RELATIVE-TO; nothing is STATED-ONLY except the "Not formalized" list at the end.

## Reused declarations (see REUSE.md)

| Declaration | Source | Use |
|---|---|---|
| `IsAddSidon` | add-combi `d66459ce`, `AddCombi/Mathlib/Combinatorics/Additive/Sidon.lean` (Apache-2.0) | imported; target of the bridge lemma |
| `LeapsInBounds.Golomb.IsGolomb/LowerBound/UpperBound` | registry `colpg/proving-ground-registry-bounds@816e7b9` (copy of Munro, MIT) → `Registry.lean`, verbatim | registry-compatible predicate; bridge lemma |
| `Finset.card_product_filter_lt`, `Nat.choose_two_right`, `Finset.sum_range_id`, `Nat.findGreatest` API, `Finset.sum_image/sum_sdiff`, `Finset.induction_on_max`, `Int.card_Icc`, … | Mathlib `903b0b6` | proofs |

## Model / bridges (`Basic.lean`, `Registry.lean`)

| Lean | Statement | Status | Hypotheses |
|---|---|---|---|
| `registry_isGolomb_iff_isAddSidon` | "distinct positive differences ⇔ Sidon" | PROVED | — |
| `isGolombSeq_iff_registry`, `isGolombSeq_iff_isAddSidon` | bridge to registry / add-combi | PROVED | `IsRuler` |
| `IsAddSidon.injOn_sub` | differences injective on `offDiag` (cf. Alexeev `Erdos707.lean`, own proof) | PROVED | — |
| `rulerEnergy_eq_windowEnergy` (`Energy.lean`) | ruler-level = set-level energy | PROVED | `IsRuler` |

## T1 Sharpness (`Sharpness.lean`, `Attain.lean`)

| Lean | Statement | Status | Hypotheses |
|---|---|---|---|
| `sharpness_lower` | Thm `thm:sharpness`, "Lower bound", (a) | PROVED | none (any naturals `m,W,C`) |
| `sharpness_attain` | Thm `thm:sharpness`, "Attainment", (b): Golomb, energy exactly `C`, span | PROVED | `Params m W C`: `C ≤ C(m+1,2)`, `W ≥ ⌊(m+2)²/4⌋` (`params_of_div`) |
| `sharpness` | eq. `eq:exact_rmin`: exact minimum `mW + C(m-q,2) - C` (additive form `y m + C = …`) | PROVED | `Params` |
| `sharpness_int` | same in `ℤ` | PROVED | `Params` |
| `real_C_counterexample` | real `C = 1/2, m = 2, W = 4`: formula 8.5, true minimum 9 | PROVED | — |
| `check_attainer_m2/3/4`, `check_min_m2/m3`, `check_attained_m3` (`Checks.lean`) | exhaustive small-instance cross-check | PROVED by `decide +kernel` (not in headline theorems, no `native_decide`) | — |
| `dsum_sep`, `dsum_rank`, `attainer_golomb` | the rank-separation argument | PROVED | `Params` |

## T2 (`Energy.lean`)

| `windowEnergy_identity` | `∑_t C(c_t,2) = ∑_{a<b∈Y} max(0, W-(b-a))` for finite `Y ⊆ ℤ` | PROVED | none (no `W ≥ 2` needed) |
|---|---|---|---|

## T3 (`Reflection.lean`)

| Lean | Statement | Status | Hypotheses |
|---|---|---|---|
| `IsRuler.mirror_isRuler`, `GolombRuler.mirror_golomb`, `IsRuler.reflect_length`, `IsRuler.reflect_reflect` | reflection preserves Golomb-ness and length | PROVED | — |
| `GolombRuler.sum_ne` | `m_p + m_q ≠ m_M` for `1 ≤ p ≤ q = M-p` (incl. `p = q`) | PROVED | `1 ≤ p ≤ q`, `p+q = M` |
| `GolombRuler.canonical_xor`, `canonical_or` | exactly one of `X`, `ρX` satisfies `m_p+m_q ≤ m_M - 1` (actual length) | PROVED | same |
| `pivot_pos`, `pivot_two`, `not_canonical_pivot_zero`, `pivot_examples` | small-order exception (`p = 0` at `M = 2`); `(13,14),(13,15),(14,15)` | PROVED | `M ≥ 3` for `pivot_pos` |

## T4 (`Collision.lean`)

| `collision_witness` | collision at `y ≤ T` ⇒ witness with `δ ≤ ⌊T/2⌋`, `y = c+δ` (original or inner-endpoint-interchanged) | PROVED | marks `≤ P < y ≤ T` |
|---|---|---|---|
| `mem_compW_iff` | `r ∈ COMP^{(W)} ⇔ r ∈ COMP^{(∞)}` for `r ∈ [1, min(W, T-P)]` | PROVED | `⌊T/2⌋ ≤ W` |
| `not_collides_of_golomb` | legal landing does not collide | PROVED | — |
| `distSet_le`, `listSet_le`, `compSet_le`, `high_bits_vanish` | if `T-P > W`, `T ≤ 2W`: LIST, DIST, COMP elements `≤ P < W` | PROVED | `T - P > W`, `T ≤ 2W` |

## T5 per-node rules (`Rules.lean`, `Wt.lean`)

| Lean | Rule | Status | Hypotheses |
|---|---|---|---|
| `lookahead1` | (a) `y-P ∉ COMP`, `P + firstblank(COMP) ≤ y` | PROVED | — |
| `rem1`, `rem1_ceiling` | (b) `m_{M-1} ≤ T - firstblank(DIST)` | PROVED | — |
| `remaining_in_zeroSlots`, `hk_bound`, `kth_zero_bound`, `zeroSlots_compW` | (c) remaining marks in zero slots; `x_M ≤ P+hk`; `x_{n+1} ≤ P + (k-th largest zero slot)`; width-truncated variant | PROVED | `zeroSlots_compW`: `⌊T/2⌋ ≤ W`, `T-P ≤ W` |
| `mirror_floor`, `mirror_floor_hk` | (d) canonical: completions have length `≥ m_p+m_q+1`; `m_p+m_q+1 ≤ P+hk` | PROVED | `Canonical` |
| `span_ge_minlen`, `pre_midpoint`, `pre_midpoint_floor` | (e) `m_d ≤ ⌊(U-1-ml(p-d,D)-ml(q-d,D))/2⌋` | PROVED-RELATIVE-TO `H_minlen` | `Canonical`, `x M ≤ U`, `D ⊆ DIST` |
| `at_midpoint` | (f) at-midpoint `m_d ≤ (U-1) - m_p - [d<q]·firstblank(DIST)` | PROVED | `Canonical` |
| `outer_limit`, `hk_ge_minlen`, `hk_ge_firstBlank` | (f) outer suffix / post-midpoint `L_k`, `hk ≥ firstblank` | PROVED-RELATIVE-TO `H_minlen` (not `hk_ge_firstBlank`) | `D ⊆ DIST` |
| `energy_add_choose_le`, `smallPairs_card_le_floating`, `smallPairs_card_le_anchored` | (g) counting core of the window-energy bound: `F_W ≤ raw - C(max(0,cnt-Pmax)+1,2)`, `Pmax = C(k,2)+min(k,z)` | PROVED (no table) | — |
| `wt_feasible`, `wt_limit` | (g) `wt[W][k][C*] ≤ hk`; `x_{n+1} + wt[W][k-1][C^flt] ≤ P+hk` | PROVED-RELATIVE-TO `H_wt` | `GolombRuler`, `x M ≤ T` |

(g) precisely: **proved** — `F_W` counting (distinct small differences lie in `F_W`; non-anchor pairs
`≤ C(k,2)`; anchor pairs `≤ min(k,z)` via COMP zero slots; omitted weights cost `≥ C(Δ+1,2)`);
**assumed** — the table value `wt_minlen` (`H_wt`); **not modelled** — computing `raw`, `cnt` by
`et_pack16` bytes, the 64-bit word windows, `z64/z96/z128/z160` popcounts (the code's `z = W-1` when
`T-P > W_bmap` is `≥` the true count and is covered because `Pmax` is a free upper bound).

## G1 (`G1.lean`)

| Declaration | Statement | Status |
|---|---|---|
| `g1Pair_of_golomb` | in a Golomb ruler the next two marks after `m d` are free landings with a new mutual distance | PROVED |
| `g1_bound` | canonical bound `v <= T - 2P - 1` (even M) / `u + v <= T - 2P - 1` (odd M) | PROVED |
| `g1_pair_exists` | both, at `d* = q - 2`, for every canonical Golomb ruler of length <= T | PROVED, no table premise |

## Late price rule (`Late.lean`) and the final profile (`Profile.lean`)

| Declaration | Statement | Status |
|---|---|---|
| `family_ineq` | Lemma 1 summed over a family of cuts: `R <= sum_t gap_t * load_t + sum mult * C(W)` for a Golomb ruler | PROVED |
| `cut_ineq` | Lemma 2: `(v - l_1) z_1 + sum_{t>=2} (v - l_t) <= v H + a G + sum mult C(W) - R` | PROVED |
| `steps_ge` | the clamp / reciprocal / shift arithmetic returns at least `z_1` (`1 <= z_1 <= 768`) | PROVED |
| `admissible_late` | the late per-node limit is `Admissible` for any valid rows and any bound `H >= x M - x n` | PROVED |
| `admissible_g1` | the G1 rejection is `Admissible` for any `rej` that only rejects states without the G1 pair | PROVED |
| `search_complete_profile` | rules (a)-(d) + late rule + G1: every canonical Golomb ruler of length <= T <= 768 is visited | PROVED-RELATIVE-TO `H_minlen`, valid cuts, `rej` |

## T6 capstone (`Search.lean`, `Final.lean`)

| Lean | Statement | Status | Hypotheses |
|---|---|---|---|
| `search_complete` | admissible limit ⇒ every canonical Golomb ruler with `x M ≤ T` (incl. `< T`) is visited | PROVED | `Admissible` |
| `admissible_min`, `admissible_iInf`, `admissible_prune`, `admissible_base/outer/rem1/hk/trim/kth/mid/pre/wt`, `admissible_pruneWt` | each rule limit admissible; `min`, prunes preserve admissibility | PROVED(-RELATIVE-TO `H_minlen`/`H_wt` for `outer, trim, pre` / `wt`) | |
| `ruleLimitRaw_admissible`, `ruleLimit_admissible`, `search_complete_ruleLimit` | explicit composition (a)-(f) | PROVED-RELATIVE-TO `H_minlen` | `1 ≤ p ≤ q`, `p+q = M` |
| `search_complete_up_to_reflection` | every Golomb ruler `≤ T`: it or its mirror is visited (T3+T6) | PROVED-RELATIVE-TO `H_minlen` | same |
| `search_complete_ruleLimitWt` | composition incl. WT rule + both prunes | PROVED-RELATIVE-TO `H_minlen`, `H_wt` | same |

## Not formalized (outside this development)

the tension relaxation theorem (supporting-slope certificate), the strengthened table construction (flow
overlay, Lindström short-rank refinement), the table-match claims for the window-energy tables ( its
structural item 1 follows from the proof of `gaps_bound` but is not stated), `prop:separation`
(computational counterexamples), the dynamic-horizon and ANDN-restoration theorem, the first part of the collision-exactness theorem
beyond the set-level statements above, §4.1 table construction (`choose16`, SubConv16, `B=18`
capped SOS, `u8` delta encoding), all empirical claims.
