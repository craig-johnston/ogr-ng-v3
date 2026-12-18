#!/bin/bash
export OGR_TABLES="<repo>/_internal/work/v32/cache_v31/ogr_v31_b16.tables"
cd "$(dirname "$0")"
E=./ph0_o.exe
$E xneg5 29 0x7A3290000001 24000 > g6_xneg5_29.txt 2>&1
$E xneg5 30 0x7A3300000001 24000 > g6_xneg5_30.txt 2>&1
$E xwit 1 x0f x0k x6f x0c x0v x0cv x0b x0bv x2b x2cv > g6_xwit1.txt 2>&1
$E xwit 3 x0c x0cv x0b x2cv x6f > g6_xwit3.txt 2>&1
$E xeq 29 0x7A3290000001 24000 a x0f x6f x0k > g6_xeqF29.txt 2>&1
$E xeq 30 0x7A3300000001 24000 a x0f x6f x0k > g6_xeqF30.txt 2>&1
$E xinv 29 0x7A3290000001 24000 a 40 x0 x2 x6 x5 x1 x0k x0f x6f x0c x0v x0cv x0b x2b > g6_xinv29.txt 2>&1
$E xinv 30 0x7A3300000001 24000 a 40 x0 x2 x6 x0f x0k > g6_xinv30.txt 2>&1
$E xresume 29 0x7A3290000001 24000 a 40 50 x0 x2 x6 x0k x0f x0cv x0b x2b > g6_xresume29.txt 2>&1
$E xresume 30 0x7A3300000001 24000 a 40 50 x0 x2 x6 x0f > g6_xresume30.txt 2>&1
echo done > g6.done
