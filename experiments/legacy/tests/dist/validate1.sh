#!/bin/bash
# Validation 1: plan an order into ranges for two simulated machines (m1, m2: CPU engine, TH threads each), kill m1's worker mid-chunk,
# restart (the engine resumes the chunk from its checkpoint), finish, merge: found/first_len/digest and the canonical node total equal the known results, coverage 100%.   usage: validate1.sh [ORDER=17] [K=3] [PARTS=2] [CHUNKS=12]
source "$(dirname "$0")/lib.sh"
O=${1:-17}; K=${2:-3}; P=${3:-2}; NCH=${4:-12}; T=$S/val1_o$O; rm -rf $T; mkcfg $T $O $K $(gam $O)
echo "== order $O depth $K: $P ranges -> machines m1,m2, ~$NCH chunks (scratch $T)"
"$RANGES" split --order $O --depth $K --parts $P --gamma $(gam $O) --out $T/ranges.txt | sed -n "1,3p" || exit 2
"$DIST" plan --dir $T --ranges $T/ranges.txt --machines m1,m2 --npw 1 --chunks $NCH | tail -5
echo "== start m1, kill its worker mid-chunk"
"$DIST" run --dir $T --machine m1 --idle > $T/m1_run1.out 2>&1 &
for i in $(seq 1 120); do [ -n "$(ls $T/running/*.run 2>/dev/null)" ] && break; sleep 1; done
sleep ${KILL_AFTER:-8}
RUNF=$(ls $T/running/*.run | head -1); CID=$(basename $RUNF .run); WPID=$(sed -n 's/.* pid=\([0-9]*\).*/\1/p' $RUNF)
echo "worker pid $WPID is running chunk $CID"
[ -f $T/results/$CID.res ] && { echo "FAIL: chunk already finished before the kill; use a larger order or more KILL_AFTER tuning"; exit 2; }
if command -v taskkill >/dev/null 2>&1; then taskkill //F //T //PID $WPID >/dev/null; else kill -9 $WPID; fi
wait; sleep 2
check "killed chunk has no result file" "$([ -f $T/results/$CID.res ] && echo yes || echo no)" no
"$DIST" status --dir $T | grep -E "^range|running"
"$DIST" merge --dir $T > $T/merge_partial.txt; check "merge after kill is INCOMPLETE (exit 1)" $? 1
echo "== restart m1, run m2 concurrently"
"$DIST" run --dir $T --machine m1 --idle > $T/m1_run2.out 2>&1 &
"$DIST" run --dir $T --machine m2 --idle > $T/m2_run1.out 2>&1
wait
check "killed chunk now has a result" "$([ -f $T/results/$CID.res ] && echo yes || echo no)" yes
"$DIST" status --dir $T | grep -E "^range"
"$DIST" merge --dir $T | tee $T/merge_final.txt; check "merge exit code (0 = complete)" ${PIPESTATUS[0]} 0
checkre "coverage 100%" "$(cat $T/merge_final.txt)" "VERDICT: COMPLETE \(coverage 100%\)"
TOT=$(grep '^totals' $T/merge_final.txt); K3=$(known $O)
if [ -n "$K3" ]; then set -- $K3; checkre "found/first_len/digest equal the known order-$O result ($K3)" "$TOT" "found=$1 first_len=$2 xor_digest=$3"; fi
KC=$(known_canon $O); [ -n "$KC" ] && check "canonical nodes = the uninterrupted total ($KC)" "$(canon_of "$(cat $T/merge_final.txt)")" "$KC"
grep -q "chunk_failed" $T/logs/worker_m1.log && echo "(worker log has chunk_failed events: $(grep -c chunk_failed $T/logs/worker_m1.log))"
echo "worker m1 log:"; cut -c1-110 $T/logs/worker_m1.log
summary
