#!/bin/bash
# End-to-end: ogr_ranges split -> ogr_dist plan -> ogr_dist run (ogr_search as the engine, two simulated machines) -> merge.
#   usage: dist_e2e.sh [ORDER=17] [K=3] [PARTS=2] [CHUNKS=8]
# Needs tools/ogr_search, tools/ogr_ranges, tools/ogr_dist built (build.cmd / build.sh) and a table cache directory:
#   OGR_TEST_CACHE_DIR=<dir with ogr_v31_b16.tables, or with choose16.bin to build it>   (default: build/cache)
# Scratch: $OGR_TEST_TMP (default <repo>/build/search_tests). Two machines x OGR_TEST_THREADS (default 2) threads, idle priority.
# OGR_TEST_GPU=<index>: machine m1 is a GPU machine (tools/ogr_search built with `gpu`, template searchgpu) and m2 stays a CPU machine (a mixed cluster).
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ROOT="$(cd "$HERE/../.." && pwd)"
EXE=""; case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) EXE=".exe";; esac
SEARCH="$ROOT/tools/ogr_search/bin/ogr_search$EXE"; DIST="$ROOT/tools/ogr_dist/bin/ogr_dist$EXE"; RANGES="$ROOT/tools/ogr_ranges/bin/ogr_ranges$EXE"
for x in "$SEARCH" "$DIST" "$RANGES"; do [ -x "$x" ] || { echo "missing $x (build it first)"; exit 2; }; done
native() { if command -v cygpath >/dev/null 2>&1; then cygpath -m "$1"; else echo "$1"; fi; }
O=${1:-17}; K=${2:-3}; P=${3:-2}; NCH=${4:-8}; TH=${OGR_TEST_THREADS:-2}
CACHE="$(native "${OGR_TEST_CACHE_DIR:-$ROOT/build/cache}")"
T="${OGR_TEST_TMP:-$ROOT/build/search_tests}/dist_e2e_o$O"; rm -rf "$T"; mkdir -p "$T"; T="$(cd "$T" && pwd)"
case $O in 17|18) G=0.22;; 19) G=0.205;; *) G=0.19;; esac
case $O in 15) KNOWN="found=1 first_len=151 xor_digest=0x2CD45235C618FF9D";; 16) KNOWN="found=1 first_len=177 xor_digest=0xC8E4794B2D2FB47D";; 17) KNOWN="found=1 first_len=199 xor_digest=0xB3BC73A6F04D4567";; 18) KNOWN="found=1 first_len=216 xor_digest=0xBE612A9498090DCF";; 14) KNOWN="found=1 first_len=127 xor_digest=0x26351547372F4DEB";; *) KNOWN="";; esac
M1="machine m1 template=search engine=newcpu threads=$TH bin=$(native "$SEARCH") cache=$CACHE rate_mnps=1 normal_arg=--normal"
GT=""
[ -n "$OGR_TEST_GPU" ] && { M1="machine m1 template=searchgpu engine=newgpu gpu=$OGR_TEST_GPU pool=32 quota=262144 bin=$(native "$SEARCH") cache=$CACHE rate_mnps=1"; GT="template searchgpu {bin} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --engine gpu --gpu {gpu} --quota {quota} --pool {pool} --checkpoint-sec {ckpt_sec} --cache-dir {cache} {normal}"; }
cat > "$T/config.txt" <<CFG
order $O
space_depth $K
weight_gamma $G
template search {bin} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --threads {threads} --checkpoint-sec {ckpt_sec} --cache-dir {cache} {normal}
$M1
$GT
machine m2 template=search engine=newcpu threads=$TH bin=$(native "$SEARCH") cache=$CACHE rate_mnps=1 normal_arg=--normal
CFG
"$RANGES" split --order $O --depth $K --parts $P --gamma $G --out "$T/ranges.txt" | head -3 || exit 2
"$DIST" plan --dir "$T" --ranges "$T/ranges.txt" --machines m1,m2 --npw 1 --chunks $NCH | tail -4 || exit 2
"$DIST" run --dir "$T" --machine m1 --idle > "$T/m1.out" 2>&1 &
"$DIST" run --dir "$T" --machine m2 --idle > "$T/m2.out" 2>&1
wait
"$DIST" status --dir "$T" | grep -E "^range|chunks"
"$DIST" merge --dir "$T" | tee "$T/merge.txt"; RC=${PIPESTATUS[0]}
TOT=$(grep '^totals' "$T/merge.txt"); FAIL=0
[ $RC -eq 0 ] && echo "PASS merge exit 0 (coverage complete)" || { echo "FAIL merge exit $RC"; FAIL=1; }
if [ -n "$KNOWN" ]; then echo "$TOT" | grep -q "$KNOWN" && echo "PASS $KNOWN" || { echo "FAIL expected $KNOWN, got: $TOT"; FAIL=1; }; fi
exit $FAIL
