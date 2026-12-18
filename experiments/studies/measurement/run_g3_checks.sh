#!/bin/bash
export OGR_TABLES="<repo>/_internal/work/v32/cache_v31/ogr_v31_b16.tables"
cd "$(dirname "$0")"
./ph0_d.exe xref 29 0x7A3290000001 24000 a 0 0 1000 2000 3000 8 1008 3008 > g3_xref29a.txt 2>&1
./ph0_d.exe xeq 29 0x7A3290000001 24000 a x0c x0v x0cv x2c x2cv > g3_xeq29a.txt 2>&1
./ph0_d.exe xref 29 0x7A3290000002 24000 b 0 0 1000 2000 3000 8 1008 3008 > g3_xref29b.txt 2>&1
./ph0_d.exe xref 30 0x7A3300000001 24000 a 0 0 1000 2000 3000 > g3_xref30a.txt 2>&1
./ph0_d.exe xeq 30 0x7A3300000001 24000 a x0c x0v x0cv > g3_xeq30a.txt 2>&1
echo done > g3_checks.done
