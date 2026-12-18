#!/bin/bash
# ogr_search_asm test suite, Linux/bash version of run_asm_tests.ps1 (x86-64 Linux, needs NASM 2.x: set NASM=/path/to/nasm).
#   CACHE=<table cache dir or dir with choose16.bin> THREADS=4 FULL=1 SKIP_BUILD=1 WORK=<dir> NICE="nice -n 19" ./run_asm_tests.sh [step ...]
# Steps (default: all): known cores golden20 ranges merge-guards mismatch sigint stopfile resume (KILL_ORDER=16 for a longer run)     FULL=1 adds `big` (order 17 depth 2: 69,310,147,906 raw nodes).
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
THREADS="${THREADS:-4}"; NICE="${NICE:-}"
CACHE="${CACHE:-$ROOT/build/cache}"; WORK="${WORK:-$ROOT/build/search_asm_tests}"
mkdir -p "$CACHE" "$WORK"; CACHE="$(cd "$CACHE" && pwd)"; WORK="$(cd "$WORK" && pwd)"
[ -n "${SKIP_BUILD:-}" ] || { sh "$ROOT/tools/ogr_ranges/build.sh" >"$WORK/build_ranges.log" 2>&1 && bash "$ROOT/tools/ogr_search_asm/build.sh" >"$WORK/build_asm.log" 2>&1 || { tail "$WORK/build_asm.log"; echo "build failed"; exit 1; }; }
S="$ROOT/tools/ogr_search_asm/bin/ogr_search_asm"; R="$ROOT/tools/ogr_ranges/bin/ogr_ranges"
SEARCH=($NICE "$S" --cache-dir "$CACHE" --threads "$THREADS")
fail=0
step() { local name="$1"; shift; echo "== $name"; local t0=$SECONDS; if "$@"; then echo "   PASS $name ($((SECONDS - t0)) s)"; else echo "   FAIL $name"; fail=$((fail + 1)); fi; }
STEPS=("$@"); [ ${#STEPS[@]} -eq 0 ] && { STEPS=(known cores golden20 ranges merge-guards mismatch sigint stopfile resume); [ -n "${FULL:-}" ] && STEPS+=(big); }
want() { for s in "${STEPS[@]}"; do [ "$s" = "$1" ] && return 0; done; return 1; }
field() { sed -n 's/.*RESULT engine=.* '"$1"'=\([^ ]*\).*/\1/p' "$2" | tail -n 1; }
key() { echo "stub=$(field stub_nodes "$1") found=$(field found "$1") L=$(field first_len "$1") digest=$(field digest "$1") completed=$(field completed "$1")/$(field stubs "$1")"; }
same() { [ "$(key "$1")" = "$(key "$2")" ]; }
run() { local log="$1"; shift; "${SEARCH[@]}" "$@" >"$log" 2>&1; }
declare -A KNOWN=([14]="1 127 0x26351547372F4DEB" [15]="1 151 0x2CD45235C618FF9D" [16]="1 177 0xC8E4794B2D2FB47D")
fld3() { echo "$(field found "$1") $(field first_len "$1") $(field digest "$1")"; }

t_known() { local ok=1 o; for o in 14 15 16; do run "$WORK/k$o.log" --order $o --depth 2 --quiet; local g; g=$(fld3 "$WORK/k$o.log"); echo "   order $o: $(key "$WORK/k$o.log")"; [ "$g" = "${KNOWN[$o]}" ] || { echo "   MISMATCH (expected ${KNOWN[$o]})"; ok=0; }; done; [ $ok = 1 ]; }
t_cores() {
  local ok=1 c ref=""
  for c in generic sse2 sse2-lzcnt auto; do
    run "$WORK/core_$c.log" --order 14 --depth 2 --core $c --quiet
    if grep -q 'no LZCNT' "$WORK/core_$c.log"; then echo "   $c: CPU without LZCNT, refused (ok)"; continue; fi
    [ -z "$ref" ] && ref="$WORK/core_$c.log"
    if same "$ref" "$WORK/core_$c.log"; then echo "   $c: $(key "$WORK/core_$c.log") ok"; else echo "   $c: $(key "$WORK/core_$c.log") MISMATCH"; ok=0; fi
  done; [ $ok = 1 ]
}
t_golden20() {
  declare -A G=([25]="1-2-4-5-8-10-14 2-7-22-5-14-4-64-37 12-17-10-33-19-55-11"
    [27]="3-12-26-25-29-2-9-36 8-47-19-11-2-4-1-9 1-2-4-5-8-10-14-21 5-12-11-8-16-10-44-30"
    [28]="3-12-26-25-29-2-9-36-10 3-12-26-25-29-2-9-36-13 1-2-4-5-8-10-14-21-28 4-9-15-22-7-31-18-12-40 1-2-4-5-8-10-14-21-28-33"
    [29]="7-4-20-12-10-47-21-23-6-52 7-4-20-12-10-47-21-23-6-52-18 7-4-20-12-10-47-21-23-6-55 7-4-20-12-10-47-21-23-6-56 1-2-4-5-8-10-14-21-28 1-2-4-5-8-10-14-21-28-33 3-12-26-25-29-2-9-36-10-18 4-9-15-22-7-31-18-12-40-25")
  declare -A E=([25]="44813692 1 480" [27]="377047260 1 553" [28]="52783458 1 585" [29]="24475524 2 623")
  local ok=1 total=0 o i sd
  for o in 25 27 28 29; do
    i=1; : >"$WORK/golden_$o.txt"; for sd in ${G[$o]}; do echo "$i $o/$sd 0" >>"$WORK/golden_$o.txt"; i=$((i + 1)); done
    run "$WORK/golden_$o.log" --manifest "$WORK/golden_$o.txt" --allow-overlap --quiet
    local g="$(field stub_nodes "$WORK/golden_$o.log") $(field found "$WORK/golden_$o.log") $(field first_len "$WORK/golden_$o.log")"
    if [ "$g" = "${E[$o]}" ]; then echo "   order $o: $(key "$WORK/golden_$o.log") ok"; else echo "   order $o: $(key "$WORK/golden_$o.log") MISMATCH"; ok=0; fi
    total=$((total + $(field stub_nodes "$WORK/golden_$o.log")))
  done
  echo "   total $total (expected 499119934)"; [ $ok = 1 ] && [ $total -eq 499119934 ]
}
t_ranges() {
  local rf="$WORK/r14.txt" files=() id stubs=0 ok=1
  "$R" split --order 14 --depth 3 --parts 3 --out "$rf" >/dev/null || return 1
  for id in R0001 R0002 R0003; do run "$WORK/r14_$id.log" --order 14 --ranges "$rf" --range $id --out "$WORK/r14_$id.out" --quiet; files+=("$WORK/r14_$id.out"); stubs=$((stubs + $(field stubs "$WORK/r14_$id.log"))); done
  local m; m=$("$S" --merge "${files[@]}"); echo "   merged: $m"
  run "$WORK/whole.log" --order 14 --depth 3 --quiet --write-manifest "$WORK/r14_d3.txt"
  run "$WORK/viaman.log" --manifest "$WORK/r14_d3.txt" --quiet
  [ $stubs -eq 16361 ] && [[ "$m" == *"stub_nodes=$(field stub_nodes "$WORK/whole.log") found=1 first_len=127 digest=0x26351547372F4DEB"* ]] && same "$WORK/whole.log" "$WORK/viaman.log" || ok=0
  run "$WORK/from_to.log" --order 14 --from 3-1-6 --to 6-3-4 --quiet; [ "$(field stubs "$WORK/from_to.log")" = 3281 ] || ok=0
  [ $ok = 1 ]
}
t_mismatch() {
  local ck="$WORK/mismatch.ck"; rm -f "$ck" "$ck".*
  run "$WORK/mm1.log" --order 14 --depth 1 --checkpoint "$ck" --quiet
  run "$WORK/mm2.log" --order 14 --depth 2 --checkpoint "$ck" --quiet; local rc=$?
  { [ $rc -ne 0 ] && grep -q 'another selection' "$WORK/mm2.log"; } || return 1
  run "$WORK/mm3.log" --order 14 --depth 2 --checkpoint "$ck" --fresh --quiet
}
baseline() { local o="${1:-15}"; grep -qs "^RESULT" "$WORK/base_$o.log" || run "$WORK/base_$o.log" --order $o --depth 1 --quiet; }
interrupt_test() {
  local o=15; baseline $o; echo "   uninterrupted: $(key "$WORK/base_$o.log")  wall $(field wall_sec "$WORK/base_$o.log") s"
  local kind=$1 ck="$WORK/int_$1.ck" log="$WORK/int_$1.log" a=(--order 15 --depth 1 --checkpoint "$WORK/int_$1.ck" --checkpoint-sec 1 --quiet) ok=1
  rm -f "$ck" "$ck".*
  "${SEARCH[@]}" "${a[@]}" >"$log" 2>&1 & local pid=$!
  sleep "${INT_DELAY:-2.5}"
  case $kind in sigint) kill -INT $pid;; stopfile) : >"$ck.stop";; esac
  wait $pid; local code=$?
  echo "   $kind: exit code $code, status=$(field status "$log") completed=$(field completed "$log")/$(field stubs "$log")"
  [ $code -eq 130 ] && [ "$(field status "$log")" = interrupted ] && [ "$(field completed "$log")" -lt "$(field stubs "$log")" ] || ok=0
  local infl; infl=$(grep -c '^INFL ' "$ck"); echo "   in-flight stub states saved: $infl"; [ "$infl" -gt 0 ] || ok=0
  run "$WORK/int_${kind}_2.log" "${a[@]}"; local rc=$?
  echo "   resumed: $(grep -o 'resumed from checkpoint[^|]*' "$WORK/int_${kind}_2.log" | head -n 1) -> $(key "$WORK/int_${kind}_2.log")"
  same "$WORK/base_$o.log" "$WORK/int_${kind}_2.log" && [ $rc -eq 0 ] && [ $ok = 1 ]
}
t_resume() {
  local o="${KILL_ORDER:-15}"; baseline $o
  local ck="$WORK/kill.ck" a=(--order $o --depth 1 --checkpoint "$WORK/kill.ck" --checkpoint-sec 1 --quiet) i
  rm -f "$ck" "$ck".*; RANDOM=7
  for i in 0 1 2 3 4; do
    "${SEARCH[@]}" "${a[@]}" >"$WORK/kill_$i.log" 2>&1 & local pid=$!
    sleep $((2 + RANDOM % 4)).$((RANDOM % 10))
    if kill -0 $pid 2>/dev/null; then kill -9 $pid; wait $pid 2>/dev/null; echo "   round $((i + 1)): killed"; else wait $pid; echo "   round $((i + 1)): finished early"; break; fi
  done
  run "$WORK/kill_final.log" "${a[@]}"; local rc=$?
  echo "   resumed: $(grep -o 'resumed from checkpoint[^|]*' "$WORK/kill_final.log" | head -n 1) -> $(key "$WORK/kill_final.log")"
  same "$WORK/base_$o.log" "$WORK/kill_final.log" && [ $rc -eq 0 ]
}
t_big() {
  run "$WORK/big.log" --order 17 --depth 2 --quiet; echo "   $(key "$WORK/big.log")"
  [ "$(field stub_nodes "$WORK/big.log")" = 69310147906 ] && [ "$(fld3 "$WORK/big.log")" = "1 199 0xB3BC73A6F04D4567" ]
}
crc_footer() { printf 'FOOTER_CRC32 0x%08X\n' "0x$(gzip -c < "$1" | tail -c8 | head -c4 | od -An -tx4 -v | tr -d ' \n')"; }   # IEEE CRC-32 of a file via its gzip trailer
rewrite_out() { sed '$d' "$1" | sed -e "$3" > "$2.body"; { cat "$2.body"; crc_footer "$2.body"; } > "$2"; rm -f "$2.body"; }   # rewrite_out SRC DST SED-EXPR (footer recomputed)
merge() { MLOG="$WORK/merge_$$_$RANDOM.log"; "$MERGER" --merge "$@" >"$MLOG" 2>&1; MRC=$?; }
t_merge_guards() {
  local rf="$WORK/g14.txt" o=() id ok=1 MERGER="$S" OS="$ROOT/tools/ogr_search/bin/ogr_search"
  "$R" split --order 14 --depth 3 --parts 3 --out "$rf" >/dev/null || return 1
  for id in R0001 R0002 R0003; do run "$WORK/g14_$id.log" --order 14 --ranges "$rf" --range $id --out "$WORK/g14_$id.out" --quiet; o+=("$WORK/g14_$id.out"); done
  merge "${o[@]}"; { [ $MRC -eq 0 ] && grep -q 'found=1 first_len=127 digest=0x26351547372F4DEB' "$MLOG"; } || { echo "   FAIL: disjoint ranges merge"; ok=0; }
  merge "${o[0]}" "${o[0]}"; { [ $MRC -eq 3 ] && grep -q overlap "$MLOG" && ! grep -q RESULT "$MLOG"; } || { echo "   FAIL: the same file twice is refused"; ok=0; }
  merge "${o[@]}" "${o[2]}"; { [ $MRC -eq 3 ] && ! grep -q RESULT "$MLOG"; } || { echo "   FAIL: a range merged twice among others is refused"; ok=0; }
  run "$WORK/g14_d2.log" --order 14 --depth 2 --out "$WORK/g14_d2.out" --quiet
  merge "$WORK/g14_d2.out" "${o[0]}"; { [ $MRC -eq 3 ] && grep -q ancestor "$MLOG"; } || { echo "   FAIL: ancestor/descendant stubs are refused"; ok=0; }
  run "$WORK/g13.log" --order 13 --depth 2 --out "$WORK/g13.out" --quiet
  merge "$WORK/g13.out" "${o[0]}"; { [ $MRC -eq 3 ] && grep -q 'different orders' "$MLOG"; } || { echo "   FAIL: different orders are refused"; ok=0; }
  rewrite_out "${o[0]}" "$WORK/g14_old.out" '/^\(CANON\|ORDER\|PFX\) /d'
  merge "$WORK/g14_old.out" "${o[1]}" "${o[2]}"; { [ $MRC -eq 0 ] && grep -q warning "$MLOG" && grep -q 'RESULT merged' "$MLOG"; } || { echo "   FAIL: old-format file: warning, still merged"; ok=0; }
  rewrite_out "${o[0]}" "$WORK/g14_x.out" 's/0x434A3141/0x5700AEB3/g'
  merge "$WORK/g14_x.out" "${o[1]}"; { [ $MRC -eq 3 ] && grep -q 'another engine/profile' "$MLOG"; } || { echo "   FAIL: a file of another profile is refused"; ok=0; }
  if [ -x "$OS" ] || [ -x "$OS.exe" ]; then
    "$OS" --cache-dir "$CACHE" --threads "$THREADS" --order 14 --ranges "$rf" --range R0001 --out "$WORK/g14_search.out" --quiet >"$WORK/g14_search.log" 2>&1
    merge "$WORK/g14_search.out" "${o[1]}"; { [ $MRC -eq 3 ] && grep -q 'another engine/profile' "$MLOG"; } || { echo "   FAIL: asm merge refuses an ogr_search file"; ok=0; }
    MERGER="$OS"; merge "$WORK/g14_search.out" "${o[0]}"; { [ $MRC -eq 3 ] && grep -q profile "$MLOG"; } || { echo "   FAIL: ogr_search merge refuses an ogr_search + asm file mix"; ok=0; }
  else echo "   (ogr_search not built: cross-engine cases skipped)"; fi
  [ $ok = 1 ]
}
want known && step 'known (orders 14-16)' t_known
want cores && step 'cores' t_cores
want golden20 && step 'golden20' t_golden20
want ranges && step 'ranges' t_ranges
want merge-guards && step 'merge-guards' t_merge_guards
want mismatch && step 'mismatch' t_mismatch
want sigint && step 'sigint' interrupt_test sigint
want stopfile && step 'stopfile' interrupt_test stopfile
want resume && step 'resume' t_resume
want big && step 'big' t_big
if [ $fail -eq 0 ]; then echo "ALL PASS"; exit 0; else echo "$fail step(s) FAILED"; exit 1; fi
