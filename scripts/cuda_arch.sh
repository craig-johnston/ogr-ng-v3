#!/bin/sh
# Prints the nvcc architecture for the CUDA engine: $CUDA_ARCH if set, else the compute capability of GPU 0 (nvidia-smi), else sm_89.
if [ -n "$CUDA_ARCH" ]; then echo "$CUDA_ARCH"; exit 0; fi
cc=$(nvidia-smi --query-gpu=compute_cap --format=csv,noheader 2>/dev/null | head -n 1 | tr -d '. \r')
case "$cc" in [0-9][0-9]|[0-9][0-9][0-9]) echo "sm_$cc";; *) echo sm_89;; esac
