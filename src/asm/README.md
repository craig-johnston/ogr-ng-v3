# src/asm - the production FLEGE-pruning assembly cores

Four NASM files, written by Craig Johnston (the author of this repository) for distributed.net's OGR-NG client in 2009 and used there as the
`cj1` AMD64 cores. They implement the FLEGE 2.0 search (a shift-register backtracker over the forward-exclusion bitmap COMP and the used-distance bitmap DIST, table-driven limits) and are
what `tools/ogr_search_asm` runs, as the FLEGE baseline next to `ogr_search`.

| file | purpose |
|---|---|
| `ogrng64-cj1-base.asm` | shared body of the two SSE2 cores (macros; `%include`d) |
| `ogrng64-cj1-generic-asm.asm` | `ogrng64_cycle_256_cj1_generic`: plain x86-64 (scalar 64-bit registers) |
| `ogrng64-cj1-sse2-asm.asm` | `ogrng64_cycle_256_cj1_sse2`: SSE2 (the fastest on most CPUs) |
| `ogrng64-cj1-sse2-lzcnt-asm.asm` | `ogrng64_cycle_256_cj1_sse2_lzcnt`: SSE2 + LZCNT/PEXTRW (needs a CPU with LZCNT) |
| `cj1_core.h` | our own C++ interface: state layout, per-order limit table, start state of a stub, core declarations |

Changes to the assembly files: only the NASM directive `cpu 686` became `cpu x64` (three files), which NASM >= 2.15 requires for 64-bit
registers. Build them with NASM **2.x** (2.16.03 tested; NASM 3.x is not supported): `nasm -O5 -f win64 -D_WINDOWS -I src/asm/` on Windows,
`nasm -O5 -f elf64 -I src/asm/` on Linux. `build.cmd` / `build.sh` of `tools/ogr_search_asm` do this.

`cj1_core.h` contains no code or data of the original client: the structure offsets and the calling convention were read off the
assembly (static asserts in the header), the limit table is computed from our own `choose16` seed table (`tools/ogr_tables`), and the
start state of a stub is rebuilt from the documented meaning of the bitmaps (the bitmaps and limits it produces were compared level by level with independently derived start states).
