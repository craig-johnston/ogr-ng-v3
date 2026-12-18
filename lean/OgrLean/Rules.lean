import Mathlib
import OgrLean.Basic
import OgrLean.Collision
import OgrLean.Reflection

/-!
# T5. Per-node rule soundness (relative to explicit table hypotheses)

Model: `x` is a Golomb ruler with `M` gaps (`GolombRuler M x`), ceiling `T` (`x M ≤ T`).  A search
node is the prefix `x 0 .. x n` (`n < M`); `P = x n` is the last placed mark, the next mark is
`x (n+1)`.  Bitmaps are sets of naturals (`distSet`, `compSet` of `Collision.lean`):
`DIST_n = distSet (marks n x)`, `COMP_n = compSet (marks n x) (x n)`.

The C++ reference is `src/spec/ogr29_canonical_spec.h`, `compute_canonical_child_limit`.  Rule names below follow the code comments
§4.2.  Tables are hypotheses: `H_minlen` below; the WT hypothesis `H_wt` is in `Wt.lean`.
-/

namespace Ogr

open Finset

/-- `firstblank(S)`: least `r ≥ 1` with `r ∉ S` (set-level `firstblank` of a bitmap). -/
noncomputable def firstBlank (S : Set ℕ) : ℕ := sInf {r | 1 ≤ r ∧ r ∉ S}

theorem firstBlank_le {S : Set ℕ} {r : ℕ} (h1 : 1 ≤ r) (h : r ∉ S) : firstBlank S ≤ r :=
  Nat.sInf_le ⟨h1, h⟩

section
open Classical
/-- Zero slots of a bitmap `S` inside `[1, B]`. -/
noncomputable def zeroSlots (S : Set ℕ) (B : ℕ) : Finset ℕ := (Icc 1 B).filter (fun r => r ∉ S)

/-- `hk`: the largest zero slot of `S` in `[1, B]` (`0` if there is none). -/
noncomputable def hkTop (S : Set ℕ) (B : ℕ) : ℕ := Nat.findGreatest (fun r => r ∈ zeroSlots S B) B

/-- The `k`-th largest zero slot of `S` in `[1, B]`: the largest `r` such that at least `k`
zero slots are `≥ r` (`0` if there are fewer than `k` zero slots). -/
noncomputable def kthZero (S : Set ℕ) (B k : ℕ) : ℕ :=
  Nat.findGreatest (fun r => k ≤ ((zeroSlots S B).filter (fun z => r ≤ z)).card) B

end

/-- **Hypothesis `H_minlen`** (a table, assumed; it is not certified here): `ml s D` is
a lower bound for the span of any `s`-segment Golomb ruler whose differences avoid `D`.
Used by rules (e), (f) and the outer/trim limits.  Models `minlen_tbl` / `ml_B(s, D)`. -/
def H_minlen (ml : ℕ → Set ℕ → ℕ) : Prop :=
  ∀ (s : ℕ) (D : Set ℕ) (y : ℕ → ℕ), GolombRuler s y →
    (∀ i j, i < j → j ≤ s → y j - y i ∉ D) → ml s D ≤ y s

section
variable {M : ℕ} {x : ℕ → ℕ}

theorem IsRuler.lt_of_lt (h : IsRuler M x) {i j : ℕ} (hi : i ≤ M) (hj : j ≤ M) (e : x i < x j) :
    i < j := by
  by_contra hn
  have := h.le_of_le (not_lt.1 hn) hi
  omega

theorem GolombRuler.restrict (h : GolombRuler M x) {n : ℕ} (hn : n ≤ M) : GolombRuler n x :=
  ⟨⟨h.ruler.zero, fun i j hij hj => h.ruler.mono i j hij (by omega)⟩,
    fun a b c d hab hb hcd hd e => h.golomb a b c d hab (by omega) hcd (by omega) e⟩

/-- A difference involving an index beyond the prefix is not in `DIST_n`.  STATUS: PROVED. -/
theorem GolombRuler.diff_notin_dist (h : GolombRuler M x) {n i j : ℕ} (hij : i < j) (hjM : j ≤ M)
    (hn : n < j) : x j - x i ∉ distSet (marks n x) := by
  rintro ⟨a, ha, b, hb, hab, e⟩
  obtain ⟨i1, hi1, rfl⟩ := mem_marks.1 ha
  obtain ⟨i2, hi2, rfl⟩ := mem_marks.1 hb
  have h12 : i1 < i2 := h.ruler.lt_of_lt (by omega) (by omega) hab
  have := h.golomb i j i1 i2 hij hjM h12 (by omega) e.symm
  omega

theorem GolombRuler.firstBlank_dist_le (h : GolombRuler M x) {n i j : ℕ} (hij : i < j)
    (hjM : j ≤ M) (hn : n < j) : x i + firstBlank (distSet (marks n x)) ≤ x j := by
  have := firstBlank_le (S := distSet (marks n x)) (r := x j - x i)
    (by have := h.ruler.mono i j hij hjM; omega) (h.diff_notin_dist hij hjM hn)
  have := h.ruler.mono i j hij hjM
  omega

/-- Any later landing offset `x j - x n` is not in `COMP_n`.  STATUS: PROVED. -/
theorem GolombRuler.sub_notin_comp (h : GolombRuler M x) {n j : ℕ} (hnj : n < j) (hjM : j ≤ M) :
    x j - x n ∉ compSet (marks n x) (x n) := by
  rintro ⟨-, c, hc, δ, ⟨a, ha, b, hb, hab, rfl⟩, e⟩
  obtain ⟨i, hi, rfl⟩ := mem_marks.1 hc
  obtain ⟨i1, hi1, rfl⟩ := mem_marks.1 ha
  obtain ⟨i2, hi2, rfl⟩ := mem_marks.1 hb
  have h12 : i1 < i2 := h.ruler.lt_of_lt (by omega) (by omega) hab
  have hxj : x n < x j := h.ruler.mono n j hnj hjM
  have hin : x i ≤ x n := h.ruler.le_of_le hi (by omega)
  have := h.golomb i j i1 i2 (by omega) hjM h12 (by omega) (by omega)
  omega

/-! ### (a) Lookahead1 -/

/-- **T5(a), Lookahead1.**  A legal next mark `y = x (n+1)` has `y - P ∉ COMP`, hence
`y - P ≥ firstblank(COMP)`, i.e. `P + firstblank(COMP) ≤ y`.  Uses no table hypothesis.
Rule "Lookahead1" of the spec.  STATUS: PROVED. -/
theorem lookahead1 (h : GolombRuler M x) {n : ℕ} (hn : n < M) :
    x (n + 1) - x n ∉ compSet (marks n x) (x n) ∧
      x n + firstBlank (compSet (marks n x) (x n)) ≤ x (n + 1) := by
  have h1 := h.sub_notin_comp (n := n) (j := n + 1) (by omega) hn
  have h2 := h.ruler.mono n (n + 1) (by omega) hn
  refine ⟨h1, ?_⟩
  have := firstBlank_le (S := compSet (marks n x) (x n)) (r := x (n + 1) - x n) (by omega) h1
  omega

/-! ### (b) rem-1 exactness -/

/-- **T5(b), rem-1 exactness.**  `x (n+1) + firstblank(DIST_n) ≤ x (n+2)`; with `M = n + 2` and
`x M ≤ T` this is `m_{M-1} ≤ T - firstblank(DIST)`.  STATUS: PROVED (no table hypothesis). -/
theorem rem1 (h : GolombRuler M x) {n : ℕ} (hn : n + 2 ≤ M) :
    x (n + 1) + firstBlank (distSet (marks n x)) ≤ x (n + 2) :=
  h.firstBlank_dist_le (n := n) (i := n + 1) (j := n + 2) (by omega) hn (by omega)

theorem rem1_ceiling (h : GolombRuler M x) {n T : ℕ} (hM : M = n + 2) (hT : x M ≤ T) :
    x (n + 1) ≤ T - firstBlank (distSet (marks n x)) := by
  have := rem1 h (n := n) (by omega)
  subst hM
  omega

/-! ### (c) hk and the k-th zero slot -/

/-- All remaining marks `x j - x n` (`n < j ≤ M`) lie in the zero slots of `COMP_n` within
`[1, T - P]`.  STATUS: PROVED. -/
theorem remaining_in_zeroSlots (h : GolombRuler M x) {n T j : ℕ} (hT : x M ≤ T) (hnj : n < j)
    (hjM : j ≤ M) :
    x j - x n ∈ zeroSlots (compSet (marks n x) (x n)) (T - x n) := by
  classical
  have h1 := h.ruler.mono n j hnj hjM
  have h2 := h.ruler.le_top (i := j) hjM
  unfold zeroSlots
  rw [mem_filter, mem_Icc]
  exact ⟨⟨by omega, by omega⟩, h.sub_notin_comp hnj hjM⟩

/-- **T5(c), `hk`.**  `m_M = P + y_k ≤ P + hk` where `hk` is the largest zero slot of `COMP` in
`[1, T-P]`.  STATUS: PROVED. -/
theorem hk_bound (h : GolombRuler M x) {n T : ℕ} (hn : n < M) (hT : x M ≤ T) :
    x M ≤ x n + hkTop (compSet (marks n x) (x n)) (T - x n) := by
  classical
  have hmem := remaining_in_zeroSlots h hT (n := n) (j := M) hn le_rfl
  have h1 := h.ruler.mono n M hn le_rfl
  have : x M - x n ≤ hkTop (compSet (marks n x) (x n)) (T - x n) := by
    unfold hkTop
    apply Nat.le_findGreatest _ hmem
    omega
  omega

/-- **T5(c), `k`-th zero slot.**  With `k = M - n` marks remaining, the first of them satisfies
`x (n+1) ≤ P + (k-th largest zero slot of COMP in [1, T-P])`.  STATUS: PROVED. -/
theorem kth_zero_bound (h : GolombRuler M x) {n T : ℕ} (hn : n < M) (hT : x M ≤ T) :
    x (n + 1) ≤ x n + kthZero (compSet (marks n x) (x n)) (T - x n) (M - n) := by
  classical
  set S := compSet (marks n x) (x n) with hS
  have hsub : (Icc (n + 1) M).image (fun j => x j - x n) ⊆
      (zeroSlots S (T - x n)).filter (fun z => x (n + 1) - x n ≤ z) := by
    intro z hz
    obtain ⟨j, hj, rfl⟩ := mem_image.1 hz
    rw [mem_Icc] at hj
    rw [mem_filter]
    refine ⟨remaining_in_zeroSlots h hT (by omega) hj.2, ?_⟩
    have := h.ruler.le_of_le hj.1 hj.2
    omega
  have hinj : Set.InjOn (fun j => x j - x n) (Icc (n + 1) M : Set ℕ) := by
    intro i hi j hj e
    simp only [mem_coe, mem_Icc] at hi hj
    have := h.ruler.injOn (by omega) (by omega) (show x i = x j by
      have := h.ruler.mono n i (by omega) (by omega)
      have := h.ruler.mono n j (by omega) (by omega)
      simp only at e; omega)
    exact this
  have hcard : M - n ≤ ((zeroSlots S (T - x n)).filter (fun z => x (n + 1) - x n ≤ z)).card := by
    have := card_le_card hsub
    rwa [card_image_of_injOn hinj, Nat.card_Icc, show M + 1 - (n + 1) = M - n by omega] at this
  have h1 := h.ruler.mono n (n + 1) (by omega) hn
  have h2 := h.ruler.le_of_le (i := n + 1) (j := M) (by omega) le_rfl
  have : x (n + 1) - x n ≤ kthZero S (T - x n) (M - n) := by
    unfold kthZero
    exact Nat.le_findGreatest (by omega) hcard
  omega

/-- Width variant of (c): for `T ≤ 2W` and `T - P ≤ W`, the zero slots of the width-`W`
truncated COMP agree with those of the full COMP on `[1, T - P]` (via T4).  STATUS: PROVED. -/
theorem zeroSlots_compW (A : Finset ℕ) {P T W : ℕ} (hA : ∀ a ∈ A, a ≤ P) (hW : T / 2 ≤ W)
    (hTP : T - P ≤ W) : zeroSlots (compW W A P) (T - P) = zeroSlots (compSet A P) (T - P) := by
  classical
  unfold zeroSlots
  apply Finset.filter_congr
  intro r hr
  rw [mem_Icc] at hr
  have : r ∈ compW W A P ↔ r ∈ compSet A P := by
    apply mem_compW_iff hA hW hr.1 (by omega)
    by_cases hPT : P ≤ T
    · omega
    · omega
  rw [this]

/-! ### (d) canonical mirror floor -/

/-- **T5(d), canonical mirror floor.**  Under the canonical condition every completion has length
`≥ m_p + m_q + 1`; combined with (c): `m_p + m_q + 1 ≤ P + hk`.  STATUS: PROVED. -/
theorem mirror_floor {p q : ℕ} (hc : Canonical M p q x) : x p + x q + 1 ≤ x M := hc

theorem mirror_floor_hk (h : GolombRuler M x) {p q n T : ℕ} (hc : Canonical M p q x) (hn : n < M)
    (hT : x M ≤ T) :
    x p + x q + 1 ≤ x n + hkTop (compSet (marks n x) (x n)) (T - x n) := by
  have := hk_bound h hn hT
  have := mirror_floor hc
  omega

/-! ### Table-based rules: sub-ruler span bounds from `H_minlen` -/

/-- Contiguous sub-rulers of a Golomb ruler are Golomb rulers (after translating to start at 0). -/
theorem GolombRuler.shift (h : GolombRuler M x) {d s : ℕ} (hds : d + s ≤ M) :
    GolombRuler s (fun i => x (d + i) - x d) := by
  refine ⟨⟨by simp, fun i j hij hj => ?_⟩, fun a b c e hab hb hce he hh => ?_⟩
  · have h1 := h.ruler.mono (d + i) (d + j) (by omega) (by omega)
    have h2 := h.ruler.le_of_le (i := d) (j := d + i) (by omega) (by omega)
    omega
  · have h1 := h.ruler.mono (d + a) (d + b) (by omega) (by omega)
    have h2 := h.ruler.mono (d + c) (d + e) (by omega) (by omega)
    have h3 := h.ruler.le_of_le (i := d) (j := d + a) (by omega) (by omega)
    have h4 := h.ruler.le_of_le (i := d) (j := d + c) (by omega) (by omega)

    have := h.golomb (d + a) (d + b) (d + c) (d + e) (by omega) (by omega) (by omega) (by omega)
      (by omega)
    omega

/-- The core table step: a sub-ruler starting at mark `d ≥ n` with `s` segments avoids `DIST_n`
(all its differences involve an index `> n`), so by `H_minlen` its span is `≥ ml s D` for every
`D ⊆ DIST_n` (truncation of the bitmap only shrinks `D`).  STATUS: PROVED-RELATIVE-TO `H_minlen`. -/
theorem span_ge_minlen {ml : ℕ → Set ℕ → ℕ} (hml : H_minlen ml) (h : GolombRuler M x)
    {n d s : ℕ} (hd : n ≤ d) (hds : d + s ≤ M) {D : Set ℕ} (hD : D ⊆ distSet (marks n x)) :
    x d + ml s D ≤ x (d + s) := by
  have hs := hml s D (fun i => x (d + i) - x d) (h.shift hds) (by
    intro i j hij hj hmem
    have h1 := h.ruler.mono (d + i) (d + j) (by omega) (by omega)
    have h2 := h.ruler.le_of_le (i := d) (j := d + i) (by omega) (by omega)
    have h3 := h.ruler.le_of_le (i := d) (j := d + j) (by omega) (by omega)
    apply h.diff_notin_dist (n := n) (i := d + i) (j := d + j) (by omega) (by omega) (by omega)
    apply hD

    have : x (d + j) - x d - (x (d + i) - x d) = x (d + j) - x (d + i) := by omega
    rwa [this] at hmem)
  have h3 := h.ruler.le_of_le (i := d) (j := d + s) (by omega) hds

  omega

/-! ### (e) pre-midpoint contiguous bound -/

/-- **T5(e), pre-midpoint contiguous bound.**  Canonical `Canonical M p q x`, `n + 1 ≤ p ≤ q ≤ M`,
`x M ≤ U`, `D ⊆ DIST_n`: `2·m_{n+1} + ml(p-(n+1), D) + ml(q-(n+1), D) + 1 ≤ U`; equivalently
`m_d ≤ ⌊(U - 1 - ml(p-d,D) - ml(q-d,D))/2⌋` for `d = n+1`.
Rule "contiguous pre-midpoint limit" of the spec.
STATUS: PROVED-RELATIVE-TO `H_minlen`. -/
theorem pre_midpoint {ml : ℕ → Set ℕ → ℕ} (hml : H_minlen ml) (h : GolombRuler M x)
    {p q n U : ℕ} (hc : Canonical M p q x) (hn : n + 1 ≤ p) (hpq : p ≤ q) (hqM : q ≤ M)
    (hU : x M ≤ U) {D : Set ℕ} (hD : D ⊆ distSet (marks n x)) :
    2 * x (n + 1) + ml (p - (n + 1)) D + ml (q - (n + 1)) D + 1 ≤ U := by
  have h1 := span_ge_minlen hml h (n := n) (d := n + 1) (s := p - (n + 1)) (by omega)
    (by omega) hD
  have h2 := span_ge_minlen hml h (n := n) (d := n + 1) (s := q - (n + 1)) (by omega)
    (by omega) hD
  rw [show n + 1 + (p - (n + 1)) = p by omega] at h1
  rw [show n + 1 + (q - (n + 1)) = q by omega] at h2
  have := mirror_floor hc
  omega

theorem pre_midpoint_floor {ml : ℕ → Set ℕ → ℕ} (hml : H_minlen ml) (h : GolombRuler M x)
    {p q n U : ℕ} (hc : Canonical M p q x) (hn : n + 1 ≤ p) (hpq : p ≤ q) (hqM : q ≤ M)
    (hU : x M ≤ U) {D : Set ℕ} (hD : D ⊆ distSet (marks n x)) :
    x (n + 1) ≤ (U - 1 - ml (p - (n + 1)) D - ml (q - (n + 1)) D) / 2 := by
  have := pre_midpoint hml h hc hn hpq hqM hU hD
  omega

/-! ### (f) at-midpoint, post-midpoint, outer and trim limits -/

/-- **T5(f), at-midpoint limit.**  For `p ≤ n`, `n + 1 ≤ q`, `x M ≤ U` and the canonical
condition: `m_d + [d<q]·firstblank(DIST) + m_p + 1 ≤ U` with `d = n+1`, i.e.
`m_d ≤ (U-1) - m_p - [d<q]·firstblank`.  Code: `compute_canonical_child_limit` in the spec.
(The code's `firstblank32_top` is `≤ firstblank` — a weaker, hence also sound, value.)
STATUS: PROVED (no table hypothesis). -/
theorem at_midpoint (h : GolombRuler M x) {p q n U : ℕ} (hc : Canonical M p q x) (hq : n + 1 ≤ q)
    (hqM : q ≤ M) (hU : x M ≤ U) :
    x (n + 1) + (if n + 1 < q then firstBlank (distSet (marks n x)) else 0) + x p + 1 ≤ U := by
  have := mirror_floor hc
  split_ifs with hlt
  · have := h.firstBlank_dist_le (n := n) (i := n + 1) (j := q) hlt hqM (by omega)
    omega
  · have : q = n + 1 := by omega
    subst this
    omega

/-- **T5(f), outer suffix limit** (`limit_at`, `PostMark`, post-midpoint outer bound): for
`n ≤ d ≤ M`, `D ⊆ DIST_n`: `m_d + ml(M - d, D) ≤ U` whenever `x M ≤ U`.  Instances: `d = n`
(PostMark), `d = n + 1` (child limit and `trim_outer`).
STATUS: PROVED-RELATIVE-TO `H_minlen`. -/
theorem outer_limit {ml : ℕ → Set ℕ → ℕ} (hml : H_minlen ml) (h : GolombRuler M x)
    {n d U : ℕ} (hd : n ≤ d) (hdM : d ≤ M) (hU : x M ≤ U) {D : Set ℕ}
    (hD : D ⊆ distSet (marks n x)) : x d + ml (M - d) D ≤ U := by
  have := span_ge_minlen hml h (n := n) (d := d) (s := M - d) hd (by omega) hD
  rw [show d + (M - d) = M by omega] at this
  omega

/-- **T5(f), post-midpoint lower bounds on `hk`.**  `hk ≥ firstblank(DIST)` and
`hk ≥ ml(M - n, DIST)` (the `L_k` of the spec).  STATUS: PROVED-RELATIVE-TO `H_minlen`
(second part). -/
theorem hk_ge_firstBlank (h : GolombRuler M x) {n T : ℕ} (hn : n < M) (hT : x M ≤ T) :
    firstBlank (distSet (marks n x)) ≤ hkTop (compSet (marks n x) (x n)) (T - x n) := by
  have h1 := h.firstBlank_dist_le (n := n) (i := n) (j := n + 1) (by omega) hn (by omega)
  have h2 := h.ruler.le_of_le (i := n + 1) (j := M) (by omega) le_rfl
  have := hk_bound h hn hT
  omega

theorem hk_ge_minlen {ml : ℕ → Set ℕ → ℕ} (hml : H_minlen ml) (h : GolombRuler M x) {n T : ℕ}
    (hn : n < M) (hT : x M ≤ T) :
    ml (M - n) (distSet (marks n x)) ≤ hkTop (compSet (marks n x) (x n)) (T - x n) := by
  have h1 := outer_limit hml h (n := n) (d := n) le_rfl hn.le le_rfl (subset_refl _)
  have := hk_bound h hn hT
  omega

end

end Ogr
