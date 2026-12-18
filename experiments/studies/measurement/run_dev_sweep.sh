#!/bin/bash
cd "$(dirname "$0")"
for n in 29 30; do
  rm -f gp/resDev_${n}c.txt
  powershell -NoProfile -ExecutionPolicy Bypass -File gpu3h.ps1 gp/c${n}c_plan.csv 2 gp/resDev_${n}c.txt gp32 gpd1 > gp/sweepDev_${n}.log 2>&1
  node gpu_est.js gp/c${n}c_plan.csv gp/resDev_${n}c.txt gp32 gpd1 > gp/estDev_${n}c.txt 2>&1
done
echo done > DevSweep.done
