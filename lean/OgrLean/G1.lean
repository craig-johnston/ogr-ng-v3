import OgrLean.Basic

/-!
# G1, the central pair test: the pair it looks for exists in every canonical ruler (formal model)

The final profile (`docs/SPEC.md`, section 8) rejects a node at depth `d* = q - 2` when the next two marks cannot exist.  This file proves the mathematical
statement behind that test, in the model of `Basic.lean`: for every Golomb ruler `m` with `M ≥ 3` gaps whose length is at most the ceiling `T` and which satisfies the canonical
condition `m p + m q ≤ T - 1`, the offsets `u < v` of its marks `d*+1` and `d*+2` from `P = m d*`

* are free landings: no distance they create to an earlier mark (or to `P`) is a difference already used by the prefix `m 0 … m d*`;
* have a new distance `v - u` between them: not a used difference, not `u`, not `u + a` for an earlier mark's offset `a`;
* obey the canonical bound: `v ≤ T - 2P - 1` for even `M`, `u + v ≤ T - 2P - 1` for odd `M`.

So a state with no such pair on the way to a ruler within the ceiling cannot be completed: G1's rejection loses no solution.  What is **not** proved here: that the bit-parallel code
(`g1_partners`, `g1_pair_reject` in `src/spec/rules.h`) computes this predicate on 64-bit words; that is covered by the tests of `ogr_verify rules` and `tests/engine/rule_tests`
(see `docs/PROOFS.md`).
-/

namespace Ogr

/-- Differences already used by the prefix `m 0 … m d`. -/
def usedDiffs (m : ℕ → ℕ) (d : ℕ) : Set ℕ := {x | ∃ a b, a < b ∧ b ≤ d ∧ m b - m a = x}

/-- Offsets from `P = m d` back to the marks `m 0 … m d` (`0` for `P` itself): `{0} ∪ LIST`. -/
def backOffsets (m : ℕ → ℕ) (d : ℕ) : Set ℕ := {a | ∃ i ≤ d, a = m d - m i}

/-- The pair of next marks, at offsets `u < v` from `P = m d`, as G1 looks for it. -/
structure G1Pair (m : ℕ → ℕ) (d u v : ℕ) : Prop where
  pos : 0 < u
  lt : u < v
  freeU : ∀ a ∈ backOffsets m d, u + a ∉ usedDiffs m d
  freeV : ∀ a ∈ backOffsets m d, v + a ∉ usedDiffs m d
  wNew : v - u ∉ usedDiffs m d
  wNe : ∀ a ∈ backOffsets m d, v - u ≠ u + a

/-- `midseg = 2 - M mod 2`, `p = (M - midseg)/2`, `q = p + midseg`, `d* = q - 2`. -/
def midseg (M : ℕ) : ℕ := 2 - M % 2
def pIdx (M : ℕ) : ℕ := (M - midseg M) / 2
def qIdx (M : ℕ) : ℕ := pIdx M + midseg M
def dstar (M : ℕ) : ℕ := qIdx M - 2

/-- The next two marks after `m d` form a `G1Pair`. -/
theorem g1Pair_of_golomb {M : ℕ} {m : ℕ → ℕ} (h : GolombRuler M m) {d : ℕ} (hd : d + 2 ≤ M) :
    G1Pair m d (m (d + 1) - m d) (m (d + 2) - m d) := by
  have mono := h.ruler.mono
  have g := h.golomb
  have h1 : m d < m (d + 1) := mono d (d + 1) (by omega) (by omega)
  have h2 : m (d + 1) < m (d + 2) := mono (d + 1) (d + 2) (by omega) hd
  -- a difference `m b - m a` with `a < b` is determined by the pair; used to rule out equalities
  have key : ∀ a b c e, a < b → b ≤ M → c < e → e ≤ M → m b - m a = m e - m c → b = e := by
    intro a b c e hab hb hce he hh
    exact (g a b c e hab hb hce he hh).2
  refine ⟨by omega, by omega, ?_, ?_, ?_, ?_⟩
  · rintro a ⟨i, hi, rfl⟩ ⟨a', b, hab, hb, hh⟩
    have hmi : m i ≤ m d := h.ruler.le_of_le hi (by omega)
    have := key i (d + 1) a' b (by omega) (by omega) hab (by omega) (by omega)
    omega
  · rintro a ⟨i, hi, rfl⟩ ⟨a', b, hab, hb, hh⟩
    have hmi : m i ≤ m d := h.ruler.le_of_le hi (by omega)
    have := key i (d + 2) a' b (by omega) hd hab (by omega) (by omega)
    omega
  · rintro ⟨a', b, hab, hb, hh⟩
    have := key (d + 1) (d + 2) a' b (by omega) hd hab (by omega) (by omega)
    omega
  · rintro a ⟨i, hi, rfl⟩ hh
    have hmi : m i ≤ m d := h.ruler.le_of_le hi (by omega)
    have := key (d + 1) (d + 2) i (d + 1) (by omega) hd (by omega) (by omega) (by omega)
    omega

/-- Canonical bound of the pair, with `T` any ceiling at least the length: `v ≤ T - 2P - 1` for even `M`, `u + v ≤ T - 2P - 1` for odd `M`. -/
theorem g1_bound {M : ℕ} {m : ℕ → ℕ} (h : GolombRuler M m) (hM : 3 ≤ M) {T : ℕ} (hT : m M ≤ T)
    (hcanon : m (pIdx M) + m (qIdx M) + 1 ≤ m M) :
    (M % 2 = 0 → (m (dstar M + 2) - m (dstar M)) + 2 * m (dstar M) + 1 ≤ T) ∧
    (M % 2 = 1 → (m (dstar M + 1) - m (dstar M)) + (m (dstar M + 2) - m (dstar M)) + 2 * m (dstar M) + 1 ≤ T) := by
  have mono := h.ruler.mono
  have le := fun {i j : ℕ} (hij : i ≤ j) (hj : j ≤ M) => h.ruler.le_of_le hij hj
  constructor
  · intro he
    have hm : midseg M = 2 := by simp [midseg, he]
    have hp : pIdx M = (M - 2) / 2 := by simp [pIdx, hm]
    have hq : qIdx M = pIdx M + 2 := by simp [qIdx, hm]
    have hd : dstar M = pIdx M := by simp [dstar, hq]
    have hp2 : pIdx M + 2 ≤ M := by omega
    have e2 : dstar M + 2 = qIdx M := by omega
    have hle : m (pIdx M) ≤ m (qIdx M) := le (by omega) (by omega)
    rw [e2, hd]
    omega
  · intro ho
    have hm : midseg M = 1 := by simp [midseg, ho]
    have hp : pIdx M = (M - 1) / 2 := by simp [pIdx, hm]
    have hq : qIdx M = pIdx M + 1 := by simp [qIdx, hm]
    have hd : dstar M + 1 = pIdx M := by simp [dstar, hq]; omega
    have hd2 : dstar M + 2 = qIdx M := by rw [hq]; omega
    have h0 : m (dstar M) ≤ m (dstar M + 1) := le (by omega) (by omega)
    have h1 : m (dstar M + 1) ≤ m (dstar M + 2) := le (by omega) (by omega)
    have h3 : m (dstar M) ≤ m (dstar M + 2) := le (by omega) (by omega)
    rw [hd] at h0 h1 ⊢
    rw [hd2] at h1 h3 ⊢
    omega

/-- **G1 soundness (mathematical core).**  A Golomb ruler of `M ≥ 3` gaps and length at most `T` that satisfies the canonical condition has, at depth `d* = q - 2`, a pair of next marks
at offsets `u < v` from `P = m d*` that is a `G1Pair` and obeys the canonical bound for the parity of `M`. -/
theorem g1_pair_exists {M : ℕ} {m : ℕ → ℕ} (h : GolombRuler M m) (hM : 3 ≤ M) {T : ℕ} (hT : m M ≤ T)
    (hcanon : m (pIdx M) + m (qIdx M) + 1 ≤ m M) :
    ∃ u v, G1Pair m (dstar M) u v ∧
      (M % 2 = 0 → v + 2 * m (dstar M) + 1 ≤ T) ∧
      (M % 2 = 1 → u + v + 2 * m (dstar M) + 1 ≤ T) := by
  have hd : dstar M + 2 ≤ M := by
    have : qIdx M ≤ M := by
      unfold qIdx pIdx midseg
      omega
    unfold dstar
    omega
  obtain ⟨b1, b2⟩ := g1_bound h hM hT hcanon
  exact ⟨_, _, g1Pair_of_golomb h hd, b1, b2⟩

end Ogr
