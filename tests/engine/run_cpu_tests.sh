#!/bin/bash
# OGR-NG v3 CPU test suite (Windows build in build\ by build_cpu.cmd, or a gcc build with the same sources). One templated source, orders 12..30.
#   run_cpu_tests.sh CACHE_DIR [full]    CACHE_DIR holds ogr_b16.tables (the table container of OGR-NG v3); `full` adds orders 15 and 16 and the 29/30 panels
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CACHE="${1:?cache dir}"; FULL="$2"
EXE=""; [ -f "$ROOT/build/engine_tests.exe" ] && EXE=".exe"
ET="$ROOT/build/engine_tests$EXE"; RT="$ROOT/build/rule_tests$EXE"
fail=0
step() { local name="$1"; shift; echo "== $name"; if "$@"; then echo "   PASS $name"; else echo "   FAIL $name"; fail=$((fail+1)); fi; }
export OGR_CACHE_DIR="$CACHE"
t_fp()      { "$ET" fingerprint "$CACHE" | grep -q "order 29: .*fingerprint 0xA231A791" && "$ET" fingerprint "$CACHE" | grep -q "order 30: .*fingerprint 0x4BB08FBE"; }
t_golden()  { "$ET" golden "$CACHE" | tail -1 | grep -q "^PASS golden"; }
t_counts()  { local n; for n in 12 13 14 $FULL_COUNTS; do "$ET" counts $n 4 "$CACHE" --empty | tail -1 | grep -q "^PASS" || return 1; done; }
t_resume()  { "$ET" resume 15 3 4 | tail -1 | grep -q "^PASS" && "$ET" resume 14 3 4 | tail -1 | grep -q "^PASS"; }
t_probex()  { local n; for n in 12 13 14; do "$ET" probex $n 1 300 4 --whole | tail -1 | grep -q "^PASS" || return 1; done; "$ET" probex 13 7 400 4 | tail -1 | grep -q "^PASS" && "$ET" probefail 13 | tail -1 | grep -q "^PASS"; }
t_rules()   { local t; for t in unit witness oracle solve probes; do "$RT" $t --cache-dir "$CACHE" | tail -1 | grep -q "^PASS" || { echo "   rule_tests $t failed"; return 1; }; done; }
t_panels()  { local f; for f in t29 t30; do [ -f "$ROOT/tests/engine/panels/$f.txt" ] || continue; "$RT" panel "$ROOT/tests/engine/panels/$f.txt" 1 --cache-dir "$CACHE" | tail -1 | grep -q "^PASS" || return 1; done; }
FULL_COUNTS=""; [ "$FULL" = full ] && FULL_COUNTS="15 16"
step 'fingerprints of the final cores (29: 0xA231A791, 30: 0x4BB08FBE)' t_fp
step 'golden vectors: engine = scalar reference, solutions = independent reference' t_golden
step "node totals independent of the cut (orders 12 13 14 $FULL_COUNTS)" t_counts
step 'suspend / resume chains' t_resume
step 'probes and carried-prefix accounting against the brute-force walk (explicit rules)' t_probex
step 'rule tests: unit, witnesses, oracle, solutions, probes' t_rules
[ "$FULL" = full ] && step 'coarse panels of orders 29 and 30: engine = reference' t_panels
if [ $fail = 0 ]; then echo 'ALL CPU TESTS PASSED'; else echo "$fail CPU TEST(S) FAILED"; exit 1; fi
