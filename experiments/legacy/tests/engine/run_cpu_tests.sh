#!/bin/bash
# CPU engine tests, Linux/bash subset of run_cpu_tests.ps1 (the counting-invariance and kill/resume steps live in tests/search/run_search_tests.sh).
#   CACHE=<table cache dir> CHOOSE16=<seed, only to build a missing cache> THREADS=4 QUICK=1 SKIP_BUILD=1 NICE="nice -n 19" ./run_cpu_tests.sh [step ...]
# Steps (default: all): golden probefail probex fuzz-cache rebuild fuzz-ckpt     (QUICK=1: shorter fuzz runs, no order-14 brute force)
#   golden      frozen golden-20 / OGR-30 node counts
#   probefail   an ancestor rejected by validation is reported as a probe failure (engine and CUDA host replay)
#   probex      canonical accounting vs an independent brute-force walk: orders 12-13 (and 14, whole tree = 90,996,097, unless QUICK)
#   fuzz-cache  table cache: bit flips, truncation, directory perturbation with valid CRCs, self-consistent wrong tables -> clean rejection
#   rebuild     a wrong self-consistent cache is rejected by the engine loader and rebuilt from the seed (about 40 s each)
#   fuzz-ckpt   checkpoint text mutations and tampered in-flight states: no crash, no hang
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
THREADS="${THREADS:-4}"; NICE="${NICE:-}"
CACHE="${CACHE:-$ROOT/build/cache}"
mkdir -p "$CACHE"; CACHE="$(cd "$CACHE" && pwd)"
[ -n "${CHOOSE16:-}" ] && [ ! -f "$CACHE/ogr_v31_b16.tables" ] && cp "$CHOOSE16" "$CACHE/choose16.bin"
[ -n "${SKIP_BUILD:-}" ] || bash "$ROOT/tests/engine/build_cpu.sh" >"$ROOT/build/build_cpu_tests.log" 2>&1 || { tail "$ROOT/build/build_cpu_tests.log"; echo "build failed"; exit 1; }
T="$ROOT/build/engine_tests"; F="$ROOT/build/fuzz_tests"
fail=0
step() { local name="$1"; shift; echo "== $name"; local t0=$SECONDS; if "$@"; then echo "   PASS $name ($((SECONDS - t0)) s)"; else echo "   FAIL $name"; fail=$((fail + 1)); fi; }
STEPS=("$@"); [ ${#STEPS[@]} -eq 0 ] && STEPS=(golden probefail probex fuzz-cache rebuild fuzz-ckpt)
want() { for s in "${STEPS[@]}"; do [ "$s" = "$1" ] && return 0; done; return 1; }
IT=200; [ -n "${QUICK:-}" ] && IT=60
t_golden() { $NICE "$T" golden "$CACHE"; }
t_probefail() { $NICE "$T" probefail 14 --cache-dir "$CACHE"; }
t_probex() {
  $NICE "$T" probex 12 1 300 "$THREADS" --cache-dir "$CACHE" && $NICE "$T" probex 12 2 300 "$THREADS" --whole --cache-dir "$CACHE" &&
  $NICE "$T" probex 13 11 300 "$THREADS" --cache-dir "$CACHE" && $NICE "$T" probex 13 12 150 "$THREADS" --whole --cache-dir "$CACHE" || return 1
  [ -n "${QUICK:-}" ] || $NICE "$T" probex 14 21 300 "$THREADS" --whole --expect 90996097 --cache-dir "$CACHE"
}
t_fuzz_cache() { $NICE "$F" cache "$CACHE" $IT 1; }
t_rebuild() { $NICE "$F" rebuild "$CACHE"; }
t_fuzz_ckpt() { $NICE "$F" ckpt "$CACHE" $IT 1; }
want golden && step 'golden' t_golden
want probefail && step 'probefail' t_probefail
want probex && step 'probex' t_probex
want fuzz-cache && step 'fuzz-cache' t_fuzz_cache
want rebuild && step 'rebuild' t_rebuild
want fuzz-ckpt && step 'fuzz-ckpt' t_fuzz_ckpt
if [ $fail -eq 0 ]; then echo 'ALL PASS'; exit 0; else echo "$fail step(s) FAILED"; exit 1; fi
