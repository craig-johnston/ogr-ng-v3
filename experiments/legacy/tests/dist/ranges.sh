#!/bin/bash
# Validation 4: ogr_ranges. Order 20, depth 3 (68,218 stubs): N parts must come out contiguous, disjoint, covering, fast; `fit` recovers gamma from a
# finished run. Optional: OGR_TEST_O20_WEIGHTS=<weight cache written by ogr_dist for o20 p5 d2 g0.19> (read-only, copied) must give identical ranges.
# Needs a finished run dir for the fit part (default: the order-14 base run of negative.sh, built on demand).  usage: ranges.sh
source "$(dirname "$0")/lib.sh"
chk_ranges() {   # FILE STUBS PARTS : contiguous, covering, stub total
  awk -v S=$2 -v P=$3 '/^range /{ split($3,a,"="); split($4,b,"="); split($5,c,"="); n++; st+=c[2]; if (n>1 && a[2]!=prev) { print "GAP/OVERLAP before " $2; bad=1 } prev=b[2]; last=b[2] }
    END{ if (last!="-") { print "last range not open"; bad=1 } if (st!=S) { print "stub total " st " != " S; bad=1 } if (n!=P) { print "parts " n " != " P; bad=1 } exit bad }' $1
}
for P in 8 64 1000; do
  s=$(date +%s.%N); "$RANGES" split --order 20 --depth 3 --parts $P --out $S/r20_$P.txt > $S/r20_$P.log 2>&1; e=$(date +%s.%N)
  T=$(awk -v a=$s -v b=$e 'BEGIN{printf "%.1f", b-a}'); echo "  order 20 K=3 -> $P parts in ${T}s: $(grep -c '^range' $S/r20_$P.txt) ranges"; grep -E "weight imbalance|expected real" $S/r20_$P.log | cut -c1-170
  NP=$(grep -c '^range' $S/r20_$P.txt); chk_ranges $S/r20_$P.txt 68218 $NP; check "o20 $P parts contiguous/covering, 68,218 stubs" $? 0
  check "o20 $P parts took under 10 s" $(awk -v t=$T 'BEGIN{print (t<10)?"ok":"slow"}') ok
done
if [ -n "$OGR_TEST_O20_WEIGHTS" ] && [ -f "$OGR_TEST_O20_WEIGHTS" ]; then
  cp "$OGR_TEST_O20_WEIGHTS" $S/o20w.txt; "$RANGES" split --order 20 --depth 3 --parts 8 --gamma 0.19 --weights-cache $S/o20w.txt --out $S/r20_8c.txt >/dev/null
  check "ranges identical with a pre-computed weight cache" "$(grep '^range' $S/r20_8.txt | md5sum)" "$(grep '^range' $S/r20_8c.txt | md5sum)"
fi
B=$S/neg_base_o14; ls $B/results/*.res >/dev/null 2>&1 || fullrun $B 14 3 2 6 >/dev/null 2>&1
F=$("$RANGES" fit --order 14 --depth 3 --results $B); echo "$F" | sed 's/^/    /' | cut -c1-200
G=$(echo "$F" | sed -n 's/.*best gamma = \([0-9.]*\).*/\1/p' | head -1); checkre "fit found a gamma" "$G" "^0\.[0-9]+"
"$RANGES" split --order 14 --depth 3 --parts 4 --results $B --out $S/r14_4.txt | tail -4 | cut -c1-170
chk_ranges $S/r14_4.txt 16361 4; check "o14 4 parts from fitted gamma cover the space" $? 0
"$RANGES" split --order 20 --depth 3 --stub-sec 600 --rate 1000 --npw 40 --out $S/r20_t.txt | head -1
summary
