#!/bin/bash
cd "$(dirname "$0")"
build() { name="$1"; shift; EXTRA="$*" cmd //c "build_gpu.cmd $name" 2>&1 | grep -i "error"; }
build orig
build idle
build c12 -DCOVER_KMIN=12 -DCOVER_KMAX=12
build r12 -DCOVER_KMIN=12 -DCOVER_KMAX=12 -DCOVER_IMPL=1
for f in 2 3 4 5 6; do build r12f$f -DCOVER_KMIN=12 -DCOVER_KMAX=12 -DCOVER_IMPL=1 -DCOVER_FIRST=$f; done
build r1113f4 -DCOVER_KMIN=11 -DCOVER_KMAX=13 -DCOVER_IMPL=1 -DCOVER_FIRST=4
build r1013f6 -DCOVER_KMIN=10 -DCOVER_KMAX=13 -DCOVER_IMPL=1 -DCOVER_FIRST=6
echo built
