#!/bin/bash
# Builds bin/ogr_ranges (g++ >= 9, C++17, pthreads). Shares dist_common.h / dist_core.h with ../ogr_dist.
set -e
cd "$(dirname "$0")"
mkdir -p bin
g++ -O2 -std=c++17 -pthread -I../ogr_dist ogr_ranges.cpp -o bin/ogr_ranges
echo BUILD_OK ogr_ranges
