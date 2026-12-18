#!/bin/bash
# Builds bin/ogr_dist (g++ >= 9, C++17, pthreads). Usage: build.sh [legacy]   ("legacy" also builds the legacy canon probe: needs an AVX2/BMI2 CPU, no external data, see legacy/README.md)
set -e
cd "$(dirname "$0")"
mkdir -p bin
g++ -O2 -std=c++17 -pthread ogr_dist.cpp -o bin/ogr_dist
if [ "$1" = legacy ]; then
  g++ -O3 -std=c++17 -pthread -Ilegacy/linux_shim -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -w legacy/probe/probe_children.cpp -o bin/probe_children
fi
echo BUILD_OK ogr_dist
