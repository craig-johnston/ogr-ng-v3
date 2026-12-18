import Mathlib.Data.Finset.Card

/-!
# Verbatim copy of the Leaps-in-Bounds registry Golomb statements

Source: `LeapsInBounds/Statements/Golomb.lean` of
<https://github.com/colpg/proving-ground-registry-bounds> (master, 2026-12-04, commit
`816e7b967e5f08a7edf35bfa16b75c64d22adc1c`), itself copied unchanged from
<https://github.com/daniel-munro/leaps-in-bounds> (Copyright (c) 2025 Daniel Munro, MIT licence;
the registry repo is Apache-2.0).  Only the Lean 4 `module`/`public` wrappers were removed so that
the file can be compiled as an ordinary module; the three definitions are character-identical.
-/

namespace LeapsInBounds.Golomb

/-- The marks `s` form a Golomb ruler: no two pairs of marks are the same
distance apart. -/
def IsGolomb (s : Finset ℕ) : Prop :=
  ∀ a ∈ s, ∀ b ∈ s, ∀ c ∈ s, ∀ d ∈ s, a < b → c < d → b - a = d - c → a = c ∧ b = d

/-- `G(n) ≥ L`: every Golomb ruler with `n` marks has two marks at least `L`
apart. -/
def LowerBound (n L : ℕ) : Prop :=
  ∀ s : Finset ℕ, s.card = n → IsGolomb s → ∃ a ∈ s, ∃ b ∈ s, L ≤ b - a

/-- `G(n) ≤ L`: some Golomb ruler with `n` marks has its marks in `0, …, L`. -/
def UpperBound (n L : ℕ) : Prop :=
  ∃ s : Finset ℕ, s.card = n ∧ IsGolomb s ∧ ∀ a ∈ s, a ≤ L

end LeapsInBounds.Golomb
