#!/bin/bash
# Linux counterpart of run_cpu_tests_v32.ps1 (engine-level steps; the kill/resume steps need resume_kill_v32.ps1 and are not part of it).
#   run_cpu_tests_v32.sh [--quick] [CACHE_DIR]      CACHE_DIR holds ogr_v32_b16.tables (default: <repo>/../cache). Exit 0 only if every step passes.
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
QUICK=0; CACHE=""
for a in "$@"; do case "$a" in --quick) QUICK=1;; *) CACHE="$a";; esac; done
[ -n "$CACHE" ] || CACHE="$ROOT/../cache"
B="$ROOT/build"; T="$B/engine_tests_v32"; R="$B/rule_tests_v32"; RUL="$ROOT/data/v32/optimal_rulers.txt"
fail=0
step() { local name="$1"; shift; echo "== $name"; local t0=$(date +%s); if "$@"; then echo "   PASS $name ($(( $(date +%s) - t0 )) s)"; else echo "   FAIL $name"; fail=$((fail+1)); fi; }
rule() { "$R" "$@" --cache-dir "$CACHE" --rulers "$RUL"; }
step "golden-24" "$T" golden "$CACHE"
step "probe failures reported" "$T" probefail 14 --cache-dir "$CACHE"
step "canonical accounting vs brute force (orders 12-13)" bash -c "'$T' probex 12 1 300 4 --cache-dir '$CACHE' && '$T' probex 12 2 300 4 --whole --cache-dir '$CACHE' && '$T' probex 13 11 300 4 --cache-dir '$CACHE' && '$T' probex 13 12 150 4 --whole --cache-dir '$CACHE'"
if [ $QUICK = 1 ]; then ORDERS="14 15"; else ORDERS="14 15 16 17"; fi
for o in $ORDERS; do
  extra=""; [ $o -le 16 ] && extra="--empty"; [ $o -eq 17 ] && extra="--light"
  step "counting invariance order $o" "$T" counts $o 4 "$CACHE" $extra
done
step "suspend/resume chains" bash -c "'$T' resume 14 2 2 '$CACHE' && '$T' resume 15 3 2 '$CACHE'"
step "rule: bank" rule bank
step "rule: AVX2 gate == scalar" rule simd
step "rule: optimal rulers 2..30" rule witness
step "rule: engine == reference on random prefixes / witness suffixes" rule solve
step "rule: strict ceilings" rule strict "$ROOT/tests/engine_v32/cases"
step "host-side screens" "$B/screen_tests_v32" "$ROOT/data/v32" "$ROOT/tests/engine_v32/cases"
step "fuzz: tables and checkpoints" "$B/fuzz_tests_v32" all "$CACHE" $([ $QUICK = 1 ] && echo 150 || echo 400) 7
if [ $fail = 0 ]; then echo "ALL V3.2 CPU ENGINE TESTS PASSED"; else echo "$fail V3.2 CPU ENGINE TEST(S) FAILED"; exit 1; fi
