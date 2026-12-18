#!/bin/bash
export OGR_TABLES="<repo>/_internal/work/v32/cache_v31/ogr_v31_b16.tables"
cd "$(dirname "$0")"
E=./ph0_r.exe
$E xwit 1 x0f x0k x6f x0c x0v x0cv x0b x0bv x2b x2cv x2 x6 x1 x5 x8 x10 > g7_xwit1.txt 2>&1
$E xwit 3 x0c x0cv x0b x2cv x6f x2 x10 > g7_xwit3.txt 2>&1
$E xeq 29 0x7A3290000001 24000 a x0b x0bv x2b x0c x0cv > g7_xeq29.txt 2>&1
$E xeq 30 0x7A3300000001 24000 a x0b x0cv > g7_xeq30.txt 2>&1
$E xneg5 29 0x7A3290000002 24000 > g7_xneg5_29b.txt 2>&1
echo done > g7.done
