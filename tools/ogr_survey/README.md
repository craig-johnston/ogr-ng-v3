# ogr_survey: how big is the search tree?

Estimates the total number of nodes of a complete exhaustive search of one order, for two pruning models on the **same random walks**, so that the ratio is paired:

* **FLEGE**: the child-limit rules of the FLEGE 2.0 core of the distributed.net client;
* **OGR-NG v3**: the pruning of this project ([../../docs/SPEC.md](../../docs/SPEC.md): table limits, late price rule, central pair test).

It is a survey tool, not a search: it never looks for rulers. The headline node counts of [../../docs/RESULTS.md](../../docs/RESULTS.md) come from it. For small orders it can also compute exact counts, which is how the
estimator is validated.

## Build

    tools\ogr_survey\build.cmd         (Windows, MSVC)
    sh tools/ogr_survey/build.sh       (Linux, g++)

Output: `tools/ogr_survey/bin/ogr_survey[.exe]`. Nothing external is needed. The tables come from the table cache like in `ogr_verify` (`--cache-dir DIR`, `--choose16 FILE`, `--no-cache`; default
`$OGR_CACHE_DIR`, else `cache` next to the executable; built from the seed `choose16` when missing, see [../ogr_tables/README.md](../ogr_tables/README.md)). With a warm cache the survey starts after about 0.1 s.

## Usage

    ogr_survey --order N [--split S] [--walks W] [--seed X] [--threads T] [--tsv FILE] [--target-len L]
    ogr_survey --order N --exact [--split S] [--walks W] [--threads T]
    ogr_survey --order N --census S [--threads T]
    ogr_survey --selfcheck [--quick] [--threads T]

| Option | Meaning |
|---|---|
| `--order N` | number of marks, 13..30 (OGR-N). |
| `--split S` | depth at which a random walk stops and the exact subtree below it is counted; the part of the tree above depth S is estimated by the walk. Defaults for orders 26 to 30 are the values in the table below, otherwise `N/3`. The tool refuses a split that does not stay above the depth of the central pair test. |
| `--walks W` | number of random walks (rounded up to a multiple of 4: four sampling distributions get equal numbers). Defaults for 26 to 30 are in the table below, otherwise 2000. |
| `--seed X` | random seed. Defaults for orders 26 to 30 are `0x202612060026` to `0x202612060030` (the order as decimal digits read as hex), otherwise `0x202612070000 + N`. The result is a pure function of (order, split, walks, seed, ceiling); it does not depend on `--threads`. |
| `--threads T` | worker threads for the exact subtree counts (default min(4, cores)). |
| `--tsv FILE` | write one line per walk (proposal probability, sampling distribution, depth, stratum, path length, small-difference count, upper-tree terms, exact subtree counts, CPU microseconds). |
| `--target-len L` | override the ceiling (default: the optimal length for N up to 28, the best known ruler for 29 and 30). |
| `--exact` | enumerate everything down to depth S and count the exact subtree of every depth-S prefix, giving exact totals (only for orders where the tree is small, up to about order 15). With `--walks` it also runs the survey at the same split and prints estimate/exact. |
| `--census S` | exact node counts per level down to depth S (cheap for S = 3 even at orders 29 and 30). |
| `--selfcheck` | check the survey's FLEGE counter against the verifier's and against the golden FLEGE node counts. |

Exit code 0 on success, 1 if `--selfcheck` fails, 2 on usage errors.

## What the numbers mean

Node counts are raw counts of search nodes (placed marks, depth 1 to N-2), printed with a unit in the same line (1 Exa-node = 1e18, 1 Peta-node = 1e15, 1 Tera-node = 1e12), for example:

    FLEGE-limit total nodes, one pass : 2.3107e+13 nodes (23.107 Tera-nodes)

* **One pass** is the node count of one complete exhaustive search of the order with the given ceiling, starting from the root. It is not distributed.net's "stats unit" count, and the search is not
  shortened by finding a solution.
* **Design bootstrap [2.5%, 97.5%]** is the percentile interval of 1,000 paired resamples of the walks inside each sampling distribution. It describes the sampling variability of this design; it is not a proven
  95% coverage interval.
* **Full-tree ratio** is FLEGE nodes divided by OGR-NG v3 nodes from the same walks; pairing makes it much less noisy than either total.
* **Strata table**: surviving walks are split into six strata (path length in three groups, times few or many differences below 32). The `HT` columns are Horvitz-Thompson contributions of each stratum to the
  FLEGE total. The top-1% and top-10% shares, the effective sample size (ESS) and the leave-top-1-out numbers show how heavy the tail is: a few rare compact prefixes carry most of the mass, which is why
  the intervals are wide and why the number of walks is fixed in advance.
* The `RESULT` line at the end of a survey is the same data on one machine-readable line; `EXACT` and `COMPARE` lines appear in `--exact` mode.

### Estimator

Each walk starts at the root and, at every depth down to S, picks the next gap among the gaps the FLEGE limit allows, drawn from one of four power-law distributions `q(s) ~ (s+6)^(-alpha)` with
alpha in {0, 0.75, 1.5, 2.25} (walk `i` uses distribution `i mod 4`); the importance weight uses the balance-heuristic mixture of the four. Along the walk the estimator accumulates the weighted number of
FLEGE-legal children at each level and, separately, the number of children that are still alive under the OGR-NG v3 limits (its upper tree is a subset of FLEGE's, so both are estimated on one walk). At depth S the
exact subtree below the prefix is counted by both counters. Total = mean over walks of (upper-tree terms + subtree count / proposal probability). A walk with no legal child before depth S contributes only its
upper-tree terms.

| Quantity | Function | File |
|---|---|---|
| FLEGE child limits (per depth, from `choose16`, plus the midpoint rule) | `build_flege_helper()` | `ogr_survey.cpp` |
| Exact FLEGE subtree nodes below a stub | `solve_flege_with_pch()` | `ogr_survey.cpp` |
| FLEGE nodes of a whole stub (reference implementation used by `ogr_verify`) | `solve_flege_unpruned_nodes()` | `tools/ogr_verify/ref_engine.h` |
| OGR-NG v3 child limit at a node (upper tree) | `compute_canonical_child_limit()`, `CanonicalSpecTables::limit_at()` | `src/spec/canonical_spec.h` |
| Exact OGR-NG v3 subtree nodes below a stub | `solve_cpu_leafbatch(...).nodes` | `tools/ogr_verify/ref_engine.h` |

`solve_flege_with_pch` and `solve_flege_unpruned_nodes` are two independent implementations of the same FLEGE count; `--selfcheck` requires both to agree with each other and with the golden FLEGE node counts
of the 20 core vectors (OGR-25 to 29) and the OGR-30 vectors in `data/golden/golden_values.txt`.

### Validity of the FLEGE model

The FLEGE counts are those of a reference model of the documented FLEGE 2.0 limits. They agree with the golden FLEGE node counts of 24 fixed stubs (`--selfcheck`; the quick variant covers the 11 stubs with at most
3M nodes), and `ogr_bench` shows the production assembly core returning identical solutions on the same stubs. They have not been compared node for node against the production core on identical stubs, so read
"FLEGE nodes" as "nodes of the FLEGE-limit model". The estimator itself is validated against exact counts for small orders (below), and its FLEGE side against distributed.net's exact count for OGR-27.

## Validation on small orders (exact versus estimate)

Reproduce with `ogr_survey --order N --exact --split 4 --walks 2000 --threads 3` (about a minute):

| Order | Exact FLEGE nodes | Exact OGR-NG v3 nodes | Estimate / exact, FLEGE | Estimate / exact, OGR-NG v3 |
|---|---:|---:|---:|---:|
| 13 | 12,719,685 | 9,891,883 | 1.0130 | 1.0179 |
| 14 | 115,452,321 | 90,777,642 | 0.9679 | 0.9706 |

Both exact totals lie inside the design bootstrap interval of the 2,000-walk estimate. (The exact OGR-NG v3 count here is 21 above the node count of `ogr_search`, 90,777,621, because the survey also counts the depth-1 root placements.)

## Reproducing the survey rows of the results

With the defaults (split, walks and seed below) a row is one command, for example

    ogr_survey --order 27 --threads 8 --tsv walks_o27.tsv

| Order | Ceiling | Split | Walks | FLEGE (Exa) | OGR-NG v3 (Exa) | Ratio |
|---|---:|---:|---:|---:|---:|---:|
| 26 | 492 | 8 | 6000 | 0.566 | 0.0722 | 7.84x |
| 27 | 553 | 9 | 8000 | 21.69 | 3.110 | 6.97x |
| 28 | 585 | 9 | 4000 | 58.82 | 4.809 | 12.2x |
| 29 | 623 | 10 | 24000 | 84.20 | 8.160 | 10.3x |
| 30 | 680 | 11 | 24000 | 2,275.8 | 125.4 | 18.2x |

The complete outputs are in [../../tests/bench/results](../../tests/bench/results) (`survey_o26.txt` to `survey_o30.txt`). The FLEGE value for OGR-27 (21.69 Exa) is close to the 22.70 Exa that distributed.net reports
for a single FLEGE pass. Different seeds change the totals (the OGR-29 FLEGE total was 84.2, 89.9 and 92.4 Exa for three seeds, OGR-30 2,276, 2,117 and 2,358) while the ratios stay close.

Run time: the walks of OGR-27 took 191 s on 6 below-normal threads; OGR-28, 29 and 30 took 72 s, 47 s and 17 s on 12 threads. The cost is dominated by the exact subtree counts of the surviving walks, so it scales
with 1/threads. Memory use is small. Do not use `--exact` above order 15.
