#!/bin/bash
# v3.3 tool tests: ogr_search33 and ogr_dist33 (CPU; GPU as well when GPU=1), cross-profile refusals in both directions, per-order fingerprints.
# Build first: tools/ogr_search33/build.cmd [gpu], tools/ogr_dist33/build.cmd, and (for the refusal tests) the v3.1 / v3.2 tools tools/ogr_search, tools/ogr_dist.
#   run_tools_tests_v33.sh CACHE_DIR      CACHE_DIR holds ogr_v32_b16.tables (the v3.3 cores use the v3.2 tables unchanged)
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CACHE="$(cd "${1:-$ROOT/../cache}" && pwd)"
W="$ROOT/build/tools_test_v33"; rm -rf "$W"; mkdir -p "$W"
EXE=""; [ -f "$ROOT/tools/ogr_search33/bin/ogr_search33.exe" ] && EXE=".exe"
S33="$ROOT/tools/ogr_search33/bin/ogr_search33$EXE"; D33="$ROOT/tools/ogr_dist33/bin/ogr_dist33$EXE"
S32="$ROOT/tools/ogr_search/bin/ogr_search$EXE"; D32="$ROOT/tools/ogr_dist/bin/ogr_dist$EXE"
wp() { if command -v cygpath >/dev/null 2>&1; then cygpath -m "$1"; else echo "$1"; fi; }   # native Windows paths inside config files
CACHEW="$(wp "$CACHE")"; S33W="$(wp "$S33")"
fail=0
step() { local name="$1"; shift; echo "== $name"; if "$@"; then echo "   PASS $name"; else echo "   FAIL $name"; fail=$((fail+1)); fi; }
has() { grep -q -E "$1" <<<"$2"; }

t_search() {
  local a b
  a=$("$S33" --order 14 --depth 2 --threads 4 --cache-dir "$CACHE" --out "$W/o14_33.out" --quiet 2>&1)
  has 'canonical_nodes=90777621 .*found=1 first_len=127 digest=0x26351547372F4DEB' "$a" || { echo "   $a"; return 1; }      # = the brute-force whole-tree count of rule_tests/engine_tests probex
  b=$("$S33" --order 14 --depth 3 --threads 4 --cache-dir "$CACHE" --out "$W/o14_33b.out" --quiet 2>&1)
  has 'canonical_nodes=90777621 ' "$b" || return 1                                                                          # cut independence
  has 'canonical_nodes=90777621' "$("$S33" --merge "$W/o14_33.out")" || return 1
  "$S33" --profile v3.2 --order 14 --depth 2 --cache-dir "$CACHE" --quiet >/dev/null 2>&1 && { echo "   ogr_search33 accepted --profile v3.2"; return 1; }
  if [ -x "$S32" ]; then
    "$S32" --profile v3.2 --order 14 --depth 2 --threads 4 --cache-dir "$CACHE" --out "$W/o14_32.out" --quiet >/dev/null 2>&1 || return 1
    "$S33" --merge "$W/o14_33.out" "$W/o14_32.out" >/dev/null 2>&1 && { echo "   v3.3 merge accepted a v3.2 file"; return 1; }
    "$S32" --profile v3.2 --merge "$W/o14_33.out" >/dev/null 2>&1 && { echo "   v3.2 merge accepted a v3.3 file"; return 1; }
  fi
  # the fingerprint of the core is per order: a file of order 14 must not be read as another order's core, the order-29 and order-30 cores print their own
  local f29 f30
  grep -v -E "^(9|10|11) " "$ROOT/tests/engine_v32/cases/queue_n29.txt" > "$W/q29_valid.txt"   # ids 9..11 are the negative cases (rejected by validation, exit 5)
  f29=$("$S33" --order 29 --manifest "$W/q29_valid.txt" --allow-overlap --threads 4 --cache-dir "$CACHE" --out "$W/o29.out" --quiet 2>&1)
  has 'found=3 first_len=623 digest=0x94CA8ABFBC77A5ED' "$f29" || { echo "   $f29"; return 1; }
  grep -q "spec_crc32_le=0x49708AFE" "$W/o29.out" || { echo "   order 29 file does not carry 0x49708AFE"; return 1; }
  "$S33" --order 30 --manifest "$ROOT/tests/engine_v32/cases/queue_n30.txt" --allow-overlap --threads 4 --cache-dir "$CACHE" --out "$W/o30.out" --quiet >/dev/null 2>&1 || return 1
  grep -q "spec_crc32_le=0x4BB08FBE" "$W/o30.out" || { echo "   order 30 file does not carry 0x4BB08FBE"; return 1; }
  "$S33" --merge "$W/o29.out" "$W/o30.out" >/dev/null 2>&1 && { echo "   merged files of two orders"; return 1; }
  # a checkpoint written by one order's core is refused by the other's, and by a modified fingerprint
  local eng
  for eng in cpu gpu; do
    [ $eng = gpu ] && [ "${GPU:-0}" != 1 ] && continue
    rm -f "$W/ck29" "$W/ck29".* "$W/ck30" "$W/ck32"
    "$S33" --order 29 --manifest "$W/q29_valid.txt" --allow-overlap --engine $eng --threads 2 --cache-dir "$CACHE" --checkpoint "$W/ck29" --quiet >/dev/null 2>&1
    [ -f "$W/ck29" ] || { echo "   no $eng checkpoint written"; return 1; }
    # the order-30 core refuses the order-29 checkpoint; a manifest of order 29 with the same file resumes it
    "$S33" --order 30 --manifest "$ROOT/tests/engine_v32/cases/queue_n30.txt" --allow-overlap --engine $eng --threads 2 --cache-dir "$CACHE" --checkpoint "$W/ck29" --quiet >/dev/null 2>&1 && { echo "   order-30 core ($eng) accepted an order-29 checkpoint"; return 1; }
    has 'resumed from checkpoint' "$("$S33" --order 29 --manifest "$W/q29_valid.txt" --allow-overlap --engine $eng --threads 2 --cache-dir "$CACHE" --checkpoint "$W/ck29" 2>&1)" || { echo "   order-29 core ($eng) did not resume its own checkpoint"; return 1; }
    # a v3.2 checkpoint (same stubs) is refused by the v3.3 core, and a v3.3 checkpoint by the v3.2 tool
    if [ -x "$S32" ]; then
      rm -f "$W/ck32" "$W/ck32".*
      "$S32" --profile v3.2 --order 29 --manifest "$W/q29_valid.txt" --allow-overlap --engine $eng --threads 2 --cache-dir "$CACHE" --checkpoint "$W/ck32" --quiet >/dev/null 2>&1
      [ -f "$W/ck32" ] && { "$S33" --order 29 --manifest "$W/q29_valid.txt" --allow-overlap --engine $eng --threads 2 --cache-dir "$CACHE" --checkpoint "$W/ck32" --quiet >/dev/null 2>&1 && { echo "   v3.3 core ($eng) accepted a v3.2 checkpoint"; return 1; }; }
      "$S32" --profile v3.2 --order 29 --manifest "$W/q29_valid.txt" --allow-overlap --engine $eng --threads 2 --cache-dir "$CACHE" --checkpoint "$W/ck29" --quiet >/dev/null 2>&1 && { echo "   v3.2 tool ($eng) accepted a v3.3 checkpoint"; return 1; }
    fi
  done
  if [ "${GPU:-0}" = 1 ]; then
    has 'canonical_nodes=90777621' "$("$S33" --order 14 --depth 2 --engine gpu --cache-dir "$CACHE" --quiet 2>&1)" || return 1
    has 'found=3 first_len=680 digest=0x18D73D592D0073B8' "$("$S33" --engine gpu --order 30 --manifest "$ROOT/tests/engine_v32/cases/queue_n30.txt" --allow-overlap --cache-dir "$CACHE" --quiet 2>&1)" || return 1
  fi
  return 0
}
t_dist() {
  local v w ok=0
  for v in plain screen; do
    w="$W/dist_$v"; mkdir -p "$w"
    printf '%s
' "order 12" "space_depth 3" "profile v3.3" \
      "template search {bin} {profile} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --threads {threads} --checkpoint-sec {ckpt_sec} --cache-dir {cache}" \
      "machine box1 template=search engine=newcpu threads=2 rate_mnps=50 bin=$S33W cache=$CACHEW" "range A start=- end=- machine=box1" > "$w/config.txt"
    "$D33" space --profile v3.3 --order 12 --depth 3 --out "$w/m12.txt" >/dev/null
    if [ $v = screen ]; then
      echo "plan_manifest m12.txt" >> "$w/config.txt"
      "$D33" screen --profile v3.3 --dir "$w" --cert-dir "$ROOT/data/v32" | head -1 | sed 's/^/   /'
      cp "$(ls "$w"/screen/kept_*.txt | head -1)" "$w/kept12.txt"; sed -i 's/^plan_manifest .*/plan_manifest kept12.txt/' "$w/config.txt"
    else echo "plan_manifest m12.txt" >> "$w/config.txt"; fi
    "$D33" plan --profile v3.3 --dir "$w" --chunks 4 >/dev/null; "$D33" run --profile v3.3 --dir "$w" --machine box1 --normal >/dev/null 2>&1
    local m; m=$("$D33" merge --profile v3.3 --dir "$w" 2>&1); echo "   $v: $(grep '^totals:' <<<"$m")"
    has 'VERDICT: COMPLETE' "$m" && has 'found=1 first_len=85 xor_digest=0x9AA13BF0C35FB3CA' "$m" || ok=1
    if [ $v = plain ]; then has 'canonical nodes: 486714' "$m" || ok=1; else has 'canonical nodes: n/a' "$m" && has 'rejected by the host-side screen' "$m" || ok=1; fi
    # the other profiles' campaign tool refuses the folder (profile line / magic lines)
    if [ -x "$D32" ]; then "$D32" merge --dir "$w" >/dev/null 2>&1 && ok=1; "$D32" merge --profile v3.2 --dir "$w" >/dev/null 2>&1 && ok=1; fi
  done
  return $ok
}
t_dist_refuse() {
  # results of another profile inside a work folder are not merged, in both directions
  [ -x "$D32" ] && [ -x "$S32" ] || return 0
  local w3="$W/dist_plain" w2="$W/dist_v32" S32W; S32W="$(wp "$S32")"; mkdir -p "$w2"
  printf '%s\n' "order 12" "space_depth 3" "profile v3.2" "plan_manifest m12.txt" \
    "template search {bin} {profile} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --threads {threads} --checkpoint-sec {ckpt_sec} --cache-dir {cache}" \
    "machine box1 template=search engine=newcpu threads=2 rate_mnps=50 bin=$S32W cache=$CACHEW" "range A start=- end=- machine=box1" > "$w2/config.txt"
  cp "$w3/m12.txt" "$w2/m12.txt"
  "$D32" plan --profile v3.2 --dir "$w2" --chunks 4 >/dev/null; "$D32" run --profile v3.2 --dir "$w2" --machine box1 --normal >/dev/null 2>&1
  local r2 r3; r2=$(ls "$w2"/results/*.res 2>/dev/null | head -1); r3=$(ls "$w3"/results/*.res 2>/dev/null | head -1)
  [ -n "$r2" ] && [ -n "$r3" ] || { echo "   no result files"; return 1; }
  cp "$r2" "$w3/results/zz_from_v32.res"; cp "$r3" "$w2/results/zz_from_v33.res"
  has "belongs to profile v3.2" "$("$D33" merge --profile v3.3 --dir "$w3" 2>&1)" || { echo "   v3.3 merge did not refuse the v3.2 result"; return 1; }
  has "belongs to profile|never merge|ERROR" "$("$D32" merge --profile v3.2 --dir "$w2" 2>&1)" || { echo "   v3.2 merge did not refuse the v3.3 result"; return 1; }
  rm -f "$w3/results/zz_from_v32.res"
  return 0
}
step 'ogr_search33: order 14 (canonical 90,777,621 cut independent), per-order fingerprints, 29/30 witnesses, v3.2 files never merge' t_search
step 'ogr_dist33: order 12 campaign, plain and screened; ogr_dist refuses the folder' t_dist
step 'ogr_dist33: a v3.2 result in a v3.3 work folder is refused' t_dist_refuse
if [ $fail = 0 ]; then echo 'ALL V3.3 TOOL TESTS PASSED'; else echo "$fail V3.3 TOOL TEST(S) FAILED"; exit 1; fi
