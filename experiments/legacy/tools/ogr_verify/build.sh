#!/bin/sh
# Builds bin/ogr_verify with g++ (no external data needed: tables come from the table cache at run time, see README).
set -e
cd "$(dirname "$0")"
mkdir -p bin
${CXX:-g++} -O2 -std=c++17 -pthread -o bin/ogr_verify ogr_verify_main.cpp ogr_verify.cpp ogr_verify_v32.cpp
echo "built tools/ogr_verify/bin/ogr_verify"
