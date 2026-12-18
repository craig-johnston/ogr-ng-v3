import Mathlib
import OgrLean.Basic
import OgrLean.Reflection
import OgrLean.Collision
import OgrLean.Rules

/-!
# T6. Capstone: the abstract depth-first search visits every canonical ruler

Abstract search: a depth-first search places marks left to right.  A node is the list
`l` of marks placed so far (starting from `[0]`); the child `l ++ [y]` is generated iff `y` is
larger than every placed mark, `y ≤ T` (the ceiling), `y ≤ lim l` (the per-node limit) and the
marks stay a Golomb ruler (registry predicate `LeapsInBounds.Golomb.IsGolomb`).

`Admissible lim` says: for every canonical Golomb ruler of length `≤ T` extending the node, the
next mark is `≤ lim l`.  `search_complete` shows admissibility gives completeness, including for
rulers strictly shorter than the ceiling.  `ruleLimit` is the explicit composition of the
rule-derived limits of `Rules.lean` (the `min` of admissible limits is admissible), plus the
Lookahead1 prune.
-/

namespace Ogr

open Finset

/-- The prefix list `[x 0, …, x n]`. -/
def pre (x : ℕ → ℕ) (n : ℕ) : List ℕ := (List.range (n + 1)).map x

theorem pre_succ (x : ℕ → ℕ) (n : ℕ) : pre x (n + 1) = pre x n ++ [x (n + 1)] := by
  simp [pre, List.range_succ]

theorem pre_length (x : ℕ → ℕ) (n : ℕ) : (pre x n).length = n + 1 := by simp [pre]

theorem pre_toFinset (x : ℕ → ℕ) (n : ℕ) : (pre x n).toFinset = marks n x := by
  ext a; simp [pre, marks]

theorem mem_pre {x : ℕ → ℕ} {n a : ℕ} : a ∈ pre x n ↔ ∃ i ≤ n, x i = a := by
  simp [pre, Nat.lt_succ_iff]

/-- Last placed mark `P` of a node. -/
def lastMark (l : List ℕ) : ℕ := l.getLastD 0

theorem pre_lastMark (x : ℕ → ℕ) (n : ℕ) : lastMark (pre x n) = x n := by
  cases n with
  | zero => simp [lastMark, pre]
  | succ n => simp [lastMark, pre_succ]

theorem pre_getD (x : ℕ → ℕ) {n i : ℕ} (hi : i ≤ n) : (pre x n).getD i 0 = x i := by
  simp [pre, List.getD_eq_getElem?_getD, Nat.lt_succ_of_le hi]

/-- Search tree nodes visited by the abstract DFS with per-node limit `lim` and ceiling `T`
(rulers with at most `M` gaps). -/
inductive Visited (M T : ℕ) (lim : List ℕ → ℕ) : List ℕ → Prop
  | root : Visited M T lim [0]
  | step {l : List ℕ} {y : ℕ} : Visited M T lim l → l.length ≤ M → (∀ a ∈ l, a < y) → y ≤ T →
      y ≤ lim l → LeapsInBounds.Golomb.IsGolomb (insert y l.toFinset) →
      Visited M T lim (l ++ [y])

/-- **Admissibility** of a per-node limit: for every canonical Golomb ruler `x` of length at most
the ceiling `T` that extends the node `pre x n`, the next mark `x (n+1)` is at most the limit. -/
def Admissible (M T p q : ℕ) (lim : List ℕ → ℕ) : Prop :=
  ∀ (x : ℕ → ℕ) (n : ℕ), GolombRuler M x → x M ≤ T → Canonical M p q x → n < M →
    x (n + 1) ≤ lim (pre x n)

theorem GolombRuler.isGolomb_marks (h : GolombRuler M x) {n : ℕ} (hn : n ≤ M) :
    LeapsInBounds.Golomb.IsGolomb (marks n x) :=
  (isGolombSeq_iff_registry (h.restrict hn).ruler).1 (h.restrict hn).golomb

/-- **T6 (capstone).**  If `lim` is admissible then every canonical Golomb ruler of length at most
`T` (in particular also those strictly shorter than `T`) is visited: all prefixes `pre x n`,
`n ≤ M`, are nodes, and `pre x M` is the leaf.  STATUS: PROVED. -/
theorem search_complete {M T p q : ℕ} {lim : List ℕ → ℕ} (hlim : Admissible M T p q lim)
    {x : ℕ → ℕ} (hx : GolombRuler M x) (hxT : x M ≤ T) (hc : Canonical M p q x) :
    ∀ n ≤ M, Visited M T lim (pre x n) := by
  intro n
  induction n with
  | zero => intro _; simpa [pre, hx.ruler.zero] using Visited.root
  | succ n ih =>
    intro hn
    rw [pre_succ]
    refine Visited.step (ih (by omega)) (by rw [pre_length]; omega) ?_ ?_ (hlim x n hx hxT hc (by omega))
      ?_
    · intro a ha
      obtain ⟨i, hi, rfl⟩ := mem_pre.1 ha
      exact hx.ruler.mono i (n + 1) (by omega) hn
    · exact (hx.ruler.le_top hn).trans hxT |>.trans' le_rfl
    · rw [pre_toFinset]
      have : insert (x (n + 1)) (marks n x) = marks (n + 1) x := by
        ext a; simp only [mem_insert, mem_marks]
        constructor
        · rintro (rfl | ⟨i, hi, rfl⟩)
          · exact ⟨n + 1, le_rfl, rfl⟩
          · exact ⟨i, by omega, rfl⟩
        · rintro ⟨i, hi, rfl⟩
          rcases Nat.lt_or_ge i (n + 1) with h | h
          · exact Or.inr ⟨i, by omega, rfl⟩
          · exact Or.inl (by rw [show i = n + 1 by omega])
      rw [this]
      exact hx.isGolomb_marks hn

/-- Min of admissible limits is admissible.  STATUS: PROVED. -/
theorem admissible_min {M T p q : ℕ} {l₁ l₂ : List ℕ → ℕ} (h₁ : Admissible M T p q l₁)
    (h₂ : Admissible M T p q l₂) : Admissible M T p q (fun l => min (l₁ l) (l₂ l)) :=
  fun x n hx hT hc hn => le_min (h₁ x n hx hT hc hn) (h₂ x n hx hT hc hn)

/-- Infimum of any nonempty family of admissible limits is admissible.  STATUS: PROVED. -/
theorem admissible_iInf {ι : Type*} [Nonempty ι] {M T p q : ℕ} {L : ι → List ℕ → ℕ}
    (h : ∀ i, Admissible M T p q (L i)) : Admissible M T p q (fun l => ⨅ i, L i l) :=
  fun x n hx hT hc hn => le_ciInf (fun i => h i x n hx hT hc hn)

/-- COMP of a node. -/
def nodeNc (l : List ℕ) : Set ℕ := compSet l.toFinset (lastMark l)

/-- Lookahead1 prune: replace the limit by `0` (no children) if `P + firstblank(COMP)`
exceeds it.  Admissible whenever the original limit is (`admissible_prune`). -/
noncomputable def pruneLookahead (lim : List ℕ → ℕ) (l : List ℕ) : ℕ :=
  if lastMark l + firstBlank (nodeNc l) > lim l then 0 else lim l

theorem admissible_prune {M T p q : ℕ} {lim : List ℕ → ℕ} (h : Admissible M T p q lim) :
    Admissible M T p q (pruneLookahead lim) := by
  intro x n hx hT hc hn
  have h1 := h x n hx hT hc hn
  have h2 := (lookahead1 hx hn).2
  unfold pruneLookahead nodeNc
  rw [pre_lastMark, pre_toFinset]
  rw [if_neg (by omega)]
  exact h1

/-! ### The rule-derived limits (set-level model of `compute_canonical_child_limit`) -/

section limits

variable (M T p q : ℕ) (ml : ℕ → Set ℕ → ℕ)

/-- DIST of a node. -/
def nodeNd (l : List ℕ) : Set ℕ := distSet l.toFinset

/-- Effective ceiling `P + hk` (rule (c)); at most `T`. -/
noncomputable def effMax (l : List ℕ) : ℕ := lastMark l + hkTop (nodeNc l) (T - lastMark l)

/-- Base: `x (n+1) ≤ x M ≤ T`. -/
def limBase (_l : List ℕ) : ℕ := T
/-- Outer suffix bound (`limit_at`): `T - ml(M - d, DIST)`, `d = n + 1`. -/
def limOuter (l : List ℕ) : ℕ := T - ml (M - l.length) (nodeNd l)
/-- Rule (b), rem-1 exactness (`k = 2`). -/
noncomputable def limRem1 (l : List ℕ) : ℕ :=
  if l.length + 1 = M then T - firstBlank (nodeNd l) else T
/-- Rule (c), `hk` as effective ceiling (`k = 1` case, `eff_max`). -/
noncomputable def limHk (l : List ℕ) : ℕ := effMax T l
/-- Rule (f), `trim_outer`: `eff_max - ml(k-1, DIST)`. -/
noncomputable def limTrim (l : List ℕ) : ℕ := effMax T l - ml (M - l.length) (nodeNd l)
/-- Rule (c), `k`-th zero slot. -/
noncomputable def limKth (l : List ℕ) : ℕ :=
  lastMark l + kthZero (nodeNc l) (T - lastMark l) (M - (l.length - 1))
/-- Rule (f), at-midpoint (`p < d ≤ q`, `d = n + 1`), with `eff_max` for the ceiling. -/
noncomputable def limMid (l : List ℕ) : ℕ :=
  if p < l.length ∧ l.length ≤ q then
    effMax T l - 1 - l.getD p 0 - (if l.length < q then firstBlank (nodeNd l) else 0)
  else T
/-- Rule (e), pre-midpoint contiguous bound (`d = n + 1 ≤ p`). -/
noncomputable def limPre (l : List ℕ) : ℕ :=
  if l.length ≤ p then
    (effMax T l - 1 - ml (p - l.length) (nodeNd l) - ml (q - l.length) (nodeNd l)) / 2
  else T

variable {M T p q ml}

theorem nodeNd_pre (x : ℕ → ℕ) (n : ℕ) : nodeNd (pre x n) = distSet (marks n x) := by
  simp [nodeNd, pre_toFinset]

theorem nodeNc_pre (x : ℕ → ℕ) (n : ℕ) :
    nodeNc (pre x n) = compSet (marks n x) (x n) := by
  simp [nodeNc, pre_toFinset, pre_lastMark]

theorem effMax_pre (x : ℕ → ℕ) (n : ℕ) :
    effMax T (pre x n) = x n + hkTop (compSet (marks n x) (x n)) (T - x n) := by
  simp [effMax, nodeNc_pre, pre_lastMark]

theorem admissible_base : Admissible M T p q (limBase T) := by
  intro x n hx hT hc hn
  have := hx.ruler.le_top (i := n + 1) (by omega)
  simp only [limBase]; omega

theorem admissible_outer (hml : H_minlen ml) : Admissible M T p q (limOuter M T ml) := by
  intro x n hx hT hc hn
  have := outer_limit hml hx (n := n) (d := n + 1) (U := T) (by omega) (by omega) hT
    (D := distSet (marks n x)) (subset_refl _)
  simp only [limOuter, pre_length, nodeNd_pre]; omega

theorem admissible_rem1 : Admissible M T p q (limRem1 M T) := by
  intro x n hx hT hc hn
  have hb := hx.ruler.le_top (i := n + 1) (by omega)
  simp only [limRem1, pre_length, nodeNd_pre]
  split_ifs with h
  · exact rem1_ceiling hx (n := n) (by omega) hT
  · omega

theorem admissible_hk : Admissible M T p q (limHk T) := by
  intro x n hx hT hc hn
  have := hk_bound hx hn hT
  have := hx.ruler.le_top (i := n + 1) (by omega)
  simp only [limHk, effMax_pre]; omega

theorem admissible_trim (hml : H_minlen ml) : Admissible M T p q (limTrim M T ml) := by
  intro x n hx hT hc hn
  have hk := hk_bound hx hn hT
  have := outer_limit hml hx (n := n) (d := n + 1) (U := x n + hkTop (compSet (marks n x) (x n))
    (T - x n)) (by omega) (by omega) hk (D := distSet (marks n x)) (subset_refl _)
  simp only [limTrim, pre_length, nodeNd_pre, effMax_pre]; omega

theorem admissible_kth : Admissible M T p q (limKth M T) := by
  intro x n hx hT hc hn
  have := kth_zero_bound hx hn hT
  simp only [limKth, pre_length, nodeNc_pre, pre_lastMark]
  rw [show n + 1 - 1 = n by omega]
  exact this

theorem admissible_mid (hp : 1 ≤ p) (hpq : p ≤ q) (hM : p + q = M) :
    Admissible M T p q (limMid T p q) := by
  intro x n hx hT hc hn
  have hb := hx.ruler.le_top (i := n + 1) (by omega)
  by_cases h1 : p < n + 1 ∧ n + 1 ≤ q
  · have hk := hk_bound hx hn hT
    have := at_midpoint hx (p := p) (q := q) (n := n) (U := x n + hkTop (compSet (marks n x)
      (x n)) (T - x n)) hc (by omega) (by omega) hk
    have hget := pre_getD x (n := n) (i := p) (by omega)
    simp only [limMid, pre_length]
    rw [if_pos h1, hget, nodeNd_pre, effMax_pre]
    split_ifs at this ⊢ <;> omega
  · simp only [limMid, pre_length]
    rw [if_neg h1]; omega

theorem admissible_pre (hml : H_minlen ml) (hp : 1 ≤ p) (hpq : p ≤ q) (hM : p + q = M) :
    Admissible M T p q (limPre T p q ml) := by
  intro x n hx hT hc hn
  have hb := hx.ruler.le_top (i := n + 1) (by omega)
  simp only [limPre, pre_length]
  split_ifs with h1
  · have hk := hk_bound hx hn hT
    have := pre_midpoint_floor hml hx (p := p) (q := q) (n := n) (U := x n + hkTop
      (compSet (marks n x) (x n)) (T - x n)) hc (by omega) hpq (by omega) hk
      (D := distSet (marks n x)) (subset_refl _)
    rw [nodeNd_pre, effMax_pre]
    exact this
  · omega

/-- The explicit composition: the minimum of all rule-derived limits. -/
noncomputable def ruleLimitRaw (M T p q : ℕ) (ml : ℕ → Set ℕ → ℕ) (l : List ℕ) : ℕ :=
  min (limBase T l) (min (limOuter M T ml l) (min (limRem1 M T l) (min (limHk T l)
    (min (limTrim M T ml l) (min (limKth M T l) (min (limMid T p q l)
      (limPre T p q ml l)))))))

/-- The final per-node limit: minimum of the rule limits, then the Lookahead1 prune. -/
noncomputable def ruleLimit (M T p q : ℕ) (ml : ℕ → Set ℕ → ℕ) : List ℕ → ℕ :=
  pruneLookahead (ruleLimitRaw M T p q ml)

/-- The minimum of all rule limits (a)-(f) is admissible: explicit `admissible_min` chain.
STATUS: PROVED-RELATIVE-TO `H_minlen`. -/
theorem ruleLimitRaw_admissible (hml : H_minlen ml) (hp : 1 ≤ p) (hpq : p ≤ q) (hM : p + q = M) :
    Admissible M T p q (ruleLimitRaw M T p q ml) :=
  admissible_min admissible_base (admissible_min (admissible_outer hml)
    (admissible_min admissible_rem1 (admissible_min admissible_hk (admissible_min
      (admissible_trim hml) (admissible_min admissible_kth (admissible_min
        (admissible_mid hp hpq hM) (admissible_pre hml hp hpq hM)))))))

/-- **T6 (composition).**  Each rule limit is admissible (rules (b), (c), (e), (f) and the outer
bound; `H_minlen` is used by `limOuter`, `limTrim`, `limPre`), hence so is their `min`, and so is
the Lookahead1-pruned limit.  STATUS: PROVED-RELATIVE-TO `H_minlen`. -/
theorem ruleLimit_admissible (hml : H_minlen ml) (hp : 1 ≤ p) (hpq : p ≤ q) (hM : p + q = M) :
    Admissible M T p q (ruleLimit M T p q ml) :=
  admissible_prune (ruleLimitRaw_admissible hml hp hpq hM)

/-- **T6 (headline).**  Under `H_minlen`, the search with the rule-derived limit `ruleLimit`
visits every canonical Golomb ruler of length `≤ T` (including rulers strictly shorter than the
ceiling).  STATUS: PROVED-RELATIVE-TO `H_minlen`. -/
theorem search_complete_ruleLimit (hml : H_minlen ml) (hp : 1 ≤ p) (hpq : p ≤ q) (hM : p + q = M)
    {x : ℕ → ℕ} (hx : GolombRuler M x) (hxT : x M ≤ T) (hc : Canonical M p q x) :
    Visited M T (ruleLimit M T p q ml) (pre x M) :=
  search_complete (ruleLimit_admissible hml hp hpq hM) hx hxT hc M le_rfl

/-- **T3 + T6.**  Every Golomb ruler of length `≤ T` is found by the canonical search up to
reflection: either the ruler or its mirror image is visited.  STATUS: PROVED-RELATIVE-TO
`H_minlen`. -/
theorem search_complete_up_to_reflection (hml : H_minlen ml) (hp : 1 ≤ p) (hpq : p ≤ q)
    (hM : p + q = M) {x : ℕ → ℕ} (hx : GolombRuler M x) (hxT : x M ≤ T) :
    Visited M T (ruleLimit M T p q ml) (pre x M) ∨
      Visited M T (ruleLimit M T p q ml) (pre (mirror M x) M) := by
  rcases hx.canonical_or hp hpq hM with hc | hc
  · exact Or.inl (search_complete_ruleLimit hml hp hpq hM hx hxT hc)
  · refine Or.inr (search_complete_ruleLimit hml hp hpq hM hx.mirror_golomb ?_ hc)
    rw [hx.ruler.reflect_length]; exact hxT

end limits

end Ogr
