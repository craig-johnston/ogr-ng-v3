# Tests

    tests/run_all.sh CACHE_DIR [gpu]     everything below, one line per suite
    tests/engine/                        the suites (bash scripts, C++ test programs, fixed cases, panels)
    tests/bench/                         recorded benchmark results (FLEGE against OGR-NG v3) and the script that turns them into the tables of the main README

What the suites check (details in the script headers; results of the last run on both platforms in [STATUS.md](STATUS.md)):

| Suite | Checks |
|---|---|
| `run_cpu_tests.sh` | core fingerprints; golden vectors (engine = scalar reference node for node, solution sets = an independent reference implementation); canonical-count partition invariance (orders 12 to 14, `full`: 15, 16); suspend/resume chains; probes and canonical accounting against a brute-force walk; rule tests (known optimal rulers, exhaustive pair oracle for G1, deep stubs of orders 16 to 19, `full`: the OGR-29 and OGR-30 panels) |
| `run_parity.sh` | CPU engine == CUDA engine on 85 fixed cases of orders 16 to 30 (stub nodes, found, first length, digest), witnesses 623 and 680 found |
| `run_tools_tests.sh` | `ogr_tables` (cache, fingerprints), `ogr_verify` (tables, golden counts, late-rule and G1 oracles), `ogr_bench` (FLEGE, CPU and GPU agree), `ogr_search` (order-14 canonical total, per-order fingerprints, 29/30 witnesses, files of two orders never merge, checkpoints of the other order refused), `ogr_dist` (an order-12 campaign, plain and screened), foreign fingerprints refused |

The test programs are built with `tests/engine/build_cpu.cmd` or `build_cpu.sh`; the tools with `build.cmd` / `build.sh` at the repository root ([../docs/BUILDING.md](../docs/BUILDING.md)).
`rule_tests` and `engine_tests` take sub-commands (`unit`, `witness`, `oracle`, `solve`, `probes`, `panel`, `golden`, `counts`, `fingerprint`, ...; see the header of each source).
