#!/bin/bash
cd "$(dirname "$0")"
export OGR_TUNE_TRACE=1
rm -f gp/sweepD.txt
for ht in 4 8 12; do
  OGR_HOST_THREADS=$ht powershell -NoProfile -ExecutionPolicy Bypass -File gpup.ps1 gp/sweepD.txt gpu/gpt.exe gp/c29c_P7.txt,gp/c29c_P9.txt,gp/c29c_P11.txt,gp/c29c_P13.txt 2048 32,128 2 > gp/sweepD.log 2>&1
done
echo done > sweepD.done
