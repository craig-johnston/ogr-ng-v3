#!/bin/bash
# Builds bin/ogr_search (g++ >= 9, C++17, x86-64 with AVX2/BMI1/BMI2/LZCNT/POPCNT): the final cores of OGR-NG v3.
#   build.sh          auto: CPU + CUDA engine when nvcc is on PATH, otherwise CPU only
#   build.sh cpu      CPU engine only
#   build.sh gpu      CPU + CUDA engine (architecture from $CUDA_ARCH, else the first GPU, else sm_89)
set -e
cd "$(dirname "$0")"
mkdir -p bin obj
CXXF="-O2 -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -I../ogr_dist"
mode="${1:-auto}"
if [ "$mode" = auto ]; then if command -v nvcc >/dev/null 2>&1; then mode=gpu; else mode=cpu; fi; fi
if [ "$mode" = gpu ]; then
  ARCH=${CUDA_ARCH:-$(sh ../../scripts/cuda_arch.sh)}
  g++ $CXXF -DOGR_SEARCH_GPU -c ogr_search.cpp -o obj/ogr_search.o
  g++ $CXXF -c work_select.cpp -o obj/work_select.o
  nvcc -O3 -arch=$ARCH -std=c++20 -Xcompiler "-O2,-mavx2,-mbmi,-mbmi2,-mlzcnt,-mpopcnt,-pthread" ../../src/gpu/gpu_search.cu obj/ogr_search.o obj/work_select.o -o bin/ogr_search
  echo "BUILD_OK ogr_search (cpu+gpu $ARCH)"
else
  g++ $CXXF ogr_search.cpp work_select.cpp -o bin/ogr_search
  echo "BUILD_OK ogr_search (cpu)"
fi
