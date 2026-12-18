#!/bin/bash
cd "$(dirname "$0")"
export OGR_TUNE_TRACE=1
rm -f gp/sweepE.txt
for g in 256 1024 2048; do
  OGR_DEV_GROUP=$g powershell -NoProfile -ExecutionPolicy Bypass -File gpup.ps1 gp/sweepE.txt gpu/gpd1.exe gp/c29c_P9.txt,gp/c29c_P11.txt,gp/c29c_P13.txt,gp/c29c_P15.txt 1024,4096,16384 32 2 > gp/sweepE.log 2>&1
done
echo done > sweepE.done
