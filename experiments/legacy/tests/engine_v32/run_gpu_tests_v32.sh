#!/bin/bash
# v3.2 GPU engine tests, Linux/bash version (derived from tests/engine/run_gpu_tests.sh; counterpart of run_gpu_tests_v32.ps1). Needs a free CUDA GPU, nvcc and g++.
#   ARCH=sm_90 BUILD=<dir> CACHE=<table cache dir> CHOOSE16=<seed file, only to build a missing cache> SKIP_BUILD=1 NICE="nice -n 19" ./run_gpu_tests.sh [step ...]
# Steps (default: all; each prints PASS/FAIL, exit code 0 only if all pass): verify inflight ctrlc cases invariance hardkill
#   verify      --verify: frozen golden vectors, 32 selftests, 3-solution fixture, GPU == host reference (several minutes: host reference is single threaded)
#   inflight    --test-inflight: interrupt after N slices, resume 4 times, compare with an uninterrupted run
#   ctrlc       SIGINT after CTRLC_DELAY (default 2) s to a 500-stub queue run (the in-process --test-ctrlc is Windows only), then resume: 500 stubs, nodes 12,605,285,782
#   invariance  order 14 as K=2,3,4 manifests through --run-queue: canonical 90,996,097 / found 1 / L 127 / 0x26351547372F4DEB for every cut
#   hardkill    order 16 K=3 queue killed with SIGKILL 3 times at random times and resumed: canonical 13,083,018,078 / L 177 / 0xC8E4794B2D2FB47D
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ARCH="${ARCH:-$(sh "$ROOT/scripts/cuda_arch.sh")}"
BUILD="${BUILD:-$ROOT/build}"; CACHE="${CACHE:-$BUILD/cache}"; NICE="${NICE:-}"
mkdir -p "$BUILD" "$CACHE"; BUILD="$(cd "$BUILD" && pwd)"; CACHE="$(cd "$CACHE" && pwd)"
[ -f "$CACHE/ogr_v32_b16.tables" ] || { echo "no $CACHE/ogr_v32_b16.tables (ogr_tables --profile v3.2 convert --cache-dir DIR)"; exit 1; }
EXE="$BUILD/gpu_engine_v32_$ARCH"; T="$BUILD/gpu_test_tmp"; mkdir -p "$T"
[ -n "${SKIP_BUILD:-}" ] || { bash "$ROOT/tests/engine_v32/build_gpu_v32.sh" "$ARCH" >"$T/build.log" 2>&1 || { tail "$T/build.log"; echo "gpu build failed"; exit 1; }
                             bash "$ROOT/tests/engine_v32/build_cpu_v32.sh" >>"$T/build.log" 2>&1 || { tail "$T/build.log"; echo "cpu build failed"; exit 1; }; }
CPUTOOL="$BUILD/engine_tests_v32"; CPUQUEUE="$BUILD/stub_queue_v32"
fail=0
step() { local name="$1"; shift; echo "== $name"; if "$@"; then echo "   PASS $name"; else echo "   FAIL $name"; fail=$((fail + 1)); fi; }
want() { [ $# -eq 0 ] && return 0; for s in "${STEPS[@]}"; do [ "$s" = "$1" ] && return 0; done; return 1; }
STEPS=("$@"); [ ${#STEPS[@]} -eq 0 ] && STEPS=(verify inflight ctrlc cases invariance hardkill)
BASE=($NICE "$EXE" --cache-dir "$CACHE" --tmp-dir "$T")   # run in the background as "${BASE[@]}" ... & so that $! is the engine itself (kill hits it)
run() { "${BASE[@]}" "$@"; }
totals() { sed -n 's/.*nodes=\([0-9]*\) | canonical_nodes=\([0-9n/a]*\) | found=\([0-9]*\) | first_len=\([0-9-]*\) | sol_digest=\(0x[0-9A-F]*\).*/raw=\1 canonical=\2 found=\3 first_len=\4 digest=\5/p' | tail -n 1; }

t_verify() { run --verify >"$T/verify.log" 2>&1; local rc=$?; grep -E 'PASS|FAIL|FATAL' "$T/verify.log" | cut -c1-160 | sed 's/^/   /'; [ $rc -eq 0 ] && ! grep -qE 'FATAL|FAIL' "$T/verify.log"; }
t_inflight() { run --test-inflight --stubs 40 >"$T/inflight.log" 2>&1; local rc=$?; grep -E 'InflightTest\] reference' "$T/inflight.log" | sed 's/^/   /'; [ $rc -eq 0 ] && grep -q '\[PASS\] in-flight' "$T/inflight.log"; }
t_ctrlc() {
  local ck="$T/ctrlc.ckpt"; rm -f "$ck" "$ck.tmp" "$ck.prev"
  "${BASE[@]}" --run-queue --stubs 500 --ckpt "$ck" --ckpt-sec 30 >"$T/ctrlc1.log" 2>&1 & local pid=$!
  sleep "${CTRLC_DELAY:-2}"; kill -INT $pid; wait $pid; local rc=$?
  grep -E 'Queue Done' "$T/ctrlc1.log" | sed 's/^/   first run: /'
  grep -q 'StoppedEarly=YES' "$T/ctrlc1.log" || { echo "   the run was not interrupted (rc=$rc)"; return 1; }
  run --run-queue --stubs 500 --ckpt "$ck" --ckpt-sec 30 >"$T/ctrlc2.log" 2>&1
  grep -E 'Loaded Ordered|Queue Done' "$T/ctrlc2.log" | sed 's/^/   resume: /'
  local r; r=$(totals <"$T/ctrlc2.log"); echo "   resumed total: $r"
  rm -f "$ck" "$ck.tmp" "$ck.prev"
  run --run-queue --stubs 500 --ckpt "$ck" --ckpt-sec 30 >"$T/ctrlc3.log" 2>&1
  local u; u=$(totals <"$T/ctrlc3.log"); echo "   uninterrupted: $u"
  rm -f "$ck" "$ck.tmp" "$ck.prev"
  grep -q 'Completed=500/500' "$T/ctrlc2.log" && [ -n "$r" ] && [ "$r" = "$u" ]
}
t_invariance() {
  local ref="" k
  for k in 2 3 4; do
    "$CPUTOOL" gen 14 $k "$T/o14k$k.txt" "$CACHE" >/dev/null || return 1
    run --run-queue --manifest "$T/o14k$k.txt" --ckpt "$T/inv$k.ckpt" >"$T/inv$k.log" 2>&1
    local r; r=$(totals <"$T/inv$k.log"); echo "   K=$k $r"; rm -f "$T/inv$k.ckpt"*
    local cut="${r#* }"; [ -z "$ref" ] && ref="$cut"; [ "$cut" = "$ref" ] || { echo "   cut dependent: $cut != $ref"; return 1; }
  done
  [[ "$ref" == canonical=91058653\ found=1\ first_len=127\ digest=0x26351547372F4DEB ]]
}
t_hardkill() {
  "$CPUTOOL" gen 16 3 "$T/o16k3.txt" "$CACHE" >/dev/null || return 1
  local ck="$T/kill.ckpt"; rm -f "$ck" "$ck.tmp" "$ck.prev"
  local a=(--run-queue --manifest "$T/o16k3.txt" --ckpt "$ck" --ckpt-sec 2 --quota 4096) round
  RANDOM=7
  for round in 1 2 3; do
    "${BASE[@]}" "${a[@]}" >"$T/kill_$round.log" 2>&1 & local pid=$!
    sleep $((2 + RANDOM % 6))
    if kill -0 $pid 2>/dev/null; then kill -9 $pid; wait $pid 2>/dev/null; echo "   round $round killed"; else wait $pid; break; fi
  done
  run "${a[@]}" >"$T/kill_final.log" 2>&1
  local r; r=$(totals <"$T/kill_final.log"); echo "   resumed total: $r"
  [[ "$r" == *canonical=12043794152\ found=1\ first_len=177\ digest=0xC8E4794B2D2FB47D ]]
}
want verify && step 'verify (golden consensus, selftests, fixture)' t_verify
want inflight && step 'in-flight save/restore' t_inflight
want ctrlc && step 'SIGINT + resume' t_ctrlc
t_cases() {
  local ok=0 f n ck c g
  for f in "$ROOT"/tests/engine_v32/cases/queue_n*.txt; do
    n=$(basename "$f" .txt); n=${n#queue_n}; ck="$T/cpu_cases_$n.ckpt"; rm -f "$ck"*
    c=$("$CPUQUEUE" --manifest "$f" --state "$ck" --threads 2 --cache-dir "$CACHE" 2>&1 | sed -n 's/.*nodes=\([0-9]*\) | canonical_nodes=\([0-9]*\) | found=\([0-9]*\) | first_len=\([0-9-]*\) | xor_digest=\(0x[0-9A-F]*\).*/\1 \2 \3 \4 \5/p')
    g=$(run --run-queue --manifest "$f" --ckpt "$T/cases_$n.ckpt" 2>&1 | sed -n 's/.*nodes=\([0-9]*\) | canonical_nodes=\([0-9]*\) | found=\([0-9]*\) | first_len=\([0-9-]*\) | sol_digest=\(0x[0-9A-F]*\).*/\1 \2 \3 \4 \5/p')
    if [ -n "$c" ] && [ "$c" = "$g" ]; then echo "   n=$n cpu == gpu ($c)"; else echo "   n=$n DIFFER: cpu [$c] gpu [$g]"; ok=1; fi
    rm -f "$ck"* "$T/cases_$n.ckpt"*
  done
  return $ok
}
want cases && step 'cases: GPU queue == CPU queue per order (nodes, solutions, digest)' t_cases
want invariance && step 'counting invariance (order 14 K=2,3,4: canonical 91,058,653)' t_invariance
want hardkill && step 'hard-kill resume (order 16 K=3: canonical 12,043,794,152)' t_hardkill
if [ $fail -eq 0 ]; then echo 'ALL GPU TESTS PASSED'; exit 0; else echo "$fail GPU TEST(S) FAILED"; exit 1; fi
