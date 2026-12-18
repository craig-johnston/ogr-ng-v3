#!/bin/bash
# ogr_search GPU test suite, Linux/bash version of run_gpu_search_tests.ps1. Needs a free CUDA GPU, nvcc and g++.
#   ARCH=sm_90 CACHE=<table cache dir> CHOOSE16=<seed, only to build a missing cache> GPU=0 SKIP_BUILD=1 WORK=<dir> NICE="nice -n 19" ./run_gpu_search_tests.sh [step ...]
# Steps (default: o14d2 o14d3 o16d3 inv ranges hardkill stopfile hybrid; also inv inv17 sigint sigterm big): name them on the command line to run only those
#   big = order 17 depth 2 and order 18 depth 3 on the GPU (known digests; needs a minute or so on a fast GPU).
# Every canonical_nodes / found / first_len / digest must equal the known totals (the same values the CPU engine gives).
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ARCH="${ARCH:-$(sh "$ROOT/scripts/cuda_arch.sh")}"; GPU="${GPU:-0}"; NICE="${NICE:-}"
CACHE="${CACHE:-$ROOT/build/cache}"; WORK="${WORK:-$ROOT/build/search_tests_gpu}"
mkdir -p "$CACHE" "$WORK"; CACHE="$(cd "$CACHE" && pwd)"; WORK="$(cd "$WORK" && pwd)"
[ -n "${CHOOSE16:-}" ] && [ ! -f "$CACHE/ogr_v31_b16.tables" ] && cp "$CHOOSE16" "$CACHE/choose16.bin"
[ -n "${SKIP_BUILD:-}" ] || { for t in ogr_ranges; do sh "$ROOT/tools/$t/build.sh" >"$WORK/build_$t.log" 2>&1 || { tail "$WORK/build_$t.log"; echo "build failed"; exit 1; }; done
                             bash "$ROOT/tools/ogr_search/build.sh" gpu "$ARCH" >"$WORK/build_search.log" 2>&1 || { tail "$WORK/build_search.log"; echo "gpu build failed"; exit 1; }; }
S="$ROOT/tools/ogr_search/bin/ogr_search"; R="$ROOT/tools/ogr_ranges/bin/ogr_ranges"
SEARCH=($NICE "$S" --engine gpu --gpu "$GPU" --cache-dir "$CACHE")
fail=0
step() { local name="$1"; shift; echo "== $name"; local t0=$SECONDS; if "$@"; then echo "   PASS $name ($((SECONDS - t0)) s)"; else echo "   FAIL $name"; fail=$((fail + 1)); fi; }
STEPS=("$@"); [ ${#STEPS[@]} -eq 0 ] && STEPS=(o14d2 o14d3 o16d3 inv ranges hardkill stopfile hybrid)
want() { for s in "${STEPS[@]}"; do [ "$s" = "$1" ] && return 0; done; return 1; }
field() { sed -n 's/.*RESULT engine=.* '"$1"'=\([^ ]*\).*/\1/p' "$2" | tail -n 1; }
expect() {   # log canonical found L digest
  local log="$1" ok=1 f v
  for f in canonical_nodes:$2 found:$3 first_len:$4 digest:$5; do v=$(field "${f%%:*}" "$log"); [ "$v" = "${f#*:}" ] || { echo "   ${f%%:*}: expected ${f#*:}, got '$v'"; ok=0; }; done
  [ $ok = 1 ]
}
gpu_run() { local log="$1"; shift; "${SEARCH[@]}" "$@" >"$log" 2>&1; }

t_o14d2() { gpu_run "$WORK/o14d2.log" --order 14 --depth 2 --quiet; expect "$WORK/o14d2.log" 90996097 1 127 0x26351547372F4DEB && [ "$(field stub_nodes "$WORK/o14d2.log")" = 90995612 ]; }
t_o14d3() { gpu_run "$WORK/o14d3.log" --order 14 --depth 3 --quiet; expect "$WORK/o14d3.log" 90996097 1 127 0x26351547372F4DEB; }
t_o16d3() { gpu_run "$WORK/o16d3.log" --order 16 --depth 3 --quiet; echo "   stub_nodes $(field stub_nodes "$WORK/o16d3.log")"; expect "$WORK/o16d3.log" 13083018078 1 177 0xC8E4794B2D2FB47D; }
t_ranges() {
  local rf="$WORK/r14.txt" files=() id
  "$R" split --order 14 --depth 3 --parts 3 --out "$rf" >/dev/null || return 1
  for id in R0001 R0002 R0003; do gpu_run "$WORK/g14_$id.log" --order 14 --ranges "$rf" --range $id --out "$WORK/g14_$id.out" --quiet; files+=("$WORK/g14_$id.out"); done
  local m; m=$("$S" --merge "${files[@]}"); echo "   $m"
  [[ "$m" == *"canonical_nodes=90996097 stub_nodes=90984850 found=1 first_len=127 digest=0x26351547372F4DEB"* ]]
}
t_hardkill() {
  local ck="$WORK/gk.ck" a=(--order 16 --depth 3 --checkpoint "$WORK/gk.ck" --checkpoint-sec 2)
  rm -f "$ck" "$ck".*
  "${SEARCH[@]}" "${a[@]}" >"$WORK/gk1.log" 2>&1 & local pid=$!
  sleep "${HARDKILL_DELAY:-6}"; if kill -0 $pid 2>/dev/null; then kill -9 $pid; wait $pid 2>/dev/null; echo "   first run killed"; else wait $pid; echo "   first run had already finished (raise the work or lower HARDKILL_DELAY)"; return 1; fi
  gpu_run "$WORK/gk2.log" "${a[@]}"; local rc=$?
  grep -o 'resumed from checkpoint[^|]*' "$WORK/gk2.log" | head -n 1 | sed 's/^/   /'
  grep -q 'resumed from checkpoint' "$WORK/gk2.log" && expect "$WORK/gk2.log" 13083018078 1 177 0xC8E4794B2D2FB47D
}
t_stopfile() {
  local ck="$WORK/gs.ck" a=(--order 16 --depth 3 --checkpoint "$WORK/gs.ck" --checkpoint-sec 60)
  rm -f "$ck" "$ck".*
  "${SEARCH[@]}" "${a[@]}" >"$WORK/gs1.log" 2>&1 & local pid=$!
  sleep "${STOP_DELAY:-4}"; : >"$ck.stop"; wait $pid; local rc=$?
  echo "   exit code $rc (expect 130)"; [ $rc -eq 130 ] || return 1
  gpu_run "$WORK/gs2.log" "${a[@]}"; expect "$WORK/gs2.log" 13083018078 1 177 0xC8E4794B2D2FB47D
}
t_sigint() {
  local ck="$WORK/gi.ck" a=(--order 16 --depth 3 --checkpoint "$WORK/gi.ck" --checkpoint-sec 60)
  rm -f "$ck" "$ck".*
  "${SEARCH[@]}" "${a[@]}" >"$WORK/gi1.log" 2>&1 & local pid=$!
  sleep "${STOP_DELAY:-4}"; kill -INT $pid; wait $pid; local rc=$?
  echo "   exit code $rc (expect 130)"; [ $rc -eq 130 ] || return 1
  gpu_run "$WORK/gi2.log" "${a[@]}"; expect "$WORK/gi2.log" 13083018078 1 177 0xC8E4794B2D2FB47D
}
t_sigterm() {
  local ck="$WORK/gt.ck" a=(--order 16 --depth 3 --checkpoint "$WORK/gt.ck" --checkpoint-sec 60)
  rm -f "$ck" "$ck".*
  "${SEARCH[@]}" "${a[@]}" >"$WORK/gt1.log" 2>&1 & local pid=$!
  sleep "${STOP_DELAY:-4}"; kill -TERM $pid; wait $pid; local rc=$?
  echo "   exit code $rc (expect 130)"; [ $rc -eq 130 ] || return 1
  gpu_run "$WORK/gt2.log" "${a[@]}"; expect "$WORK/gt2.log" 13083018078 1 177 0xC8E4794B2D2FB47D
}
t_hybrid() { gpu_run "$WORK/hyb.log" --order 15 --depth 2 --cpu-workers 2 --quiet; expect "$WORK/hyb.log" 1134672067 1 151 0x2CD45235C618FF9D; }
t_big() {
  gpu_run "$WORK/o17d2.log" --order 17 --depth 2 --quiet; echo "   o17 d2: $(grep '^RESULT' "$WORK/o17d2.log")"
  [ "$(field stub_nodes "$WORK/o17d2.log")" = 51704330884 ] && [ "$(field found "$WORK/o17d2.log")" = 1 ] && [ "$(field first_len "$WORK/o17d2.log")" = 199 ] && [ "$(field digest "$WORK/o17d2.log")" = 0xB3BC73A6F04D4567 ] || return 1
  gpu_run "$WORK/o18d3.log" --order 18 --depth 3 --quiet; echo "   o18 d3: $(grep '^RESULT' "$WORK/o18d3.log")"
  [ "$(field stub_nodes "$WORK/o18d3.log")" = 68250111896 ] && expect "$WORK/o18d3.log" 68250124016 1 216 0xBE612A9498090DCF
}
t_inv() {   # canonical_nodes must be the same for every cut (depth 1..3) and equal the CPU value, orders 14-16 (inv17: order 17, a few minutes)
  local ok=1 o d orders=(${INV_ORDERS:-14 15 16}) k
  declare -A KN=([14]="90996097 1 127 0x26351547372F4DEB" [15]="1134672067 1 151 0x2CD45235C618FF9D" [16]="13083018078 1 177 0xC8E4794B2D2FB47D" [17]="51704331562 1 199 0xB3BC73A6F04D4567")
  for o in "${orders[@]}"; do for d in 1 2 3; do
    gpu_run "$WORK/inv_${o}_$d.log" --order $o --depth $d --quiet
    if expect "$WORK/inv_${o}_$d.log" ${KN[$o]}; then k=ok; else k=MISMATCH; ok=0; fi
    echo "   order $o depth $d: stubs $(field stubs "$WORK/inv_${o}_$d.log") raw $(field stub_nodes "$WORK/inv_${o}_$d.log") canonical $(field canonical_nodes "$WORK/inv_${o}_$d.log") $k"
  done; done; [ $ok = 1 ]
}
want o14d2 && step 'order 14 depth 2 (canonical 90,996,097; raw 90,995,612)' t_o14d2
want o14d3 && step 'order 14 depth 3 (cut invariance on the GPU)' t_o14d3
want o16d3 && step 'order 16 depth 3' t_o16d3
want ranges && step 'ranges + merge (order 14, 3 parts)' t_ranges
want hardkill && step 'checkpoint resume after a hard kill (order 16 depth 3)' t_hardkill
want stopfile && step 'STOP file -> exit 130 -> resume (order 16 depth 3)' t_stopfile
want sigint && step 'SIGINT -> exit 130 -> resume (order 16 depth 3)' t_sigint
want sigterm && step 'SIGTERM -> exit 130 -> resume (order 16 depth 3)' t_sigterm
want inv && step "cut invariance on the GPU (orders 14-16, depth 1..3)" t_inv
want inv17 && INV_ORDERS=17 step "cut invariance on the GPU (order 17, depth 1..3)" t_inv
want hybrid && step 'hybrid: GPU + 2 CPU workers on one queue (order 15 depth 2)' t_hybrid
want big && step 'order 17 depth 2 and order 18 depth 3 on the GPU' t_big
if [ $fail -eq 0 ]; then echo 'ALL PASS'; exit 0; else echo "$fail step(s) FAILED"; exit 1; fi
