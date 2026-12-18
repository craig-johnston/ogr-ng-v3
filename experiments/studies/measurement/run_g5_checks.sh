#!/bin/bash
export OGR_TABLES="<repo>/_internal/work/v32/cache_v31/ogr_v31_b16.tables"
cd "$(dirname "$0")"
./ph0_m.exe xref 29 0x7A3290000001 24000 a 0 0 4000 6000 3000 8 4008 > g5_xref29a.txt 2>&1
./ph0_m.exe xeq 29 0x7A3290000001 24000 a x0b x0bv x2b > g5_xeq29a.txt 2>&1
./ph0_m.exe xref 29 0x7A3290000002 24000 b 0 0 4000 6000 3000 > g5_xref29b.txt 2>&1
./ph0_m.exe xref 30 0x7A3300000001 24000 a 0 0 4000 > g5_xref30a.txt 2>&1
./ph0_m.exe xeq 30 0x7A3300000001 24000 a x0b > g5_xeq30a.txt 2>&1
echo done > g5_checks.done
