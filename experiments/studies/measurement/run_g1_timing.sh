#!/bin/bash
# usage: run_g1_timing.sh <tagprefix> ; arms: controls, group 1 variants, cost-only controls, floors
cd "$(dirname "$0")"
export OGR_PIN=10
ARMS="v31 idle v32 x0 x0f x1 x5 x2 x6 x8 x9 x10 x17 x18 x24 x26 x1f x5f x6f x10f"
for r in "29 0x7A3290000001 a" "30 0x7A3300000001 a" "29 0x7A3290000002 b" "30 0x7A3300000002 b"; do
  set -- $r
  powershell -NoProfile -ExecutionPolicy Bypass -File timed3.ps1 $1$3 ./ph0_a.exe timemix $1 $2 24000 $3 7 $ARMS > $1_tm_$1$3.txt 2>&1
done
echo done > $1.done
