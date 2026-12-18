#!/bin/bash
# Validation 2: negative tests on copies of a completed small run (order 14, two simulated machines). Every tampering must be detected.
# usage: negative.sh [ORDER=14]
source "$(dirname "$0")/lib.sh"
O=${1:-14}; BASE=$S/neg_base_o$O
if ! ls $BASE/results/*.res >/dev/null 2>&1; then echo "== building a clean order-$O run in $BASE"; fullrun $BASE $O 3 2 6 >/dev/null 2>&1; fi
"$DIST" merge --dir $BASE > $BASE/merge_clean.txt; check "baseline merge is COMPLETE (exit 0)" $? 0
CLEAN=$(grep '^totals' $BASE/merge_clean.txt)
CCAN=$(canon_of "$(cat $BASE/merge_clean.txt)"); [ -n "$(known_canon $O)" ] && check "baseline canonical nodes = depth-1 total" "$CCAN" "$(known_canon $O)"
fresh() { rm -rf $S/neg_$1; mkdir -p $S/neg_$1; cp -r $BASE/results $BASE/config.txt $BASE/plan.txt $BASE/manifests.txt $BASE/ranges.txt $BASE/space_o*.txt $BASE/logs $S/neg_$1/; }
F=$(ls $BASE/results/*.res | head -1); ID=$(basename $F .res)
echo "### 1 corrupted chunk file (flipped byte)"; fresh 1; "$DIST" _tamper --src $F --op flip --out $S/neg_1/results/$ID.res
M=$("$DIST" merge --dir $S/neg_1); E=$?; check "merge exit code 2 (error)" $E 2; checkre "corrupt file reported" "$M" "ERROR.*corrupt/invalid result file"; checkre "not declared complete" "$M" "VERDICT: INCOMPLETE|NOT COMPLETE"
checkre "status shows CORRUPT" "$("$DIST" status --dir $S/neg_1)" "CORRUPT"
echo "### 2 missing chunk (result deleted after the worker logged it done)"; fresh 2; rm $S/neg_2/results/$ID.res
checkre "status shows MISSING" "$("$DIST" status --dir $S/neg_2)" "MISSING"; M=$("$DIST" merge --dir $S/neg_2); check "merge exit code 1 (incomplete)" $? 1; checkre "gaps reported" "$M" "gaps: [1-9]"
G=$("$DIST" gaps --dir $S/neg_2); echo "$G" | head -3 | sed 's/^/    /'; checkre "gaps lists a range" "$G" "range|gap"
echo "### 2b rerun the gap as a new plan with smaller chunks, run both machines, merge"
"$DIST" plan --dir $S/neg_2 --ranges $S/neg_2/gaps.txt --machines m1,m2 --npw 1 --chunks 4 | tail -4
"$DIST" run --dir $S/neg_2 --machine m1 --idle > $S/neg_2/m1_re.out 2>&1 &
"$DIST" run --dir $S/neg_2 --machine m2 --idle > $S/neg_2/m2_re.out 2>&1
wait
M=$("$DIST" merge --dir $S/neg_2); check "merge exit code 0 after the rerun" $? 0; check "totals equal the clean run" "$(echo "$M" | grep '^totals')" "$CLEAN"; check "canonical nodes equal the clean run" "$(canon_of "$M")" "$CCAN"
echo "### 3 duplicate stubs with a different result"; fresh 3; "$DIST" _tamper --src $F --op mutrow --out $S/neg_3/results/dup.res; "$DIST" _tamper --src $S/neg_3/results/dup.res --op id --value dupchunk --out $S/neg_3/results/dup2.res; rm $S/neg_3/results/dup.res
M=$("$DIST" merge --dir $S/neg_3); check "merge exit code 3 (fatal)" $? 3; checkre "MISMATCH reported" "$M" "FATAL.*MISMATCH"
echo "### 3b duplicate with an identical result (kept once, not fatal)"; fresh 3b; cp $F $S/neg_3b/results/copy_of_$ID.res
M=$("$DIST" merge --dir $S/neg_3b); check "merge exit code 0" $? 0; checkre "duplicate noted" "$M" "duplicate stub\(s\) with identical results"; check "totals unchanged" "$(echo "$M" | grep '^totals')" "$CLEAN"; check "canonical unchanged" "$(canon_of "$M")" "$CCAN"
echo "### 4 manifest-hash mismatch in a chunk file"; fresh 4; "$DIST" _tamper --src $F --op sethash --out $S/neg_4/results/$ID.res
M=$("$DIST" merge --dir $S/neg_4); check "merge exit code 2" $? 2; checkre "manifest hash mismatch reported" "$M" "manifest-hash mismatch"
echo "### 4b invalid prefix in a result"; fresh 4b; "$DIST" _tamper --src $F --op badprefix --out $S/neg_4b/results/$ID.res
M=$("$DIST" merge --dir $S/neg_4b); check "merge exit code 3" $? 3; checkre "invalid prefix reported" "$M" "FATAL.*invalid prefix"
echo "### 5 overlapping stub ranges in the plan"; fresh 5; cp $S/neg_5/plan.txt $S/neg_5/plan.keep
cat > $S/neg_5/overlap.txt <<RG
order $O
space_depth 3
range A start=$O/1-2-4 end=$O/10-3-5 machine=m1
range B start=$O/9-1-2 end=- machine=m2
RG
"$DIST" plan --dir $S/neg_5 --ranges $S/neg_5/overlap.txt > $S/neg_5/plan.out 2>&1; E=$?; check "plan exit code 2" $E 2; checkre "overlap named" "$(cat $S/neg_5/plan.out)" "overlap"
echo "### 6 overlap: a result for an ancestor of already-done stubs"; fresh 6; "$DIST" _tamper --src $F --op ancestor --out $S/neg_6/results/$ID.res
M=$("$DIST" merge --dir $S/neg_6); check "merge exit code 3" $? 3; checkre "OVERLAP reported" "$M" "FATAL.*(OVERLAP|duplicate prefix)"
echo "### 7 plan manifest modified after planning (worker must refuse)"; fresh 7; echo "# tampered" >> $S/neg_7/space_o${O}_d3.txt
"$DIST" run --dir $S/neg_7 --machine m1 --idle > $S/neg_7/run.out 2>&1; E=$?; check "run exit code 2" $E 2; checkre "hash mismatch reported" "$(cat $S/neg_7/run.out)" "manifest hash mismatch"
echo "### 8 order mismatch: result of another order dropped into results/"; fresh 8; sed 's/^order 14$/order 15/' $F > $S/neg_8/results/other.res
M=$("$DIST" merge --dir $S/neg_8); checkre "bad file reported, not counted" "$M" "ERROR.*(order|corrupt)"
echo "### 9 ancestor list with a prefix that is not above any stub of the file"; fresh 9; "$DIST" _tamper --src $F --op badanc --out $S/neg_9/results/$ID.res
M=$("$DIST" merge --dir $S/neg_9); check "merge exit code 2" $? 2; checkre "bad ancestor file reported, rows not counted" "$M" "ERROR.*not above any stub"
echo "### 10 one chunk written by an older ogr_dist (RES_1, no ancestor info): canonical total is n/a, everything else fine"; fresh 10; "$DIST" _tamper --src $F --op legacy --out $S/neg_10/results/$ID.res
M=$("$DIST" merge --dir $S/neg_10); check "merge exit code 0" $? 0; checkre "canonical n/a" "$M" "^canonical nodes: n/a"; check "raw totals unchanged" "$(echo "$M" | grep '^totals')" "$CLEAN"
echo "### 10b all chunks without ancestor info"; fresh 10b; for g in $BASE/results/*.res; do "$DIST" _tamper --src $g --op legacy --out $S/neg_10b/results/$(basename $g); done
M=$("$DIST" merge --dir $S/neg_10b); check "merge exit code 0" $? 0; checkre "canonical n/a" "$M" "^canonical nodes: n/a"; check "raw totals unchanged" "$(echo "$M" | grep '^totals')" "$CLEAN"
echo "### 11 manifest hash in the config: too short / ambiguous / file hash mismatch"; fresh 11; SPF=$(ls $S/neg_11/space_o${O}_d3.txt); SHA=$(sha256sum $SPF | cut -c1-64); NSPF=$(native "$SPF"); NCOPY=$(native "$S/neg_11/copy_of_space.txt"); cp $S/neg_11/config.txt $S/neg_11/config.keep
echo "manifest abcd $NSPF" >> $S/neg_11/config.txt; M=$("$DIST" status --dir $S/neg_11 2>&1); E=$?; check "status refuses a 4-character manifest hash (exit 1)" $E 1; checkre "length rule named" "$M" "8\.\.64 hex"
cp $S/neg_11/config.keep $S/neg_11/config.txt; cp $SPF $S/neg_11/copy_of_space.txt; printf 'manifest %s %s\nmanifest %s %s\nrange X start=idx:1@%s end=- machine=m1\n' ${SHA:0:10} $NSPF ${SHA:0:10} $NCOPY ${SHA:0:10} >> $S/neg_11/config.txt
M=$("$DIST" status --dir $S/neg_11 2>&1); E=$?; check "ambiguous manifest hash prefix refused (exit 1)" $E 1; checkre "ambiguity named" "$M" "ambiguous"
cp $S/neg_11/config.keep $S/neg_11/config.txt; echo "# tampered" >> $SPF; printf 'manifest %s %s\nrange X start=idx:1@%s end=- machine=m1\n' ${SHA:0:10} $NSPF ${SHA:0:10} >> $S/neg_11/config.txt
M=$("$DIST" status --dir $S/neg_11 2>&1); E=$?; check "idx bound against a modified manifest refused (exit 1)" $E 1; checkre "hash mismatch named" "$M" "manifest hash mismatch"
echo "### 12 a double quote in a template value must not reach the command line"; fresh 12; rm -f $S/neg_12/results/*; sed -i 's/ cache=/ cache=x"y/' $S/neg_12/config.txt
M=$("$DIST" run --dir $S/neg_12 --machine m1 --idle --max-chunks 1 2>&1); E=$?; check "run refuses (exit 1)" $E 1; checkre "quote named" "$M" "contains a double quote"
echo "### 13 a restarted worker removes a stale stop file (otherwise the engine stops at once and the chunk fails)"; fresh 13; rm -f $S/neg_13/results/*
CID=$(awk '/^chunk/ && /machine=m1/ {print $2; exit}' $S/neg_13/plan.txt); mkdir -p $S/neg_13/work/m1; echo stop > $S/neg_13/work/m1/$CID.ckpt.work.stop; echo stop > $S/neg_13/work/m1/$CID.ckpt.stop
"$DIST" run --dir $S/neg_13 --machine m1 --idle --max-chunks 1 > $S/neg_13/run.out 2>&1; check "worker exit code 0" $? 0; check "the chunk got its result" "$([ -f $S/neg_13/results/$CID.res ] && echo yes || echo no)" yes
check "no stale stop file left" "$(ls $S/neg_13/work/m1/*.stop 2>/dev/null | wc -l | tr -d ' ')" 0
echo "### 14 crafted plan.txt (bad stub range, bad chunk id) and crafted config values are refused, not followed"; fresh 14
sed 's/^\(chunk [^ ]*\) \(.*\) i=[0-9]* j=[0-9]*/\1 \2 i=5 j=99999999999/' $BASE/plan.txt > $S/neg_14/plan.txt; M=$("$DIST" status --dir $S/neg_14 2>&1); E=$?; check "plan with a bad stub range: exit 1" $E 1; checkre "range named" "$M" "bad stub range"
sed 's/^chunk [^ ]*/chunk ..\/..\/evil/' $BASE/plan.txt > $S/neg_14/plan.txt; M=$("$DIST" status --dir $S/neg_14 2>&1); E=$?; check "plan with a path in a chunk id: exit 1" $E 1; checkre "id named" "$M" "bad chunk id"
cp $S/neg_14/config.txt $S/neg_14/config.keep; echo "order" >> $S/neg_14/config.txt; "$DIST" status --dir $S/neg_14 >/dev/null 2>&1; check "config key without a value: clean refusal (exit 1)" $? 1
echo "ranges_file config.txt" >> $S/neg_14/config.keep; cp $S/neg_14/config.keep $S/neg_14/config.txt; "$DIST" status --dir $S/neg_14 >/dev/null 2>&1; check "self-including ranges_file: clean refusal (exit 1)" $? 1
summary
