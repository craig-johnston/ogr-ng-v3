#!/bin/bash
# Robustness: damaged inputs must never crash ogr_dist / ogr_ranges (exit code >= 64 = internal error, 124 = hang). A clean refusal (exit 1..5 with a message) is fine.
# Inputs: a result file, the three engine checkpoint formats (text from ogr_search --out, binary GPU, old-core bitmap), plan.txt, config.txt, a manifest, a ranges file.
# Mutations (`ogr_dist _tamper --op fuzz`): bit flips, truncation, deleted/duplicated/swapped lines, huge or negative numbers, inserted/removed bytes; half of the cases re-seal
# the CRC footer so the damage reaches the parsers behind the CRC check.
#   usage: fuzz.sh [CASES_PER_TARGET=40] [SEED_BASE=1]
source "$(dirname "$0")/lib.sh"
NC=${1:-40}; SB=${2:-1}; O=14; BASE=$S/neg_base_o$O; F=$S/fuzz; BAD=0; RUNS=0; declare -A RC
if ! ls $BASE/results/*.res >/dev/null 2>&1; then echo "== building a clean order-$O run in $BASE"; fullrun $BASE $O 3 2 6 >/dev/null 2>&1; fi
rm -rf $F; mkdir -p $F
RES=($(ls $BASE/results/*.res)); SP=$(ls $BASE/space_o${O}_d3.txt)
fresh() { rm -rf $F/w; mkdir -p $F/w/results; cp $BASE/config.txt $BASE/plan.txt $BASE/manifests.txt $BASE/ranges.txt $SP $BASE/weights_*.txt $F/w/ 2>/dev/null; }
# run LABEL CMD... : runs a command (60 s limit), counts it, records crashes
run() {
  local lbl=$1; shift; RUNS=$((RUNS+1)); timeout 60 "$@" > $F/out.txt 2>&1; local rc=$?; RC[$rc]=$(( ${RC[$rc]:-0} + 1 ))
  if [ $rc -ge 64 ] || grep -q "internal error" $F/out.txt; then BAD=$((BAD+1)); echo "  CRASH rc=$rc: $lbl"; cp $F/last_input $F/crash_$BAD.input 2>/dev/null; tail -2 $F/out.txt | sed 's/^/        /'; fi
}
mut() { "$DIST" _tamper --src "$1" --op fuzz --seed "$2" --reseal $(( $2 % 2 )) --out "$3"; }

echo "== result file mutated inside a result directory (merge, status)"
for i in $(seq 1 $NC); do
  s=$((SB*1000+i)); fresh; for g in "${RES[@]}"; do cp $g $F/w/results/; done; V=${RES[$((i % ${#RES[@]}))]}
  mut $V $s $F/w/results/$(basename $V); cp $F/w/results/$(basename $V) $F/last_input
  run "merge res seed $s" "$DIST" merge --dir $F/w; run "status res seed $s" "$DIST" status --dir $F/w
done
echo "== engine checkpoints (ingest): binary GPU format, old-core bitmap, text (ogr_search --out)"
"$DIST" _tamper --op mkckpt0 --manifest $SP --count 5 --out $F/c0.bin; "$DIST" _tamper --op mkold --manifest $SP --count 5 --out $F/c2.old
TXT=""; if "$OGR_TEST_ENGINE" --order $O --depth 3 --from $O/1-2-4 --to $O/1-2-6 --cache-dir "$CACHE" --threads $TH --idle --quiet --out $F/c1.txt --write-manifest $F/c1.manifest >/dev/null 2>&1 && [ -s $F/c1.txt ]; then TXT=1; else echo "  (could not make a text checkpoint with $OGR_TEST_ENGINE: skipping that format)"; fi
for fmt in "c0.bin $SP" "c2.old $SP" ${TXT:+"c1.txt $F/c1.manifest"}; do
  set -- $fmt; SRC=$F/$1; MAN=$2
  for i in $(seq 1 $NC); do
    s=$((SB*2000+i)); fresh; rm -f $F/w/results/*; mut $SRC $s $F/in.ck; cp $F/in.ck $F/last_input
    run "ingest $1 seed $s" "$DIST" ingest --dir $F/w --src $F/in.ck --manifest $MAN; run "merge after ingest $1 seed $s" "$DIST" merge --dir $F/w
    run "ranges fit $1 seed $s" "$RANGES" fit --order $O --depth 3 --src $F/in.ck --manifest $MAN
  done
done
echo "== plan.txt, config.txt, manifest, ranges file"
for tgt in plan.txt config.txt $(basename $SP) ranges.txt; do
  for i in $(seq 1 $NC); do
    s=$((SB*3000+i)); fresh; for g in "${RES[@]}"; do cp $g $F/w/results/; done; mut $BASE/$tgt $s $F/w/$tgt; cp $F/w/$tgt $F/last_input
    case $tgt in
      plan.txt) run "status plan seed $s" "$DIST" status --dir $F/w; run "run --max-chunks 0 plan seed $s" "$DIST" run --dir $F/w --machine m1 --max-chunks 0 --idle ;;
      config.txt) run "status config seed $s" "$DIST" status --dir $F/w; run "merge config seed $s" "$DIST" merge --dir $F/w ;;
      ranges.txt) run "plan ranges seed $s" "$DIST" plan --dir $F/w --ranges $F/w/ranges.txt --machines m1,m2 --npw 1 --chunks 4 ;;
      *) run "plan manifest seed $s" "$DIST" plan --dir $F/w --manifest $F/w/$tgt --machines m1,m2 --npw 1 --chunks 4; run "space --check seed $s" "$DIST" space --order $O --depth 3 --check $F/w/$tgt ;;
    esac
  done
done
echo "runs: $RUNS, internal errors / hangs: $BAD; exit codes seen:$(for k in "${!RC[@]}"; do echo -n " $k x${RC[$k]}"; done)"
check "no crash, internal error or hang in $RUNS fuzzed runs" $BAD 0
summary
