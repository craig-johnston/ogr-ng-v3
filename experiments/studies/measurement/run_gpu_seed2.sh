#!/bin/bash
# usage: run_gpu_seed.sh <n> <seedhex> <tag> <rounds>   -- coarse-split panel from fresh seed: walkdump, GPU counts, mkmix, gpuplan, guarded sweep
n=$1; seed=$2; tag=$3; rounds=$4
export OGR_TABLES="<repo>/_internal/work/v32/cache_v31/ogr_v31_b16.tables" PANEL_OFF=${PANEL_OFF:-21}
C="<repo>/_internal/work/v32/cache_v31"
cd "$(dirname "$0")"
./ph0.exe walkdump $n $seed 4800 gp/walks${n}${tag}.txt 2>&1 | tail -1
for a in gp31w gp32; do ./gpu/$a.exe gp/walks${n}${tag}.txt --quota 2048 --pool 32 --reps 1 --label $a --cache $C --csv gp/cnt${n}${tag}_$a.csv 2>&1 | grep RESULT | cut -c1-150; done
COUNTS31=gp/cnt${n}${tag}_gp31w.csv COUNTS32=gp/cnt${n}${tag}_gp32.csv ./ph0.exe mkmix $n $seed 4800 1024 128 128 $tag 2>&1 | grep -v "^B16\|^v3.2"
./ph0.exe gpuplan $n $seed 4800 $tag gp/c${n}${tag} 2e9 20000 2>&1 | tail -1
rm -f gp/res${n}${tag}.txt
powershell -NoProfile -ExecutionPolicy Bypass -File gpu3.ps1 gp/c${n}${tag}_plan.csv $rounds gp/res${n}${tag}.txt gp32
node gpu_est.js gp/c${n}${tag}_plan.csv gp/res${n}${tag}.txt gp32
