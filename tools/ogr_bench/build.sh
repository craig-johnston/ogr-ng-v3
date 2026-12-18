#!/bin/sh
# Builds bin/ogr_bench. It only drives the other tools: build tools/ogr_search (build.sh gpu for the CUDA engine) and tools/ogr_search_asm first.
set -e
cd "$(dirname "$0")"
mkdir -p bin
${CXX:-g++} -O2 -std=c++17 -o bin/ogr_bench ogr_bench.cpp
echo "built tools/ogr_bench/bin/ogr_bench"
