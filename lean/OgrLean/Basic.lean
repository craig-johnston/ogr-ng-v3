import Mathlib
import AddCombi.Mathlib.Combinatorics.Additive.Sidon
import OgrLean.Registry

/-!
# Golomb rulers: definitions and bridges (formal model)

A ruler with `M` gaps (`M + 1` marks) is a function `m : ℕ → ℕ`; only the values `m 0, …, m M`
matter.  `IsRuler M m` says the marks start at `0` and are strictly increasing; `IsGolombSeq M m`
says all positive differences `m b - m a` (`a < b ≤ M`) are distinct (as index pairs).
The set of marks is `marks M m`.  Bridge lemmas connect this to

* `IsAddSidon` (add-combi, Apache-2.0, commit d66459ce),
* the Leaps-in-Bounds registry predicate `LeapsInBounds.Golomb.IsGolomb`.
-/

namespace Ogr

open Finset

/-- The finite set of marks of the sequence ruler `m` with `M` gaps. -/
def marks (M : ℕ) (m : ℕ → ℕ) : Finset ℕ := (range (M + 1)).image m

/-- Marks start at `0` and are strictly increasing on `0..M`. -/
structure IsRuler (M : ℕ) (m : ℕ → ℕ) : Prop where
  zero : m 0 = 0
  mono : ∀ i j, i < j → j ≤ M → m i < m j

/-- All positive differences `m b - m a` (`a < b ≤ M`) are distinct index-pair-wise. -/
def IsGolombSeq (M : ℕ) (m : ℕ → ℕ) : Prop :=
  ∀ a b c d, a < b → b ≤ M → c < d → d ≤ M → m b - m a = m d - m c → a = c ∧ b = d

/-- A Golomb ruler with `M` gaps: `0 = m 0 < ⋯ < m M` with distinct differences.
Its length is `m M`. -/
structure GolombRuler (M : ℕ) (m : ℕ → ℕ) : Prop where
  ruler : IsRuler M m
  golomb : IsGolombSeq M m

/-- Length (span) of a ruler. -/
abbrev length (M : ℕ) (m : ℕ → ℕ) : ℕ := m M

theorem IsRuler.le_of_le (h : IsRuler M m) {i j : ℕ} (hij : i ≤ j) (hj : j ≤ M) : m i ≤ m j := by
  rcases hij.lt_or_eq with h' | rfl
  · exact (h.mono i j h' hj).le
  · exact le_rfl

theorem IsRuler.injOn (h : IsRuler M m) {i j : ℕ} (hi : i ≤ M) (hj : j ≤ M) (e : m i = m j) :
    i = j := by
  rcases lt_trichotomy i j with h' | h' | h'
  · exact absurd e (h.mono i j h' hj).ne
  · exact h'
  · exact absurd e (h.mono j i h' hi).ne'

theorem mem_marks {M : ℕ} {m : ℕ → ℕ} {x : ℕ} : x ∈ marks M m ↔ ∃ i ≤ M, m i = x := by
  simp [marks]

theorem card_marks (h : IsRuler M m) : (marks M m).card = M + 1 := by
  rw [marks, card_image_of_injOn, card_range]
  intro i hi j hj e
  simp only [coe_range, Set.mem_Iio, Nat.lt_succ_iff] at hi hj
  exact h.injOn hi hj e

/-! ### Bridge: Golomb (distinct positive differences) ⇔ Sidon -/

/-- **Bridge (Sidon ⇔ distinct positive differences).**  The registry predicate
`IsGolomb s` (distinct positive differences) is equivalent to add-combi's `IsAddSidon`.
STATUS: PROVED. -/
theorem registry_isGolomb_iff_isAddSidon (s : Finset ℕ) :
    LeapsInBounds.Golomb.IsGolomb s ↔ IsAddSidon (s : Set ℕ) := by
  constructor
  · intro H a ha b hb c hc d hd hab
    simp only [Finset.mem_coe] at ha hb hc hd
    rcases lt_trichotomy a c with h | rfl | h
    · right
      have hdb : d < b := by omega
      have := H a ha c hc d hd b hb h hdb (by omega)
      exact ⟨this.1, this.2.symm⟩
    · left; exact ⟨rfl, by omega⟩
    · right
      have hbd : b < d := by omega
      have := H c hc a ha b hb d hd h hbd (by omega)
      exact ⟨this.2, this.1.symm⟩
  · intro H a ha b hb c hc d hd hab hcd e
    have := H (Finset.mem_coe.2 hb) (Finset.mem_coe.2 hc) (Finset.mem_coe.2 hd)
      (Finset.mem_coe.2 ha) (by omega)
    omega

/-- Our sequence-level Golomb predicate agrees with the registry's, on the set of marks. -/
theorem isGolombSeq_iff_registry (h : IsRuler M m) :
    IsGolombSeq M m ↔ LeapsInBounds.Golomb.IsGolomb (marks M m) := by
  constructor
  · intro H a ha b hb c hc d hd hab hcd e
    obtain ⟨i, hi, rfl⟩ := mem_marks.1 ha
    obtain ⟨j, hj, rfl⟩ := mem_marks.1 hb
    obtain ⟨k, hk, rfl⟩ := mem_marks.1 hc
    obtain ⟨l, hl, rfl⟩ := mem_marks.1 hd
    have hij : i < j := by
      by_contra hn; have := h.le_of_le (not_lt.1 hn) hi; omega
    have hkl : k < l := by
      by_contra hn; have := h.le_of_le (not_lt.1 hn) hk; omega
    obtain ⟨e1, e2⟩ := H i j k l hij hj hkl hl e
    subst e1; subst e2; exact ⟨rfl, rfl⟩
  · intro H a b c d hab hb hcd hd e
    have := H (m a) (mem_marks.2 ⟨a, by omega, rfl⟩) (m b) (mem_marks.2 ⟨b, hb, rfl⟩)
      (m c) (mem_marks.2 ⟨c, by omega, rfl⟩) (m d) (mem_marks.2 ⟨d, hd, rfl⟩)
      (h.mono a b hab hb) (h.mono c d hcd hd) e
    exact ⟨h.injOn (by omega) (by omega) this.1, h.injOn hb hd this.2⟩

/-- **Bridge to add-combi.**  For a strictly increasing ruler, `IsGolombSeq` iff the set of marks is
`IsAddSidon`.  STATUS: PROVED. -/
theorem isGolombSeq_iff_isAddSidon (h : IsRuler M m) :
    IsGolombSeq M m ↔ IsAddSidon (marks M m : Set ℕ) := by
  rw [isGolombSeq_iff_registry h, registry_isGolomb_iff_isAddSidon]

/-- Differences are injective on `offDiag` of a Sidon set (cf. Alexeev, `Erdos707.lean`,
`IsSidon.isSidonSubtractive'`; our own short proof for add-combi's `IsAddSidon`).
STATUS: PROVED. -/
theorem IsAddSidon.injOn_sub {α : Type*} [AddCommGroup α] {A : Set α} (hA : IsAddSidon A) :
    (A.offDiag).InjOn (fun p : α × α => p.1 - p.2) := by
  rintro ⟨a₁, a₂⟩ ⟨ha₁, ha₂, hne⟩ ⟨b₁, b₂⟩ ⟨hb₁, hb₂, -⟩ h
  simp only at h hne
  have hsum : a₁ + b₂ = b₁ + a₂ := by
    have := congrArg (fun t => t + a₂ + b₂) h
    simpa [sub_eq_add_neg, add_comm, add_left_comm, add_assoc] using this
  rcases hA ha₁ hb₂ hb₁ ha₂ hsum with ⟨e1, e2⟩ | ⟨e1, e2⟩
  · exact Prod.ext e1 e2.symm
  · exact (hne e1).elim

end Ogr
