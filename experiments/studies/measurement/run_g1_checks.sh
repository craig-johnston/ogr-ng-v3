#!/bin/bash
export OGR_TABLES="<repo>/_internal/work/v32/cache_v31/ogr_v31_b16.tables"
cd "$(dirname "$0")"
./ph0_x.exe xeq 29 0x7A3290000001 24000 a x0 x1 x2 x5 x6 x8 x9 x10 x0k x10k > xeq29a.txt 2>&1
./ph0_x.exe xeq 30 0x7A3300000001 24000 a x0 x1 x2 x5 x6 x8 x9 x10 x0k x10k > xeq30a.txt 2>&1
./ph0_x.exe xref 29 0x7A3290000001 24000 a 1 0 1 2 5 6 8 9 10 > xref29a.txt 2>&1
./ph0_x.exe xref 29 0x7A3290000002 24000 b 1 0 1 2 5 6 8 9 10 > xref29b.txt 2>&1
./ph0_x.exe xref 30 0x7A3300000001 24000 a 1 0 1 2 5 6 8 9 10 > xref30a.txt 2>&1
./ph0_x.exe xref 30 0x7A3300000002 24000 b 1 0 1 2 5 6 8 9 10 > xref30b.txt 2>&1
echo done > g1_checks.done
