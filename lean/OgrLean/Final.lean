import Mathlib
import OgrLean.Search
import OgrLean.Wt

/-!
# T5(g) + T6: adding the WT rule to the composed limit

`Search.lean` composes rules (a)-(f).  Here the WT rule (g) is added (relative to `H_wt` in
addition to `H_minlen`): the first-mark limit `limWt` and the feasibility prune `pruneWt`.
-/

namespace Ogr

open Finset

section wt
variable (M T : ℕ) (wt : ℕ → ℕ → ℕ → ℕ) (W : ℕ)

/-- `hk` of a node. -/
noncomputable def nodeHk (T : ℕ) (l : List ℕ) : ℕ := hkTop (nodeNc l) (T - lastMark l)

/-- WT first-mark limit: `eff_max - wt W (k-1) (capC raw cnt C(k,2))` (`k = M - n`). -/
noncomputable def limWt (l : List ℕ) : ℕ :=
  effMax T l - wt W (M - l.length)
    (capC (fRaw W (nodeHk T l) (nodeNd l)) (fCnt W (nodeHk T l) (nodeNd l))
      ((M - (l.length - 1)).choose 2))

/-- WT feasibility prune: the limit is replaced by `0` if `wt W k (capC raw cnt Pmax) > hk`. -/
noncomputable def pruneWt (lim : List ℕ → ℕ) (l : List ℕ) : ℕ :=
  if nodeHk T l <
      wt W (M - (l.length - 1))
        (capC (fRaw W (nodeHk T l) (nodeNd l)) (fCnt W (nodeHk T l) (nodeNd l))
          ((M - (l.length - 1)).choose 2 +
            min (M - (l.length - 1)) (zCount W (nodeHk T l) (nodeNc l))))
  then 0 else lim l

variable {M T wt W}

theorem admissible_wt {p q : ℕ} (hwt : H_wt wt) : Admissible M T p q (limWt M T wt W) := by
  intro x n hx hT hc hn
  have := wt_limit hwt hx hn hT W
  have hmo := hx.ruler.le_of_le (i := n + 1) (j := M) (by omega) le_rfl
  simp only [limWt, pre_length, nodeHk, nodeNd_pre, nodeNc_pre, pre_lastMark, effMax_pre,
    Nat.add_sub_cancel]
  rw [show M - (n + 1) = M - n - 1 by omega]
  omega

theorem admissible_pruneWt {p q : ℕ} {lim : List ℕ → ℕ} (hwt : H_wt wt)
    (h : Admissible M T p q lim) : Admissible M T p q (pruneWt M T wt W lim) := by
  intro x n hx hT hc hn
  have h1 := h x n hx hT hc hn
  have h2 := wt_feasible hwt hx hn hT W
  simp only [pruneWt, pre_length, nodeHk, nodeNd_pre, nodeNc_pre, pre_lastMark,
    Nat.add_sub_cancel]
  rw [if_neg (by omega)]
  exact h1

variable (p q : ℕ) (ml : ℕ → Set ℕ → ℕ)

/-- Complete composed limit: rules (a)-(f) and the WT rule (g). -/
noncomputable def ruleLimitWt : List ℕ → ℕ :=
  pruneWt M T wt W (pruneLookahead (fun l => min (ruleLimitRaw M T p q ml l) (limWt M T wt W l)))

/-- **T6 (complete composition).**  Under `H_minlen` and `H_wt`, the limit that takes the minimum
of all rule limits (a)-(g), the Lookahead1 prune and the WT feasibility prune is admissible, and
the abstract search with it visits every canonical Golomb ruler of length `≤ T`.
STATUS: PROVED-RELATIVE-TO `H_minlen`, `H_wt`. -/
theorem search_complete_ruleLimitWt (hml : H_minlen ml) (hwt : H_wt wt) {p q : ℕ} (hp : 1 ≤ p)
    (hpq : p ≤ q) (hM : p + q = M) {x : ℕ → ℕ} (hx : GolombRuler M x) (hxT : x M ≤ T)
    (hc : Canonical M p q x) :
    Visited M T (ruleLimitWt (M := M) (T := T) (wt := wt) (W := W) p q ml) (pre x M) := by
  have hmin : Admissible M T p q
      (fun l => min (ruleLimitRaw M T p q ml l) (limWt M T wt W l)) :=
    admissible_min (ruleLimitRaw_admissible hml hp hpq hM) (admissible_wt hwt)
  have hall : Admissible M T p q (ruleLimitWt (M := M) (T := T) (wt := wt) (W := W) p q ml) :=
    admissible_pruneWt hwt (admissible_prune hmin)
  exact search_complete hall hx hxT hc M le_rfl

end wt

end Ogr
