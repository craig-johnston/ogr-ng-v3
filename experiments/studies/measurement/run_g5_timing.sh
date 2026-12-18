#!/bin/bash
cd "$(dirname "$0")"
export OGR_PIN=10
mkdir -p R5
for rep in 1 2; do
for r in "29 0x7A3290000001 a" "29 0x7A3290000002 b" "30 0x7A3300000001 a" "30 0x7A3300000002 b"; do
  set -- $r
  if [ $1 = 29 ]; then ARMS="v31 idle v32 x0 x0c x0cn x0v x0vn x0cv x0cvn x0b x0bn x0bv x0bvn x2 x2b x2bn"; else ARMS="v31 idle v32 x0 x0b x0bn x2 x2b x2bn"; fi
  powershell -NoProfile -ExecutionPolicy Bypass -File timed3.ps1 g5_$1$3_$rep ./ph0_m.exe timemix $1 $2 24000 $3 7 $ARMS > R5/${1}_tm_${1}${3}_$rep.txt 2>&1
done
done
echo done > R5.done
