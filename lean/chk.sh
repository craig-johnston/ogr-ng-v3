#!/bin/sh
# Builds the Lean development and checks that every headline theorem depends only on
# propext, Classical.choice, Quot.sound (no sorryAx, no Lean.ofReduceBool from native_decide, no extra axioms).
set -e
cd "$(dirname "$0")"
export PATH="$HOME/.elan/bin:$USERPROFILE/.elan/bin:$PATH"
lake build
lake env lean OgrLean/Axioms.lean > AXIOMS.txt.new
n=$(grep -c "axioms" AXIOMS.txt.new || true)
bad=$(grep -v "does not depend on any axioms" AXIOMS.txt.new | grep -v "depends on axioms: \[propext, Classical.choice, Quot.sound\]" || true)
if [ -n "$bad" ] || [ "$n" -lt 40 ]; then
  echo "AXIOM CHECK FAILED:"; echo "$bad"; echo "(checked $n declarations)"; rm -f AXIOMS.txt.new; exit 1
fi
mv AXIOMS.txt.new AXIOMS.txt
echo "LEAN CHECK PASSED: $n headline declarations, axioms only propext/Classical.choice/Quot.sound"
