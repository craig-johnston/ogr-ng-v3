#!/bin/bash
cd "$(dirname "$0")"
export GPU_QUOTA=262144 OGR_DEV_GROUP=2048
for n in 29 30; do
  rm -f gp/resF_${n}c.txt
  powershell -NoProfile -ExecutionPolicy Bypass -File gpu3h.ps1 gp/c${n}c_plan.csv 2 gp/resF_${n}c.txt gp32 gpc1m gp33 > gp/sweepF_${n}.log 2>&1
  node gpu_est.js gp/c${n}c_plan.csv gp/resF_${n}c.txt gp32 gpc1m gp33 > gp/estF_${n}c.txt 2>&1
done
echo done > F.done
