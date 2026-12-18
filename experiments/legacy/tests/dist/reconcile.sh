#!/bin/bash
# Node counts versus the cut. The same order is run as stub spaces of depth 2, 3, 4: the raw per-stub sums of `merge` differ, the `canonical nodes` are identical for every
# cut and equal the depth-1 total; found/first_len/digest are identical everywhere. If the legacy probe is built (tools/ogr_dist: build.cmd legacy / build.sh legacy) the
# legacy `canon --force` path is run as an independent cross-check (needs a seed table: $OGR_TEST_CHOOSE16 or <cache dir>/choose16.bin, the OV32 cache it writes goes to the scratch dir).
#   usage: reconcile.sh [ORDER=14] ["K list"=2 3 4]
source "$(dirname "$0")/lib.sh"
O=${1:-14}; KS=${2:-"2 3 4"}; KC=$(known_canon $O)
SEED="${OGR_TEST_CHOOSE16:-$CD/choose16.bin}"
[ -x "$PROBE" ] && [ -f "$SEED" ] || { echo "legacy probe not built or no seed table: skipping the canon cross-check"; PROBE=""; }
declare -A SUM CAN FDG
for k in $KS; do
  T=$S/rec_o${O}_k$k
  if ! ls $T/results/*.res >/dev/null 2>&1; then echo "== run order $O depth $k"; fullrun $T $O $k 2 4 >/dev/null 2>&1; fi
  M=$("$DIST" merge --dir $T); SUM[$k]=$(raw_of "$M"); CAN[$k]=$(canon_of "$M"); FDG[$k]=$(echo "$M" | sed -n 's/^totals[^:]*: nodes(raw sum)=[0-9]* ([^)]*) \(.*\)/\1/p')
  checkre "depth $k merge COMPLETE" "$M" "VERDICT: COMPLETE"
  echo "  depth $k: raw sum ${SUM[$k]}  canonical ${CAN[$k]}  ${FDG[$k]}"
  if [ -n "$PROBE" ]; then
    L=$("$DIST" canon --dir $T --force --probe "$(native "$PROBE")" --cache "$(native "$S/probe_cache.ovc")" --choose16 "$(native "$SEED")" | sed -n 's/.*CANONICAL nodes *= \([0-9]*\).*/\1/p')
    check "depth $k: legacy probe canon equals the merge canonical total" "$L" "${CAN[$k]}"
  fi
done
set -- $KS; F=$1
for k in $KS; do check "found/first_len/digest identical at depth $k" "${FDG[$k]}" "${FDG[$F]}"; check "canonical total identical at depth $k" "${CAN[$k]}" "${CAN[$F]}"; done
[ -n "$KC" ] && check "order $O canonical total equals the depth-1 total ($KC)" "${CAN[$F]}" "$KC"
summary
