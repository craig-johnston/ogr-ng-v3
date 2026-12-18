#!/bin/bash
# Builds the CPU engine test tool and the stub queue into <repo>/build (Linux, g++ >= 9). No external data needed: tables come from the table cache.
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SHIM="$ROOT/tools/ogr_dist/legacy/linux_shim"
mkdir -p "$ROOT/build"
CXXF="-O3 -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -w -I$SHIM"
g++ $CXXF "$ROOT/tests/engine/engine_tests.cpp" -o "$ROOT/build/engine_tests"
g++ $CXXF "$ROOT/src/cpu/stub_queue_v31.cpp" -o "$ROOT/build/stub_queue_v31"
g++ $CXXF "$ROOT/tests/engine/fuzz_tests.cpp" -o "$ROOT/build/fuzz_tests"
echo BUILD_OK
