#!/bin/bash
# Builds the v3.2 CPU engine test tools and the stub queue into <repo>/build (Linux, g++ >= 9). Same flags as tests/engine/build_cpu.sh.
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SHIM="$ROOT/tools/ogr_dist/legacy/linux_shim"
mkdir -p "$ROOT/build"
CXXF="-O3 -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -w -I$SHIM"
for t in engine_tests_v32 rule_tests_v32 screen_tests_v32 fuzz_tests_v32; do g++ $CXXF "$ROOT/tests/engine_v32/$t.cpp" -o "$ROOT/build/$t" & done
g++ $CXXF "$ROOT/src/cpu/stub_queue_v32.cpp" -o "$ROOT/build/stub_queue_v32" &
wait
echo BUILD_OK
