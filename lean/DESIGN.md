# DESIGN — the formal model

## Objects

| Concept | Lean | Notes |
|---|---|---|
| ruler with `M` gaps (`M+1` marks) | `m : ℕ → ℕ`, only `m 0 … m M` matter | `IsRuler M m`: `m 0 = 0`, strictly increasing on `0..M` |
| Golomb | `IsGolombSeq M m`, `GolombRuler M m` | all differences `m b - m a` (`a<b≤M`) distinct as index pairs |
| mark set | `marks M m : Finset ℕ` | |
| **bridge** to Sidon | `isGolombSeq_iff_isAddSidon`, `registry_isGolomb_iff_isAddSidon` | add-combi `IsAddSidon` ⇔ distinct positive differences |
| **bridge** to registry | `isGolombSeq_iff_registry`; `Registry.lean` = verbatim copy of `LeapsInBounds.Golomb.{IsGolomb, LowerBound, UpperBound}` | same objects as the Leaps-in-Bounds rows `golomb-ruler-n` |
| length | `m M` | |
| reflection | `mirror M m i = m M - m (M - i)` | `GolombRuler.mirror_golomb`, `IsRuler.reflect_length` |
| canonical condition | `Canonical M p q m := m p + m q + 1 ≤ m M` | compared with the **actual** length `m M` |
| pivots | `pivotP M = (M - midsegSize M)/2`, `pivotQ = pivotP + midsegSize`, `midsegSize = 2 - M%2` | `p + q = M`, `1 ≤ p` only for `M ≥ 3` |
| window energy | `rulerEnergy W M y = ∑_{a<b≤M} (W - (y b - y a))` (ℕ-truncated = `max 0`); set version `windowEnergy W (Y : Finset ℤ)` | bridge `rulerEnergy_eq_windowEnergy` |
| `q` of the sharpness theorem | `qOf C = max{j | C(j+1,2) ≤ C}` (`Nat.findGreatest`) | `C` is a **natural number** (integer budget) |

## Bitmaps are sets (`Collision.lean`)

For a prefix with mark set `A` (all marks `≤ P`, `P` the last placed mark):

* `distSet A = {b - a | a<b ∈ A}` (DIST), `listSet A P = {P - c | c ∈ A, c<P}` (LIST),
* `compSet A P = {r ≥ 1 | ∃ c ∈ A, δ ∈ distSet A, c + δ = P + r}` (COMP, untruncated),
* `compW w A P`: DIST truncated to `δ ≤ w`, index truncated to `1 ≤ r ≤ w` ("truncation to width `W` is
  intersection with `[1, W]`").
* `firstBlank S = sInf {r ≥ 1 | r ∉ S}`; `zeroSlots S B`, `hkTop S B` (largest zero slot in `[1,B]`),
  `kthZero S B k` (largest `r` with ≥ `k` zero slots `≥ r`).

No shift registers, words or lanes are modelled.

## Tables are hypotheses

* `H_minlen ml := ∀ s D y, GolombRuler s y → (∀ i<j≤s, y j - y i ∉ D) → ml s D ≤ y s`
  (models `ml_B(s,D)`, `minlen_tbl`, `dts_sum`-seeded, `choose16`).  Truncating a bitmap only shrinks `D`;
  all rule lemmas accept any `D ⊆ DIST`.
* `H_wt wt := ∀ W s C y, GolombRuler s y → rulerEnergy W s y ≤ C → wt W s C ≤ y s`
  (models `wt_minlen`; the C++ fallback to `lb_segs[m]` beyond the table cut is absorbed into `wt`).

## The search (`Search.lean`)

* A node is the list `l` of placed marks; `pre x n = [x 0, …, x n]`.
* `Visited M T lim l`: root `[0]`; child `l ++ [y]` iff `l.length ≤ M`, `y` > all marks, `y ≤ T`, `y ≤ lim l`,
  and `IsGolomb (insert y l.toFinset)` (registry predicate).
* `Admissible M T p q lim`: for all `x`, `n < M` with `GolombRuler M x`, `x M ≤ T`, `Canonical M p q x`:
  `x (n+1) ≤ lim (pre x n)`.
* `search_complete`: admissible ⇒ every such `x` has all prefixes (and the leaf `pre x M`) visited.
  The hypothesis is `x M ≤ T`, so rulers strictly shorter than the ceiling are included.
* Concrete limits (all functions of the prefix list): `limBase`, `limOuter` (outer suffix / `limit_at`,
  PostMark), `limRem1`, `limHk`, `limTrim`, `limKth`, `limMid`, `limPre`, `limWt`; prunes
  `pruneLookahead`, `pruneWt` (limit `0`).  `ruleLimitRaw` is the explicit `min` chain; `ruleLimitWt`
  adds both prunes.  `admissible_min` / `admissible_iInf` / `admissible_prune` are the composition lemmas.

## Mapping to `compute_canonical_child_limit` (`src/spec/canonical_spec.h`)

| C++ | Lean |
|---|---|
| Rule (a) PostMark / `limit_at(next_d)` | `outer_limit` (`d = n`, `d = n+1`), `limOuter` |
| midpoint tie-breaker (`p < d ≤ q`), `tmp = (T-1) - m_p - [d<q]·fb` | `at_midpoint`, `limMid` |
| Rule (b) ExactRem1 | `rem1`, `rem1_ceiling`, `limRem1` |
| Rule (c) Lookahead1 | `lookahead1`, `pruneLookahead` |
| Rule (d) `hk`, `L_k`, mirror floor, trim, k-th zero slot | `hk_bound`, `hk_ge_minlen`, `hk_ge_firstBlank`, `mirror_floor_hk`, `limTrim`, `kth_zero_bound` |
| pre-midpoint `(eff_max-1-ml-ml)/2` | `pre_midpoint`, `pre_midpoint_floor`, `limPre` |
| Rule (e) joint WT | `energy_add_choose_le`, `smallPairs_card_le_*`, `wt_feasible`, `wt_limit`, `limWt`, `pruneWt` |

Differences from the C++ that are deliberate: `eff_max = P + hk` is always used (sound for any `T-P`;
the code uses `hk = T-P` when `T-P > W_bmap`, which is weaker); `firstblank32_top ≤ firstblank` in the
code (weaker, hence also sound); the WT window cascade `W = 65, 97, 129, 161` is modelled by a single
generic `W` (apply the lemma once per window).
