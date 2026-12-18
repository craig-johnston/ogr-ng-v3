#!/bin/bash
# Builds bin/ogr_dist (g++ >= 9, C++17, pthreads).
set -e
cd "$(dirname "$0")"
mkdir -p bin
g++ -O2 -std=c++17 -pthread -DOGR_DIST_SPEC_CHECK ogr_dist.cpp spec_check.cpp -o bin/ogr_dist
echo BUILD_OK ogr_dist
