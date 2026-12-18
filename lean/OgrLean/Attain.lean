import Mathlib
import OgrLean.Basic
import OgrLean.Sharpness

/-!
# T1(b). Attainment in the sharpness theorem

Technical note: Theorem `thm:sharpness`, "Attainment" (with `C` an integer).
-/

namespace Ogr

open Finset

section attain

/-- Hypotheses of the sharpness theorem: integer budget `0 ≤ C ≤ C(m+1,2)` and
`W ≥ ⌊(m+2)²/4⌋` (written as `(m+2)² ≤ 4W+3`, equivalent over `ℕ`). -/
structure Params (m W C : ℕ) : Prop where
  hC : C ≤ (m + 1).choose 2
  hW : (m + 2) ^ 2 ≤ 4 * W + 3

theorem params_of_div {m W C : ℕ} (hC : C ≤ (m + 1).choose 2) (hW : (m + 2) ^ 2 / 4 ≤ W) :
    Params m W C := by
  refine ⟨hC, ?_⟩
  have := (Nat.div_lt_iff_lt_mul (by norm_num : 0 < 4)).1 (Nat.lt_succ_of_le hW)
  omega

variable {m W C : ℕ}

theorem Params.q_le (h : Params m W C) : qOf C ≤ m := qOf_le_of_le h.hC

theorem Params.r_le (h : Params m W C) : C - (qOf C + 1).choose 2 ≤ qOf C := by
  have h1 := lt_choose_qOf C
  have h2 := choose_two_succ (qOf C + 1)
  omega

theorem Params.r_zero (h : Params m W C) (hq : qOf C = m) : C - (qOf C + 1).choose 2 = 0 := by
  have h1 := eq_of_qOf_eq h.hC hq
  omega

theorem Params.W_gt (h : Params m W C) : m + 1 ≤ W := by
  have := h.hW
  by_contra hn
  nlinarith

theorem Params.W_two (h : Params m W C) : 2 * m ≤ W := by
  have := h.hW
  have h8 : 8 * m ≤ (m + 2) ^ 2 := by zify; nlinarith [sq_nonneg ((m : ℤ) - 2)]
  omega

/-- Adjacent gaps `g_i = (W - q + i - 1) - [i ≤ C - C(q+1,2)]`, `1 ≤ i ≤ m`,
re-indexed from `0` (`gapSeq W C i` is the paper's `g_{i+1}`). -/
def gapSeq (W C i : ℕ) : ℕ :=
  W - qOf C + i - (if i < C - (qOf C + 1).choose 2 then 1 else 0)

/-- The ruler with the paper's gaps: marks are partial sums. -/
def attainer (W C n : ℕ) : ℕ := ∑ i ∈ range n, gapSeq W C i

/-- Sum of `ℓ` consecutive gaps starting at gap index `a` (a difference of marks). -/
def dsum (W C a ℓ : ℕ) : ℕ := ∑ i ∈ range ℓ, gapSeq W C (a + i)

theorem attainer_add (a ℓ : ℕ) : attainer W C (a + ℓ) = attainer W C a + dsum W C a ℓ := by
  simp only [attainer, dsum]; exact sum_range_add _ _ _

theorem attainer_succ (n : ℕ) : attainer W C (n + 1) = attainer W C n + gapSeq W C n := by
  simp [attainer, sum_range_succ]

theorem gapSeq_lt_succ (h : Params m W C) (i : ℕ) : gapSeq W C i < gapSeq W C (i + 1) := by
  have := h.W_gt; have := h.q_le
  unfold gapSeq; split_ifs <;> omega

theorem gapSeq_strictMono (h : Params m W C) : StrictMono (gapSeq W C) :=
  strictMono_nat_of_lt_succ (gapSeq_lt_succ h)

theorem gapSeq_jump (h : Params m W C) (j t : ℕ) : gapSeq W C (j + t) ≤ gapSeq W C j + t + 1 := by
  have := h.W_gt; have := h.q_le
  unfold gapSeq; split_ifs <;> omega

theorem gapSeq_zero (h : Params m W C) : W ≤ gapSeq W C 0 + m := by
  have := h.W_gt; have := h.q_le
  have h0 := h.r_zero
  unfold gapSeq; split_ifs <;> omega

theorem gapSeq_ge_q (h : Params m W C) {i : ℕ} (hi : qOf C ≤ i) : W ≤ gapSeq W C i := by
  have := h.W_gt; have := h.q_le; have := h.r_le
  unfold gapSeq; split_ifs <;> omega

theorem gapSeq_lt_q (h : Params m W C) {i : ℕ} (hi : i < qOf C) :
    W - gapSeq W C i = (qOf C - i) + (if i < C - (qOf C + 1).choose 2 then 1 else 0) := by
  have := h.W_gt; have := h.q_le
  unfold gapSeq; split_ifs <;> omega

theorem gapSeq_pos (h : Params m W C) (i : ℕ) : 1 ≤ gapSeq W C i := by
  have h0 := gapSeq_zero h
  have h1 := h.W_gt
  have := (gapSeq_strictMono h).monotone (Nat.zero_le i)
  omega

theorem arith_key (ℓ u W : ℕ) (hW : (ℓ + u + 2) ^ 2 ≤ 4 * W + 3) : ℓ * u + (ℓ + u) < W := by
  zify at *
  nlinarith [sq_nonneg ((ℓ : ℤ) - u)]

theorem dsum_lt_succ_start (h : Params m W C) {ℓ : ℕ} (hℓ : 1 ≤ ℓ) (a a' : ℕ) (haa : a < a') :
    dsum W C a ℓ < dsum W C a' ℓ :=
  sum_lt_sum_of_nonempty ⟨0, mem_range.2 hℓ⟩
    (fun i _ => gapSeq_strictMono h (by omega))

theorem dsum_mono_start (h : Params m W C) {a a' : ℕ} (haa : a ≤ a') (ℓ : ℕ) :
    dsum W C a ℓ ≤ dsum W C a' ℓ :=
  sum_le_sum (fun i _ => (gapSeq_strictMono h).monotone (by omega))

theorem dsum_mono_len (a : ℕ) {ℓ ℓ' : ℕ} (hℓ : ℓ ≤ ℓ') : dsum W C a ℓ ≤ dsum W C a ℓ' :=
  sum_le_sum_of_subset (range_subset_range.2 hℓ)

/-- The crucial rank separation: the largest rank-`ℓ` gap sum is below the smallest rank-`ℓ+1`
gap sum.  Technical note: Thm `thm:sharpness`, Attainment.  STATUS: PROVED. -/
theorem dsum_sep (h : Params m W C) {ℓ : ℕ} (hℓ : 1 ≤ ℓ) (hℓm : ℓ + 1 ≤ m) :
    dsum W C (m - ℓ) ℓ < dsum W C 0 (ℓ + 1) := by
  have key := arith_key ℓ (m - ℓ) W (by rw [Nat.add_sub_cancel' (by omega)]; exact h.hW)
  rw [Nat.add_sub_cancel' (by omega)] at key
  have hG0 := gapSeq_zero h
  have hle : dsum W C (m - ℓ) ℓ ≤ ∑ i ∈ range ℓ, (gapSeq W C (0 + (i + 1)) + (m - ℓ)) := by
    apply sum_le_sum
    intro i _
    have := gapSeq_jump h (i + 1) (m - ℓ - 1)
    rw [show i + 1 + (m - ℓ - 1) = m - ℓ + i by omega] at this
    rw [zero_add]; omega
  rw [sum_add_distrib, sum_const, card_range, smul_eq_mul] at hle
  have hD : dsum W C 0 (ℓ + 1) = ∑ i ∈ range ℓ, gapSeq W C (0 + (i + 1)) + gapSeq W C 0 := by
    simp only [dsum]; rw [sum_range_succ']
  rw [hD]; nlinarith

theorem dsum_rank (h : Params m W C) {ℓ ℓ' a c : ℕ} (hℓ : 1 ≤ ℓ) (hlt : ℓ < ℓ') (hℓ' : ℓ' ≤ m)
    (ha : a + ℓ ≤ m) : dsum W C a ℓ < dsum W C c ℓ' :=
  calc dsum W C a ℓ ≤ dsum W C (m - ℓ) ℓ := dsum_mono_start h (by omega) ℓ
    _ < dsum W C 0 (ℓ + 1) := dsum_sep h hℓ (by omega)
    _ ≤ dsum W C 0 ℓ' := dsum_mono_len 0 hlt
    _ ≤ dsum W C c ℓ' := dsum_mono_start h (Nat.zero_le c) ℓ'

theorem attainer_strictMono (h : Params m W C) : StrictMono (attainer W C) :=
  strictMono_nat_of_lt_succ (fun n => by rw [attainer_succ]; have := gapSeq_pos h n; omega)

theorem attainer_isRuler (h : Params m W C) : IsRuler m (attainer W C) :=
  ⟨by simp [attainer], fun i j hij _ => attainer_strictMono h hij⟩

theorem attainer_golomb (h : Params m W C) : IsGolombSeq m (attainer W C) := by
  intro a b c d hab hb hcd hd e
  obtain ⟨ℓ, rfl⟩ : ∃ ℓ, b = a + ℓ := ⟨b - a, by omega⟩
  obtain ⟨ℓ', rfl⟩ : ∃ ℓ', d = c + ℓ' := ⟨d - c, by omega⟩
  rw [attainer_add, attainer_add] at e
  have e' : dsum W C a ℓ = dsum W C c ℓ' := by omega
  rcases lt_trichotomy ℓ ℓ' with hl | rfl | hl
  · exact absurd e' (dsum_rank h (by omega) hl (by omega) hb).ne
  · rcases lt_trichotomy a c with hac | rfl | hac
    · exact absurd e' (dsum_lt_succ_start h (by omega) a c hac).ne
    · exact ⟨rfl, rfl⟩
    · exact absurd e' (dsum_lt_succ_start h (by omega) c a hac).ne'
  · exact absurd e' (dsum_rank h (by omega) hl (by omega) hd).ne'

theorem attainer_isGolombRuler (h : Params m W C) : GolombRuler m (attainer W C) :=
  ⟨attainer_isRuler h, attainer_golomb h⟩

/-- Non-adjacent differences cost nothing: any difference of rank `≥ 2` is `≥ W`. -/
theorem attainer_diff_ge (h : Params m W C) {a b : ℕ} (hab : a + 2 ≤ b) :
    W ≤ attainer W C b - attainer W C a := by
  obtain ⟨ℓ, rfl⟩ : ∃ ℓ, b = a + ℓ := ⟨b - a, by omega⟩
  rw [attainer_add]
  have h2 : dsum W C a 2 ≤ dsum W C a ℓ := dsum_mono_len a (by omega)
  have h3 : dsum W C a 2 = gapSeq W C a + gapSeq W C (a + 1) := by
    simp [dsum, sum_range_succ]
  have hm := (gapSeq_strictMono h).monotone (Nat.zero_le a)
  have hs : gapSeq W C a < gapSeq W C (a + 1) := gapSeq_strictMono h (by omega)
  have := gapSeq_zero h
  have := h.W_two
  omega

theorem sum_range_sub_self (n : ℕ) : ∑ i ∈ range n, (n - i) = (n + 1).choose 2 := by
  induction n with
  | zero => simp
  | succ n ih =>
    rw [sum_range_succ, choose_two_succ (n + 1), ← ih]
    have : ∑ i ∈ range n, (n + 1 - i) = ∑ i ∈ range n, ((n - i) + 1) :=
      sum_congr rfl (fun i hi => by simp only [mem_range] at hi; omega)
    rw [this, sum_add_distrib]; simp; omega

theorem sum_range_ite_lt (n r : ℕ) (hr : r ≤ n) :
    ∑ i ∈ range n, (if i < r then 1 else 0) = r := by
  rw [sum_boole]
  have : (range n).filter (fun i => i < r) = range r := by
    ext i; simp only [mem_filter, mem_range]; omega
  simp [this]

theorem rulerEnergy_attainer (h : Params m W C) :
    rulerEnergy W m (attainer W C) = ∑ i ∈ range m, (W - gapSeq W C i) := by
  unfold rulerEnergy
  rw [sum_range_succ']
  simp only [range_zero, sum_empty, add_zero]
  apply sum_congr rfl
  intro b _
  rw [sum_range_succ, sum_eq_zero, zero_add, attainer_succ]
  · simp
  · intro a ha
    rw [mem_range] at ha
    have := attainer_diff_ge h (a := a) (b := b + 1) (by omega)
    omega

theorem energy_sum_attainer (h : Params m W C) :
    ∑ i ∈ range m, (W - gapSeq W C i) = C := by
  have hq := h.q_le
  rw [← sum_range_add_sum_Ico _ hq, sum_eq_zero (s := Ico (qOf C) m), add_zero]
  · rw [sum_congr rfl (fun i hi => gapSeq_lt_q h (mem_range.1 hi)), sum_add_distrib,
      sum_range_sub_self, sum_range_ite_lt _ _ h.r_le]
    have := qOf_spec C
    omega
  · intro i hi
    have := gapSeq_ge_q h (mem_Ico.1 hi).1
    omega

theorem choose_identity (q u : ℕ) :
    (q + u).choose 2 + (q + 1).choose 2 = (q + u) * q + u.choose 2 := by
  rw [choose_two_add, choose_two_succ]
  have := two_mul_choose_two_add q
  nlinarith

theorem span_attainer (h : Params m W C) :
    attainer W C m + C = m * W + (m - qOf C).choose 2 := by
  have hq := h.q_le
  have hr := h.r_le
  have hWq := h.W_gt
  have hsum : attainer W C m + ∑ i ∈ range m, (if i < C - (qOf C + 1).choose 2 then 1 else 0)
      = ∑ i ∈ range m, (W - qOf C + i) := by
    unfold attainer
    rw [← sum_add_distrib]
    apply sum_congr rfl
    intro i _
    unfold gapSeq; split_ifs <;> omega
  rw [sum_range_ite_lt m _ (by omega)] at hsum
  have hs : ∑ i ∈ range m, (W - qOf C + i) = m * (W - qOf C) + m.choose 2 := by
    rw [sum_add_distrib, sum_const, card_range, smul_eq_mul, Finset.sum_range_id,
      ← Nat.choose_two_right]
  have hid := choose_identity (qOf C) (m - qOf C)
  rw [Nat.add_sub_cancel' hq] at hid
  have hC := qOf_spec C
  have hmq : m * (W - qOf C) + m * qOf C = m * W := by
    rw [← mul_add, Nat.sub_add_cancel (by omega)]
  have hCr : C = (qOf C + 1).choose 2 + (C - (qOf C + 1).choose 2) := by omega
  nlinarith

/-- **T1(b), attainment.**  The ruler with the paper's gaps is a Golomb ruler, has window energy
exactly `C`, and has span `m W + C(m-q,2) - C` (stated additively).
Technical note: Thm `thm:sharpness`, Attainment.  STATUS: PROVED.
(The proof does not use `m ≥ 2`; the hypotheses are exactly the integer budget
`0 ≤ C ≤ C(m+1,2)` and `W ≥ ⌊(m+2)²/4⌋`.) -/
theorem sharpness_attain (h : Params m W C) :
    GolombRuler m (attainer W C) ∧ rulerEnergy W m (attainer W C) = C ∧
      attainer W C m + C = m * W + (m - qOf C).choose 2 :=
  ⟨attainer_isGolombRuler h, by rw [rulerEnergy_attainer h, energy_sum_attainer h],
    span_attainer h⟩

/-- **T1 (headline): exact minimum span under an integer window-energy budget.**
For integers `m`, `W ≥ ⌊(m+2)²/4⌋`, `0 ≤ C ≤ C(m+1,2)`, `q = max{j | j(j+1)/2 ≤ C}`: there is a
Golomb ruler with energy exactly `C` and span `s = mW + C(m-q,2) - C` and every Golomb ruler with
energy `≤ C` has span `≥ s`.  Technical note: Thm `thm:sharpness` (eq. `eq:exact_rmin`).
STATUS: PROVED (no hypotheses beyond integrality of `C`). -/
theorem sharpness (h : Params m W C) :
    ∃ y : ℕ → ℕ, GolombRuler m y ∧ rulerEnergy W m y = C ∧
      y m + C = m * W + (m - qOf C).choose 2 ∧
      ∀ y' : ℕ → ℕ, GolombRuler m y' → rulerEnergy W m y' ≤ C → y m ≤ y' m := by
  obtain ⟨h1, h2, h3⟩ := sharpness_attain h
  refine ⟨attainer W C, h1, h2, h3, fun y' hy' hE => ?_⟩
  have := sharpness_lower hy' hE
  omega

/-- Integer-valued form of the minimum span: `R_min = m W + C(m-q,2) - C` in `ℤ`. -/
theorem sharpness_int (h : Params m W C) :
    ∃ y : ℕ → ℕ, GolombRuler m y ∧ rulerEnergy W m y = C ∧
      (y m : ℤ) = m * W + ((m - qOf C).choose 2 : ℕ) - C := by
  obtain ⟨y, h1, h2, h3, -⟩ := sharpness h
  exact ⟨y, h1, h2, by omega⟩

/-- **Integrality is needed (paper's `C = 1/2, m = 2, W = 4` example).**  With the real `C = 1/2`
the formula gives `2·4 + C(2,2) - 1/2 = 8.5`, but window energies are integers, so `F ≤ 1/2`
means `F ≤ 0` and the true minimum span is `9` (gaps `4, 5`).  We prove: every 3-mark Golomb
ruler with `F_4 ≤ 0` has span `≥ 9` (so no ruler of span `8.5`, i.e. `≤ 8`, exists) and span `9`
is attained.  STATUS: PROVED. -/
theorem real_C_counterexample :
    ((2 * 4 + (2 : ℕ).choose 2 : ℚ) - 1 / 2 = 17 / 2) ∧
    (∀ y : ℕ → ℕ, GolombRuler 2 y → rulerEnergy 4 2 y ≤ 0 → 9 ≤ y 2) ∧
    (∃ y : ℕ → ℕ, GolombRuler 2 y ∧ rulerEnergy 4 2 y = 0 ∧ y 2 = 9) := by
  have hP : Params 2 4 0 := params_of_div (by decide) (by norm_num)
  refine ⟨by norm_num, fun y hy hE => ?_, ?_⟩
  · have := sharpness_lower hy hE
    have hq : qOf 0 = 0 := by decide
    rw [hq] at this
    simpa using this
  · obtain ⟨h1, h2, h3⟩ := sharpness_attain hP
    refine ⟨attainer 4 0, h1, h2, ?_⟩
    have hq : qOf 0 = 0 := by decide
    rw [hq] at h3
    simpa using h3

end attain

end Ogr
