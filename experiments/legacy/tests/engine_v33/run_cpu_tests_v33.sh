#!/bin/bash
# v3.3 CPU test suite (Windows build in build\ by build_cpu_v33.cmd, or a gcc build with the same sources). One templated source, orders 12..30.
#   run_cpu_tests_v33.sh CACHE_DIR [full]    CACHE_DIR holds ogr_v32_b16.tables (the v3.3 cores use the v3.2 tables unchanged); `full` adds orders 15 and 16 and the 29/30 panels
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CACHE="${1:?cache dir}"; FULL="$2"
EXE=""; [ -f "$ROOT/build/engine_tests_v33.exe" ] && EXE=".exe"
ET="$ROOT/build/engine_tests_v33$EXE"; RT="$ROOT/build/rule_tests_v33$EXE"
fail=0
step() { local name="$1"; shift; echo "== $name"; if "$@"; then echo "   PASS $name"; else echo "   FAIL $name"; fail=$((fail+1)); fi; }
export OGR_CACHE_DIR="$CACHE"
t_fp()      { "$ET" fingerprint "$CACHE" | grep -q "order 29: .*fingerprint 0x49708AFE" && "$ET" fingerprint "$CACHE" | grep -q "order 30: .*fingerprint 0x4BB08FBE"; }
t_golden()  { "$ET" golden "$CACHE" | tail -1 | grep -q "^PASS golden"; }
t_counts()  { local n; for n in 12 13 14 $FULL_COUNTS; do "$ET" counts $n 4 "$CACHE" --empty | tail -1 | grep -q "^PASS" || return 1; done; }
t_resume()  { "$ET" resume 15 3 4 | tail -1 | grep -q "^PASS" && "$ET" resume 14 3 4 | tail -1 | grep -q "^PASS"; }
t_probex()  { local n; for n in 12 13 14; do "$ET" probex $n 1 300 4 --whole | tail -1 | grep -q "^PASS" || return 1; done; "$ET" probex 13 7 400 4 | tail -1 | grep -q "^PASS" && "$ET" probefail 13 | tail -1 | grep -q "^PASS"; }
t_rules()   { local t; for t in unit witness oracle solve probes; do "$RT" $t --cache-dir "$CACHE" | tail -1 | grep -q "^PASS" || { echo "   rule_tests_v33 $t failed"; return 1; }; done; }
t_panels()  { local f; for f in t29 t30; do [ -f "$ROOT/_internal/work/v32r3/studies/gp/$f.txt" ] || continue; "$RT" panel "$ROOT/_internal/work/v32r3/studies/gp/$f.txt" 1 --cache-dir "$CACHE" | tail -1 | grep -q "^PASS" || return 1; done; }
FULL_COUNTS=""; [ "$FULL" = full ] && FULL_COUNTS="15 16"
step 'fingerprints of the final cores (29: 0x49708AFE, 30: 0x4BB08FBE)' t_fp
step 'golden vectors: engine = scalar reference, solutions = v3.1' t_golden
step "canonical-count partition invariance (orders 12 13 14 $FULL_COUNTS)" t_counts
step 'suspend / resume chains' t_resume
step 'probes and canonical accounting against the brute-force walk (explicit rules)' t_probex
step 'rule tests: unit, witnesses, oracle, solutions, probes' t_rules
[ "$FULL" = full ] && step 'coarse panels of orders 29 and 30: engine = reference' t_panels
if [ $fail = 0 ]; then echo 'ALL V3.3 CPU TESTS PASSED'; else echo "$fail V3.3 CPU TEST(S) FAILED"; exit 1; fi
