import Mathlib
import OgrLean.Basic

/-!
# T1. Exact minimum span under an integer window-energy budget

Technical note: Theorem `thm:sharpness`, in the form where **`C` is an integer**.

Conventions.  A ruler with `m` gaps (`m + 1` marks) is `y : ℕ → ℕ`, `GolombRuler m y`.
Window energy: `rulerEnergy W m y = ∑_{a<b≤m} max 0 (W - (y b - y a))` (natural truncated
subtraction is `max 0`).  `q = qOf C = max {j | j(j+1)/2 ≤ C}` (`Nat.choose (j+1) 2 = j(j+1)/2`).
Spans are stated additively (`span + C = …`) to avoid truncated subtraction.
-/

namespace Ogr

open Finset

/-! ### Small arithmetic helpers (binomial coefficients) -/

theorem choose_two_succ (n : ℕ) : (n + 1).choose 2 = n + n.choose 2 := by
  rw [Nat.choose_succ_succ, Nat.choose_one_right]

theorem two_mul_choose_two_add (n : ℕ) : 2 * n.choose 2 + n = n * n := by
  induction n with
  | zero => simp
  | succ n ih => rw [choose_two_succ]; nlinarith

theorem choose_two_add (a b : ℕ) :
    (a + b).choose 2 = a.choose 2 + b.choose 2 + a * b := by
  induction b with
  | zero => simp
  | succ b ih =>
    rw [← add_assoc, choose_two_succ, choose_two_succ, ih]; nlinarith

/-- A finite set of naturals, all `≥ L`, with `k` elements has sum `≥ k L + C(k,2)`. -/
theorem sum_ge_of_distinct (L : ℕ) (s : Finset ℕ) (h : ∀ x ∈ s, L ≤ x) :
    s.card * L + s.card.choose 2 ≤ ∑ x ∈ s, x := by
  induction s using Finset.induction_on_max with
  | empty => simp
  | insert a s ha ih =>
    have has : a ∉ s := fun h' => lt_irrefl _ (ha a h')
    rw [card_insert_of_notMem has, sum_insert has, choose_two_succ]
    have hL : L ≤ a := h a (mem_insert_self _ _)
    have ih' := ih (fun x hx => h x (mem_insert_of_mem hx))
    have hc : s.card ≤ a - L := by
      have : s ⊆ Ico L a := fun x hx => mem_Ico.2 ⟨h x (mem_insert_of_mem hx), ha x hx⟩
      simpa using card_le_card this
    have hc' : s.card + L ≤ a := by omega
    nlinarith

/-! ### Window energy of a sequence ruler, and `q` -/

/-- Window energy `F_W` of the ruler `y` with `m` gaps. -/
def rulerEnergy (W m : ℕ) (y : ℕ → ℕ) : ℕ :=
  ∑ b ∈ range (m + 1), ∑ a ∈ range b, (W - (y b - y a))

/-- `qOf C = max {j | C(j+1,2) ≤ C}`. -/
def qOf (C : ℕ) : ℕ := Nat.findGreatest (fun j => (j + 1).choose 2 ≤ C) C

theorem qOf_spec (C : ℕ) : (qOf C + 1).choose 2 ≤ C :=
  Nat.findGreatest_spec (P := fun j => (j + 1).choose 2 ≤ C) (m := 0) (Nat.zero_le C) (by simp)

theorem le_qOf {C j : ℕ} (h : (j + 1).choose 2 ≤ C) : j ≤ qOf C := by
  have := choose_two_succ j
  exact Nat.le_findGreatest (by omega) h

theorem lt_choose_qOf (C : ℕ) : C < (qOf C + 1 + 1).choose 2 := by
  by_contra hn
  have := le_qOf (j := qOf C + 1) (not_lt.1 hn)
  omega

theorem qOf_le_of_le {C m : ℕ} (h : C ≤ (m + 1).choose 2) : qOf C ≤ m := by
  by_contra hn
  have h1 := qOf_spec C
  have h2 : (m + 1 + 1).choose 2 ≤ (qOf C + 1).choose 2 := Nat.choose_le_choose 2 (by omega)
  have h3 := choose_two_succ (m + 1)
  omega

theorem eq_of_qOf_eq {C m : ℕ} (h : C ≤ (m + 1).choose 2) (hq : qOf C = m) :
    C = (qOf C + 1).choose 2 := by
  have := qOf_spec C
  rw [hq] at this ⊢
  omega

/-! ### Lower bound (T1a) -/

section lower

variable {m W C : ℕ} {y : ℕ → ℕ}

/-- Adjacent gap `y (i+1) - y i` (0-indexed: `gap y i` is the paper's `g'_{i+1}`). -/
def gap (y : ℕ → ℕ) (i : ℕ) : ℕ := y (i + 1) - y i

theorem GolombRuler.gap_inj (hy : GolombRuler m y) : Set.InjOn (gap y) (range m : Set ℕ) := by
  intro i hi j hj e
  simp only [coe_range, Set.mem_Iio] at hi hj
  rcases lt_trichotomy i j with h | h | h
  · have := hy.golomb i (i + 1) j (j + 1) (by omega) (by omega) (by omega) (by omega) e
    omega
  · exact h
  · have := hy.golomb j (j + 1) i (i + 1) (by omega) (by omega) (by omega) (by omega) e.symm
    omega

theorem IsRuler.y_eq_sum (hy : IsRuler m y) : ∀ n ≤ m, y n = ∑ i ∈ range n, gap y i := by
  intro n
  induction n with
  | zero => intro _; simp [hy.zero]
  | succ n ih =>
    intro hn
    rw [sum_range_succ, ← ih (by omega)]
    have := hy.mono n (n + 1) (by omega) hn
    simp only [gap]; omega

theorem rulerEnergy_ge_adj (W m : ℕ) (y : ℕ → ℕ) :
    ∑ i ∈ range m, (W - gap y i) ≤ rulerEnergy W m y := by
  unfold rulerEnergy
  rw [sum_range_succ']
  simp only [range_zero, sum_empty, add_zero]
  apply sum_le_sum
  intro i _
  exact single_le_sum (f := fun a => W - (y (i + 1) - y a)) (fun _ _ => Nat.zero_le _)
    (mem_range.2 (Nat.lt_succ_self i))

/-- Core counting argument: distinct gaps `g 0, …, g (m-1)` with total deficit
`∑ max 0 (W - g i) ≤ C` have sum at least `m W + C(m-q,2) - C`. -/
theorem gaps_bound (g : ℕ → ℕ) (m W C : ℕ) (hinj : Set.InjOn g (range m : Set ℕ))
    (hA : ∑ i ∈ range m, (W - g i) ≤ C) :
    m * W + (m - qOf C).choose 2 ≤ ∑ i ∈ range m, g i + C := by
  classical
  set S := (range m).filter (fun i => g i < W) with hS
  set T := (range m).filter (fun i => ¬ g i < W) with hT
  have hAS : ∑ i ∈ S, (W - g i) = ∑ i ∈ range m, (W - g i) := by
    rw [hS]; apply sum_filter_of_ne; intro i _ h; omega
  have hSinj : Set.InjOn (fun i => W - g i) (S : Set ℕ) := by
    intro i hi j hj e
    simp only [hS, mem_coe, mem_filter, mem_range] at hi hj
    exact hinj (by simpa using hi.1) (by simpa using hj.1) (by simp only at e; omega)
  have hD := sum_ge_of_distinct 1 (S.image (fun i => W - g i)) (by
    intro x hx
    obtain ⟨i, hi, rfl⟩ := mem_image.1 hx
    simp only [hS, mem_filter] at hi; omega)
  rw [card_image_of_injOn hSinj, sum_image hSinj, hAS] at hD
  have hp : S.card ≤ qOf C := by
    apply le_qOf
    have := choose_two_succ S.card
    omega
  have hTinj : Set.InjOn g (T : Set ℕ) := fun i hi j hj e =>
    hinj (mem_coe.2 (mem_filter.1 (mem_coe.1 hi)).1) (mem_coe.2 (mem_filter.1 (mem_coe.1 hj)).1) e
  have hG := sum_ge_of_distinct W (T.image g) (by
    intro x hx
    obtain ⟨i, hi, rfl⟩ := mem_image.1 hx
    simp only [hT, mem_filter] at hi; omega)
  rw [card_image_of_injOn hTinj, sum_image hTinj] at hG
  have hpt : S.card + T.card = m := by
    rw [hS, hT, card_filter_add_card_filter_not, card_range]
  have hsplit : ∑ i ∈ range m, g i = ∑ i ∈ S, g i + ∑ i ∈ T, g i :=
    (sum_filter_add_sum_filter_not (range m) (fun i => g i < W) g).symm
  have hSsum : ∑ i ∈ S, g i + ∑ i ∈ S, (W - g i) = S.card * W := by
    rw [← sum_add_distrib, sum_congr rfl (g := fun _ => W), sum_const, smul_eq_mul]
    intro i hi; simp only [hS, mem_filter] at hi; omega
  have hmW : m * W = S.card * W + T.card * W := by rw [← hpt]; ring
  have hc : (m - qOf C).choose 2 ≤ T.card.choose 2 := by
    apply Nat.choose_le_choose; omega
  nlinarith

/-- **T1(a), lower bound.**  Every `(m+1)`-mark Golomb ruler with window energy `F_W ≤ C` has
`span ≥ m W + C(m-q,2) - C`, `q = max{j | j(j+1)/2 ≤ C}` (stated additively).
Holds for all natural `m, W, C` (no side conditions needed for the lower bound).
Technical note: Thm `thm:sharpness`, lower bound.  STATUS: PROVED. -/
theorem sharpness_lower (hy : GolombRuler m y) (hE : rulerEnergy W m y ≤ C) :
    m * W + (m - qOf C).choose 2 ≤ y m + C := by
  rw [hy.ruler.y_eq_sum m le_rfl]
  exact gaps_bound (gap y) m W C hy.gap_inj ((rulerEnergy_ge_adj W m y).trans hE)

end lower


end Ogr
