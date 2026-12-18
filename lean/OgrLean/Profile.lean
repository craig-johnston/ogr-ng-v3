import OgrLean.G1
import OgrLean.Late

/-!
# The final profile in the abstract search: rules (a)-(d), the late price rule and G1 together

`search_complete_profile`: with the per-node limit

    min (ruleLimit …) (lateLimit …) (g1Limit …)

(`ruleLimit` = rules (a) to (d) of `Search.lean`, `lateLimit` = the late price rule of `Late.lean` for any valid bank, `g1Limit` = rejection of the node at depth `d*` by any
predicate that only rejects states without the G1 pair), the depth-first search visits every canonical Golomb ruler of length at most the ceiling.

Premises that remain: `H_minlen` (the tables, assumptions A1 and A5); that the bank rows handed to `lateLimit` are valid cuts (checked by the loader, not here); that the G1 predicate
implemented on 64-bit words rejects only states without the pair (`rej`; tested, `docs/PROOFS.md`).  Not in the model: the bitmaps, the engines, node counting.
-/

namespace Ogr

open scoped Classical

/-- The G1 pair for a node given as the list `l` of its marks (`P = lastMark l`). -/
def G1PairL (M T : ℕ) (l : List ℕ) (u v : ℕ) : Prop :=
  0 < u ∧ u < v ∧
  (∀ a ∈ {a | ∃ c ∈ l, c ≤ lastMark l ∧ a = lastMark l - c}, u + a ∉ distSet l.toFinset) ∧
  (∀ a ∈ {a | ∃ c ∈ l, c ≤ lastMark l ∧ a = lastMark l - c}, v + a ∉ distSet l.toFinset) ∧
  v - u ∉ distSet l.toFinset ∧
  (∀ a ∈ {a | ∃ c ∈ l, c ≤ lastMark l ∧ a = lastMark l - c}, v - u ≠ u + a) ∧
  ((M % 2 = 0 → v + 2 * lastMark l + 1 ≤ T) ∧ (M % 2 = 1 → u + v + 2 * lastMark l + 1 ≤ T))

/-- G1: at the node of depth `d*` the predicate `rej` may reject (limit 0); everywhere else the limit is `T`. -/
noncomputable def g1Limit (M T : ℕ) (rej : List ℕ → Prop) (l : List ℕ) : ℕ :=
  if l.length - 1 = dstar M ∧ rej l then 0 else T

theorem g1Pair_toL {M T : ℕ} {x : ℕ → ℕ} {d u v : ℕ} (h : G1Pair x d u v)
    (hb : (M % 2 = 0 → v + 2 * x d + 1 ≤ T) ∧ (M % 2 = 1 → u + v + 2 * x d + 1 ≤ T)) (hmono : IsRuler M x) (hd : d ≤ M) :
    G1PairL M T (pre x d) u v := by
  have hB : {a | ∃ c ∈ pre x d, c ≤ lastMark (pre x d) ∧ a = lastMark (pre x d) - c} = backOffsets x d := by
    ext a
    simp only [Set.mem_ofPred_eq, mem_pre, pre_lastMark, backOffsets]
    constructor
    · rintro ⟨c, ⟨i, hi, rfl⟩, _, rfl⟩; exact ⟨i, hi, rfl⟩
    · rintro ⟨i, hi, rfl⟩
      exact ⟨x i, ⟨i, hi, rfl⟩, hmono.le_of_le hi hd, rfl⟩
  have hD : distSet (pre x d).toFinset ⊆ usedDiffs x d := by
    rw [pre_toFinset]
    rintro δ ⟨a, ha, b, hb', hab, rfl⟩
    obtain ⟨i, hi, rfl⟩ := mem_marks.1 ha
    obtain ⟨j, hj, rfl⟩ := mem_marks.1 hb'
    have hij : i < j := by
      by_contra hcon
      have := hmono.le_of_le (show j ≤ i by omega) (by omega)
      omega
    exact ⟨i, j, hij, hj, rfl⟩
  refine ⟨h.pos, h.lt, ?_, ?_, ?_, ?_, ?_⟩
  · rw [hB]; intro a ha hm; exact h.freeU a ha (hD hm)
  · rw [hB]; intro a ha hm; exact h.freeV a ha (hD hm)
  · intro hm; exact h.wNew (hD hm)
  · rw [hB]; exact h.wNe
  · simpa [pre_lastMark] using hb

theorem admissible_g1 {M T p q : ℕ} (hM3 : 3 ≤ M) (hp : p = pIdx M) (hq : q = qIdx M) (rej : List ℕ → Prop)
    (hrej : ∀ l, l.length - 1 = dstar M → rej l → ¬ ∃ u v, G1PairL M T l u v) :
    Admissible M T p q (g1Limit M T rej) := by
  intro x n hx hxT hc hn
  unfold g1Limit
  by_cases hcond : (pre x n).length - 1 = dstar M ∧ rej (pre x n)
  · exfalso
    have hlen : (pre x n).length - 1 = n := by rw [pre_length]; rfl
    have hnd : n = dstar M := by rw [← hlen]; exact hcond.1
    subst hp hq
    obtain ⟨u, v, hpair, hb1, hb2⟩ := g1_pair_exists hx hM3 hxT hc
    have hdM : dstar M ≤ M := by
      unfold dstar qIdx pIdx midseg; omega
    have := g1Pair_toL (M := M) (T := T) hpair ⟨hb1, hb2⟩ hx.ruler hdM
    rw [← hnd] at this
    exact hrej (pre x n) hcond.1 hcond.2 ⟨u, v, this⟩
  · simp only [hcond, ite_false]
    have := hx.ruler.le_of_le (show n + 1 ≤ M by omega) le_rfl
    omega

/-- The bound `H l = T − P`. -/
theorem hH_trivial {M T : ℕ} : ∀ (x : ℕ → ℕ) (n : ℕ), GolombRuler M x → x M ≤ T → n < M →
    x M ≤ x n + (fun l => T - lastMark l) (pre x n) := by
  intro x n hx hxT hn
  simp only [pre_lastMark]
  have := hx.ruler.le_of_le (show n ≤ M by omega) le_rfl
  omega

/-- The bound `H l = hk` of rule (d) (largest zero slot of COMP). -/
theorem hH_hk {M T : ℕ} : ∀ (x : ℕ → ℕ) (n : ℕ), GolombRuler M x → x M ≤ T → n < M →
    x M ≤ x n + (fun l => hkTop (nodeNc l) (T - lastMark l)) (pre x n) := by
  intro x n hx hxT hn
  simp only [nodeNc_pre, pre_lastMark]
  exact hk_bound hx hn hxT

/-- **The final profile is complete (abstract search).** -/
theorem search_complete_profile {M T : ℕ} {ml : ℕ → Set ℕ → ℕ} (hml : H_minlen ml) (hM3 : 3 ≤ M) (hT : T ≤ 768)
    (rowOf : ℕ → Row) (hvalid : ∀ n, 1 ≤ n → n < M → ∀ i, ValidCut n M ((rowOf n).cuts i))
    (H : List ℕ → ℕ) (hH : ∀ (x : ℕ → ℕ) (n : ℕ), GolombRuler M x → x M ≤ T → n < M → x M ≤ x n + H (pre x n))
    (rej : List ℕ → Prop) (hrej : ∀ l, l.length - 1 = dstar M → rej l → ¬ ∃ u v, G1PairL M T l u v)
    {x : ℕ → ℕ} (hx : GolombRuler M x) (hxT : x M ≤ T) (hc : Canonical M (pIdx M) (qIdx M) x) :
    Visited M T (fun l => min (min (ruleLimit M T (pIdx M) (qIdx M) ml l) (lateLimit M T rowOf H l)) (g1Limit M T rej l)) (pre x M) := by
  have hp : 1 ≤ pIdx M := by simp only [pIdx, midseg]; omega
  have hpq : pIdx M ≤ qIdx M := by simp only [qIdx]; omega
  have hsum : pIdx M + qIdx M = M := by simp only [pIdx, qIdx, midseg]; omega
  have h1 := ruleLimit_admissible (T := T) hml hp hpq hsum
  have h2 := admissible_late (p := pIdx M) (q := qIdx M) hT rowOf hvalid H hH
  have h3 := admissible_g1 (T := T) (p := pIdx M) (q := qIdx M) hM3 rfl rfl rej hrej
  exact search_complete (admissible_min (admissible_min h1 h2) h3) hx hxT hc M le_rfl

end Ogr
