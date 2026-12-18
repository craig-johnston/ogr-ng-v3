#!/bin/bash
cd "$(dirname "$0")"
while [ ! -f R4.done ]; do sleep 10; done
rm -f gp/resG3_29c.txt gp/resG3_30c.txt
powershell -NoProfile -ExecutionPolicy Bypass -File gpu3.ps1 gp/c29c_plan.csv 2 gp/resG3_29c.txt gp32 gx0 gz1 gz3 > gp/sweepG3_29.log 2>&1
node gpu_est.js gp/c29c_plan.csv gp/resG3_29c.txt gp32 gx0 gz1 gz3 > gp/estG3_29c.txt 2>&1
powershell -NoProfile -ExecutionPolicy Bypass -File gpu3.ps1 gp/c30c_plan.csv 2 gp/resG3_30c.txt gp32 gx0 gy1 gy2 > gp/sweepG3_30.log 2>&1
node gpu_est.js gp/c30c_plan.csv gp/resG3_30c.txt gp32 gx0 gy1 gy2 > gp/estG3_30c.txt 2>&1
echo done > G3gpu.done
