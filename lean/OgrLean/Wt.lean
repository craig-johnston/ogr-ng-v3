import Mathlib
import OgrLean.Basic
import OgrLean.Sharpness
import OgrLean.Collision
import OgrLean.Rules

/-!
# T5(g). The joint COMP/DIST capacity bound ("WT" rule)

Technical note: Theorem `thm:joint_wt`; code:
`compute_canonical_child_limit`, "Rule (e): Joint (COMP, DIST) WT Bound".

What is **proved** here (set level, no tables):
* the counting steps of the proof of `thm:joint_wt`: the differences of the floating sub-ruler
  below the window `W` are distinct elements of `F_W = {1..W-1} \ DIST_{≤hk}`; at most
  `C(k,2)` non-anchor pairs plus `min(k, z)` anchor pairs can realize one (`z` = number of zero
  COMP slots in `[1, min(hk, W-1)]`); omitting `Δ` unused distinct positive weights costs at least
  `C(Δ+1, 2)`.  Result: `F_W(Y) ≤ capC raw cnt Pmax` with `raw = ∑_{δ∈F_W}(W-δ)`,
  `cnt = |F_W|`, `Pmax = C(k,2) + min(k, z)`, `capC raw cnt mp = raw - C(max(0,cnt-mp)+1, 2)`.
* the two uses of that bound with a table lookup: feasibility
  (`wt W k (capC …) ≤ hk`) and the first-mark limit (`x_{n+1} + wt W (k-1) (capC …) ≤ P + hk`).

What is **assumed** (hypothesis `H_wt`): the table `wt_minlen` (`wt W s C ≤` span of any `s`-segment
Golomb ruler with window energy `≤ C`; the C++ fallback to `lb_segs[m]` beyond the table cut is
absorbed into `wt`).  Implementation details **not** modelled: the computation of `raw`, `cnt` by
`et_pack16` byte tables, the 64-bit word split into `W = 65/97/129/161` windows, and the
`z64/z96/…` popcounts (the code takes `z = W-1` when `T-P > W_bmap`, which is `≥` the true count and
hence covered by the monotone parameter `Pmax` below).
-/

namespace Ogr

open Finset

open Classical in
/-- `F_W`: differences `δ ∈ [1, W-1]` not consumed by `DIST` and not exceeding `hk`
(bits above `hk` are treated as consumed). -/
noncomputable def fSet (W hk : ℕ) (D : Set ℕ) : Finset ℕ :=
  (Icc 1 (W - 1)).filter (fun δ => δ ≤ hk ∧ δ ∉ D)

/-- `raw = ∑_{δ∈F_W} (W - δ)`. -/
noncomputable def fRaw (W hk : ℕ) (D : Set ℕ) : ℕ := ∑ δ ∈ fSet W hk D, (W - δ)

/-- `cnt = |F_W|`. -/
noncomputable def fCnt (W hk : ℕ) (D : Set ℕ) : ℕ := (fSet W hk D).card

open Classical in
/-- `z`: number of zero COMP slots in `[1, min(hk, W-1)]`. -/
noncomputable def zCount (W hk : ℕ) (C : Set ℕ) : ℕ :=
  ((Icc 1 (min hk (W - 1))).filter (fun r => r ∉ C)).card

/-- The code's `cap_c`: `raw - C(max(0, cnt - mp) + 1, 2)` (truncated at 0). -/
def capC (raw cnt mp : ℕ) : ℕ := raw - (cnt - mp + 1).choose 2

/-- **Hypothesis `H_wt`** (the `wt_minlen` table, assumed): `wt W s C` lower-bounds the
span of any `s`-segment Golomb ruler with window energy `F_W ≤ C`. -/
def H_wt (wt : ℕ → ℕ → ℕ → ℕ) : Prop :=
  ∀ (W s C : ℕ) (y : ℕ → ℕ), GolombRuler s y → rulerEnergy W s y ≤ C → wt W s C ≤ y s

section
variable {s : ℕ} {y : ℕ → ℕ}

/-- Pairs of marks closer than the window. -/
def smallPairs (W s : ℕ) (y : ℕ → ℕ) : Finset (ℕ × ℕ) :=
  ((range (s + 1) ×ˢ range (s + 1)).filter (fun q => q.1 < q.2)).filter
    (fun q => y q.2 - y q.1 < W)

theorem rulerEnergy_eq_pairs (hy : IsRuler s y) (W : ℕ) :
    rulerEnergy W s y =
      ∑ q ∈ (range (s + 1) ×ˢ range (s + 1)).filter (fun q => q.1 < q.2),
        (W - (y q.2 - y q.1)) := by
  rw [rulerEnergy, sum_filter, sum_product_right]
  apply sum_congr rfl
  intro b hb
  rw [← sum_filter]
  have : (range (s + 1)).filter (fun a => a < b) = range b := by
    ext a; simp only [mem_filter, mem_range] at *; omega
  rw [this]

theorem rulerEnergy_eq_small (hy : IsRuler s y) (W : ℕ) :
    rulerEnergy W s y = ∑ q ∈ smallPairs W s y, (W - (y q.2 - y q.1)) := by
  rw [rulerEnergy_eq_pairs hy, smallPairs]
  symm
  apply sum_filter_of_ne
  intro q _ h; omega

/-- **Counting core of `thm:joint_wt` (set level).**  For a Golomb ruler `y` with `s` segments
(`y 0 = 0`), span `≤ hk`, all of whose differences avoid `D`, if at most `Pmax` pairs of marks are
closer than `W`, then `F_W(y) + C(max(0, cnt - Pmax) + 1, 2) ≤ raw`.
STATUS: PROVED (no table). -/
theorem energy_add_choose_le (hy : GolombRuler s y) {W hk : ℕ} {D : Set ℕ} (hs : y s ≤ hk)
    (hD : ∀ i j, i < j → j ≤ s → y j - y i ∉ D) {Pmax : ℕ}
    (hP : (smallPairs W s y).card ≤ Pmax) :
    rulerEnergy W s y + (fCnt W hk D - Pmax + 1).choose 2 ≤ fRaw W hk D := by
  classical
  set R := (smallPairs W s y).image (fun q => y q.2 - y q.1) with hR
  have hmem : ∀ q ∈ smallPairs W s y, q.1 < q.2 ∧ q.2 ≤ s ∧ y q.2 - y q.1 < W := by
    intro q hq
    simp only [smallPairs, mem_filter, mem_product, mem_range] at hq
    exact ⟨hq.1.2, by omega, hq.2⟩
  have hinj : Set.InjOn (fun q : ℕ × ℕ => y q.2 - y q.1) (smallPairs W s y : Set (ℕ × ℕ)) := by
    rintro ⟨a, b⟩ hq ⟨c, d⟩ hq' e
    have h1 := hmem _ (mem_coe.1 hq)
    have h2 := hmem _ (mem_coe.1 hq')
    simp only at h1 h2 e
    have := hy.golomb a b c d h1.1 h1.2.1 h2.1 h2.2.1 e
    rw [this.1, this.2]
  have hRF : R ⊆ fSet W hk D := by
    intro δ hδ
    obtain ⟨q, hq, rfl⟩ := mem_image.1 hδ
    have h1 := hmem q hq
    have hm1 := hy.ruler.mono q.1 q.2 h1.1 h1.2.1
    have hm2 := hy.ruler.le_top (i := q.2) h1.2.1
    unfold fSet
    rw [mem_filter, mem_Icc]
    exact ⟨⟨by omega, by omega⟩, by omega, hD q.1 q.2 h1.1 h1.2.1⟩
  have hRsum : ∑ δ ∈ R, (W - δ) = rulerEnergy W s y := by
    rw [hR, sum_image hinj, rulerEnergy_eq_small hy.ruler]
  have hRcard : R.card = (smallPairs W s y).card := card_image_of_injOn hinj
  have hsplit := sum_sdiff hRF (f := fun δ => W - δ)
  have hS : ∀ δ ∈ fSet W hk D \ R, 1 ≤ W - δ := by
    intro δ hδ
    have := (mem_filter.1 (sdiff_subset hδ)).1
    rw [mem_Icc] at this; omega
  have hinj2 : Set.InjOn (fun δ => W - δ) ((fSet W hk D \ R : Finset ℕ) : Set ℕ) := by
    intro a ha b hb e
    have h1 := (mem_filter.1 (sdiff_subset (mem_coe.1 ha))).1
    have h2 := (mem_filter.1 (sdiff_subset (mem_coe.1 hb))).1
    rw [mem_Icc] at h1 h2
    simp only at e; omega
  have hge := sum_ge_of_distinct 1 ((fSet W hk D \ R).image (fun δ => W - δ)) (by
    intro v hv
    obtain ⟨δ, hδ, rfl⟩ := mem_image.1 hv
    exact hS δ hδ)
  rw [card_image_of_injOn hinj2, sum_image hinj2] at hge
  have hcard : fCnt W hk D - (smallPairs W s y).card ≤ (fSet W hk D \ R).card := by
    rw [card_sdiff_of_subset hRF, hRcard]; rfl
  have hΔ : fCnt W hk D - Pmax ≤ (fSet W hk D \ R).card := by omega
  have h1 : (fCnt W hk D - Pmax + 1).choose 2 ≤ ((fSet W hk D \ R).card + 1).choose 2 :=
    Nat.choose_le_choose 2 (by omega)
  have h2 := choose_two_succ (fSet W hk D \ R).card
  unfold fRaw
  rw [← hsplit, hRsum]
  omega

theorem smallPairs_card_le_floating (W s : ℕ) (y : ℕ → ℕ) :
    (smallPairs W s y).card ≤ (s + 1).choose 2 := by
  have := card_le_card (filter_subset (fun q : ℕ × ℕ => y q.2 - y q.1 < W)
    ((range (s + 1) ×ˢ range (s + 1)).filter (fun q => q.1 < q.2)))
  rwa [card_product_filter_lt, card_range] at this

/-- At most `C(s,2) + min(s, z)` pairs of an anchored ruler (`y 0 = 0`) are closer than `W`:
non-anchor pairs number at most `C(s,2)`; anchor pairs `(0, b)` need `y b` to be a zero COMP slot in
`[1, min(hk, W-1)]`.  STATUS: PROVED. -/
theorem smallPairs_card_le_anchored (hy : GolombRuler s y) {W hk : ℕ} {C : Set ℕ}
    (hs : y s ≤ hk) (hC : ∀ r, 1 ≤ r → r ≤ s → y r ∉ C) :
    (smallPairs W s y).card ≤ s.choose 2 + min s (zCount W hk C) := by
  classical
  have hmem : ∀ q ∈ smallPairs W s y, q.1 < q.2 ∧ q.2 ≤ s ∧ y q.2 - y q.1 < W := by
    intro q hq
    simp only [smallPairs, mem_filter, mem_product, mem_range] at hq
    exact ⟨hq.1.2, by omega, hq.2⟩
  have hsplit := card_filter_add_card_filter_not (s := smallPairs W s y) (fun q => q.1 = 0)
  have hB : ((smallPairs W s y).filter (fun q => ¬ q.1 = 0)).card ≤ s.choose 2 := by
    have hsub : (smallPairs W s y).filter (fun q => ¬ q.1 = 0) ⊆
        (Icc 1 s ×ˢ Icc 1 s).filter (fun q => q.1 < q.2) := by
      intro q hq
      rw [mem_filter] at hq
      have := hmem q hq.1
      rw [mem_filter, mem_product, mem_Icc, mem_Icc]
      omega
    have := card_le_card hsub
    rwa [card_product_filter_lt, Nat.card_Icc, Nat.add_sub_cancel] at this
  have hAs : ((smallPairs W s y).filter (fun q => q.1 = 0)).card ≤ s := by
    have := card_le_card_of_injOn (fun q : ℕ × ℕ => q.2)
      (s := (smallPairs W s y).filter (fun q => q.1 = 0)) (t := Icc 1 s) (by
        intro q hq
        rw [mem_coe, mem_filter] at hq
        have := hmem q hq.1
        simp only [mem_coe, mem_Icc]; omega) (by
        rintro ⟨a, b⟩ hq ⟨c, d⟩ hq' e
        have h1 := (mem_filter.1 (mem_coe.1 hq)).2
        have h2 := (mem_filter.1 (mem_coe.1 hq')).2
        simp only at h1 h2 e
        rw [h1, h2, e])
    simpa using this
  have hAz : ((smallPairs W s y).filter (fun q => q.1 = 0)).card ≤ zCount W hk C := by
    unfold zCount
    apply card_le_card_of_injOn (fun q : ℕ × ℕ => y q.2)
    · intro q hq
      rw [mem_coe, mem_filter] at hq
      have h1 := hmem q hq.1
      have h0 := hq.2
      have hm1 := hy.ruler.mono q.1 q.2 h1.1 h1.2.1
      have hm2 := hy.ruler.le_top (i := q.2) h1.2.1
      have hy1 : y q.1 = 0 := by rw [h0]; exact hy.ruler.zero
      simp only [mem_coe, mem_filter, mem_Icc, Nat.le_min]
      refine ⟨⟨by omega, by omega, by omega⟩, hC q.2 (by omega) h1.2.1⟩
    · rintro ⟨a, b⟩ hq ⟨c, d⟩ hq' e
      have h1 := hmem _ (mem_filter.1 (mem_coe.1 hq)).1
      have h2 := hmem _ (mem_filter.1 (mem_coe.1 hq')).1
      have h3 := (mem_filter.1 (mem_coe.1 hq)).2
      have h4 := (mem_filter.1 (mem_coe.1 hq')).2
      simp only at h1 h2 h3 h4 e
      have := hy.ruler.injOn h1.2.1 h2.2.1 e
      rw [h3, h4, this]
  omega

end

/-! ### The two uses of the WT bound at a search node -/

section node
variable {M : ℕ} {x : ℕ → ℕ}

/-- **T5(g1), WT feasibility.**  With `k = M - n` marks remaining,
`wt W k (capC raw cnt (C(k,2) + min(k,z))) ≤ hk` — a state with `wt > hk` is infeasible.
Here `raw`, `cnt` are computed from `D = DIST_n`, `hk` (largest COMP zero slot in `[1, T-P]`),
and `z` from `COMP_n`.  STATUS: PROVED-RELATIVE-TO `H_wt` (counting steps proved in
`energy_add_choose_le`, `smallPairs_card_le_anchored`; the table value is assumed). -/
theorem wt_feasible {wt : ℕ → ℕ → ℕ → ℕ} (hwt : H_wt wt) (h : GolombRuler M x) {n T : ℕ}
    (hn : n < M) (hT : x M ≤ T) (W : ℕ) :
    wt W (M - n)
      (capC (fRaw W (hkTop (compSet (marks n x) (x n)) (T - x n)) (distSet (marks n x)))
        (fCnt W (hkTop (compSet (marks n x) (x n)) (T - x n)) (distSet (marks n x)))
        ((M - n).choose 2 + min (M - n)
          (zCount W (hkTop (compSet (marks n x) (x n)) (T - x n)) (compSet (marks n x) (x n)))))
      ≤ hkTop (compSet (marks n x) (x n)) (T - x n) := by
  set hk := hkTop (compSet (marks n x) (x n)) (T - x n) with hhk
  have hsh := h.shift (d := n) (s := M - n) (by omega)
  have hkb := hk_bound h hn hT
  rw [← hhk] at hkb
  have hlast : x (n + (M - n)) - x n = x M - x n := by rw [show n + (M - n) = M by omega]
  have hspan : (fun i => x (n + i) - x n) (M - n) ≤ hk := by
    simp only; rw [hlast]; omega
  have havoid : ∀ i j, i < j → j ≤ M - n →
      (fun i => x (n + i) - x n) j - (fun i => x (n + i) - x n) i ∉ distSet (marks n x) := by
    intro i j hij hj
    have h1 := h.ruler.mono (n + i) (n + j) (by omega) (by omega)
    have h2 := h.ruler.le_of_le (i := n) (j := n + i) (by omega) (by omega)
    have := h.diff_notin_dist (n := n) (i := n + i) (j := n + j) (by omega) (by omega) (by omega)
    simp only
    rwa [show x (n + j) - x n - (x (n + i) - x n) = x (n + j) - x (n + i) by omega]
  have hcomp : ∀ r, 1 ≤ r → r ≤ M - n →
      (fun i => x (n + i) - x n) r ∉ compSet (marks n x) (x n) := by
    intro r hr1 hr2
    exact h.sub_notin_comp (n := n) (j := n + r) (by omega) (by omega)
  have henergy := energy_add_choose_le hsh (W := W) (hk := hk) (D := distSet (marks n x)) hspan
    havoid (Pmax := (M - n).choose 2 + min (M - n)
      (zCount W hk (compSet (marks n x) (x n))))
    (smallPairs_card_le_anchored hsh hspan hcomp)
  have hE : rulerEnergy W (M - n) (fun i => x (n + i) - x n) ≤
      capC (fRaw W hk (distSet (marks n x))) (fCnt W hk (distSet (marks n x)))
        ((M - n).choose 2 + min (M - n) (zCount W hk (compSet (marks n x) (x n)))) := by
    unfold capC; omega
  have := hwt W (M - n) _ _ hsh hE
  omega

/-- **T5(g2), WT first-mark limit.**  With `k = M - n` marks remaining (`k ≥ 1`) and the floating
sub-ruler `x_{n+1}, …, x_M` (no anchor, `C(k,2)` pairs):
`x_{n+1} + wt W (k-1) (capC raw cnt C(k,2)) ≤ P + hk`.  STATUS: PROVED-RELATIVE-TO `H_wt`. -/
theorem wt_limit {wt : ℕ → ℕ → ℕ → ℕ} (hwt : H_wt wt) (h : GolombRuler M x) {n T : ℕ}
    (hn : n < M) (hT : x M ≤ T) (W : ℕ) :
    x (n + 1) + wt W (M - n - 1)
      (capC (fRaw W (hkTop (compSet (marks n x) (x n)) (T - x n)) (distSet (marks n x)))
        (fCnt W (hkTop (compSet (marks n x) (x n)) (T - x n)) (distSet (marks n x)))
        ((M - n).choose 2))
      ≤ x n + hkTop (compSet (marks n x) (x n)) (T - x n) := by
  set hk := hkTop (compSet (marks n x) (x n)) (T - x n) with hhk
  have hsh := h.shift (d := n + 1) (s := M - n - 1) (by omega)
  have hkb := hk_bound h hn hT
  rw [← hhk] at hkb
  have hlast : x (n + 1 + (M - n - 1)) - x (n + 1) = x M - x (n + 1) := by
    rw [show n + 1 + (M - n - 1) = M by omega]
  have h1 := h.ruler.mono n (n + 1) (by omega) hn
  have hspan : (fun i => x (n + 1 + i) - x (n + 1)) (M - n - 1) ≤ hk := by
    simp only; rw [hlast]; omega
  have havoid : ∀ i j, i < j → j ≤ M - n - 1 →
      (fun i => x (n + 1 + i) - x (n + 1)) j - (fun i => x (n + 1 + i) - x (n + 1)) i ∉
        distSet (marks n x) := by
    intro i j hij hj
    have h1 := h.ruler.mono (n + 1 + i) (n + 1 + j) (by omega) (by omega)
    have h2 := h.ruler.le_of_le (i := n + 1) (j := n + 1 + i) (by omega) (by omega)
    have := h.diff_notin_dist (n := n) (i := n + 1 + i) (j := n + 1 + j) (by omega) (by omega)
      (by omega)
    simp only
    rwa [show x (n + 1 + j) - x (n + 1) - (x (n + 1 + i) - x (n + 1)) =
      x (n + 1 + j) - x (n + 1 + i) by omega]
  have hP := smallPairs_card_le_floating W (M - n - 1) (fun i => x (n + 1 + i) - x (n + 1))
  rw [show M - n - 1 + 1 = M - n by omega] at hP
  have henergy := energy_add_choose_le hsh (W := W) (hk := hk) (D := distSet (marks n x)) hspan
    havoid (Pmax := (M - n).choose 2) hP
  have hE : rulerEnergy W (M - n - 1) (fun i => x (n + 1 + i) - x (n + 1)) ≤
      capC (fRaw W hk (distSet (marks n x))) (fCnt W hk (distSet (marks n x)))
        ((M - n).choose 2) := by
    unfold capC; omega
  have := hwt W (M - n - 1) _ _ hsh hE
  rw [hlast] at this
  have hmo := h.ruler.le_of_le (i := n + 1) (j := M) (by omega) le_rfl
  omega

end node

end Ogr
