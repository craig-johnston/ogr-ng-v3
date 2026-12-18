#!/bin/sh
# Builds bin/ogr_survey with g++ (no external data needed: tables come from the table cache at run time, see README).
set -e
cd "$(dirname "$0")"
mkdir -p bin
${CXX:-g++} -O2 -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -w -o bin/ogr_survey ogr_survey.cpp
echo "built tools/ogr_survey/bin/ogr_survey"
