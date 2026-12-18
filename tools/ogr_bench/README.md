# ogr_bench: FLEGE against the OGR-NG v3 cores

One command, no data to prepare: it runs the production FLEGE assembly cores (`ogr_search_asm`), the OGR-NG v3 CPU engine and CUDA engine (`ogr_search`) on the same stubs (prefixes of the search tree, the unit of work), with the same
thread count, each to completion, and prints nodes, wall time, nodes/s and the speed-up. Tables and device upload are excluded (the tools report them separately).

    tools\ogr_bench\bin\ogr_bench.exe                                   default: the OGR-29 panel, all engines available, about 20 s for the slowest
    ogr_bench --fixture panel30 --json out.json --normal

Build `tools/ogr_search` (with the CUDA engine if wanted) and `tools/ogr_search_asm` first (`build.cmd` / `build.sh` at the repository root builds everything), then `build.cmd` / `build.sh` here.
The tool finds its siblings from its own path (`--search`, `--search-asm` override). A missing GPU build or GPU is skipped with `--engine all`.

| option | meaning |
|---|---|
| `--fixture panel29\|panel30\|cases29\|cases30` | `data/bench`: coarse panels of the OGR-29 (384 stubs) and OGR-30 (622 stubs) trees, and the fixed cases with known rulers |
| `--order N --manifest FILE` | your own stubs (`<id> <marks>/<d1>-<d2>-... <stop>` lines, one order) |
| `--engine flege\|cpu\|gpu\|all` | default all (the engines run one after the other) |
| `--threads N` | CPU worker threads (default logical cores - 2) |
| `--passes N` / `--seconds S` | repeat the stub set N times; default: chosen from a one-pass FLEGE run so that it takes about S (20) seconds |
| `--gpu INDEX`, `--cache-dir DIR` | CUDA device, table cache |
| `--normal`, `--idle` | priority (default: below normal so the desktop stays usable; `--normal` gives higher rates, compare like with like) |
| `--json FILE` | machine readable result (`tests/bench/results`) |

**What is checked.** All engines must return the same solutions (found, first length, XOR digest), and the CPU and GPU engines must agree node for node; otherwise the exit code is 3. FLEGE counts more nodes
by design (that is the pruning). The output ends with an ESTIMATE of one complete OGR pass on the machine (survey node counts divided by the rate measured here); a panel rate is not the rate of the whole tree,
so read it as a planning figure. FLEGE's assembly cores stop at order 29: for an order-30 fixture its rate is measured on the order-29 panel and no time ratio is printed.

Exit codes: 0 all engines agree, 1 usage, 2 setup error, 3 engines disagree or a run failed, 4 cannot write the JSON file. Results of this repository: [../../tests/bench/results](../../tests/bench/results); `node ../../tests/bench/readme_tables.js` turns them into the README tables.
