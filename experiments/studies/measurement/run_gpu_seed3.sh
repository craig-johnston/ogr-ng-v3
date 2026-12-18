#!/bin/bash
# usage: PANEL_OFF=<22|23> run_gpu_seed3.sh <n> <seedhex> <tag> <rounds> <pool>   -- coarser-split panel (v3.2 counts only; the v3.1 count column is set equal to it, so the P stratum holds every draw)
n=$1; seed=$2; tag=$3; rounds=$4; pool=$5
export OGR_TABLES="<repo>/_internal/work/v32/cache_v31/ogr_v31_b16.tables" PANEL_OFF=${PANEL_OFF:-22}
C="<repo>/_internal/work/v32/cache_v31"
cd "$(dirname "$0")"
./ph0.exe walkdump $n $seed $pool gp/walks${n}${tag}.txt 2>&1 | tail -1
./gpu/gp32.exe gp/walks${n}${tag}.txt --quota 2048 --pool 32 --reps 1 --label gp32 --cache $C --csv gp/cnt${n}${tag}_gp32.csv 2>&1 | grep RESULT | cut -c1-150
COUNTS31=gp/cnt${n}${tag}_gp32.csv COUNTS32=gp/cnt${n}${tag}_gp32.csv ./ph0.exe mkmix $n $seed $pool 512 64 64 $tag 2>&1 | grep -v "^B16\|^v3.2"
./ph0.exe gpuplan $n $seed $pool $tag gp/c${n}${tag} 2e10 20000 2>&1 | tail -1
rm -f gp/res${n}${tag}.txt
powershell -NoProfile -ExecutionPolicy Bypass -File gpu3.ps1 gp/c${n}${tag}_plan.csv $rounds gp/res${n}${tag}.txt gp32
node gpu_est.js gp/c${n}${tag}_plan.csv gp/res${n}${tag}.txt gp32
