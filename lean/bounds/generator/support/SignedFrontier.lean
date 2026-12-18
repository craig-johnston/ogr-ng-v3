import LeapsInBounds.Proofs.GolombShiftedPolymatroid.Bridge

/- A partial tree proves a necessary shape, not a lower bound. Use the
   public dual soundness theorem from the pinned checker, and carry a
   predicate on the actual gaps through the unresolved children. -/
namespace SignedFrontier
open LeapsInBounds.Proofs.GolombShiftedPolymatroid.Core

abbrev Shape := (Nat → Nat) → Prop
def Forces (n L d : Nat) (f ex : List Nat) (P : Shape) : Prop :=
  ∀ g, IsGolombGaps n g → StateHolds n g d f ex → gapSum g 0 (n - 1) < L → P g

variable {n L d : Nat} {f ex : List Nat} {P : Shape}

theorem priced (M : Nat) (poly : List (Nat × List (Nat × Nat × Nat)))
    (ok : checkDualLeaf n L M d f ex [] poly [] = true) : Forces n L d f ex P := by
  intro g hg hs h
  have nil : SubLbsValid [] := fun _ _ _ _ => Nat.zero_le _
  exact False.elim (Nat.not_le.mpr h (checkDualLeaf_sound hg hs nil ok))

theorem collision (i j k l v : Nat)
    (h : i < j ∧ j < n ∧ k < l ∧ l < n ∧ (i ≠ k ∨ j ≠ l) ∧
      fixedSpanSum f i (j-i) 0 = some v ∧ fixedSpanSum f k (l-k) 0 = some v) :
    Forces n L d f ex P := by
  intro g hg hs _
  rcases h with ⟨h1, h2, h3, h4, h5, a, b⟩
  have ha : pairVal g i j = v := fixedSpanSum_eq_gapSum hs (by omega) a
  have hb : pairVal g k l = v := fixedSpanSum_eq_gapSum hs (by omega) b
  have := hg.2 i j k l h1 h2 h3 h4 (ha.trans hb.symm)
  omega

def Clear (n d : Nat) (f : List Nat) : Bool :=
  (List.range n).all fun i => (List.range n).all fun j =>
    decide (i < j → fixedSpanSum f i (j-i) 0 ≠ some d)

private theorem raiseMin {g : Nat → Nat} (hs : StateHolds n g d f [])
    (none : ∀ i < n - 1, g i ≠ d) : StateHolds n g (d+1) f [] := by
  refine ⟨by omega, hs.2.1, ?_, hs.2.2.2⟩
  intro i hi
  have := none i hi
  rcases hs.2.2.1 i hi with ⟨hz, hv⟩ | ⟨ha, hb, hc⟩
  · exact Or.inl ⟨hz, by omega⟩
  · exact Or.inr ⟨ha, by omega, hc⟩

private theorem smallFixed {g : Nat → Nat} (hs : StateHolds n g (d+1) f []) :
    ∀ i k a, i + k ≤ n - 1 → gapSum g i k ≤ d →
      fixedSpanSum f i k a = some (a + gapSum g i k) := by
  intro i k
  induction k generalizing i with
  | zero => simp [gapSum, fixedSpanSum]
  | succ k ih =>
    intro a hi h
    rw [gapSum] at h
    rcases hs.2.2.1 i (by omega) with ⟨_, hv⟩ | ⟨hp, _, he⟩
    · omega
    · have hn : (fgGet f i == 0) = false := beq_false_of_ne (by omega)
      simp only [fixedSpanSum, hn, Bool.false_eq_true, ↓reduceIte, gapSum]
      rw [ih (i+1) (a + fgGet f i) (by omega) (by omega), he, Nat.add_assoc]

private theorem omitted {g : Nat → Nat} (hs : StateHolds n g d f [])
    (none : ∀ i < n - 1, g i ≠ d) (hclear : Clear n d f = true) :
    StateHolds n g (d+1) f [d] := by
  have h := raiseMin hs none
  refine ⟨h.1, h.2.1, h.2.2.1, ?_⟩
  intro x hx i j hi hj e
  have hxd : x = d := by simpa [memNat] using hx
  rw [hxd] at e
  have a := List.all_eq_true.mp hclear i (List.mem_range.mpr (lt_trans hi hj))
  have b := of_decide_eq_true (List.all_eq_true.mp a j (List.mem_range.mpr hj))
  unfold pairVal at e
  have c := smallFixed h i (j-i) 0 (by omega) e.le
  rw [e, Nat.zero_add] at c
  exact b hi c

theorem advance (i j : Nat)
    (h : i+2 ≤ j ∧ j < n ∧ fixedSpanSum f i (j-i) 0 = some d)
    (child : Forces n L (d+1) f [] P) : Forces n L d f [] P := by
  intro g hg hs short
  refine child g hg (raiseMin hs ?_) short
  intro k hk e
  have ha : pairVal g i j = d := fixedSpanSum_eq_gapSum hs (by omega) h.2.2
  have hb : pairVal g k (k+1) = d := by simp [pairVal, gapSum, e]
  have := hg.2 i j k (k+1) (by omega) h.2.1 (by omega) (by omega) (ha.trans hb.symm)
  omega

def Cases (n L d : Nat) (f : List Nat) (P : Shape) : Nat → Prop
  | 0 => True
  | k+1 => Cases n L d f P k ∧
      (if fgGet f k = 0 then Forces n L (d+1) (fgSet f k d) [] P else True)

private theorem applyCases {g : Nat → Nat} (hg : IsGolombGaps n g)
    (hs : StateHolds n g d f []) (short : gapSum g 0 (n - 1) < L)
    {k : Nat} (hk : k < n - 1) (ek : g k = d)
    {cnt : Nat} (cs : Cases n L d f P cnt) (lt : k < cnt) : P g := by
  induction cnt with
  | zero => omega
  | succ c ih =>
    rw [Cases] at cs
    by_cases eq : k = c
    · subst c
      have hz : fgGet f k = 0 := by
        rcases hs.2.2.1 k hk with a | b <;> omega
      have h := cs.2
      simp only [hz, ↓reduceIte] at h
      refine h g hg ⟨by omega, by rw [fgSet_length, hs.2.1], ?_, hs.2.2.2⟩ short
      intro j hj
      by_cases hjk : j = k
      · subst j
        rw [fgGet_fgSet_eq (by rw [hs.2.1]; exact hk)]
        exact Or.inr ⟨hs.1, by omega, ek⟩
      · rw [fgGet_fgSet_ne hjk]
        rcases hs.2.2.1 j hj with ⟨z, lo⟩ | ⟨pos, hi, e⟩
        · have hn : g j ≠ d := by
            intro a
            have he : pairVal g j (j+1) = pairVal g k (k+1) := by simp [pairVal, gapSum, a, ek]
            exact hjk (hg.2 j (j+1) k (k+1) (by omega) (by omega) (by omega) (by omega) he).1
          exact Or.inl ⟨z, by omega⟩
        · exact Or.inr ⟨pos, by omega, e⟩
    · exact ih cs.1 (by omega)

theorem splitGap (clear : Clear n d f = true)
    (miss : Forces n L (d+1) f [d] P)
    (cs : Cases n L d f P (n-1)) : Forces n L d f [] P := by
  intro g hg hs short
  by_cases found : ∃ i < n - 1, g i = d
  · obtain ⟨i, hi, e⟩ := found
    exact applyCases hg hs short hi e cs hi
  · exact miss g hg (omitted hs (fun i hi e => found ⟨i, hi, e⟩) clear) short

private theorem init {g : Nat → Nat} (hg : IsGolombGaps n g) :
    StateHolds n g 1 (fgInit (n-1)) [] := by
  refine ⟨by decide, fgInit_length _, fun i hi => Or.inl ⟨fgGet_fgInit _ _, hg.1 i hi⟩, ?_⟩
  intro x h
  simp [memNat] at h

theorem orient (clear : Clear n 1 (fgInit (n-1)) = true)
    (miss : Forces n L 2 (fgInit (n-1)) [1] P)
    (cs : Cases n L 1 (fgInit (n-1)) P (n/2)) :
    ∀ g, IsGolombGaps n g → gapSum g 0 (n-1) < L → P g ∨ P (revG n g) := by
  intro g hg short
  by_cases found : ∃ i < n - 1, g i = 1
  · obtain ⟨i, hi, e⟩ := found
    by_cases small : i < n/2
    · exact Or.inl (applyCases hg (init hg) short hi e cs small)
    · have hr := isGolombGaps_revG hg
      have hj : n-2-i < n-1 := by omega
      have hjv : revG n g (n-2-i) = 1 := by
        simp only [revG, hj, ↓reduceIte]
        rwa [show n-2-(n-2-i) = i by omega]
      have hs : gapSum (revG n g) 0 (n-1) < L := by
        rw [gapSum_revG g 0 (n-1) (by omega)]
        simpa using short
      exact Or.inr (applyCases hr (init hr) hs hj hjv cs (by omega))
  · exact Or.inl (miss g hg (omitted (init hg) (fun i hi e => found ⟨i, hi, e⟩) clear) short)

end SignedFrontier
