# ogr_verify

Independent verification of the OGR-NG v3 rules. It uses only the spec headers, the scalar reference solvers (`ref_engine.h`) and plain integer code; it links no production engine.

    ogr_verify spec  [--quick|--full]   tables and the two core fingerprints, the late-bank file against the embedded bank, prefix-key and rank-screen certificates,
                                        golden counts (scalar reference against the golden values; solution sets against an independent reference implementation)
    ogr_verify rules [--quick|--full]   late price rule oracle and G1 oracle: all rulers of 9..11 marks (--full: 12) up to optimum + 8 in both orientations, the known optimal rulers
                                        2..30; sensitivity checks (a bank made 60 units too strong, a ceiling 8 below the ruler length) must fail
    ogr_verify all   [--quick|--full]
    options: --cache-dir DIR (cache ogr_b16.tables, see ../ogr_tables/README.md)  --choose16 FILE  --no-cache

Exit code 0 = all checks passed, 1 = a check failed, 2 = usage or setup error. `--quick` takes about a minute, `--full` a few minutes.

Build: `build.cmd` (MSVC) or `./build.sh` (g++). The reference solvers: `solve_cpu_leafbatch` (the production rules), `solve_cpu_leafbatch_baseline` (the same without G1; the final rules must visit a subset of
its nodes), `solve_cpu_leafbatch_window` (an independent oracle for solution sets), `solve_flege_unpruned_nodes` (FLEGE node counts).
