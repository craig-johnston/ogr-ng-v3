#!/bin/bash
cd "$(dirname "$0")"
export GPU_QUOTA=262144 OGR_DEV_GROUP=2048
for n in 29 30; do
  rm -f gp/resG_${n}c.txt
  powershell -NoProfile -ExecutionPolicy Bypass -File gpu3h.ps1 gp/c${n}c_plan.csv 2 gp/resG_${n}c.txt gpc1m gp33 > gp/sweepG_${n}.log 2>&1
  node gpu_est.js gp/c${n}c_plan.csv gp/resG_${n}c.txt gpc1m gp33 > gp/estG_${n}c.txt 2>&1
done
echo done > G.done
