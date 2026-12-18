import LeapsInBounds.Proofs.GolombShiftedPolymatroid.Bridge

/- Unfolding lemmas for the upstream `checkTreeNode` (no mathematics, no new axioms).  They let a
   branch/advance node be proved from the Boolean results of its children as *hypotheses*, so the kernel
   never has to unify `checkTreeNode ... child` with the recursor-built (`brecOn`) view of the whole
   subtree.  With the plain `dsimp only [...]; rw [...]; decide +kernel` script the kernel memory grows with
   the size of the subtree below the node and exceeded 14 GB near the root of the 11/72 tree. -/
namespace CertHelpers
open LeapsInBounds.Proofs.GolombShiftedPolymatroid.Core

theorem branch_ok {n L d : Nat} {fgVec ex : List Nat} {sl : List (Nat × Nat)} {useSym : Bool}
    {exChild : CertTree} {gc : List (Nat × CertTree)}
    (h1 : ((if useSym then checkFgSym fgVec (n - 1) (n - 1) else true) &&
        noFixedPairEq n fgVec d (n - 1) &&
        checkAllUnfixedCovered (n - 1) useSym fgVec (gapChildrenKeys gc) (n - 1)) = true)
    (h2 : checkTreeNode n L (d + 1) fgVec (d :: ex) sl exChild = true)
    (h3 : checkTreeNode.checkGapChildren n L d fgVec ex sl gc = true) :
    checkTreeNode n L d fgVec ex sl (.branch useSym exChild gc) = true := by
  unfold checkTreeNode
  rw [h2, h3, h1]
  rfl

theorem gc_nil {n L d : Nat} {fgVec ex : List Nat} {sl : List (Nat × Nat)} :
    checkTreeNode.checkGapChildren n L d fgVec ex sl [] = true := by
  unfold checkTreeNode.checkGapChildren
  rfl

theorem gc_cons {n L d : Nat} {fgVec ex : List Nat} {sl : List (Nat × Nat)} {r : Nat}
    {ch : CertTree} {rest : List (Nat × CertTree)}
    (h0 : (Nat.blt r (n - 1) && (fgGet fgVec r == 0)) = true)
    (h1 : checkTreeNode n L (d + 1) (fgSet fgVec r d) ex sl ch = true)
    (h2 : checkTreeNode.checkGapChildren n L d fgVec ex sl rest = true) :
    checkTreeNode.checkGapChildren n L d fgVec ex sl ((r, ch) :: rest) = true := by
  unfold checkTreeNode.checkGapChildren
  rw [h1, h2]
  simpa [Bool.and_assoc] using h0

theorem adv_ok {n L d i j : Nat} {fgVec ex : List Nat} {sl : List (Nat × Nat)} {child : CertTree}
    (h1 : (Nat.ble (i + 2) j && Nat.blt j n && (fixedSpanSum fgVec i (j - i) 0 == some d)) = true)
    (h2 : checkTreeNode n L (d + 1) fgVec ex sl child = true) :
    checkTreeNode n L d fgVec ex sl (.advance i j child) = true := by
  unfold checkTreeNode
  rw [h2, h1]
  rfl

#print axioms branch_ok
#print axioms gc_cons
#print axioms adv_ok
end CertHelpers
