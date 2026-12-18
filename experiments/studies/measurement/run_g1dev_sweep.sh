#!/bin/bash
cd "$(dirname "$0")"
for n in 29 30; do
  rm -f gp/resG1D_${n}c.txt
  powershell -NoProfile -ExecutionPolicy Bypass -File gpu3h.ps1 gp/c${n}c_plan.csv 2 gp/resG1D_${n}c.txt gpd1 gpc1m gpc4m gdx2 gdx5 gdx6 > gp/sweepG1D_${n}.log 2>&1
  node gpu_est.js gp/c${n}c_plan.csv gp/resG1D_${n}c.txt gpd1 gpc1m gpc4m gdx2 gdx5 gdx6 > gp/estG1D_${n}c.txt 2>&1
done
echo done > G1D.done
