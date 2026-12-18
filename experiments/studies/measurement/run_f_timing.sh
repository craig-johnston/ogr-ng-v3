#!/bin/bash
cd "$(dirname "$0")"
export OGR_PIN=10
mkdir -p R7
for rep in 1 2; do
for r in "29 0x7A3290000001 a" "29 0x7A3290000002 b" "30 0x7A3300000001 a" "30 0x7A3300000002 b"; do
  set -- $r
  powershell -NoProfile -ExecutionPolicy Bypass -File timed3.ps1 f33_$1$3_$rep ./ph0f33.exe timemix $1 $2 24000 $3 7 v31 idle v32 x0 x2 fg f > R7/${1}_tm_${1}${3}_$rep.txt 2>&1
done
done
echo done > R7.done
