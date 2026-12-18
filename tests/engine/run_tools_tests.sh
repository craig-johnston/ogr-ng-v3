#!/bin/bash
# OGR-NG v3 tool tests: ogr_search and ogr_dist (CPU; GPU as well when GPU=1), cross-profile refusals in both directions, per-order fingerprints.
# Build first: tools/ogr_search/build.cmd [gpu], tools/ogr_dist/build.cmd, and.
#   run_tools_tests.sh CACHE_DIR          CACHE_DIR holds ogr_b16.tables (the table container of OGR-NG v3) and choose16.bin
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CACHE="$(cd "${1:-$ROOT/../cache}" && pwd)"
W="$ROOT/build/tools_test"; rm -rf "$W"; mkdir -p "$W"
EXE=""; [ -f "$ROOT/tools/ogr_search/bin/ogr_search.exe" ] && EXE=".exe"
S33="$ROOT/tools/ogr_search/bin/ogr_search$EXE"; D33="$ROOT/tools/ogr_dist/bin/ogr_dist$EXE"
wp() { if command -v cygpath >/dev/null 2>&1; then cygpath -m "$1"; else echo "$1"; fi; }   # native Windows paths inside config files
CACHEW="$(wp "$CACHE")"; S33W="$(wp "$S33")"
fail=0
step() { local name="$1"; shift; echo "== $name"; if "$@"; then echo "   PASS $name"; else echo "   FAIL $name"; fail=$((fail+1)); fi; }
has() { grep -q -E "$1" <<<"$2"; }

t_search() {
  local a b
  a=$("$S33" --order 14 --depth 2 --threads 4 --cache-dir "$CACHE" --out "$W/o14_33.out" --quiet 2>&1)
  has 'stub_nodes=90777621 .*found=1 first_len=127 digest=0x26351547372F4DEB' "$a" || { echo "   $a"; return 1; }      # = the brute-force whole-tree count of rule_tests/engine_tests probex
  b=$("$S33" --order 14 --depth 3 --threads 4 --cache-dir "$CACHE" --out "$W/o14_33b.out" --quiet 2>&1)
  has 'stub_nodes=90777621 ' "$b" || return 1                                                                          # cut independence
  has 'stub_nodes=90777621' "$("$S33" --merge "$W/o14_33.out")" || return 1
  # the fingerprint of the core is per order: a file of order 14 must not be read as another order's core, the order-29 and order-30 cores print their own
  local f29 f30
  grep -v -E "^(9|10|11) " "$ROOT/tests/engine/cases/queue_n29.txt" > "$W/q29_valid.txt"   # ids 9..11 are the negative cases (rejected by validation, exit 5)
  f29=$("$S33" --order 29 --manifest "$W/q29_valid.txt" --allow-overlap --threads 4 --cache-dir "$CACHE" --out "$W/o29.out" --quiet 2>&1)
  has 'found=3 first_len=623 digest=0x94CA8ABFBC77A5ED' "$f29" || { echo "   $f29"; return 1; }
  grep -q "spec_crc32_le=0xA231A791" "$W/o29.out" || { echo "   order 29 file does not carry 0xA231A791"; return 1; }
  "$S33" --order 30 --manifest "$ROOT/tests/engine/cases/queue_n30.txt" --allow-overlap --threads 4 --cache-dir "$CACHE" --out "$W/o30.out" --quiet >/dev/null 2>&1 || return 1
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
    "$S33" --order 30 --manifest "$ROOT/tests/engine/cases/queue_n30.txt" --allow-overlap --engine $eng --threads 2 --cache-dir "$CACHE" --checkpoint "$W/ck29" --quiet >/dev/null 2>&1 && { echo "   order-30 core ($eng) accepted an order-29 checkpoint"; return 1; }
    has 'resumed from checkpoint' "$("$S33" --order 29 --manifest "$W/q29_valid.txt" --allow-overlap --engine $eng --threads 2 --cache-dir "$CACHE" --checkpoint "$W/ck29" 2>&1)" || { echo "   order-29 core ($eng) did not resume its own checkpoint"; return 1; }
  done
  if [ "${GPU:-0}" = 1 ]; then
    has 'stub_nodes=90777621' "$("$S33" --order 14 --depth 2 --engine gpu --cache-dir "$CACHE" --quiet 2>&1)" || return 1
    has 'found=3 first_len=680 digest=0x18D73D592D0073B8' "$("$S33" --engine gpu --order 30 --manifest "$ROOT/tests/engine/cases/queue_n30.txt" --allow-overlap --cache-dir "$CACHE" --quiet 2>&1)" || return 1
  fi
  return 0
}
t_dist() {
  local v w ok=0
  for v in plain screen; do
    w="$W/dist_$v"; mkdir -p "$w"
    printf '%s
' "order 12" "space_depth 3" "profile v3" \
      "template search {bin} {profile} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --threads {threads} --checkpoint-sec {ckpt_sec} --cache-dir {cache}" \
      "machine box1 template=search engine=newcpu threads=2 rate_mnps=50 bin=$S33W cache=$CACHEW" "range A start=- end=- machine=box1" > "$w/config.txt"
    "$D33" space --profile v3 --order 12 --depth 3 --out "$w/m12.txt" >/dev/null
    if [ $v = screen ]; then
      echo "plan_manifest m12.txt" >> "$w/config.txt"
      "$D33" screen --profile v3 --dir "$w" --cert-dir "$ROOT/data/profile" | head -1 | sed 's/^/   /'
      cp "$(ls "$w"/screen/kept_*.txt | head -1)" "$w/kept12.txt"; sed -i 's/^plan_manifest .*/plan_manifest kept12.txt/' "$w/config.txt"
    else echo "plan_manifest m12.txt" >> "$w/config.txt"; fi
    "$D33" plan --profile v3 --dir "$w" --chunks 4 >/dev/null; "$D33" run --profile v3 --dir "$w" --machine box1 --normal >/dev/null 2>&1
    local m; m=$("$D33" merge --profile v3 --dir "$w" 2>&1); echo "   $v: $(grep '^totals:' <<<"$m")"
    has 'VERDICT: COMPLETE' "$m" && has 'found=1 first_len=85 xor_digest=0x9AA13BF0C35FB3CA' "$m" || ok=1
    if [ $v = plain ]; then has 'total nodes: 486714' "$m" || ok=1; else has 'total nodes: [0-9]' "$m" && has 'rejected by the host-side screen' "$m" || ok=1; fi
  done
  return $ok
}
t_foreign_fingerprint() {
  # a result file whose profile fingerprint is not the core of its order (here: the fingerprint of the base rule set) is refused by --merge
  [ -f "$W/o29.out" ] || return 1
  sed 's/spec_crc32_le=0xA231A791/spec_crc32_le=0xD6D3B319/' "$W/o29.out" > "$W/o29_foreign.out"
  grep -q "0xD6D3B319" "$W/o29_foreign.out" || { echo "   could not fabricate the foreign file"; return 1; }
  "$S33" --merge "$W/o29_foreign.out" >/dev/null 2>&1 && { echo "   merge accepted a foreign fingerprint"; return 1; }
  return 0
}
t_tables() {
  local T="$ROOT/tools/ogr_tables/bin/ogr_tables$EXE" out
  [ -x "$T" ] || { echo "   ogr_tables not built"; return 1; }
  out=$("$T" info --cache-dir "$CACHE" 2>&1)
  has 'order 29 0xA231A791, order 30 0x4BB08FBE' "$out" || { echo "   $out" | head -5; return 1; }
  has 'frozen 0x35A8243D' "$out" || return 1
  out=$("$T" verify --quick --cache-dir "$CACHE" 2>&1)
  has 'protocol CRC 0x35A8243D, structural checks and per-order rebuild OK' "$out" || { echo "   $out" | head -5; return 1; }
}
t_verify() {
  local V="$ROOT/tools/ogr_verify/bin/ogr_verify$EXE" out
  [ -x "$V" ] || { echo "   ogr_verify not built"; return 1; }
  out=$("$V" all --quick --cache-dir "$CACHE" 2>&1)
  has 'OGR_VERIFY \(OGR-NG v3\): PASS' "$out" || { echo "$out" | tail -8; return 1; }
}
t_bench() {
  local B="$ROOT/tools/ogr_bench/bin/ogr_bench$EXE" out
  [ -x "$B" ] || { echo "   ogr_bench not built"; return 1; }
  [ -x "$ROOT/tools/ogr_search_asm/bin/ogr_search_asm$EXE" ] || { echo "   ogr_search_asm not built"; return 1; }
  out=$("$B" --fixture cases29 --engine all --passes 1 --threads 4 --cache-dir "$CACHE" --quiet 2>&1)
  has 'identical in every engine' "$out" || { echo "$out" | tail -12; return 1; }
}
step 'ogr_tables: info (core fingerprints) and quick verify' t_tables
step 'ogr_verify: tables, golden counts, late rule and G1 oracles (quick)' t_verify
step 'ogr_bench: FLEGE, CPU and (if present) GPU engines agree on the OGR-29 fixed cases' t_bench
step 'ogr_search: order 14 (90,777,621 nodes for every cut), per-order fingerprints, 29/30 witnesses, files of two orders never merge' t_search
step 'ogr_dist: order 12 campaign, plain and screened' t_dist
step 'ogr_search: a result file with a foreign profile fingerprint is refused' t_foreign_fingerprint
if [ $fail = 0 ]; then echo 'ALL TOOL TESTS PASSED'; else echo "$fail TOOL TEST(S) FAILED"; exit 1; fi
