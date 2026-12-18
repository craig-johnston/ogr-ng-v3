# ogr_search: the CPU and CUDA search cores

`ogr_search` runs the OGR-NG v3 search ([../../docs/SPEC.md](../../docs/SPEC.md)) on a set of stubs and reports exact node counts, solutions and a digest. One executable, one core per
order (OGR-29 and OGR-30 are the production orders; any order 4 to 30 works as a test instance), a multi-threaded CPU engine and a CUDA engine.

    ogr_search --order 20 --depth 3 --threads 8 --checkpoint o20.ck
    ogr_search --order 29 --manifest data/bench/panel_o29.txt --allow-overlap --engine gpu --out o29.out

## Build

    build.cmd [cpu | gpu [sm_89|sm_90]]     Windows, MSVC build tools; with no argument the CUDA engine is built when nvcc is found (CUDA_PATH or PATH)
    ./build.sh [cpu | gpu]                  Linux, g++ >= 9 (x86-64 with AVX2, BMI1/2, LZCNT, POPCNT); nvcc for the CUDA engine, architecture from $CUDA_ARCH or the first GPU

Tables are not part of the build: the executable loads the table cache `ogr_b16.tables` from `--cache-dir` (default `$OGR_CACHE_DIR`, else `cache` next to
the executable). Create it once with `ogr_tables build --choose16 choose16.bin` (see [../ogr_tables/README.md](../ogr_tables/README.md)); `--choose16 FILE` on the first run
builds it too.

## Work selection and options

    work (one of):  --depth K | --manifest FILE | --ranges FILE --range ID[,ID...] | --from PREFIX [--to PREFIX]
    engine:         --engine cpu|gpu (cpu)  --threads N (all cores)  --gpu INDEX (0)  --quota Q (262144, kernel slice per slot)
    checkpoint:     --checkpoint FILE  --checkpoint-sec S (30)  --fresh  --cleanup  --stop-file FILE (or Ctrl+C: the state is saved, exit 130)
    output:         --out FILE  --write-manifest FILE  --list  --quiet
    merge:          --merge OUT1 OUT2 ...   exact totals of disjoint ranges (refuses overlapping stubs, mixed orders and results made with another rule set)
    priority:       --idle | --normal (default: below normal)   --allow-overlap (golden vectors and benchmarks run overlapping stubs on purpose)

Selection by `--depth` / `--ranges` supports orders 4..28; orders 29 and 30 take a manifest (`<id> <marks>/<d1>-<d2>-... <stop_on_first>` per line) from `ogr_dist`.
The last output line is `RESULT engine=... order=... stubs=... completed=... stub_nodes=... found=... first_len=... digest=... wall_sec=... tables_sec=...`; `ogr_bench` and the
test scripts read it. `stub_nodes` is the node count of the selected stubs: it includes the placements above each stub that the stub carries, so it does not depend on how the work is cut and results of different ranges can be added (docs/SPEC.md, section 9).

CPU engine: one worker thread per stub in flight, 128-bit-safe counters, exact state checkpoints. GPU engine: the host sends stubs in groups; the head of every stub is
expanded on the device, so the host does not feed the kernel. A stop request returns the group in flight to the queue (those stubs restart from their root, completed
stubs stay in the checkpoint). `--cpu-workers N` lets host threads share the GPU queue with the reference solver (slow, for tests only).

On a hybrid CPU the largest stubs first and affinity that fills performance-core primaries before efficiency cores and SMT siblings gave +3 to +6% on an i5-13500
([../../experiments/EXPERIMENTS.md](../../experiments/EXPERIMENTS.md)); this is not automatic.

## Tests

[../../tests/engine](../../tests/engine) (`run_cpu_tests.sh`, `run_parity.sh`, `run_tools_tests.sh`); results in [../../tests/STATUS.md](../../tests/STATUS.md).
