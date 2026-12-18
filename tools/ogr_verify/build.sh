#!/bin/sh
# Builds bin/ogr_verify with g++ (no external data needed to build; it needs the table cache to run).
set -e
cd "$(dirname "$0")"
mkdir -p bin
${CXX:-g++} -O2 -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -w -o bin/ogr_verify ogr_verify.cpp
echo "built tools/ogr_verify/bin/ogr_verify"
