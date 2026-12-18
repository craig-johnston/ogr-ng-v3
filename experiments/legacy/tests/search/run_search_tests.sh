#!/bin/bash
# ogr_search CPU test suite, Linux/bash version of run_search_tests.ps1.
#   CACHE=<table cache dir> CHOOSE16=<seed, only to build a missing cache> THREADS=4 FULL=1 SKIP_BUILD=1 WORK=<dir> NICE="nice -n 19" ./run_search_tests.sh [step ...]
# Steps (default: all): ranges invariance sigint sigterm stopfile resume merge-guards bad-input ckpt-audit      FULL=1 adds order 16 to the invariance step.
#   ranges      depth / --from-to / ogr_ranges ranges select the right stubs; --merge of range outputs = the whole space
#   invariance  canonical_nodes identical for depth 1..3 (and the known totals) on orders 14, 15 (FULL: 16)
#   sigint, sigterm, stopfile   interrupt after 5 s -> exit 130 with in-flight state saved -> resume == uninterrupted
#   resume      SIGKILL at random times (order KILL_ORDER, default 15; 16 gives longer runs on fast hosts) (and during a checkpoint write) + resume == uninterrupted run
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
THREADS="${THREADS:-4}"; NICE="${NICE:-}"
CACHE="${CACHE:-$ROOT/build/cache}"; WORK="${WORK:-$ROOT/build/search_tests}"
mkdir -p "$CACHE" "$WORK"; CACHE="$(cd "$CACHE" && pwd)"; WORK="$(cd "$WORK" && pwd)"
[ -n "${CHOOSE16:-}" ] && [ ! -f "$CACHE/ogr_v31_b16.tables" ] && cp "$CHOOSE16" "$CACHE/choose16.bin"
[ -n "${SKIP_BUILD:-}" ] || { sh "$ROOT/tools/ogr_ranges/build.sh" >"$WORK/build_ranges.log" 2>&1 && bash "$ROOT/tools/ogr_search/build.sh" >"$WORK/build_search.log" 2>&1 || { echo "build failed"; exit 1; }; }
S="$ROOT/tools/ogr_search/bin/ogr_search"; R="$ROOT/tools/ogr_ranges/bin/ogr_ranges"
SEARCH=($NICE "$S" --cache-dir "$CACHE" --threads "$THREADS")
fail=0
step() { local name="$1"; shift; echo "== $name"; local t0=$SECONDS; if "$@"; then echo "   PASS $name ($((SECONDS - t0)) s)"; else echo "   FAIL $name"; fail=$((fail + 1)); fi; }
STEPS=("$@"); [ ${#STEPS[@]} -eq 0 ] && STEPS=(ranges invariance sigint sigterm stopfile resume merge-guards bad-input ckpt-audit)
want() { for s in "${STEPS[@]}"; do [ "$s" = "$1" ] && return 0; done; return 1; }
field() { sed -n 's/.*RESULT engine=.* '"$1"'=\([^ ]*\).*/\1/p' "$2" | tail -n 1; }
key() { echo "canonical=$(field canonical_nodes "$1") stub=$(field stub_nodes "$1") found=$(field found "$1") L=$(field first_len "$1") digest=$(field digest "$1") completed=$(field completed "$1")/$(field stubs "$1")"; }
expect() { local log="$1" ok=1 f v; for f in canonical_nodes:$2 found:$3 first_len:$4 digest:$5; do v=$(field "${f%%:*}" "$log"); [ "$v" = "${f#*:}" ] || { echo "   ${f%%:*}: expected ${f#*:}, got '$v'"; ok=0; }; done; [ $ok = 1 ]; }
declare -A KNOWN=([14]="90996097 1 127 0x26351547372F4DEB" [15]="1134672067 1 151 0x2CD45235C618FF9D" [16]="13083018078 1 177 0xC8E4794B2D2FB47D")
run() { local log="$1"; shift; "${SEARCH[@]}" "$@" >"$log" 2>&1; }

t_ranges() {
  local rf="$WORK/r14.txt" files=() id total=0 n ok=1
  "$R" split --order 14 --depth 3 --parts 3 --out "$rf" >/dev/null || return 1
  for id in R0001 R0002 R0003; do run "$WORK/r14_$id.log" --order 14 --ranges "$rf" --range $id --out "$WORK/r14_$id.out" --quiet; files+=("$WORK/r14_$id.out"); total=$((total + $(field stubs "$WORK/r14_$id.log"))); done
  [ $total -eq 16361 ] || { echo "   stub total $total != 16361"; ok=0; }
  local m; m=$("$S" --merge "${files[@]}"); echo "   merged ranges: $m"
  [[ "$m" == *"canonical_nodes=90996097 stub_nodes=90984850 found=1 first_len=127 digest=0x26351547372F4DEB"* ]] || ok=0
  run "$WORK/from_to.log" --order 14 --from 3-1-6 --to 6-3-4 --quiet; [ "$(field stubs "$WORK/from_to.log")" = 3281 ] || { echo "   --from/--to stubs != 3281"; ok=0; }
  run "$WORK/d2.log" --order 14 --depth 2 --quiet
  [ "$(field canonical_nodes "$WORK/d2.log")" = 90996097 ] && [ "$(field stub_nodes "$WORK/d2.log")" = 90995612 ] && [ "$(field stubs "$WORK/d2.log")" = 630 ] || { echo "   depth 2 mismatch"; ok=0; }
  local ck="$WORK/mismatch.ck"; rm -f "$ck" "$ck".*
  run "$WORK/mm1.log" --order 14 --depth 1 --checkpoint "$ck" --quiet
  run "$WORK/mm2.log" --order 14 --depth 2 --checkpoint "$ck" --quiet; local rc=$?
  { [ $rc -ne 0 ] && grep -q 'different manifest' "$WORK/mm2.log"; } || { echo "   a checkpoint of another selection was not refused"; ok=0; }
  run "$WORK/mm3.log" --order 14 --depth 2 --checkpoint "$ck" --fresh --quiet || { echo "   --fresh failed"; ok=0; }
  [ $ok = 1 ]
}
t_invariance() {
  local ok=1 o d orders=(14 15); [ -n "${FULL:-}" ] && orders+=(16)
  for o in "${orders[@]}"; do for d in 1 2 3; do
    run "$WORK/inv_${o}_$d.log" --order $o --depth $d --quiet
    if expect "$WORK/inv_${o}_$d.log" ${KNOWN[$o]}; then echo "   order $o depth $d: $(key "$WORK/inv_${o}_$d.log") ok"; else echo "   order $o depth $d: $(key "$WORK/inv_${o}_$d.log") MISMATCH"; ok=0; fi
  done; done
  [ $ok = 1 ]
}
interrupt_test() {   # kind = sigint | sigterm | stopfile
  local kind=$1 ck="$WORK/int_$1.ck" log="$WORK/int_$1.log" a=(--order 15 --depth 1 --checkpoint "$WORK/int_$1.ck" --checkpoint-sec 1 --quiet)
  rm -f "$ck" "$ck".*
  "${SEARCH[@]}" "${a[@]}" >"$log" 2>&1 & local pid=$!
  sleep 5
  case $kind in sigint) kill -INT $pid;; sigterm) kill -TERM $pid;; stopfile) : >"$ck.stop";; esac
  wait $pid; local code=$? ok=1
  echo "   $kind: exit code $code, status=$(field status "$log") completed=$(field completed "$log")/$(field stubs "$log")"
  [ $code -eq 130 ] && [ "$(field status "$log")" = interrupted ] && [ "$(field completed "$log")" -lt "$(field stubs "$log")" ] || ok=0
  local infl; infl=$(grep -c '^INFL ' "$ck"); echo "   in-flight stub states saved: $infl"; [ "$infl" -gt 0 ] || ok=0
  run "$WORK/int_${kind}_2.log" "${a[@]}"; local rc=$?
  echo "   resumed: $(grep -o 'resumed from checkpoint[^|]*' "$WORK/int_${kind}_2.log" | head -n 1)"
  expect "$WORK/int_${kind}_2.log" ${KNOWN[15]} && [ $rc -eq 0 ] && [ $ok = 1 ]
}
t_resume() {
  local ko="${KILL_ORDER:-15}"
  local ck="$WORK/kill.ck" a=(--order $ko --depth 1 --checkpoint "$WORK/kill.ck" --checkpoint-sec 1 --quiet) i kinds=(hard hard-during-write hard) extra
  rm -f "$ck" "$ck".*
  RANDOM=7
  for i in 0 1 2 3 4 5; do
    extra=(); [ "${kinds[$((i % 3))]}" = hard-during-write ] && extra=(--write-delay-ms 60)
    "${SEARCH[@]}" "${a[@]}" "${extra[@]}" >"$WORK/kill_$i.log" 2>&1 & local pid=$!
    sleep $((2 + RANDOM % 5)).$((RANDOM % 10))
    if kill -0 $pid 2>/dev/null; then kill -9 $pid; wait $pid 2>/dev/null; echo "   round $((i + 1)) (${kinds[$((i % 3))]}): killed"; else wait $pid; echo "   round $((i + 1)): finished early"; break; fi
  done
  run "$WORK/kill_final.log" "${a[@]}"; local rc=$?
  echo "   resumed: $(grep -o 'resumed from checkpoint[^|]*' "$WORK/kill_final.log" | head -n 1)"
  expect "$WORK/kill_final.log" ${KNOWN[$ko]} && [ $rc -eq 0 ]
}
# --- merge guards, bad input, checkpoint audit (bash versions of the ps1 steps) ---
crc_footer() {   # prints 'FOOTER_CRC32 0xXXXXXXXX' for the file $1 (IEEE CRC-32 = the CRC-32 field of its gzip image)
  printf 'FOOTER_CRC32 0x%08X\n' "0x$(gzip -c < "$1" | tail -c8 | head -c4 | od -An -tx4 -v | tr -d ' \n')"
}
rewrite_out() {  # rewrite_out SRC DST SED-EXPR: applies the sed expression to the lines before the footer and recomputes the CRC footer
  sed '$d' "$1" | sed -e "$3" > "$2.body"
  { cat "$2.body"; crc_footer "$2.body"; } > "$2"; rm -f "$2.body"
}
merge() { MLOG="$WORK/merge_$$_$RANDOM.log"; "$S" --merge "$@" >"$MLOG" 2>&1; MRC=$?; }   # sets MRC and MLOG (stdout + stderr)
gate() { local cond=$1; shift; if [ "$cond" != 0 ]; then echo "   FAIL: $*"; return 1; fi; return 0; }
t_merge_guards() {
  local rf="$WORK/g14.txt" o=() id ok=1
  "$R" split --order 14 --depth 3 --parts 3 --out "$rf" >/dev/null || return 1
  for id in R0001 R0002 R0003; do run "$WORK/g14_$id.log" --order 14 --ranges "$rf" --range $id --out "$WORK/g14_$id.out" --quiet; o+=("$WORK/g14_$id.out"); done
  merge "${o[@]}"; grep -q 'canonical_nodes=90996097 stub_nodes=90984850 found=1 first_len=127 digest=0x26351547372F4DEB profile=B16' "$MLOG" || { echo "   FAIL: disjoint ranges merge exactly"; ok=0; }
  merge "${o[0]}" "${o[0]}"; { [ $MRC -eq 3 ] && grep -q overlap "$MLOG" && ! grep -q RESULT "$MLOG"; } || { echo "   FAIL: the same file twice is refused"; ok=0; }
  merge "${o[@]}" "${o[1]}"; { [ $MRC -eq 3 ] && ! grep -q RESULT "$MLOG"; } || { echo "   FAIL: a range merged twice among others is refused"; ok=0; }
  run "$WORK/g14_d2.log" --order 14 --depth 2 --out "$WORK/g14_d2.out" --quiet
  merge "$WORK/g14_d2.out" "${o[0]}"; { [ $MRC -eq 3 ] && grep -q ancestor "$MLOG"; } || { echo "   FAIL: ancestor/descendant stubs are refused"; ok=0; }
  # no ancestor information: stop_on_first stubs
  "$S" --order 14 --ranges "$rf" --range R0001 --write-manifest "$WORK/g14_m.txt" --list >/dev/null
  sed -e '/^[0-9]/s/ 0$/ 1/' "$WORK/g14_m.txt" > "$WORK/g14_stop1.txt"
  run "$WORK/g14_s1.log" --order 14 --manifest "$WORK/g14_stop1.txt" --out "$WORK/g14_s1.out" --quiet
  [ "$(field canonical_nodes "$WORK/g14_s1.log")" = "n/a" ] || { echo "   FAIL: stop_on_first run reports canonical n/a"; ok=0; }
  grep -q '^CANON 0$' "$WORK/g14_s1.out" && ! grep '^REC ' "$WORK/g14_s1.out" | grep -qv ' -1$' || { echo "   FAIL: no-ANC file has CANON 0 and root_counted -1 on every REC"; ok=0; }
  merge "$WORK/g14_s1.out" "${o[1]}" "${o[2]}"; { [ $MRC -eq 0 ] && grep -q 'canonical_nodes=n/a' "$MLOG" && grep -q 'stub_nodes=90984850' "$MLOG"; } || { echo "   FAIL: no-ANC input makes canonical n/a"; ok=0; }
  # old-format file (no CANON/ORDER/PFX lines)
  rewrite_out "${o[0]}" "$WORK/g14_old.out" '/^\(CANON\|ORDER\|PFX\) /d'
  merge "$WORK/g14_old.out" "${o[1]}" "${o[2]}"; { [ $MRC -eq 0 ] && grep -q 'canonical_nodes=n/a' "$MLOG" && grep -q 'stub_nodes=90984850' "$MLOG"; } || { echo "   FAIL: old-format file: canonical n/a"; ok=0; }
  # profiles
  rewrite_out "${o[0]}" "$WORK/g14_b18.out" 's/0x5700AEB3/0x5981FC5F/g'
  merge "$WORK/g14_b18.out" "${o[1]}"; { [ $MRC -eq 3 ] && grep -q profile "$MLOG" && ! grep -q RESULT "$MLOG"; } || { echo "   FAIL: B16 + B18 files are refused"; ok=0; }
  merge "$WORK/g14_b18.out"; { [ $MRC -eq 0 ] && grep -q 'profile=B18' "$MLOG"; } || { echo "   FAIL: a B18 file alone is read as B18"; ok=0; }
  rewrite_out "${o[0]}" "$WORK/g14_x.out" 's/0x5700AEB3/0x12345678/g'
  merge "$WORK/g14_x.out"; { [ $MRC -eq 3 ] && grep -q 'unknown spec profile' "$MLOG"; } || { echo "   FAIL: unknown profile is refused"; ok=0; }
  rewrite_out "${o[0]}" "$WORK/g14_mix.out" '/^REC 5 /s/0x5700AEB3/0x5981FC5F/'
  merge "$WORK/g14_mix.out"; { [ $MRC -eq 3 ] && grep -q profile "$MLOG"; } || { echo "   FAIL: one REC of another profile inside a file is refused"; ok=0; }
  run "$WORK/g13.log" --order 13 --depth 2 --out "$WORK/g13.out" --quiet
  merge "$WORK/g13.out" "${o[0]}"; { [ $MRC -eq 3 ] && grep -q 'different orders' "$MLOG"; } || { echo "   FAIL: different orders are refused"; ok=0; }
  cp "${o[0]}" "$WORK/g14_bad.out"; printf 'X' | dd of="$WORK/g14_bad.out" bs=1 seek=200 conv=notrunc 2>/dev/null
  merge "$WORK/g14_bad.out"; [ $MRC -eq 2 ] || { echo "   FAIL: a damaged file is refused (exit 2)"; ok=0; }
  merge "$WORK/nonexistent.out"; [ $MRC -eq 2 ] || { echo "   FAIL: a missing file is refused (exit 2)"; ok=0; }
  [ $ok = 1 ]
}
t_bad_input() {
  local ok=1
  echo '1 14/3-0-5 0' > "$WORK/bad_m.txt"; rm -f "$WORK/bad.out"
  run "$WORK/bad.log" --order 14 --manifest "$WORK/bad_m.txt" --out "$WORK/bad.out" --quiet; local rc=$?
  { [ $rc -eq 5 ] && [ "$(field canonical_nodes "$WORK/bad.log")" = "n/a" ] && grep -q rejected "$WORK/bad.log" && [ ! -e "$WORK/bad.out" ]; } || { echo "   FAIL: rejected stub: exit 5, canonical n/a, no --out (rc=$rc)"; ok=0; }
  printf '1 14/3-1-5 0\n1 14/3-1-6 0\n' > "$WORK/dup_m.txt"; run "$WORK/dup.log" --order 14 --manifest "$WORK/dup_m.txt" --quiet; rc=$?
  { [ $rc -eq 1 ] && grep -q twice "$WORK/dup.log"; } || { echo "   FAIL: duplicate stub id is refused"; ok=0; }
  printf '1 14/3-1-5 0\n2 14/3-1 0\n' > "$WORK/ovl_m.txt"; run "$WORK/ovl.log" --order 14 --manifest "$WORK/ovl_m.txt" --quiet; rc=$?
  { [ $rc -eq 1 ] && grep -q 'not disjoint' "$WORK/ovl.log"; } || { echo "   FAIL: overlapping stubs are refused"; ok=0; }
  printf '1 14/3-1-5 0\ngarbage\n' > "$WORK/mal_m.txt"; run "$WORK/mal.log" --order 14 --manifest "$WORK/mal_m.txt" --quiet; rc=$?
  { [ $rc -eq 1 ] && grep -q 'malformed manifest' "$WORK/mal.log"; } || { echo "   FAIL: malformed manifest line is refused, not skipped"; ok=0; }
  [ $ok = 1 ]
}
t_ckpt_audit() {   # every periodic checkpoint holds every running stub (unsaved=0, in flight >= min(threads, pending) - 1), a clean stop saves all of them
  local ck="$WORK/audit.ck" log="$WORK/audit.log" ok=1 n=0 bad=0 c t f u line
  rm -f "$ck" "$ck".*
  "${SEARCH[@]}" --order 16 --depth 1 --checkpoint "$ck" --checkpoint-sec 0.3 --stop-after-sec 7 >"$log" 2>&1; local rc=$?
  while read -r c t f u; do
    n=$((n + 1)); local need=$((t - c < THREADS ? t - c : THREADS)); need=$((need - 1))
    { [ "$u" -ne 0 ] || [ "$f" -lt "$need" ]; } && bad=$((bad + 1))
  done < <(sed -n 's/.*\[Checkpoint\] #[0-9]* -> \([0-9]*\)\/\([0-9]*\) stubs completed, \([0-9]*\) in flight, unsaved=\([0-9]*\).*/\1 \2 \3 \4/p' "$log")
  echo "   $n periodic checkpoints, $bad without every running stub"
  [ $n -ge 8 ] && [ $bad -eq 0 ] || ok=0
  local infl; infl=$(grep -c '^INFL ' "$ck"); echo "   exit $rc, $infl INFL records (expected $THREADS)"
  [ $rc -eq 130 ] && [ "$infl" -eq "$THREADS" ] || ok=0
  rm -f "$ck" "$ck".*
  [ $ok = 1 ]
}
want ranges && step 'ranges' t_ranges
want invariance && step 'invariance' t_invariance
want sigint && step 'sigint' interrupt_test sigint
want sigterm && step 'sigterm' interrupt_test sigterm
want stopfile && step 'stopfile' interrupt_test stopfile
want merge-guards && step 'merge-guards' t_merge_guards
want bad-input && step 'bad-input' t_bad_input
want ckpt-audit && step 'ckpt-audit' t_ckpt_audit
want resume && step 'resume' t_resume
if [ $fail -eq 0 ]; then echo 'ALL PASS'; exit 0; else echo "$fail step(s) FAILED"; exit 1; fi
