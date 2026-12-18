import Mathlib
import OgrLean.Basic

/-!
# T3. Reflection symmetry and the canonical selector `C_{p,q}`

Technical note: reflection lemma and canonical selector, stated as: compare with the **actual** length
`m_M`, and the pivot satisfies `1 ≤ p ≤ q = M - p` only for `M ≥ 3` (at `M = 2` the prescribed
pivot is `p = 0`).
-/

namespace Ogr

open Finset

/-- Reflection `ρ(m)_i = m_M - m_{M-i}` (named `mirror` in Lean) (`0 ≤ i ≤ M`). -/
def mirror (M : ℕ) (m : ℕ → ℕ) : ℕ → ℕ := fun i => m M - m (M - i)

section
variable {M : ℕ} {m : ℕ → ℕ}

theorem IsRuler.le_top (h : IsRuler M m) {i : ℕ} (hi : i ≤ M) : m i ≤ m M := h.le_of_le hi le_rfl

/-- Reflection preserves the ruler property.  STATUS: PROVED. -/
theorem IsRuler.mirror_isRuler (h : IsRuler M m) : IsRuler M (mirror M m) := by
  refine ⟨by simp [Ogr.mirror], fun i j hij hj => ?_⟩
  simp only [Ogr.mirror]
  have h1 := h.mono (M - j) (M - i) (by omega) (by omega)
  have h2 := h.le_top (i := M - i) (by omega)
  omega

/-- Reflection preserves length.  STATUS: PROVED. -/
theorem IsRuler.reflect_length (h : IsRuler M m) : mirror M m M = m M := by
  simp [Ogr.mirror, h.zero]

/-- Reflection is an involution on `0..M`.  STATUS: PROVED. -/
theorem IsRuler.reflect_reflect (h : IsRuler M m) {i : ℕ} (hi : i ≤ M) :
    mirror M (mirror M m) i = m i := by
  have h1 := h.reflect_length
  have h2 : M - (M - i) = i := by omega
  have h3 := h.le_top hi
  simp only [Ogr.mirror] at *
  rw [h1, h2]
  omega

/-- Reflection preserves the Golomb property (and the set of positive differences).
STATUS: PROVED. -/
theorem GolombRuler.mirror_golomb (h : GolombRuler M m) : GolombRuler M (mirror M m) := by
  refine ⟨h.ruler.mirror_isRuler, ?_⟩
  intro a b c d hab hb hcd hd e
  simp only [Ogr.mirror] at e
  have h1 := h.ruler.le_top (i := M - a) (by omega)
  have h2 := h.ruler.le_top (i := M - b) (by omega)
  have h3 := h.ruler.le_top (i := M - c) (by omega)
  have h4 := h.ruler.le_top (i := M - d) (by omega)
  have hmono1 := h.ruler.mono (M - b) (M - a) (by omega) (by omega)
  have hmono2 := h.ruler.mono (M - d) (M - c) (by omega) (by omega)
  have := h.golomb (M - b) (M - a) (M - d) (M - c) (by omega) (by omega) (by omega) (by omega)
    (by omega)
  omega

/-- The canonical condition `C_{p,q}`: `m_p + m_q ≤ m_M - 1` (compared with the actual length). -/
def Canonical (M p q : ℕ) (m : ℕ → ℕ) : Prop := m p + m q + 1 ≤ m M

/-- **T3 (Lemma 2.1, fixed-point freeness).**  For a Golomb ruler with `1 ≤ p ≤ q = M - p`
(this includes `p = q`), `m_p + m_q ≠ m_M`: otherwise the distinct index pairs `(0,p)` and `(q,M)`
would have the same difference.  Technical note: reflection lemma.
STATUS: PROVED. -/
theorem GolombRuler.sum_ne (h : GolombRuler M m) {p q : ℕ} (hp : 1 ≤ p) (hpq : p ≤ q)
    (hM : p + q = M) : m p + m q ≠ m M := by
  intro e
  have := h.golomb 0 p q M (by omega) (by omega) (by omega) le_rfl (by
    have := h.ruler.zero; omega)
  omega

theorem reflect_sum (h : IsRuler M m) {p q : ℕ} (hM : p + q = M) :
    mirror M m p + mirror M m q + (m p + m q) = 2 * m M := by
  have h1 := h.le_top (i := p) (by omega)
  have h2 := h.le_top (i := q) (by omega)
  simp only [Ogr.mirror]
  rw [show M - p = q by omega, show M - q = p by omega]
  omega

/-- **T3 (exactly one of `X`, `ρX` is canonical).**  For `1 ≤ p ≤ q = M - p`, exactly one of a
Golomb ruler and its reflection satisfies `m_p + m_q ≤ m_M - 1`.  STATUS: PROVED. -/
theorem GolombRuler.canonical_xor (h : GolombRuler M m) {p q : ℕ} (hp : 1 ≤ p) (hpq : p ≤ q)
    (hM : p + q = M) : Canonical M p q m ↔ ¬ Canonical M p q (mirror M m) := by
  have hne := h.sum_ne hp hpq hM
  have hs := reflect_sum h.ruler hM
  have hl := h.ruler.reflect_length
  unfold Canonical
  rw [hl]
  omega

theorem GolombRuler.canonical_or (h : GolombRuler M m) {p q : ℕ} (hp : 1 ≤ p) (hpq : p ≤ q)
    (hM : p + q = M) : Canonical M p q m ∨ Canonical M p q (mirror M m) := by
  by_cases hc : Canonical M p q m
  · exact Or.inl hc
  · exact Or.inr (by by_contra hn; exact hc ((h.canonical_xor hp hpq hM).2 hn))

end

/-! ### The pivot indices of the canonical specification -/

/-- `midseg_size = 2 - (M mod 2)`. -/
def midsegSize (M : ℕ) : ℕ := 2 - M % 2

/-- `p = half_depth = (M - midseg_size) / 2`. -/
def pivotP (M : ℕ) : ℕ := (M - midsegSize M) / 2

/-- `q = half_depth2 = p + midseg_size`. -/
def pivotQ (M : ℕ) : ℕ := pivotP M + midsegSize M

theorem pivot_sum {M : ℕ} (hM : 2 ≤ M) : pivotP M + pivotQ M = M ∧ pivotP M ≤ pivotQ M := by
  unfold pivotQ pivotP midsegSize; omega

/-- **Small-order exception, positive part.**  For all `M ≥ 3`: `1 ≤ p ≤ q = M - p`.
STATUS: PROVED. -/
theorem pivot_pos {M : ℕ} (hM : 3 ≤ M) : 1 ≤ pivotP M := by
  unfold pivotP midsegSize; omega

/-- **Small-order exception.**  At `M = 2` the prescribed pivot is `p = 0`, `q = 2`, so the
claim "`1 ≤ p` for all `M ≥ 2`" is false there.  STATUS: PROVED. -/
theorem pivot_two : pivotP 2 = 0 ∧ pivotQ 2 = 2 := by decide

/-- At `p = 0`, `q = M` the canonical condition `m_0 + m_M ≤ m_M - 1` is never satisfiable
(it would force `m_M ≤ m_M - 1`), so the selector `C_{p,q}` is vacuous there: the exception is
real and not merely cosmetic.  STATUS: PROVED. -/
theorem not_canonical_pivot_zero {M : ℕ} {m : ℕ → ℕ} (h : IsRuler M m) :
    ¬ Canonical M 0 M m := by
  unfold Canonical; have := h.zero; omega

/-- The concrete pivots for OGR-28 `(13,14)`, OGR-29 `(13,15)`,
OGR-30 `(14,15)`.  Checked by `decide` (no native computation). -/
theorem pivot_examples :
    (pivotP 27 = 13 ∧ pivotQ 27 = 14) ∧ (pivotP 28 = 13 ∧ pivotQ 28 = 15) ∧
    (pivotP 29 = 14 ∧ pivotQ 29 = 15) := by decide

end Ogr
