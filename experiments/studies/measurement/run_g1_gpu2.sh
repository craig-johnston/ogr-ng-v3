#!/bin/bash
cd "$(dirname "$0")"
for n in 29 30; do
  rm -f gp/resG2_${n}c.txt
  powershell -NoProfile -ExecutionPolicy Bypass -File gpu3.ps1 gp/c${n}c_plan.csv 2 gp/resG2_${n}c.txt gp32 gx0 gy1 gy2 > gp/sweepG2_${n}.log 2>&1
  node gpu_est.js gp/c${n}c_plan.csv gp/resG2_${n}c.txt gp32 gx0 gy1 gy2 > gp/estG2_${n}c.txt 2>&1
done
echo done > G2gpu.done
