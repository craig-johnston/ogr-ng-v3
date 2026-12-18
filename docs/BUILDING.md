# Building, testing and benchmarking

Everything builds from this repository alone: no external data and no third-party library. Windows (MSVC) and Linux (g++) are tested; the commands below are the same on both.

## Requirements

| | Windows | Linux |
|---|---|---|
| C++ | Visual Studio 2022 Build Tools (C++ x64 workload) | g++ >= 9 (13.3 tested), C++17 |
| CPU | x86-64 with AVX2, BMI1, BMI2, LZCNT, POPCNT (Haswell or later, Zen) | same; the build scripts pass `-mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt` |
| CUDA engine (optional) | CUDA Toolkit (nvcc), `CUDA_PATH` set; default `sm_89`, `build.cmd gpu sm_90` for Hopper | nvcc on PATH; architecture from `$CUDA_ARCH` or the first GPU (tested: sm_90) |
| FLEGE core for the benchmark (optional) | NASM **2.x** (2.16.03 tested; NASM 3 does not work), `%NASM%` or `nasm` on PATH | NASM 2.x |
| tests | bash (Git Bash) | bash |

## Build

    build.cmd              Windows: all tools (ogr_tables ogr_verify ogr_survey ogr_search ogr_search_asm ogr_ranges ogr_dist ogr_bench)
    ./build.sh             Linux: the same
    build.cmd ogr_search   one tool (each tools/<name>/ has its own build.cmd and build.sh)

`ogr_search` builds the CUDA engine automatically when nvcc is found (`cpu` or `gpu [arch]` as argument forces a choice). `ogr_search_asm` needs NASM; build the others with
`build.cmd ogr_tables ogr_verify ogr_survey ogr_search ogr_ranges ogr_dist ogr_bench` if you have none (the benchmark then skips FLEGE). Executables end up in `tools/<name>/bin`.
Test programs: `tests/engine/build_cpu.cmd` or `tests/engine/build_cpu.sh` (-> `build/engine_tests`, `build/rule_tests`).

## Tables (once)

The engines need the table cache `ogr_b16.tables` (67 MiB, built from the 2 MiB seed shipped in `data/tables`; about 30 to 45 s):

    tools/ogr_tables/bin/ogr_tables build --choose16 data/tables/choose16.bin --cache-dir cache
    tools/ogr_tables/bin/ogr_tables verify --cache-dir cache --choose16 data/tables/choose16.bin

Tools find the cache in `--cache-dir`, else `$OGR_CACHE_DIR`, else `cache/` next to the executable.

## Test

    tests/run_all.sh cache [gpu]          all suites; "gpu" adds the CPU/GPU parity suite and the GPU parts of the tool tests

or one at a time: `tests/engine/run_cpu_tests.sh cache [full]` (fingerprints, golden vectors, node totals independent of the cut, suspend/resume, probes against a brute-force walk, rule tests;
`full` adds orders 15 and 16 and the two coarse panels, about an hour), `tests/engine/run_parity.sh cache` (CPU == GPU on 85 fixed cases), `tests/engine/run_tools_tests.sh cache`
(`GPU=1` for the CUDA parts; tables, verify, bench, search, an order-12 campaign with `ogr_dist`, refusal of results made with another rule set). Results of the last full run on both platforms:
[../tests/STATUS.md](../tests/STATUS.md). `ogr_verify all` is an engine-free second opinion (about a minute with `--quick`).

## Benchmark: FLEGE against OGR-NG v3

    tools/ogr_bench/bin/ogr_bench --cache-dir cache                  OGR-29 panel, FLEGE + CPU + GPU, about 20 s for the slowest
    tools/ogr_bench/bin/ogr_bench --fixture panel30 --json out.json

See [../tools/ogr_bench/README.md](../tools/ogr_bench/README.md). The default priority is below normal; `--normal` gives the upper bound.

## Layout

    src/spec    rules, tables, profile identity (headers, shared by CPU, CUDA and the tools)
    src/cpu     CPU engine (kernel, engine, queue)       src/gpu   CUDA engine       src/asm   the FLEGE assembly cores (comparison and benchmark)
    tools/      ogr_search ogr_dist ogr_ranges ogr_tables ogr_verify ogr_survey ogr_bench ogr_search_asm
    tests/      engine/ (suites, fixed cases, panels)   bench/ (recorded results)
    data/       tables/choose16.bin  profile/ (late bank and certificates)  bench/ (fixtures)  golden/
    docs/       SPEC  OPTIMISATIONS  PROOFS  ASSUMPTIONS  RESULTS  BUILDING
    experiments ideas that were tried and not adopted (EXPERIMENTS.md, and the code behind them)
    lean/       machine-checked proofs (the rules, the late rule, G1 and the completeness of the search; bounds/ lower-bound proofs, with the generator and the checker; the modules are release assets)
