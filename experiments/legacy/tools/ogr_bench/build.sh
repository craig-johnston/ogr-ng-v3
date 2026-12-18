#!/bin/bash
# Builds bin/ogr_bench with g++ (>= 9, C++17, pthreads); the CPU engine header uses MSVC intrinsics, supplied by the Linux shims of
# tools/ogr_dist/legacy. Optional parts are detected: NASM 2.x (flege-asm engine; NASM 3.x does not work), nvcc (CUDA engine).
# Usage: build.sh [noasm] [nogpu] [sm_XY]   (the CUDA architecture defaults to the one of GPU 0, see scripts/cuda_arch.sh)
set -e
cd "$(dirname "$0")"
mkdir -p bin obj
SHIM=../ogr_dist/legacy/linux_shim
ARCH=$(sh ../../scripts/cuda_arch.sh); USE_ASM=1; USE_GPU=1
for a in "$@"; do case "$a" in noasm) USE_ASM=0;; nogpu) USE_GPU=0;; sm_*) ARCH="$a";; esac; done
CXXF="-O3 -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -w -I$SHIM"
DEFS=""; OBJ=""
NASM=${NASM:-nasm}
if [ $USE_ASM = 1 ]; then
  if $NASM -v 2>/dev/null | grep -q "version 2\."; then
    for c in generic sse2 sse2-lzcnt; do $NASM -O5 -f elf64 -I ../../src/asm/ -o obj/cj1_$c.o ../../src/asm/ogrng64-cj1-$c-asm.asm; done
    DEFS="$DEFS -DOGR_BENCH_ASM"; OBJ="obj/cj1_generic.o obj/cj1_sse2.o obj/cj1_sse2-lzcnt.o"
  else echo "[ogr_bench] NASM 2.x not found: building without the flege-asm engine"; fi
fi
if [ $USE_GPU = 1 ] && command -v nvcc >/dev/null 2>&1; then
  g++ $CXXF $DEFS -DOGR_BENCH_GPU -c ogr_bench.cpp -o obj/ogr_bench.o
  g++ $CXXF $DEFS -DOGR_BENCH_GPU -c ogr_bench_v32.cpp -o obj/ogr_bench_v32.o
  g++ $CXXF -c ogr_bench_main.cpp -o obj/ogr_bench_main.o
  if nvcc -O3 -arch=$ARCH -std=c++20 -Xcompiler "-O3,-pthread,-mavx2,-mbmi,-mbmi2,-mlzcnt,-mpopcnt,-w" -Xlinker -z,noexecstack -I$SHIM bench_gpu.cu bench_gpu_v32.cu obj/ogr_bench_main.o obj/ogr_bench.o obj/ogr_bench_v32.o $OBJ -o bin/ogr_bench; then
    echo "BUILD_OK ogr_bench (cpu$DEFS, gpu $ARCH)"; exit 0
  fi
  echo "[ogr_bench] CUDA build failed: building the CPU-only variant"
elif [ $USE_GPU = 1 ]; then echo "[ogr_bench] nvcc not found: building without the CUDA engine (no GPU)"; fi
g++ $CXXF $DEFS ogr_bench_main.cpp ogr_bench.cpp ogr_bench_v32.cpp $OBJ -Wl,-z,noexecstack -o bin/ogr_bench
echo "BUILD_OK ogr_bench (cpu$DEFS, no GPU engine)"
