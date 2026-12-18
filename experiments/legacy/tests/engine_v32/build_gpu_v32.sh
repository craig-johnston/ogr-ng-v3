#!/bin/bash
# Builds the v3.2 CUDA engine CLI into <repo>/build/gpu_engine_v32_<arch> (default: detected from nvidia-smi, else sm_89), or only compiles it with "compile".
#   build_gpu_v32.sh [sm_89|sm_90] [compile]        needs nvcc in PATH (or CUDA_HOME/bin)
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SHIM="$ROOT/tools/ogr_dist/legacy/linux_shim"
[ -n "$CUDA_HOME" ] && PATH="$CUDA_HOME/bin:$PATH"
ARCH=""; COMPILE=0
for a in "$@"; do case "$a" in sm_*) ARCH="$a";; compile) COMPILE=1;; esac; done
[ -n "$ARCH" ] || ARCH=$(sh "$ROOT/scripts/cuda_arch.sh")
mkdir -p "$ROOT/build"
XF="-O3,-pthread,-mavx2,-mbmi,-mbmi2,-mlzcnt,-mpopcnt,-w"
if [ $COMPILE = 1 ]; then
  nvcc -O3 -arch=$ARCH -std=c++20 -Xcompiler "$XF" -I"$SHIM" -c "$ROOT/src/gpu/v32_cuda_engine.cu" -o "$ROOT/build/gpu_engine_v32_$ARCH.o"
  echo COMPILE_OK $ARCH; exit 0
fi
nvcc -O3 -arch=$ARCH -std=c++20 -Xcompiler "$XF" -I"$SHIM" "$ROOT/src/gpu/v32_cuda_engine.cu" -o "$ROOT/build/gpu_engine_v32_$ARCH"
echo BUILD_OK $ARCH
