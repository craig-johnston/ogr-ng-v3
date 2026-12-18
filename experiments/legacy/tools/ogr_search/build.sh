#!/bin/bash
# Builds bin/ogr_search with g++ (>= 9, C++17, pthreads); the CPU engine header uses MSVC intrinsics, supplied by the Linux shims of
# tools/ogr_dist/legacy. Usage: build.sh [gpu [sm_XY]]   (gpu needs nvcc; the architecture defaults to the one of GPU 0, see scripts/cuda_arch.sh)
set -e
cd "$(dirname "$0")"
mkdir -p bin obj
SHIM=../ogr_dist/legacy/linux_shim
CXXF="-O3 -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -w -I$SHIM -I../ogr_dist"
if [ "$1" = gpu ]; then
  ARCH="${2:-$(sh ../../scripts/cuda_arch.sh)}"
  g++ $CXXF -DOGR_SEARCH_GPU -c ogr_search.cpp -o obj/ogr_search.o
  g++ $CXXF -DOGR_SEARCH_GPU -c ogr_search_v32.cpp -o obj/ogr_search_v32.o
  g++ $CXXF -c ogr_search_main.cpp -o obj/ogr_search_main.o
  g++ $CXXF -c work_select.cpp -o obj/work_select.o
  nvcc -O3 -arch=$ARCH -std=c++20 -Xcompiler "-O3,-pthread,-mavx2,-mbmi,-mbmi2,-mlzcnt,-mpopcnt,-w" -I$SHIM \
       ../../src/gpu/v31_gpu_search.cu ../../src/gpu/v32_gpu_search.cu obj/ogr_search_main.o obj/ogr_search.o obj/ogr_search_v32.o obj/work_select.o -o bin/ogr_search
  echo "BUILD_OK ogr_search (cpu+gpu $ARCH)"
else
  g++ $CXXF ogr_search_main.cpp ogr_search.cpp ogr_search_v32.cpp work_select.cpp -o bin/ogr_search
  echo "BUILD_OK ogr_search (cpu)"
fi
