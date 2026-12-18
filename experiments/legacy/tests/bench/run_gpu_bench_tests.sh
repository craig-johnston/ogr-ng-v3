#!/bin/bash
# ogr_bench GPU test suite, Linux/bash version of run_gpu_bench_tests.ps1. Needs a free CUDA GPU.
#   ARCH=sm_90 CACHE=<dir> SECONDS_=15 GPU=0 THREADS=4 BUILD=1 WORK=<dir> NICE="nice -n 19" ./run_gpu_bench_tests.sh [step ...]
# Steps (default: all): gpu-verify gpu-timed gpu-slices gpu-sigint gpu-repeat all
#   gpu-verify  --engine v31-gpu --verify-only: golden-20 + OGR-30 fixtures in one queue = 46,566,091 nodes, found 7
#   gpu-timed   --engine v31-gpu --seconds N: window N.0x s, nodes counted, no stub finished, JSON has the device facts
#   gpu-slices  quota 8192 vs 262144 (informational)
#   gpu-sigint  SIGINT during the window: clean exit 130 within seconds, JSON interrupted
#   gpu-repeat  three windows: rates within 3 % of each other, window length exact (startup and warm-up excluded)
#   all         --engine all: every engine of the build one after the other, comparison table
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ARCH="${ARCH:-$(sh "$ROOT/scripts/cuda_arch.sh")}"; GPU="${GPU:-0}"; THREADS="${THREADS:-4}"; SECS="${SECONDS_:-15}"; NICE="${NICE:-}"
[ "$THREADS" -gt 4 ] && THREADS=4
CACHE="${CACHE:-$ROOT/build/cache}"; WORK="${WORK:-$ROOT/build/bench_tests}"
mkdir -p "$CACHE" "$WORK"; CACHE="$(cd "$CACHE" && pwd)"; WORK="$(cd "$WORK" && pwd)"
B="$ROOT/tools/ogr_bench/bin/ogr_bench"
[ -z "${BUILD:-}" ] || { bash "$ROOT/tools/ogr_bench/build.sh" "$ARCH" 2>&1 | tail -n 3 | tee "$WORK/build.log"; grep -q "gpu $ARCH" "$WORK/build.log" || { echo "build without the GPU engine"; exit 1; }; }
[ -x "$B" ] || { echo "$B missing: run with BUILD=1 or build it first"; exit 2; }
"$B" --engine v31-gpu --list-stubs 2>&1 | grep -q 'no GPU engine' && { echo 'this build has no GPU engine (nvcc missing?)'; exit 2; }
fail=0
step() { local name="$1"; shift; echo "== $name"; if "$@"; then echo "   PASS"; else echo "   FAIL"; fail=$((fail + 1)); fi; }
STEPS=("$@"); [ ${#STEPS[@]} -eq 0 ] && STEPS=(gpu-verify gpu-timed gpu-slices gpu-sigint gpu-repeat all)
want() { for s in "${STEPS[@]}"; do [ "$s" = "$1" ] && return 0; done; return 1; }
jget() { grep -o "\"$1\":\"\?[^,}\"]*" "$2" | head -n 1 | sed 's/^[^:]*:"\?//'; }
common() { echo --cache-dir "$CACHE" --threads "$THREADS" --gpu "$GPU"; }
bench() { local tag="$1"; shift; $NICE "$B" $(common) "$@" >"$WORK/$tag.out" 2>"$WORK/$tag.err"; }
ge() { awk -v a="$1" -v b="$2" 'BEGIN{exit !(a>=b)}'; }
lt() { awk -v a="$1" -v b="$2" 'BEGIN{exit !(a<b)}'; }

t_verify() { bench gpu_verify --engine v31-gpu --verify-only; local rc=$?; grep -E 'verify|GPU|golden' "$WORK/gpu_verify.out" | sed 's/^/   /'; [ $rc -eq 0 ] && grep -q 'verify: PASS' "$WORK/gpu_verify.out" && grep -q '46,566,091' "$WORK/gpu_verify.out"; }
t_timed() {
  local j="$WORK/gpu_timed.json"; bench gpu_timed --engine v31-gpu --seconds "$SECS" --no-ratio --json "$j"; local rc=$?
  local w nodes rate sc; w=$(jget window_sec "$j"); nodes=$(jget nodes "$j"); rate=$(jget nodes_per_sec "$j"); sc=$(jget stubs_completed "$j")
  echo "   window $w s, nodes $nodes, rate $rate nodes/s, completed stubs $sc, gpu $(jget gpu_name "$j")"
  [ $rc -eq 0 ] && [ "$(jget status "$j")" = ok ] && ge "$w" "$SECS" && lt "$w" "$(awk -v s="$SECS" 'BEGIN{print s + 0.8}')" && [ "$nodes" -gt 0 ] && [ "$sc" = 0 ] && grep -q '"verify":{"ran":true,"pass":true' "$j" && [ -n "$(jget gpu_name "$j")" ]
}
t_slices() {
  local ok=1 q; for q in 8192 262144; do
    bench gpu_q$q --engine v31-gpu --seconds "$SECS" --no-verify --no-ratio --quota $q --json "$WORK/gpu_q$q.json" || ok=0
    echo "   quota $q: $(awk -v r="$(jget nodes_per_sec "$WORK/gpu_q$q.json")" 'BEGIN{printf "%.3f", r/1e9}') Gn/s"; [ "$(jget status "$WORK/gpu_q$q.json")" = ok ] || ok=0
  done; [ $ok = 1 ]
}
t_sigint() {
  local j="$WORK/gpu_sigint.json"; rm -f "$j"
  $NICE "$B" $(common) --engine v31-gpu --seconds 60 --warmup 2 --no-verify --no-ratio --json "$j" >"$WORK/gpu_sigint.out" 2>&1 & local pid=$!
  sleep 8; local t0=$(date +%s.%N); kill -INT $pid; wait $pid; local code=$? ms; ms=$(awk -v a="$t0" -v b="$(date +%s.%N)" 'BEGIN{printf "%d", (b-a)*1000}')
  echo "   exit code $code, stopped $ms ms after the signal, interrupted=$(jget interrupted "$j")"
  [ $code -eq 130 ] && [ "$ms" -lt 8000 ] && [ "$(jget interrupted "$j")" = true ]
}
t_repeat() {
  local r rates=() ok=1
  for r in 1 2 3; do bench gpu_rep$r --engine v31-gpu --seconds "$SECS" --no-verify --no-ratio --json "$WORK/gpu_rep$r.json" || ok=0
    rates+=("$(jget nodes_per_sec "$WORK/gpu_rep$r.json")"); local w; w=$(jget window_sec "$WORK/gpu_rep$r.json"); echo "   run $r: window $w s, ${rates[-1]} nodes/s"
    ge "$w" "$SECS" && lt "$w" "$(awk -v s="$SECS" 'BEGIN{print s + 0.8}')" || ok=0; done
  awk -v a="${rates[0]}" -v b="${rates[1]}" -v c="${rates[2]}" 'BEGIN{m=a; M=a; if(b<m)m=b; if(c<m)m=c; if(b>M)M=b; if(c>M)M=c; exit !((M-m)/M < 0.03)}' || { echo "   rates differ by more than 3 %"; ok=0; }
  [ $ok = 1 ]
}
t_all() {
  bench gpu_all --engine all --seconds "$SECS" --json "$WORK/gpu_all.json"; local rc=$?
  grep -E '^(v31|flege)' "$WORK/gpu_all.out" | sed 's/^/   /'
  [ $rc -eq 0 ] && [ "$(grep -o '"status":"ok"' "$WORK/gpu_all.json" | wc -l)" -ge 2 ] && grep -q '"engine":"v31-gpu","label":"[^"]*","status":"ok"' "$WORK/gpu_all.json"
}
want gpu-verify && step gpu-verify t_verify
want gpu-timed && step gpu-timed t_timed
want gpu-slices && step gpu-slices t_slices
want gpu-sigint && step gpu-sigint t_sigint
want gpu-repeat && step gpu-repeat t_repeat
want all && step all t_all
echo
if [ $fail -eq 0 ]; then echo "TESTS BENCH GPU: ALL PASS"; else echo "TESTS BENCH GPU: $fail step(s) FAILED"; exit 1; fi
