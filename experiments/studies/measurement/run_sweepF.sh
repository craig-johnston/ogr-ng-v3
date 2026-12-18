#!/bin/bash
cd "$(dirname "$0")"
export OGR_TUNE_TRACE=1
rm -f gp/sweepF.txt
OGR_DEV_GROUP=2048 powershell -NoProfile -ExecutionPolicy Bypass -File gpup.ps1 gp/sweepF.txt gpu/gpd1.exe gp/c29c_P9.txt,gp/c29c_P11.txt,gp/c29c_P13.txt,gp/c29c_P15.txt,gp/c29c_P16.txt 16384,65536,262144,1048576 32 2 > gp/sweepF.log 2>&1
echo done > sweepF.done
