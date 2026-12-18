#!/bin/sh
# Builds bin/ogr_tables with g++ (no external data needed).
set -e
cd "$(dirname "$0")"
mkdir -p bin
${CXX:-g++} -O2 -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -o bin/ogr_tables ogr_tables.cpp
echo "built tools/ogr_tables/bin/ogr_tables"
