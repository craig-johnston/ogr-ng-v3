#!/bin/bash
# Runs the whole test suite of the final cores and prints one line per suite. Usage: tests/run_all.sh CACHE_DIR [gpu]
#   CACHE_DIR holds ogr_b16.tables and choose16.bin (ogr_tables build --choose16 data/tables/choose16.bin --cache-dir CACHE_DIR)
#   gpu     also runs the CPU/GPU parity suite and the GPU parts of the tool tests (needs a CUDA build of ogr_search and a GPU)
# Build first: ./build.sh (Linux) or build.cmd (Windows), then tests/engine/build_cpu.sh (or build_cpu.cmd). Needs bash (Git Bash on Windows).
here=$(cd "$(dirname "$0")" && pwd)
cache=${1:?usage: run_all.sh CACHE_DIR [gpu]}
fail=0
run() { echo "##### $1"; shift; "$@" || fail=1; }
run "engine, rule, golden, counting, resume tests (CPU)" bash "$here/engine/run_cpu_tests.sh" "$cache"
if [ "$2" = gpu ]; then
  run "CPU == GPU on the 85 fixed cases" bash "$here/engine/run_parity.sh" "$cache"
  GPU=1 run "tools (search, dist, tables, verify, bench)" bash "$here/engine/run_tools_tests.sh" "$cache"
else
  run "tools (search, dist, tables, verify, bench)" bash "$here/engine/run_tools_tests.sh" "$cache"
fi
[ $fail = 0 ] && echo "ALL SUITES PASSED" || { echo "SOME SUITE FAILED"; exit 1; }
