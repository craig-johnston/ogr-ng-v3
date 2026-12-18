#!/bin/bash
# Builds bin/ogr_search_asm with g++ (>= 9, C++17, pthreads) and NASM 2.x (NOT 3.x; $NASM overrides the nasm in PATH). x86-64 Linux only.
set -e
cd "$(dirname "$0")"
NASM=${NASM:-nasm}
$NASM -v | grep -q "version 2\." || { echo "NASM 2.x required"; exit 1; }
mkdir -p bin obj
ASM=../../src/asm
for c in generic sse2 sse2-lzcnt; do
  $NASM -O5 -f elf64 -I $ASM/ -o obj/cj1_$c.o $ASM/ogrng64-cj1-$c-asm.asm
done
g++ -O3 -std=c++17 -pthread -mpopcnt -w -I../ogr_dist ogr_search_asm.cpp ../ogr_search/work_select.cpp \
    obj/cj1_generic.o obj/cj1_sse2.o obj/cj1_sse2-lzcnt.o -Wl,-z,noexecstack -o bin/ogr_search_asm
echo BUILD_OK ogr_search_asm
