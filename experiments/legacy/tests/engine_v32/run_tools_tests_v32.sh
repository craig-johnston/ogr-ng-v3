#!/bin/bash
# Linux counterpart of run_tools_tests_v32.ps1: --profile v3.2 of the tools (ogr_tables, ogr_search, ogr_verify, ogr_survey, ogr_bench, ogr_dist, ogr_ranges);
# CPU only (plus the GPU engine of ogr_search/ogr_bench when GPU=1), no timing. Build the tools first (tools/*/build.sh).
#   run_tools_tests_v32.sh CACHE_DIR      CACHE_DIR holds ogr_v31_b16.tables and (made by `ogr_tables --profile v3.2 convert`) ogr_v32_b16.tables
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CACHE="$(cd "${1:-$ROOT/../cache}" && pwd)"
W="$ROOT/build/tools_test_v32"; rm -rf "$W"; mkdir -p "$W"
T() { echo "$ROOT/tools/ogr_$1/bin/ogr_$1"; }
fail=0
step() { local name="$1"; shift; echo "== $name"; if "$@"; then echo "   PASS $name"; else echo "   FAIL $name"; fail=$((fail+1)); fi; }
has() { grep -q -E "$1" <<<"$2"; }

t_tables() {
  local d="$W/cache"; mkdir -p "$d" "$W/cross31" "$W/cross32"; cp "$CACHE/ogr_v31_b16.tables" "$d/"
  $(T tables) --profile v3.2 convert --cache-dir "$d" >/dev/null || return 1
  $(T tables) --profile v3.2 verify --quick --cache-dir "$d" >/dev/null || return 1
  has 'fingerprint .*: 0xD6D3B319' "$($(T tables) --profile v3.2 info --cache-dir "$d")" || return 1
  cp "$d/ogr_v32_b16.tables" "$W/cross31/ogr_v31_b16.tables"; cp "$d/ogr_v31_b16.tables" "$W/cross32/ogr_v32_b16.tables"
  $(T tables) verify --quick --cache-dir "$W/cross31" >/dev/null 2>&1 && { echo "   v3.1 loader accepted a v3.2 file"; return 1; }
  $(T tables) --profile v3.2 verify --quick --cache-dir "$W/cross32" >/dev/null 2>&1 && { echo "   v3.2 loader accepted a v3.1 file"; return 1; }
  return 0
}
t_search() {
  local c32="$W/cache" a b
  a=$($(T search) --order 14 --depth 2 --threads 4 --cache-dir "$CACHE" --out "$W/o14_31.out" --quiet 2>&1)
  b=$($(T search) --profile v3.2 --order 14 --depth 2 --threads 4 --cache-dir "$c32" --out "$W/o14_32.out" --quiet 2>&1)
  has 'canonical_nodes=90996097 .*found=1 first_len=127 digest=0x26351547372F4DEB' "$a" || return 1
  has 'canonical_nodes=91058653 .*found=1 first_len=127 digest=0x26351547372F4DEB' "$b" || return 1
  $(T search) --merge "$W/o14_32.out" "$W/o14_31.out" >/dev/null 2>&1 && return 1
  $(T search) --profile v3.2 --merge "$W/o14_32.out" "$W/o14_31.out" >/dev/null 2>&1 && return 1
  has 'canonical_nodes=91058653' "$($(T search) --profile v3.2 --merge "$W/o14_32.out")" || return 1
  if [ "${GPU:-0}" = 1 ]; then
    has 'canonical_nodes=91058653' "$($(T search) --profile v3.2 --engine gpu --order 14 --depth 2 --cache-dir "$c32" --quiet 2>&1)" || return 1
    has 'found=3 first_len=680 digest=0x18D73D592D0073B8' "$($(T search) --profile v3.2 --engine gpu --order 30 --manifest "$ROOT/tests/engine_v32/cases/queue_n30.txt" --allow-overlap --cache-dir "$c32" --quiet 2>&1)" || return 1
  fi
  return 0
}
t_verify() {
  $(T verify) --profile v3.2 all --quick --cache-dir "$W/cache" >"$W/verify32.log" 2>&1 || { tail -5 "$W/verify32.log"; return 1; }
  tail -2 "$W/verify32.log" | sed 's/^/   /'
  $(T verify) spec --quick --cache-dir "$CACHE" >"$W/verify31.log" 2>&1 || { tail -5 "$W/verify31.log"; return 1; }
}
t_survey() {
  has 'v31_nodes=90996118' "$($(T survey) --order 14 --exact --cache-dir "$CACHE" 2>&1)" && has 'v32_nodes=91058674' "$($(T survey) --profile v3.2 --order 14 --exact --cache-dir "$W/cache" 2>&1)"
}
t_bench() {
  has 'verify PASS' "$($(T bench) --engine v31-cpu --verify-only --no-ratio --threads 4 --cache-dir "$CACHE" 2>&1)" && has 'verify PASS' "$($(T bench) --profile v3.2 --engine v32-cpu --verify-only --no-ratio --threads 4 --cache-dir "$W/cache" 2>&1)" || return 1
  if [ "${GPU:-0}" = 1 ]; then has 'v32-gpu .*verify PASS' "$($(T bench) --profile v3.2 --engine v32-gpu --verify-only --no-ratio --cache-dir "$W/cache" 2>&1)" || return 1; fi
  return 0
}
t_ranges() {
  $(T ranges) split --order 14 --depth 3 --parts 2 --out "$W/r31.txt" >/dev/null 2>&1 && $(T ranges) split --profile v3.2 --order 14 --depth 3 --parts 2 --out "$W/r32.txt" >/dev/null 2>&1 || return 1
  ! grep -q '^profile' "$W/r31.txt" && grep -q '^profile v3.2' "$W/r32.txt"
}
t_dist() {
  local v w ok=0 S; S="$(T search)"
  for v in plain screen; do
    w="$W/dist_$v"; mkdir -p "$w"
    printf '%s\n' "order 12" "space_depth 3" "profile v3.2" \
      "template search {bin} {profile} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --threads {threads} --checkpoint-sec {ckpt_sec} --cache-dir {cache}" \
      "machine box1 template=search engine=newcpu threads=2 rate_mnps=50 bin=$S cache=$W/cache" "range A start=- end=- machine=box1" > "$w/config.txt"
    $(T dist) space --profile v3.2 --order 12 --depth 3 --out "$w/m12.txt" >/dev/null
    if [ $v = screen ]; then
      echo "plan_manifest m12.txt" >> "$w/config.txt"
      $(T dist) screen --profile v3.2 --dir "$w" --cert-dir "$ROOT/data/v32" | head -1 | sed 's/^/   /'
      cp "$(ls "$w"/screen/kept_*.txt | head -1)" "$w/kept12.txt"; sed -i 's/^plan_manifest .*/plan_manifest kept12.txt/' "$w/config.txt"
    else echo "plan_manifest m12.txt" >> "$w/config.txt"; fi
    $(T dist) plan --profile v3.2 --dir "$w" --chunks 4 >/dev/null; $(T dist) run --profile v3.2 --dir "$w" --machine box1 --normal >/dev/null 2>&1
    local m; m=$($(T dist) merge --profile v3.2 --dir "$w" 2>&1); echo "   $v: $(grep '^totals:' <<<"$m")"
    has 'VERDICT: COMPLETE' "$m" && has 'found=1 first_len=85 xor_digest=0x9AA13BF0C35FB3CA' "$m" || ok=1
    if [ $v = plain ]; then has 'canonical nodes: 488570' "$m" || ok=1; else has 'canonical nodes: n/a' "$m" && has 'rejected by the host-side screen' "$m" || ok=1; fi
    $(T dist) merge --dir "$w" >/dev/null 2>&1 && ok=1
  done
  return $ok
}
step 'ogr_tables: convert, verify, fingerprint, cross-profile refusal' t_tables
step 'ogr_search: order 14 (v3.1 90,996,097; v3.2 91,058,653), results never merge' t_search
step 'ogr_verify: v3.2 spec + rules (quick), v3.1 spec (quick)' t_verify
step 'ogr_survey: order 14 exact' t_survey
step 'ogr_bench: golden verification of both profiles' t_bench
step 'ogr_ranges: profile tag' t_ranges
step 'ogr_dist: order 12 campaign, plain and screened; v3.1 dist refuses the folder' t_dist
if [ $fail = 0 ]; then echo 'ALL V3.2 TOOL TESTS PASSED'; else echo "$fail V3.2 TOOL TEST(S) FAILED"; exit 1; fi
