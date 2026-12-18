#!/bin/bash
# 128-bit node totals and orders up to 30.
#  1. two result files with 9e18 nodes each merge to exactly 1.8e19; three give 2.7e19 (> 2^64) for the raw sum and for the canonical total; 2e38 + 2e38 overflows 128 bits and is refused (exit 3)
#  2. synthetic engine checkpoints (GPU binary with a 128-bit header, old-core bitmap) are ingested; a damaged header total is rejected
#  3. orders 29 and 30 end to end without an engine (synthetic results): ranges -> plan -> results -> merge (exact total > 2^64) -> a gap -> gaps/refine; selfcheck against the spec header
#   usage: big.sh            (needs the order-14 base run of negative.sh, built on demand)
source "$(dirname "$0")/lib.sh"
O=14; BASE=$S/neg_base_o$O
if ! ls $BASE/results/*.res >/dev/null 2>&1; then echo "== building a clean order-$O run in $BASE"; fullrun $BASE $O 3 2 6 >/dev/null 2>&1; fi
fresh() { rm -rf $S/big_$1; mkdir -p $S/big_$1/results; cp -r $BASE/config.txt $BASE/plan.txt $BASE/manifests.txt $BASE/ranges.txt $BASE/space_o*.txt $S/big_$1/; }
FILES=($(ls $BASE/results/*.res)); V9=9000000000000000000; V2E38=200000000000000000000000000000000000000
anc_of() { echo "$1" | sed -n 's/^canonical nodes: .* \([0-9]*\) distinct counted ancestors.*/\1/p' | head -1; }
echo "### 1a two files with 9e18 nodes each"; fresh 1a
for i in 0 1; do "$DIST" _tamper --src ${FILES[$i]} --op setnodes --value $V9 --out $S/big_1a/results/$(basename ${FILES[$i]}); done
M=$("$DIST" merge --dir $S/big_1a); check "raw sum is exactly 1.8e19" "$(raw_of "$M")" 18000000000000000000
C=$(canon_of "$M"); A=$(anc_of "$M"); check "canonical total = 1.8e19 + ancestors ($A)" "${C:0:14}:$((10#${C:14}))" "18000000000000:$A"
checkre "scientific notation printed next to the decimal total" "$M" "nodes\(raw sum\)=18000000000000000000 \(1\.8e\+19\)"
echo "### 1b three files with 9e18 nodes each (sum 2.7e19 > 2^64 = 18446744073709551616)"; fresh 1b
for i in 0 1 2; do "$DIST" _tamper --src ${FILES[$i]} --op setnodes --value $V9 --out $S/big_1b/results/$(basename ${FILES[$i]}); done
M=$("$DIST" merge --dir $S/big_1b); R=$(raw_of "$M"); check "raw sum is exactly 2.7e19" "$R" 27000000000000000000
check "raw sum is above 2^64" "$([[ "$R" > 18446744073709551615 ]] && echo above)" above
C=$(canon_of "$M"); A=$(anc_of "$M"); check "canonical total = 2.7e19 + ancestors ($A)" "${C:0:14}:$((10#${C:14}))" "27000000000000:$A"
"$DIST" status --dir $S/big_1b | grep -q "raw nodes 27000000000000000000" && echo "  PASS  status prints the exact total" && PASS=$((PASS+1)) || { echo "  FAIL  status total"; FAILN=$((FAILN+1)); }
echo "### 1c a single row of 2e38 nodes is fine, two of them overflow 128 bits"; fresh 1c
"$DIST" _tamper --src ${FILES[0]} --op setnodes --value $V2E38 --out $S/big_1c/results/$(basename ${FILES[0]}); M=$("$DIST" merge --dir $S/big_1c); check "2e38 raw sum exact" "$(raw_of "$M")" $V2E38
"$DIST" _tamper --src ${FILES[1]} --op setnodes --value $V2E38 --out $S/big_1c/results/$(basename ${FILES[1]}); M=$("$DIST" merge --dir $S/big_1c); E=$?
check "merge exit code 3 (fatal)" $E 3; checkre "overflow reported" "$M" "FATAL.*exceeds 128 bits"; checkre "canonical n/a" "$M" "^canonical nodes: n/a"
"$DIST" _tamper --src ${FILES[0]} --op setnodes --value 340282366920938463463374607431768211456 --out $S/big_1c/x.res >/dev/null 2>&1; check "a value above 2^128-1 is refused" "$([ $? -ne 0 ] && echo refused)" refused
echo "### 1d a result file of the new format is not readable as the old one (the magic is covered by the CRC)"; fresh 1d
head -1 ${FILES[0]} | grep -q OGRDIST_RES_3 && echo "  PASS  results are written as OGRDIST_RES_3" && PASS=$((PASS+1)) || { echo "  FAIL  magic"; FAILN=$((FAILN+1)); }
sed '1s/RES_3/RES_2/' ${FILES[0]} > $S/big_1d/results/old.res; M=$("$DIST" merge --dir $S/big_1d); checkre "a relabelled file is rejected, not misread" "$M" "ERROR.*CRC32 mismatch"

echo "### 2 synthetic engine checkpoints"
SP=$(ls $BASE/space_o${O}_d3.txt); fresh 2; rm -f $S/big_2/results/*
"$DIST" _tamper --op mkckpt0 --manifest $SP --count 3 --out $S/big_2/synth0.ckpt; "$DIST" ingest --dir $S/big_2 --src $S/big_2/synth0.ckpt --manifest $SP | tail -2 | cut -c1-200
M=$("$DIST" merge --dir $S/big_2); check "ingested binary checkpoint: raw sum 1+2+3" "$(raw_of "$M")" 6
"$DIST" _tamper --op mkckpt0 --manifest $SP --count 3 --out $S/big_2/t.ckpt
"$DIST" _tamper --src $S/big_2/t.ckpt --op fuzz --seed 5 --reseal 1 --out $S/big_2/t2.ckpt; "$DIST" ingest --dir $S/big_2 --src $S/big_2/t2.ckpt --manifest $SP >/dev/null 2>&1; check "a damaged binary checkpoint never crashes the ingest (exit < 64)" "$([ $? -lt 64 ] && echo ok)" ok
fresh 2b; rm -f $S/big_2b/results/*; "$DIST" _tamper --op mkold --manifest $SP --count 3 --out $S/big_2b/synth.old; "$DIST" ingest --dir $S/big_2b --src $S/big_2b/synth.old --manifest $SP | tail -2 | cut -c1-160
M=$("$DIST" merge --dir $S/big_2b); check "old-core aggregate: raw sum 1+2+3" "$(raw_of "$M")" 6; checkre "old-core: canonical n/a" "$M" "^canonical nodes: n/a"

for N in 29 30; do
  echo "### 3 order $N end to end (synthetic results, depth 3)"; T=$S/big_o$N; rm -rf $T; mkdir -p $T
  printf 'order %s\nspace_depth 3\nweight_gamma 0.12\nmachine m1 rate_mnps=1\nmachine m2 rate_mnps=1\n' $N > $T/config.txt
  "$RANGES" split --order $N --depth 3 --parts 4 --gamma 0.12 --out $T/ranges.txt >/dev/null; check "o$N ogr_ranges split exit 0" $? 0
  "$DIST" plan --dir $T --ranges $T/ranges.txt --machines m1,m2 --npw 1 --chunks 8 > $T/plan.out 2>&1; check "o$N plan exit 0" $? 0
  NS=$("$DIST" space --order $N --depth 3 | sed -n 's/.*: \([0-9]*\) legal.*/\1/p'); echo "  order $N depth 3: $NS stubs"
  "$DIST" _tamper --op synth --dir $T --value 1000000000000000 >/dev/null
  M=$("$DIST" merge --dir $T); E=$?; check "o$N merge exit 0 (COMPLETE)" $E 0
  R=$(raw_of "$M"); check "o$N raw sum = stubs x 1e15 (exact, > 2^64)" "$R" "${NS}000000000000000"
  check "o$N raw sum above 2^64" "$([[ ${#R} -gt 20 || "$R" > 18446744073709551615 ]] && echo above)" above
  checkre "o$N canonical n/a without ancestor info" "$M" "^canonical nodes: n/a"
  rm -rf $T/results; "$DIST" _tamper --op synth --dir $T --value 1 --skip 1 >/dev/null
  M=$("$DIST" merge --dir $T); check "o$N merge with a missing chunk is INCOMPLETE (exit 1)" $? 1
  "$DIST" gaps --dir $T > $T/gaps.out 2>&1; check "o$N gaps exit 0" $? 0
  "$DIST" refine --dir $T --npw 1 --rate 1 --stub-sec 1000000000000 --out $T/refined.txt > $T/refine.out 2>&1; check "o$N refine exit 0 (done + refined cover the space exactly once)" $? 0
  checkre "o$N refine verified" "$(cat $T/refine.out)" "pairwise disjoint=yes, coverage of full space=100%"
done
echo "### 4 selfcheck against the spec header (Windows builds only)"
SC=$("$DIST" selfcheck 2>&1); if echo "$SC" | grep -q "unknown command"; then echo "  (no selfcheck in this build)"; else checkre "tables and maximum order equal the spec header" "$SC" "match the frozen spec header"; fi
summary
