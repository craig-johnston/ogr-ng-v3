#!/bin/bash
cd "$(dirname "$0")"
export GPU_QUOTA=262144 OGR_DEV_GROUP=2048
for n in 29 30; do
  rm -f gp/resQ_${n}c.txt
  powershell -NoProfile -ExecutionPolicy Bypass -File gpu3h.ps1 gp/c${n}c_plan.csv 2 gp/resQ_${n}c.txt gpd1 > gp/sweepQ_${n}.log 2>&1
  node gpu_est.js gp/c${n}c_plan.csv gp/resQ_${n}c.txt gpd1 > gp/estQ_${n}c.txt 2>&1
done
echo done > Q.done
