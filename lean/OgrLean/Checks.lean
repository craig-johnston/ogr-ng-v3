import Mathlib
import OgrLean.Attain

/-!
# Computational cross-checks of the sharpness formula (small instances)

These are *sanity checks only*; the theorems `sharpness_lower`, `sharpness_attain` in
`Sharpness.lean` / `Attain.lean` are proved for all parameters and do not use this file.
All checks use `decide` (kernel evaluation of closed terms); **no `native_decide`**.
-/

namespace Ogr

open Finset

set_option maxRecDepth 100000

/-- The closed form `m W + C(m - q, 2) - C` (in `ℤ`) of the sharpness theorem. -/
def rmin (m W C : ℕ) : ℤ := (m * W + (m - qOf C).choose 2 : ℕ) - C

/-- The constructed ruler of `Attain.lean` has the claimed span and energy (all budgets,
boundary window `W = ⌊(m+2)²/4⌋` and `W + 1`), for `m = 2, 3, 4`. -/
theorem check_attainer_m2 :
    ∀ C ∈ range (3 + 1), ∀ W ∈ ({4, 5} : Finset ℕ),
      ((attainer W C 2 : ℕ) : ℤ) = rmin 2 W C ∧ rulerEnergy W 2 (attainer W C) = C := by
  decide +kernel

theorem check_attainer_m3 :
    ∀ C ∈ range (6 + 1), ∀ W ∈ ({6, 7} : Finset ℕ),
      ((attainer W C 3 : ℕ) : ℤ) = rmin 3 W C ∧ rulerEnergy W 3 (attainer W C) = C := by
  decide +kernel

theorem check_attainer_m4 :
    ∀ C ∈ range (10 + 1), ∀ W ∈ ({9, 10} : Finset ℕ),
      ((attainer W C 4 : ℕ) : ℤ) = rmin 4 W C ∧ rulerEnergy W 4 (attainer W C) = C := by
  decide +kernel

/-! ### Independent exhaustive minimality (direct enumeration of gap vectors) -/

/-- Energy of the 3-mark ruler `0, a, a+b`. -/
def energy2 (W a b : ℕ) : ℕ := (W - a) + (W - b) + (W - (a + b))

/-- Energy of the 4-mark ruler `0, a, a+b, a+b+c`. -/
def energy3 (W a b c : ℕ) : ℕ :=
  (W - a) + (W - b) + (W - c) + (W - (a + b)) + (W - (b + c)) + (W - (a + b + c))

/-- `0, a, a+b` is Golomb iff `a ≠ b` (positive gaps). -/
def golomb2 (a b : ℕ) : Bool := a != b

/-- `0, a, a+b, a+b+c` is Golomb iff its 6 differences are distinct. -/
def golomb3 (a b c : ℕ) : Bool :=
  [a, b, c, a + b, b + c, a + b + c].Nodup

/-- `m = 2`, boundary `W = 4`: every Golomb 3-mark ruler (gaps `< 20`) with energy `≤ C`
has span `≥ rmin 2 4 C`, for all budgets `C ≤ 3`. -/
theorem check_min_m2 :
    ∀ C ∈ range (3 + 1), ∀ a ∈ Icc 1 20, ∀ b ∈ Icc 1 20,
      golomb2 a b = true → energy2 4 a b ≤ C → rmin 2 4 C ≤ ((a + b : ℕ) : ℤ) := by
  decide +kernel

/-- `m = 3`, boundary `W = 6`: every Golomb 4-mark ruler (gaps `< 16`) with energy `≤ C` has
span `≥ rmin 3 6 C`, all `C ≤ 6`. -/
theorem check_min_m3 :
    ∀ C ∈ range (6 + 1), ∀ a ∈ Icc 1 15, ∀ b ∈ Icc 1 15, ∀ c ∈ Icc 1 15,
      golomb3 a b c = true → energy3 6 a b c ≤ C → rmin 3 6 C ≤ ((a + b + c : ℕ) : ℤ) := by
  decide +kernel

/-- Sharpness is attained in the enumeration as well (`m = 3`, `W = 6`): some Golomb ruler with
gaps `< 16` has energy `≤ C` and span exactly `rmin 3 6 C`. -/
theorem check_attained_m3 :
    ∀ C ∈ range (6 + 1), ∃ a ∈ Icc 1 15, ∃ b ∈ Icc 1 15, ∃ c ∈ Icc 1 15,
      golomb3 a b c = true ∧ energy3 6 a b c ≤ C ∧ rmin 3 6 C = ((a + b + c : ℕ) : ℤ) := by
  decide +kernel

end Ogr
