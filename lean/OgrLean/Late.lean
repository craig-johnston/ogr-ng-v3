import OgrLean.Search

/-!
# The late price rule is sound (formal model)

`docs/SPEC.md` section 7.  After the prefix `x 0 … x n` of a Golomb ruler (`P = x n`, previous mark `x (n-1)`), the marks `x (n+1) … x M` are still to be placed.
A **bank row** is a finite family of *cuts*; a cut is a multiplier, a window width `W ≤ 129` and a set of index pairs `(a, b)` with `n-1 ≤ a < b`, `n+1 ≤ b ≤ M`
(the pair `(n-1, b)` uses the previous mark, whose distance to `P` is capped at 129).

* `hinge` (Lemma 1): `W · |A| ≤ Σ_{(a,b) ∈ A} d(a,b) + C(W)`, `C(W) = Σ_{t ∈ [1,W-1], t ∉ D} (W - t)`, `D` the differences of the prefix.
* `cut_ineq` (Lemma 2): for any `v` at least as large as every load, `b · z₁ ≤ v·H + a·G + Σ mult·C(W) − R − Σ_{t ≥ 2} (v − l_t)`, where `z₁ = x (n+1) − x n`,
  `H ≥ x M − x n`, `l_t` the multiplicity-weighted number of pairs covering the gap `t`, `a` the load on the old gap, `R = Σ mult·W·|A|`, `b = v − l₁`.
* `steps_ge` : the integer arithmetic of the implementation (clamp to `[0, 769 b]`, multiplication by the rounded-up reciprocal `⌈2^20 / b⌉`, shift) never returns less than `z₁`.
* `admissible_lateRow` : the resulting per-node limit is `Admissible` in the sense of `Search.lean`, for every family whatsoever, so for the embedded bank.

Not in the model: that `src/spec/late_rule.h` and the AVX2 / CUDA code compute these integers as written (32-bit ranges are checked when the bank is loaded; tests compare the
implementations with a scalar reference and with an integer oracle, `docs/PROOFS.md`), and the parsing of the bank text into cuts.
-/

namespace Ogr

open Finset
open scoped Classical

/-- One cut of a bank row: multiplier, window width, set of index pairs. -/
structure Cut where
  mult : ℕ
  W : ℕ
  pairs : Finset (ℕ × ℕ)

/-- Capacity of the width `W` over the differences `D` already used: `Σ_{t ∈ [1, W-1], t ∉ D} (W - t)`. -/
noncomputable def capacity (D : Set ℕ) (W : ℕ) : ℕ :=
  ∑ t ∈ (Finset.Ico 1 W).filter (fun t => t ∉ D), (W - t)

/-- Distance of an index pair as the rule uses it: a pair with the previous mark `n-1` goes through the gap of capped length `G` (`= min (x n - x (n-1)) 129`). -/
def dcap (x : ℕ → ℕ) (n G : ℕ) (p : ℕ × ℕ) : ℕ := if p.1 < n then x p.2 - x n + G else x p.2 - x p.1

/-- Pairs allowed in a cut for a node after `n` marks of a ruler with `M` gaps. -/
def ValidCut (n M : ℕ) (c : Cut) : Prop :=
  c.W ≤ 129 ∧ ∀ p ∈ c.pairs, n - 1 ≤ p.1 ∧ p.1 < p.2 ∧ n + 1 ≤ p.2 ∧ p.2 ≤ M

section Hinge

variable {M n : ℕ} {x : ℕ → ℕ}

private theorem dcap_eq_of_lt (h : GolombRuler M x) (hn : 1 ≤ n) (hnM : n < M) {W : ℕ} (hW : W ≤ 129) {p : ℕ × ℕ}
    (hp : n - 1 ≤ p.1 ∧ p.1 < p.2 ∧ n + 1 ≤ p.2 ∧ p.2 ≤ M)
    (hd : dcap x n (min (x n - x (n - 1)) 129) p < W) : dcap x n (min (x n - x (n - 1)) 129) p = x p.2 - x p.1 := by
  obtain ⟨h1, h2, h3, h4⟩ := hp
  unfold dcap at *
  by_cases hlt : p.1 < n
  · have hp1 : p.1 = n - 1 := by omega
    simp only [hlt, ite_true] at *
    have hlt129 : min (x n - x (n - 1)) 129 < 129 := by
      by_contra hcon
      have : 129 ≤ min (x n - x (n - 1)) 129 := by omega
      omega
    have hmin : min (x n - x (n - 1)) 129 = x n - x (n - 1) := by omega
    have hmono : x (n - 1) < x n := h.ruler.mono (n - 1) n (by omega) (by omega)
    have hmono2 : x n < x p.2 := h.ruler.mono n p.2 (by omega) h4
    rw [hmin, hp1]
    omega
  · simp only [hlt, ite_false] at *

private theorem hinge_cut (h : GolombRuler M x) (hn : 1 ≤ n) (hnM : n < M) {c : Cut} (hc : ValidCut n M c) :
    c.W * c.pairs.card ≤ ∑ p ∈ c.pairs, dcap x n (min (x n - x (n - 1)) 129) p + capacity (distSet (marks n x)) c.W := by
  obtain ⟨hW, hpairs⟩ := hc
  set G := min (x n - x (n - 1)) 129 with hG
  set A := c.pairs with hA
  have hmono := h.ruler.mono
  have gol := h.golomb
  -- positivity of dcap
  have hpos : ∀ p ∈ A, 1 ≤ dcap x n G p := by
    intro p hp
    obtain ⟨h1, h2, h3, h4⟩ := hpairs p hp
    unfold dcap
    by_cases hlt : p.1 < n
    · simp only [hlt, ite_true]
      have : x n < x p.2 := hmono n p.2 (by omega) h4
      omega
    · simp only [hlt, ite_false]
      have : x p.1 < x p.2 := hmono p.1 p.2 h2 h4
      omega
  let A' := A.filter (fun p => dcap x n G p < c.W)
  -- the small distances are true differences, new ones, and pairwise distinct
  have htrue : ∀ p ∈ A', dcap x n G p = x p.2 - x p.1 := fun p hp =>
    dcap_eq_of_lt h hn hnM hW (hpairs p (Finset.mem_filter.1 hp).1) (Finset.mem_filter.1 hp).2
  have hnotD : ∀ p ∈ A', dcap x n G p ∉ distSet (marks n x) := by
    intro p hp hmem
    obtain ⟨h1, h2, h3, h4⟩ := hpairs p (Finset.mem_filter.1 hp).1
    rw [htrue p hp] at hmem
    obtain ⟨u, hu, v, hv, huv, e⟩ := hmem
    obtain ⟨i, hi, rfl⟩ := mem_marks.1 hu
    obtain ⟨j, hj, rfl⟩ := mem_marks.1 hv
    have hij : i < j := by
      by_contra hcon
      have : x j ≤ x i := h.ruler.le_of_le (by omega) (by omega)
      omega
    have := (gol p.1 p.2 i j h2 h4 hij (by omega) (by omega)).2
    omega
  have hinj : Set.InjOn (dcap x n G) (A' : Set (ℕ × ℕ)) := by
    intro p hp q hq e
    have hp' := Finset.mem_coe.1 hp
    have hq' := Finset.mem_coe.1 hq
    rw [htrue p hp', htrue q hq'] at e
    obtain ⟨p1, p2, p3, p4⟩ := hpairs p (Finset.mem_filter.1 hp').1
    obtain ⟨q1, q2, q3, q4⟩ := hpairs q (Finset.mem_filter.1 hq').1
    have := gol p.1 p.2 q.1 q.2 p2 p4 q2 q4 e
    exact Prod.ext this.1 this.2
  -- sum of the hinge terms
  have hsum : ∑ p ∈ A, (c.W - dcap x n G p) ≤ capacity (distSet (marks n x)) c.W := by
    have h0 : ∑ p ∈ A, (c.W - dcap x n G p) = ∑ p ∈ A', (c.W - dcap x n G p) := by
      rw [Finset.sum_filter]
      apply Finset.sum_congr rfl
      intro p _
      by_cases hlt : dcap x n G p < c.W
      · simp [hlt]
      · simp only [hlt, ite_false]; omega
    rw [h0, ← Finset.sum_image (f := fun t => c.W - t) hinj]
    unfold capacity
    apply Finset.sum_le_sum_of_subset
    intro t ht
    obtain ⟨p, hp, rfl⟩ := Finset.mem_image.1 ht
    refine Finset.mem_filter.2 ⟨Finset.mem_Ico.2 ⟨hpos p (Finset.mem_filter.1 hp).1, (Finset.mem_filter.1 hp).2⟩, hnotD p hp⟩
  calc c.W * A.card = ∑ p ∈ A, c.W := by simp [mul_comm]
    _ ≤ ∑ p ∈ A, (dcap x n G p + (c.W - dcap x n G p)) := Finset.sum_le_sum (fun p _ => by omega)
    _ = ∑ p ∈ A, dcap x n G p + ∑ p ∈ A, (c.W - dcap x n G p) := Finset.sum_add_distrib
    _ ≤ _ := by omega

end Hinge

section Combine

variable {M n : ℕ} {x : ℕ → ℕ}

/-- Load of a family on gap `t`: multiplicity-weighted number of pairs `(a, b)` with `a < t ≤ b`. -/
def load {m : ℕ} (F : Fin m → Cut) (t : ℕ) : ℕ :=
  ∑ i, (F i).mult * ((F i).pairs.filter (fun p => p.1 < t ∧ t ≤ p.2)).card

/-- `R = Σ mult · W · |A|`. -/
def volume {m : ℕ} (F : Fin m → Cut) : ℕ := ∑ i, (F i).mult * ((F i).W * (F i).pairs.card)

/-- `Σ mult · C(W)`. -/
noncomputable def capTotal {m : ℕ} (F : Fin m → Cut) (D : Set ℕ) : ℕ := ∑ i, (F i).mult * capacity D (F i).W

/-- The gap lengths as the rule sees them: the old gap `n` is capped at `G`, the others are the real gaps. -/
def gapf (x : ℕ → ℕ) (n G t : ℕ) : ℕ := if t = n then G else x t - x (t - 1)

private theorem tele (h : GolombRuler M x) {a b : ℕ} (hab : a ≤ b) (hb : b ≤ M) :
    ∑ t ∈ Finset.Ioc a b, (x t - x (t - 1)) = x b - x a := by
  induction b, hab using Nat.le_induction with
  | base => simp
  | succ b hab ih =>
    rw [Finset.sum_Ioc_succ_top (by omega), ih (by omega)]
    have h1 : x a ≤ x b := h.ruler.le_of_le hab (by omega)
    have h2 : x b < x (b + 1) := h.ruler.mono b (b + 1) (by omega) hb
    simp only [Nat.add_sub_cancel]
    omega

private theorem dcap_sum (h : GolombRuler M x) (hn : 1 ≤ n) (hnM : n < M) {G : ℕ} {p : ℕ × ℕ}
    (hp : n - 1 ≤ p.1 ∧ p.1 < p.2 ∧ n + 1 ≤ p.2 ∧ p.2 ≤ M) :
    dcap x n G p = ∑ t ∈ Finset.Ioc p.1 p.2, gapf x n G t := by
  obtain ⟨h1, h2, h3, h4⟩ := hp
  unfold dcap
  by_cases hlt : p.1 < n
  · simp only [hlt, ite_true]
    have hp1 : p.1 = n - 1 := by omega
    have hsplit : Finset.Ioc p.1 p.2 = insert n (Finset.Ioc n p.2) := by
      ext t; simp only [Finset.mem_Ioc, Finset.mem_insert]; omega
    rw [hsplit, Finset.sum_insert (by simp)]
    have : ∑ t ∈ Finset.Ioc n p.2, gapf x n G t = ∑ t ∈ Finset.Ioc n p.2, (x t - x (t - 1)) := by
      apply Finset.sum_congr rfl
      intro t ht
      have := (Finset.mem_Ioc.1 ht).1
      simp [gapf, show t ≠ n by omega]
    rw [this, tele h (by omega) h4]
    simp [gapf]
    omega
  · simp only [hlt, ite_false]
    rw [← tele h (by omega) h4]
    apply Finset.sum_congr rfl
    intro t ht
    have := (Finset.mem_Ioc.1 ht).1
    simp [gapf, show t ≠ n by omega]

/-- Sum of the distances of all pairs of a cut = Σ over the gaps of (gap length × number of pairs covering it). -/
private theorem cut_dist_sum (h : GolombRuler M x) (hn : 1 ≤ n) (hnM : n < M) {G : ℕ} {c : Cut} (hc : ValidCut n M c) :
    ∑ p ∈ c.pairs, dcap x n G p
      = ∑ t ∈ Finset.Icc n M, gapf x n G t * (c.pairs.filter (fun p => p.1 < t ∧ t ≤ p.2)).card := by
  have : ∀ p ∈ c.pairs, dcap x n G p = ∑ t ∈ Finset.Icc n M, if p.1 < t ∧ t ≤ p.2 then gapf x n G t else 0 := by
    intro p hp
    rw [dcap_sum h hn hnM (hc.2 p hp), ← Finset.sum_filter]
    apply Finset.sum_congr _ (fun _ _ => rfl)
    ext t
    have := hc.2 p hp
    simp only [Finset.mem_Ioc, Finset.mem_filter, Finset.mem_Icc]
    omega
  rw [Finset.sum_congr rfl this, Finset.sum_comm]
  apply Finset.sum_congr rfl
  intro t _
  rw [← Finset.sum_filter, Finset.sum_const, smul_eq_mul, mul_comm]

/-- Summed form of Lemma 1: `R ≤ Σ_t gap_t · load_t + Σ mult·C(W)`. -/
theorem family_ineq (h : GolombRuler M x) (hn : 1 ≤ n) (hnM : n < M) {m : ℕ} (F : Fin m → Cut)
    (hF : ∀ i, ValidCut n M (F i)) :
    volume F ≤ ∑ t ∈ Finset.Icc n M, gapf x n (min (x n - x (n - 1)) 129) t * load F t
      + capTotal F (distSet (marks n x)) := by
  set G := min (x n - x (n - 1)) 129
  have key : ∀ i, (F i).mult * ((F i).W * (F i).pairs.card)
      ≤ ∑ t ∈ Finset.Icc n M, gapf x n G t * ((F i).mult * ((F i).pairs.filter (fun p => p.1 < t ∧ t ≤ p.2)).card)
        + (F i).mult * capacity (distSet (marks n x)) (F i).W := by
    intro i
    have h1 := hinge_cut h hn hnM (hF i)
    rw [cut_dist_sum h hn hnM (hF i)] at h1
    calc (F i).mult * ((F i).W * (F i).pairs.card)
        ≤ (F i).mult * (∑ t ∈ Finset.Icc n M, gapf x n G t * ((F i).pairs.filter (fun p => p.1 < t ∧ t ≤ p.2)).card
            + capacity (distSet (marks n x)) (F i).W) := Nat.mul_le_mul_left _ h1
      _ = _ := by
        rw [mul_add, Finset.mul_sum]
        congr 1
        apply Finset.sum_congr rfl
        intro t _
        ring
  calc volume F = ∑ i, (F i).mult * ((F i).W * (F i).pairs.card) := rfl
    _ ≤ ∑ i, (∑ t ∈ Finset.Icc n M, gapf x n G t * ((F i).mult * ((F i).pairs.filter (fun p => p.1 < t ∧ t ≤ p.2)).card)
        + (F i).mult * capacity (distSet (marks n x)) (F i).W) := Finset.sum_le_sum (fun i _ => key i)
    _ = ∑ t ∈ Finset.Icc n M, gapf x n G t * load F t + capTotal F (distSet (marks n x)) := by
        rw [Finset.sum_add_distrib, Finset.sum_comm]
        unfold load capTotal
        congr 1
        apply Finset.sum_congr rfl
        intro t _
        rw [Finset.mul_sum]

end Combine

section Lemma2

variable {M n : ℕ} {x : ℕ → ℕ}

/-- **Lemma 2.**  For every `v` at least as large as every load on a future gap and every `H ≥ x M − x n`:
`(v − l₁) · z₁ + Σ_{t ≥ 2} (v − l_t) ≤ v·H + a·G + Σ mult·C(W) − R`, in the integers; `z₁ = x (n+1) − x n`, `a = l_n` the load on the old gap. -/
theorem cut_ineq (h : GolombRuler M x) (hn : 1 ≤ n) (hnM : n < M) {m : ℕ} (F : Fin m → Cut)
    (hF : ∀ i, ValidCut n M (F i)) {v H : ℕ} (hv : ∀ t ∈ Finset.Ioc n M, load F t ≤ v) (hH : x M - x n ≤ H) :
    (((v - load F (n + 1) : ℕ) : ℤ) * ((x (n + 1) - x n : ℕ) : ℤ)
      + ∑ t ∈ (Finset.Ioc n M).erase (n + 1), ((v - load F t : ℕ) : ℤ))
      ≤ (v : ℤ) * H + (load F n : ℤ) * (min (x n - x (n - 1)) 129 : ℕ) + (capTotal F (distSet (marks n x)) : ℤ) - (volume F : ℤ) := by
  set G := min (x n - x (n - 1)) 129 with hG
  have hfam := family_ineq h hn hnM F hF
  have hIcc : Finset.Icc n M = insert n (Finset.Ioc n M) := by
    ext t; simp only [Finset.mem_Icc, Finset.mem_insert, Finset.mem_Ioc]; omega
  rw [hIcc, Finset.sum_insert (by simp)] at hfam
  have hg0 : gapf x n G n = G := by simp [gapf]
  rw [hg0] at hfam
  have hgap : ∀ t ∈ Finset.Ioc n M, gapf x n G t = x t - x (t - 1) := by
    intro t ht; have := (Finset.mem_Ioc.1 ht).1; simp [gapf, show t ≠ n by omega]
  have hz1 : ∀ t ∈ Finset.Ioc n M, 1 ≤ x t - x (t - 1) := by
    intro t ht
    have ⟨h1, h2⟩ := Finset.mem_Ioc.1 ht
    have := h.ruler.mono (t - 1) t (by omega) h2
    omega
  have hZ : ∑ t ∈ Finset.Ioc n M, (x t - x (t - 1)) = x M - x n := tele h (by omega) le_rfl
  have hmem : n + 1 ∈ Finset.Ioc n M := by simp; omega
  -- split off the first future gap
  have hsplit : ∀ f : ℕ → ℤ, ∑ t ∈ Finset.Ioc n M, f t = f (n + 1) + ∑ t ∈ (Finset.Ioc n M).erase (n + 1), f t := by
    intro f; rw [← Finset.add_sum_erase _ _ hmem]
  have hfam' : (volume F : ℤ) ≤ (G : ℤ) * (load F n : ℤ) + ∑ t ∈ Finset.Ioc n M, ((x t - x (t - 1) : ℕ) : ℤ) * (load F t : ℤ)
      + (capTotal F (distSet (marks n x)) : ℤ) := by
    have := hfam
    rw [Finset.sum_congr rfl (fun t ht => by rw [hgap t ht])] at this
    exact_mod_cast this
  -- v * Z - Σ l z = Σ (v - l) z ≥ (v - l_1) z_1 + Σ_{t ≥ 2} (v - l_t)
  have hvz : (v : ℤ) * ((x M - x n : ℕ) : ℤ) = ∑ t ∈ Finset.Ioc n M, (v : ℤ) * ((x t - x (t - 1) : ℕ) : ℤ) := by
    rw [← Finset.mul_sum]; congr 1; exact_mod_cast hZ.symm
  have hdiff : ∑ t ∈ Finset.Ioc n M, ((v : ℤ) - (load F t : ℤ)) * ((x t - x (t - 1) : ℕ) : ℤ)
      = (v : ℤ) * ((x M - x n : ℕ) : ℤ) - ∑ t ∈ Finset.Ioc n M, ((x t - x (t - 1) : ℕ) : ℤ) * (load F t : ℤ) := by
    rw [hvz, ← Finset.sum_sub_distrib]
    apply Finset.sum_congr rfl; intro t _; ring
  have hlow : (((v - load F (n + 1) : ℕ) : ℤ)) * ((x (n + 1) - x n : ℕ) : ℤ)
      + ∑ t ∈ (Finset.Ioc n M).erase (n + 1), ((v - load F t : ℕ) : ℤ)
      ≤ ∑ t ∈ Finset.Ioc n M, ((v : ℤ) - (load F t : ℤ)) * ((x t - x (t - 1) : ℕ) : ℤ) := by
    rw [hsplit (fun t => ((v : ℤ) - (load F t : ℤ)) * ((x t - x (t - 1) : ℕ) : ℤ))]
    have h1 : ((v - load F (n + 1) : ℕ) : ℤ) = (v : ℤ) - (load F (n + 1) : ℤ) := by
      have := hv (n + 1) hmem; omega
    simp only [Nat.add_sub_cancel]
    rw [h1]
    gcongr 1
    · apply Finset.sum_le_sum
      intro t ht
      have ht' := (Finset.mem_erase.1 ht).2
      have h2 : ((v - load F t : ℕ) : ℤ) = (v : ℤ) - (load F t : ℤ) := by
        have := hv t ht'; omega
      rw [h2]
      have := hz1 t ht'
      have h3 : (0 : ℤ) ≤ (v : ℤ) - (load F t : ℤ) := by have := hv t ht'; omega
      nlinarith [(by exact_mod_cast this : (1 : ℤ) ≤ ((x t - x (t - 1) : ℕ) : ℤ))]
  have hH' : (v : ℤ) * ((x M - x n : ℕ) : ℤ) ≤ (v : ℤ) * H := by
    apply mul_le_mul_of_nonneg_left (by exact_mod_cast hH) (by positivity)
  linarith

end Lemma2

section Steps

/-- `⌈2^20 / b⌉`. -/
def recipUp (b : ℕ) : ℕ := (2 ^ 20 + b - 1) / b

/-- Clamp to `[0, 769 b]`. -/
def clampZ (b : ℕ) (r : ℤ) : ℕ := (max 0 (min r ((769 * b : ℕ) : ℤ))).toNat

/-- The integer arithmetic of a row: `b = 0` is a sign test (769 if the right side is at least 1, else 0), otherwise `⌊clamp(right) · ⌈2^20/b⌉ / 2^20⌋`. -/
def steps (b : ℕ) (r : ℤ) : ℕ :=
  if b = 0 then (if 1 ≤ r then 769 else 0) else (clampZ b r * recipUp b) / 2 ^ 20

private theorem recipUp_mul (b : ℕ) (hb : 0 < b) : 2 ^ 20 ≤ b * recipUp b := by
  unfold recipUp
  have h1 := Nat.div_add_mod (2 ^ 20 + b - 1) b
  have h2 := Nat.mod_lt (2 ^ 20 + b - 1) hb
  generalize b * ((2 ^ 20 + b - 1) / b) = k at h1 ⊢
  omega

/-- **The arithmetic never undercuts the real next gap**: if `b · z ≤ right`, `1 ≤ z ≤ 768`, then `z ≤ steps`. -/
theorem steps_ge {b z : ℕ} {r0 : ℤ} (hz1 : 1 ≤ z) (hz : z ≤ 768) (hr : (b : ℤ) * z ≤ r0) :
    z ≤ steps b (r0 + if b = 0 then 1 else 0) := by
  by_cases hb : b = 0
  · subst hb
    simp only [steps, ite_true]
    have : (0 : ℤ) ≤ r0 := by simpa using hr
    have : 1 ≤ r0 + 1 := by omega
    simp [this]
    omega
  · have hbpos : 0 < b := Nat.pos_of_ne_zero hb
    simp only [steps, hb, ite_false, add_zero]
    have hrc : b * z ≤ clampZ b r0 := by
      unfold clampZ
      have h1 : ((b * z : ℕ) : ℤ) ≤ max 0 (min r0 ((769 * b : ℕ) : ℤ)) := by
        apply le_max_of_le_right
        apply le_min
        · push_cast; exact hr
        · push_cast; nlinarith
      have h2 : 0 ≤ max 0 (min r0 ((769 * b : ℕ) : ℤ)) := le_max_left _ _
      omega
    have hmul := recipUp_mul b hbpos
    rw [Nat.le_div_iff_mul_le (by positivity)]
    calc z * 2 ^ 20 ≤ z * (b * recipUp b) := Nat.mul_le_mul_left _ hmul
      _ = (b * z) * recipUp b := by ring
      _ ≤ clampZ b r0 * recipUp b := Nat.mul_le_mul_right _ hrc

end Steps

section Node

/-- A bank row for one node: a finite family of cuts. -/
structure Row where
  m : ℕ
  cuts : Fin m → Cut

/-- The per-node limit of one row (`n` marks placed, `M` gaps, bound `H ≥ x M − x n`, capped old gap `G`, used differences `D`, last mark `P`):
`P + steps` of the integers `v, b, a, R, Σ mult·C(W)` the loader recomputes from the cuts. -/
noncomputable def rowLimit (R : Row) (n M H G : ℕ) (D : Set ℕ) (P : ℕ) : ℕ :=
  let v := (Finset.Ioc n M).sup (load R.cuts)
  let b := v - load R.cuts (n + 1)
  let S : ℤ := ∑ t ∈ (Finset.Ioc n M).erase (n + 1), ((v - load R.cuts t : ℕ) : ℤ)
  let right0 : ℤ := (v : ℤ) * H + (load R.cuts n : ℤ) * G + (capTotal R.cuts D : ℤ) - (volume R.cuts : ℤ) - S
  P + steps b (right0 + if b = 0 then 1 else 0)

/-- The limit of a node `l` (the marks placed so far) from the row `rowOf n` chosen for its depth. -/
noncomputable def lateLimit (M T : ℕ) (rowOf : ℕ → Row) (H : List ℕ → ℕ) (l : List ℕ) : ℕ :=
  if 1 ≤ l.length - 1 ∧ l.length - 1 < M then
    rowLimit (rowOf (l.length - 1)) (l.length - 1) M (H l) (min (lastMark l - l.getD (l.length - 2) 0) 129) (distSet l.toFinset) (lastMark l)
  else T

/-- **The late price rule is admissible** (in the sense of `Search.lean`): for every canonical Golomb ruler within the ceiling `T ≤ 768`, the next mark never exceeds the limit,
for any choice of valid rows (so for the embedded bank) and any `H` that bounds the remaining span. -/
theorem admissible_late {M T p q : ℕ} (hT : T ≤ 768) (rowOf : ℕ → Row)
    (hvalid : ∀ n, 1 ≤ n → n < M → ∀ i, ValidCut n M ((rowOf n).cuts i))
    (H : List ℕ → ℕ) (hH : ∀ (x : ℕ → ℕ) (n : ℕ), GolombRuler M x → x M ≤ T → n < M → x M ≤ x n + H (pre x n)) :
    Admissible M T p q (lateLimit M T rowOf H) := by
  intro x n hx hxT _ hn
  have hmono := hx.ruler.mono
  have hlen : (pre x n).length - 1 = n := by rw [pre_length]; rfl
  unfold lateLimit
  rw [hlen]
  by_cases hn1 : 1 ≤ n
  · simp only [hn1, hn, and_self, ite_true]
    have hl2 : (pre x n).length - 2 = n - 1 := by rw [pre_length]; omega
    rw [hl2, pre_lastMark, pre_getD x (show n - 1 ≤ n by omega), pre_toFinset]
    have hz1 : 1 ≤ x (n + 1) - x n := by have := hmono n (n + 1) (by omega) hn; omega
    have hz2 : x (n + 1) - x n ≤ 768 := by
      have := hx.ruler.le_of_le (show n + 1 ≤ M by omega) le_rfl
      have h0 := hx.ruler.zero
      have := hx.ruler.le_of_le (show 0 ≤ n by omega) (by omega : n ≤ M)
      omega
    set R := rowOf n
    set D := distSet (marks n x)
    set G := min (x n - x (n - 1)) 129
    have hv0 : ∀ t ∈ Finset.Ioc n M, load R.cuts t ≤ (Finset.Ioc n M).sup (load R.cuts) := fun t ht => Finset.le_sup (f := load R.cuts) ht
    have hHn := hH x n hx hxT hn
    have hHx : x M - x n ≤ H (pre x n) := by omega
    unfold rowLimit
    simp only []
    generalize (Finset.Ioc n M).sup (load R.cuts) = v at hv0 ⊢
    have hcut := cut_ineq hx hn1 hn R.cuts (hvalid n hn1 hn) hv0 hHx
    set b := v - load R.cuts (n + 1) with hbdef
    have hr : (b : ℤ) * ((x (n + 1) - x n : ℕ) : ℤ) ≤
        (v : ℤ) * (H (pre x n)) + (load R.cuts n : ℤ) * G + (capTotal R.cuts D : ℤ) - (volume R.cuts : ℤ)
          - ∑ t ∈ (Finset.Ioc n M).erase (n + 1), ((v - load R.cuts t : ℕ) : ℤ) := by
      linarith
    have := steps_ge hz1 hz2 hr
    omega
  · have hn0 : n = 0 := by omega
    subst hn0
    simp only [show ¬ (1 ≤ 0 ∧ 0 < M) by omega, ite_false]
    have := hx.ruler.le_of_le (show 0 + 1 ≤ M by omega) le_rfl
    omega

end Node

end Ogr
