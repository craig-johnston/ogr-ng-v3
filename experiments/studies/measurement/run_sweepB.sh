#!/bin/bash
cd "$(dirname "$0")"
export OGR_TUNE_TRACE=1
rm -f gp/sweepB.txt
for sa in 2 3 4 5 6; do
  OGR_SPLIT_ADD=$sa powershell -NoProfile -ExecutionPolicy Bypass -File gpup.ps1 gp/sweepB.txt gpu/gpt.exe gp/c29c_P7.txt,gp/c29c_P9.txt,gp/c29c_P11.txt,gp/c29c_P13.txt 2048 32 2 > gp/sweepB.log 2>&1
done
echo done > sweepB.done
