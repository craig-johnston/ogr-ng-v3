#!/bin/sh
# Builds bin/ogr_survey with g++ (no external data needed: tables come from the table cache at run time, see README).
set -e
cd "$(dirname "$0")"
mkdir -p bin
${CXX:-g++} -O2 -mpopcnt -std=c++17 -pthread -o bin/ogr_survey ogr_survey_main.cpp ogr_survey.cpp ogr_survey_v32.cpp
echo "built tools/ogr_survey/bin/ogr_survey"
