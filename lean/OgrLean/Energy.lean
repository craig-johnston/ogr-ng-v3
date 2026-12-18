import Mathlib
import OgrLean.Basic
import OgrLean.Sharpness

/-!
# T2. The window-energy identity

Technical note: eq. `eq:et_identity`: double counting of window starts.

For a finite set `Y ⊆ ℤ` and window width `W`,
`∑_t C(c_t, 2) = ∑_{a<b ∈ Y} max(0, W - (b - a))` where `c_t = |Y ∩ [t, t+W-1]|`.
-/

namespace Ogr

open Finset

/-- Window energy `F_W(Y) = ∑_{a<b in Y} max(0, W - (b - a))` of a finite set of integers. -/
def windowEnergy (W : ℕ) (Y : Finset ℤ) : ℕ :=
  ∑ p ∈ (Y ×ˢ Y).filter (fun p => p.1 < p.2), ((W : ℤ) - (p.2 - p.1)).toNat

/-- `c_t = |Y ∩ [t, t + W - 1]|`. -/
def windowCount (W : ℕ) (Y : Finset ℤ) (t : ℤ) : ℕ :=
  (Y.filter (fun a => t ≤ a ∧ a ≤ t + W - 1)).card

theorem choose_window (Y : Finset ℤ) (W : ℕ) (t : ℤ) :
    (windowCount W Y t).choose 2 =
      ∑ p ∈ (Y ×ˢ Y).filter (fun p => p.1 < p.2), (if t ≤ p.1 ∧ p.2 ≤ t + W - 1 then 1 else 0) := by
  rw [windowCount, ← card_product_filter_lt, sum_boole, filter_filter, Nat.cast_id]
  congr 1
  ext ⟨a, b⟩
  simp only [mem_filter, mem_product]
  constructor
  · rintro ⟨⟨⟨ha, ⟨h1, h2⟩⟩, ⟨hb, ⟨h3, h4⟩⟩⟩, hab⟩
    exact ⟨⟨ha, hb⟩, hab, h1, h4⟩
  · rintro ⟨⟨ha, hb⟩, hab, h1, h4⟩
    exact ⟨⟨⟨ha, h1, by omega⟩, ⟨hb, by omega, h4⟩⟩, hab⟩

/-- **T2. Window-energy identity.**  For a finite set `Y` of integers and any window width `W`
(the paper assumes `W ≥ 2`; the identity needs no such assumption), and any integer range
`[lo, hi]` of window starts containing all `t` with `Y ∩ [t,t+W-1] ≠ ∅`
(e.g. `[-W+1, R]` for `Y ⊆ [0,R]`):
`∑_{t=lo}^{hi} C(c_t, 2) = ∑_{a<b ∈ Y} max(0, W - (b - a))`.
Technical note: eq. `eq:et_identity`.  STATUS: PROVED. -/
theorem windowEnergy_identity (Y : Finset ℤ) (W : ℕ) (lo hi : ℤ)
    (hlo : ∀ y ∈ Y, lo ≤ y - W + 1) (hhi : ∀ y ∈ Y, y ≤ hi) :
    ∑ t ∈ Icc lo hi, (windowCount W Y t).choose 2 = windowEnergy W Y := by
  simp_rw [choose_window]
  rw [sum_comm, windowEnergy]
  apply sum_congr rfl
  rintro ⟨a, b⟩ hp
  simp only [mem_filter, mem_product] at hp
  obtain ⟨⟨ha, hb⟩, hab⟩ := hp
  rw [sum_boole, Nat.cast_id]
  have h1 := hlo b hb
  have h2 := hhi a ha
  have : (Icc lo hi).filter (fun t => t ≤ a ∧ b ≤ t + W - 1) = Icc (b - W + 1) a := by
    ext t; simp only [mem_filter, mem_Icc]; omega
  rw [this, Int.card_Icc]
  congr 1; omega

/-! ### Bridge: sequence energy = set energy of the marks -/

/-- The marks of a sequence ruler as a set of integers. -/
def marksZ (M : ℕ) (y : ℕ → ℕ) : Finset ℤ := (range (M + 1)).image (fun i => (y i : ℤ))

/-- **Bridge.**  The window energy of a ruler as used in T1 (`rulerEnergy`, a double sum over index
pairs) equals the set-level `windowEnergy` of its marks used in T2.  STATUS: PROVED. -/
theorem rulerEnergy_eq_windowEnergy {M : ℕ} {y : ℕ → ℕ} (hy : IsRuler M y) (W : ℕ) :
    rulerEnergy W M y = windowEnergy W (marksZ M y) := by
  have hinj : Set.InjOn (fun i => (y i : ℤ)) (range (M + 1) : Set ℕ) := by
    intro i hi j hj e
    simp only [coe_range, Set.mem_Iio] at hi hj
    simp only at e; exact hy.injOn (by omega) (by omega) (by exact_mod_cast e)
  have himg : (marksZ M y ×ˢ marksZ M y).filter (fun p => p.1 < p.2) =
      ((range (M + 1) ×ˢ range (M + 1)).filter (fun q => q.1 < q.2)).image
        (fun q => ((y q.1 : ℤ), (y q.2 : ℤ))) := by
    ext ⟨u, v⟩
    simp only [marksZ, mem_filter, mem_product, mem_image, Prod.mk.injEq, mem_range, Prod.exists]
    constructor
    · rintro ⟨⟨⟨i, hi, rfl⟩, ⟨j, hj, rfl⟩⟩, huv⟩
      have : i < j := by
        by_contra hn
        have := hy.le_of_le (not_lt.1 hn) (by omega)
        omega
      exact ⟨i, j, ⟨⟨hi, hj⟩, this⟩, rfl, rfl⟩
    · rintro ⟨i, j, ⟨⟨hi, hj⟩, hij⟩, rfl, rfl⟩
      exact ⟨⟨⟨i, hi, rfl⟩, ⟨j, hj, rfl⟩⟩, by exact_mod_cast hy.mono i j hij (by omega)⟩
  rw [windowEnergy, himg, sum_image]
  · rw [rulerEnergy, sum_filter, sum_product_right]
    apply sum_congr rfl
    intro b hb
    rw [← sum_filter]
    have : (range (M + 1)).filter (fun a => a < b) = range b := by
      ext a; simp only [mem_filter, mem_range] at *; omega
    rw [this]
    apply sum_congr rfl
    intro a ha
    simp only [mem_range] at ha hb; dsimp only
    have := hy.mono a b ha (by omega)
    omega
  · rintro ⟨a, b⟩ hq ⟨c, d⟩ hq' e
    simp only [mem_coe, mem_filter, mem_product, mem_range, Prod.mk.injEq] at hq hq' e
    have h1 : (y a : ℤ) = y c := e.1
    have h2 : (y b : ℤ) = y d := e.2
    have := hinj (by simpa using hq.1.1) (by simpa using hq'.1.1) h1
    have := hinj (by simpa using hq.1.2) (by simpa using hq'.1.2) h2
    simp_all

end Ogr
