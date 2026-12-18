#!/bin/bash
# Exact canonical totals with ogr_search as the engine. For each order and each cut depth K the order is planned (ogr_ranges -> ogr_dist plan) for two simulated
# machines and run; the merged `canonical nodes` must equal the uninterrupted (depth-1) total although the raw sums differ with the cut.
#   usage: canonical.sh [ORDERS="14"] [KS="2 3 4"]            e.g.  canonical.sh "14 15" "2 3"   (KS="" skips the cut-depth part)
# Extra cases (last order of the list; use 15 or higher, order 14 finishes too fast for a mid-chunk kill): a worker killed mid-chunk and restarted (the engine resumes the chunk from its own checkpoint), and a plan that is first run
# partially, then `refine`d into stubs of mixed depths and finished (canonical total still the same).
source "$(dirname "$0")/lib.sh"
ORDERS=${1:-14}; KS=${2-"2 3 4"}
for O in $ORDERS; do
  KC=$(known_canon $O); K3=$(known $O); set -- $K3
  declare -A RAW
  for k in $KS; do
    T=$S/can_o${O}_k$k; echo "== order $O cut at depth $k (2 machines)"; fullrun $T $O $k 2 8 >/dev/null 2>&1
    M=$("$DIST" merge --dir $T); E=$?; RAW[$k]=$(raw_of "$M")
    check "o$O K=$k merge exit 0 (COMPLETE)" $E 0
    check "o$O K=$k canonical nodes = depth-1 total" "$(canon_of "$M")" "$KC"
    checkre "o$O K=$k found/first_len/digest" "$M" "found=$1 first_len=$2 xor_digest=$3"
    echo "      raw sum ${RAW[$k]}, canonical $(canon_of "$M")"
  done
  if [ $(echo $KS | wc -w) -gt 1 ]; then set -- $KS; check "raw sums differ between cuts (so the canonical total is not just the raw sum)" "$([ "${RAW[$1]}" != "${RAW[$2]}" ] && echo different)" different; fi
  unset RAW
done
O=${ORDERS##* }; KC=$(known_canon $O); K3=$(known $O); set -- $K3

echo "== order $O: worker m1 killed mid-chunk and restarted"
T=$S/can_kill_o$O; CKPT_SEC=1 planonly $T $O 3 2 4 >/dev/null
"$DIST" run --dir $T --machine m1 --idle > $T/m1_run1.out 2>&1 &
for i in $(seq 1 120); do [ -n "$(ls $T/work/m1/*.work 2>/dev/null)" ] && break; sleep 0.5; done   # kill right after the engine wrote its first checkpoint of a chunk
RUNF=$(ls $T/running/*.run | head -1); CID=$(basename $RUNF .run); WPID=$(sed -n 's/.* pid=\([0-9]*\).*/\1/p' $RUNF)
if command -v taskkill >/dev/null 2>&1; then taskkill //F //T //PID $WPID >/dev/null; else kill -9 $WPID; fi
wait; sleep 1
check "killed chunk has no result" "$([ -f $T/results/$CID.res ] && echo yes || echo no)" no
"$DIST" run --dir $T --machine m1 --idle > $T/m1_run2.out 2>&1 &
"$DIST" run --dir $T --machine m2 --idle > $T/m2_run1.out 2>&1
wait
M=$("$DIST" merge --dir $T); E=$?
check "after restart merge exit 0" $E 0
check "canonical nodes = depth-1 total after kill+restart" "$(canon_of "$M")" "$KC"
checkre "found/first_len/digest" "$M" "found=$1 first_len=$2 xor_digest=$3"
if grep -l "resumed from checkpoint" $T/logs/chunks/${CID}.m1.*.log >/dev/null 2>&1; then echo "  (the restarted chunk resumed from the engine checkpoint)"; else echo "  (note: no in-flight resume was logged: the kill came before the first checkpoint or after the chunk)"; fi

echo "== order $O: partial run, refine into mixed-depth stubs, finish"
T=$S/can_refine_o$O; planonly $T $O 2 2 6 >/dev/null
"$DIST" run --dir $T --machine m1 --idle --max-chunks 2 > $T/m1_part.out 2>&1
M=$("$DIST" merge --dir $T); E=$?; check "partial merge is INCOMPLETE (exit 1)" $E 1
"$DIST" refine --dir $T --stub-sec 0.05 --rate 70 --out $T/refined.txt > $T/refine.out 2>&1; check "refine exit 0" $? 0; grep "stubs by depth" $T/refine.out
"$DIST" plan --dir $T --manifest $T/refined.txt --machines m1,m2 --auto m1,m2 --chunks 4 --npw 1 --rate 1 > $T/plan2.out 2>&1; check "re-plan exit 0" $? 0
"$DIST" run --dir $T --machine m1 --idle > $T/m1_fin.out 2>&1 &
"$DIST" run --dir $T --machine m2 --idle > $T/m2_fin.out 2>&1
wait
M=$("$DIST" merge --dir $T); E=$?
check "refined run merge exit 0" $E 0
check "canonical nodes = depth-1 total with mixed-depth stubs" "$(canon_of "$M")" "$KC"
checkre "found/first_len/digest" "$M" "found=$1 first_len=$2 xor_digest=$3"
summary
