#!/bin/bash
cd "$(dirname "$0")"
export OGR_PIN=10
mkdir -p R4
for rep in 1 2; do
for r in "29 0x7A3290000001 a" "29 0x7A3290000002 b" "30 0x7A3300000001 a" "30 0x7A3300000002 b"; do
  set -- $r
  if [ $1 = 29 ]; then FAM="x0 x0c x0v x0cv x2 x2cv"; else FAM="x0 x2 x2cv"; fi
  ARMS="v31 idle v32"
  for f in $FAM; do ARMS="$ARMS $f ${f}_d1 ${f}_d2 ${f}_d3"; done
  powershell -NoProfile -ExecutionPolicy Bypass -File timed3.ps1 lot_$1$3_$rep ./ph0_i.exe timemix $1 $2 24000 $3 7 $ARMS > R4/${1}_tm_${1}${3}_$rep.txt 2>&1
done
done
echo done > R4.done
