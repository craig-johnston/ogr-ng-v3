import Mathlib
import OgrLean.Basic

/-!
# T4. Collision-witness length and the width rule

Technical note: collision exactness and the width rule.  Statement of the width rule, as proved below:
"For a collision at landing `y ≤ T`, interchange the two inner endpoints if intervals
interleave.  There is always a nonoverlapping equal-difference witness of length `≤ ⌊T/2⌋`."

Bitmaps are abstracted as sets of naturals (offsets `≥ 1`).  For a prefix with mark set `A` (all
marks `≤ P`, `P` the last placed mark):

* `distSet A  = {b - a | a < b ∈ A}`                                   (DIST),
* `listSet A P = {P - c | c ∈ A, c < P}`                                (LIST),
* `compSet A P = {c + δ - P | c ∈ A, δ ∈ DIST, c + δ > P}`               (COMP, untruncated),
* `compW w A P`: DIST truncated to `δ ≤ w` and COMP truncated to the index range `[1, w]`.
-/

namespace Ogr

open Finset

/-- DIST: the set of positive differences of the prefix marks. -/
def distSet (A : Finset ℕ) : Set ℕ := {δ | ∃ a ∈ A, ∃ b ∈ A, a < b ∧ b - a = δ}

/-- LIST: distances back from the last placed mark `P`. -/
def listSet (A : Finset ℕ) (P : ℕ) : Set ℕ := {r | ∃ c ∈ A, c < P ∧ P - c = r}

/-- COMP (untruncated): offsets `r ≥ 1` past `P` that are blocked: `P + r = c + δ`,
`c ∈ A`, `δ ∈ DIST`. -/
def compSet (A : Finset ℕ) (P : ℕ) : Set ℕ :=
  {r | 1 ≤ r ∧ ∃ c ∈ A, ∃ δ ∈ distSet A, c + δ = P + r}

/-- COMP with DIST truncated to `[1, w]` and the index truncated to `[1, w]`
(truncation to width `w` is intersection with `[1, w]`). -/
def compW (w : ℕ) (A : Finset ℕ) (P : ℕ) : Set ℕ :=
  {r | 1 ≤ r ∧ r ≤ w ∧ ∃ c ∈ A, ∃ δ ∈ distSet A, δ ≤ w ∧ c + δ = P + r}

theorem compW_subset (w : ℕ) (A : Finset ℕ) (P : ℕ) : compW w A P ⊆ compSet A P := by
  rintro r ⟨h1, -, c, hc, δ, hδ, -, e⟩
  exact ⟨h1, c, hc, δ, hδ, e⟩

/-- A new mark `y` *collides* with the prefix if it repeats an existing difference:
`y - c = b - a` for marks `c, a < b` of the prefix. -/
def Collides (A : Finset ℕ) (y : ℕ) : Prop := ∃ c ∈ A, ∃ a ∈ A, ∃ b ∈ A, a < b ∧ c + (b - a) = y

/-- **T4 (collision-witness length).**  If a new mark `y ∈ (P, T]` repeats a difference of the
prefix, then there is an equal-difference pair with common difference `≤ ⌊T/2⌋` — either the
original one, or the one obtained by interchanging the two inner endpoints — which is recorded in
DIST and blocks `y` through COMP (`y = c' + δ'`).
Technical note: collision witness (width rule).  STATUS: PROVED. -/
theorem collision_witness {A : Finset ℕ} {P y T : ℕ} (hA : ∀ a ∈ A, a ≤ P) (hy : P < y)
    (hyT : y ≤ T) (hcol : Collides A y) :
    ∃ c ∈ A, ∃ a ∈ A, ∃ b ∈ A, a < b ∧ c + (b - a) = y ∧ b - a ≤ T / 2 := by
  obtain ⟨c, hc, a, ha, b, hb, hab, e⟩ := hcol
  have hbP := hA b hb
  have hcP := hA c hc
  by_cases h : b ≤ c
  · exact ⟨c, hc, a, ha, b, hb, hab, e, by omega⟩
  · refine ⟨b, hb, a, ha, c, hc, by omega, by omega, by omega⟩

/-- A legal (non-colliding in the Golomb sense) landing: if `A ∪ {y}` is Golomb and `y` exceeds
every mark, `y` does not collide.  STATUS: PROVED. -/
theorem not_collides_of_golomb {A : Finset ℕ} {y : ℕ} (hy : ∀ a ∈ A, a < y)
    (hG : LeapsInBounds.Golomb.IsGolomb (insert y A)) : ¬ Collides A y := by
  rintro ⟨c, hc, a, ha, b, hb, hab, e⟩
  have := hG c (mem_insert_of_mem hc) y (mem_insert_self _ _) a (mem_insert_of_mem ha) b
    (mem_insert_of_mem hb) (hy c hc) hab (by have := hy b hb; have := hy c hc; omega)
  have := hy b hb
  omega

/-- **T4, set level.**  For a landing `y = P + r ≤ T` with `r ∈ [1, min(W, T - P)]` and
`⌊T/2⌋ ≤ W`, membership of the offset `r` in COMP is unchanged by truncating DIST and COMP to
width `W`: `r ∈ compW W ↔ r ∈ compSet`.  Technical note: width rule.  STATUS: PROVED. -/
theorem mem_compW_iff {A : Finset ℕ} {P T W r : ℕ} (hA : ∀ a ∈ A, a ≤ P) (hW : T / 2 ≤ W)
    (hr1 : 1 ≤ r) (hrW : r ≤ W) (hrT : P + r ≤ T) :
    r ∈ compW W A P ↔ r ∈ compSet A P := by
  refine ⟨fun h => compW_subset W A P h, ?_⟩
  rintro ⟨-, c, hc, δ, ⟨a, ha, b, hb, hab, rfl⟩, e⟩
  obtain ⟨c', hc', a', ha', b', hb', hab', e', hle⟩ :=
    collision_witness (A := A) (P := P) (y := P + r) (T := T) hA (by omega) hrT
      ⟨c, hc, a, ha, b, hb, hab, e⟩
  exact ⟨hr1, hrW, c', hc', b' - a', ⟨a', ha', b', hb', hab', rfl⟩, by omega, e'⟩

/-- **T4, DIST/LIST truncation.**  `DIST` and `LIST` contain only elements `≤ P`, so truncation to
any width `w ≥ P` is the identity.  STATUS: PROVED. -/
theorem distSet_le {A : Finset ℕ} {P : ℕ} (hA : ∀ a ∈ A, a ≤ P) {δ : ℕ} (h : δ ∈ distSet A) :
    1 ≤ δ ∧ δ ≤ P := by
  obtain ⟨a, ha, b, hb, hab, rfl⟩ := h
  have := hA b hb; omega

theorem listSet_le {A : Finset ℕ} {P : ℕ} {r : ℕ} (h : r ∈ listSet A P) : 1 ≤ r ∧ r ≤ P := by
  obtain ⟨c, hc, hcP, rfl⟩ := h
  omega

theorem compSet_le {A : Finset ℕ} {P : ℕ} (hA : ∀ a ∈ A, a ≤ P) {r : ℕ} (h : r ∈ compSet A P) :
    1 ≤ r ∧ r ≤ P := by
  obtain ⟨h1, c, hc, δ, hδ, e⟩ := h
  have := hA c hc
  have := distSet_le hA hδ
  omega

/-- **T4, high-bit vanishing.**  If `T - P > W` and `T ≤ 2W`, then `P < W` and every possible
element of LIST, DIST and COMP is `≤ P < W` (so all bits above `W` vanish identically).
Technical note: width rule.  STATUS: PROVED. -/
theorem high_bits_vanish {A : Finset ℕ} {P T W : ℕ} (hA : ∀ a ∈ A, a ≤ P) (hTP : W < T - P)
    (hT : T ≤ 2 * W) :
    P < W ∧ (∀ r ∈ listSet A P, r ≤ P ∧ r < W) ∧ (∀ r ∈ distSet A, r ≤ P ∧ r < W) ∧
      (∀ r ∈ compSet A P, r ≤ P ∧ r < W) := by
  have hPW : P < W := by omega
  refine ⟨hPW, fun r h => ?_, fun r h => ?_, fun r h => ?_⟩
  · have := listSet_le h; omega
  · have := distSet_le hA h; omega
  · have := compSet_le hA h; omega

end Ogr
