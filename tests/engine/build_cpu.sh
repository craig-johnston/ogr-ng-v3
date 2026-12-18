#!/bin/bash
# Builds build/engine_tests and build/rule_tests (g++ >= 9, x86-64 with AVX2/BMI1/BMI2/LZCNT/POPCNT).
set -e
cd "$(dirname "$0")/../.."
mkdir -p build
F="-O2 -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -w"
g++ $F tests/engine/engine_tests.cpp -o build/engine_tests
g++ $F tests/engine/rule_tests.cpp -o build/rule_tests
echo BUILD_OK
