# Results

Every number here is **measured** (a deterministic count or a timing on one machine), **estimated** (a statistical survey), or **projected** (arithmetic on measured and estimated inputs); the label is
given where it matters. 1 Exa = 10^18 nodes. FLEGE is the search core of the distributed.net client (FLEGE 2.0; the production assembly core `cj-asm-sse2` unless stated). OGR-NG v3 is the
search specified in [SPEC.md](SPEC.md). A *node* is one trial placement of a mark ([SPEC.md](SPEC.md) section 9); a *stub* is a prefix of marks, the unit of work.

The pruning tables and any bound that drops marks use the published optimal lengths for up to 28 marks (assumption A1, [ASSUMPTIONS.md](ASSUMPTIONS.md)); comparison figures for distributed.net's
earlier projects (A2) are as published.

## 1. How big the search is (estimated)

Source: a fixed-size survey of the search tree (a preset number of random walks, all run to completion, 1,000 design-bootstrap replicates) with `ogr_survey`; the raw outputs are in
[../tests/bench/results](../tests/bench/results). The intervals describe the sampling design and do not bound unsampled low-probability tails. Tool: [../tools/ogr_survey/README.md](../tools/ogr_survey/README.md).

| Order (ceiling) | FLEGE, one pass | OGR-NG v3, one pass | Search space removed | Reported by distributed.net (Exa unless stated) |
|---|---:|---:|---:|---|
| 26 (492) | 0.566 Exa [0.50, 0.63] | 0.0722 Exa [0.065, 0.080] | 87.2% (7.8-fold) | 0.540 (derived from its FAQ subspace counts) |
| 27 (553) | 21.69 Exa [18.2, 26.0] | 3.110 Exa [2.64, 3.68] | 85.7% (7.0-fold) | 22.70 exact; 51.78 received over 1,822 days |
| 28 (585) | 58.8 Exa [46.8, 71.5] | 4.81 Exa [3.85, 5.79] | 91.8% (12.2-fold) | 115.57 received over 3,198 days (at least 2 passes) |
| 29 (623) | 84.2 Exa [75.5, 93.7] | 8.16 Exa [7.52, 8.84] | 90.3% (10.3-fold) | not searched |
| 30 (680) | 2,276 Exa [1,965, 2,660] | 125.4 Exa [109.3, 143.1] | 94.5% (18.2-fold) | not searched |

The FLEGE estimate for OGR-27 contains distributed.net's exact single-pass count (22.70 Exa); this checks the FLEGE side of the estimator, not the OGR-NG v3 side. The ratios are tight, but the absolute
totals move with the random seed: three seeds at OGR-29 gave FLEGE totals of 84.2, 89.9 and 92.4 Exa, and at OGR-30 2,276, 2,117 and 2,358 Exa (about 13% between seeds). Exact censuses of the shallow
levels (OGR-28 depth 3: 115,676 prefixes; OGR-29 depth 3: 157,394; OGR-30 depth 3: 267,116) agree with the survey weights within 1.3%. The tail from unsampled prefix classes is unbounded; treat the totals as
planning figures.

## 2. Speed of the cores (measured)

`ogr_bench` runs FLEGE, the CPU core and the GPU core to completion on the same stubs, with the same number of threads, tables and device upload excluded. The stubs are samples of the OGR-29 and OGR-30
trees (384 and 622 stubs, `data/bench`), repeated until the run is long enough to time. Raw files: [../tests/bench/results](../tests/bench/results). The three engines return identical node counts, solution
counts and digests (the XOR of a hash of every ruler found) on every panel.

| Machine | Sample | FLEGE | OGR-NG v3 CPU | OGR-NG v3 GPU |
|---|---|---:|---:|---:|
| i5-13500 (18 threads), RTX 4070 | OGR-29, 384 stubs x 12 | 9.54e9 nodes, 18.5 s (516 Mnodes/s) | 1.53e9 nodes, 8.9 s (171 Mnodes/s) | 1.53e9 nodes, 1.55 s (987 Mnodes/s) |
| i5-13500 (18 threads), RTX 4070 | OGR-30, 622 stubs x 12 | (OGR-29 rate used) | 2.90e9 nodes, 19.6 s (148 Mnodes/s) | 2.90e9 nodes, 3.5 s (834 Mnodes/s) |
| Xeon Platinum 8592+ (22 threads), H200 | OGR-29, 384 stubs x 33 | 2.62e10 nodes, 17.4 s (1,505 Mnodes/s) | 4.21e9 nodes, 8.1 s (522 Mnodes/s) | 4.21e9 nodes, 2.14 s (1,969 Mnodes/s) |
| Xeon Platinum 8592+ (22 threads), H200 | OGR-30, 622 stubs x 33 | (OGR-29 rate used) | 7.97e9 nodes, 17.8 s (447 Mnodes/s) | 7.97e9 nodes, 4.2 s (1,880 Mnodes/s) |

On the OGR-29 sample, OGR-NG v3 visits 1/6.2 as many nodes as FLEGE (the sample is made of large stubs, where the pruning gains less than on the whole tree, so this is lower than the survey's
10.3x). Its CPU core finishes 2.1x faster than FLEGE and its GPU core 8x to 12x faster. FLEGE's assembly cores stop at order 29, so its OGR-29 rate is used for OGR-30. One pinned performance core of the i5
runs FLEGE at 106 Mnodes/s (the `dnetc -bench` figure of the core in this repository).

## 3. Time for a whole pass (projected)

Time = nodes in the whole tree (section 1) divided by the rate (section 2); `node tests/bench/readme_tables.js [machine]` prints the tables. OGR-28 uses the rates of the OGR-29 sample. One pass only, in years of
continuous running. **"CPU" means all the worker threads of the CPU named (18 on the i5-13500, 22 on the Xeon); "GPU" means one card.**

| Machine | | FLEGE (CPU) | OGR-NG v3 (CPU) | OGR-NG v3 (GPU) |
|---|---|---:|---:|---:|
| i5-13500 + RTX 4070 | OGR-28 | 3,610 years | 890 years (75% less time than FLEGE) | 155 years (96% less) |
| | OGR-29 | 5,170 years | 1,510 years (71% less) | 260 years (95% less) |
| | OGR-30 | 139,800 years | 26,900 years (81% less) | 4,770 years (97% less) |
| Xeon 8592+ + H200 | OGR-28 | 1,240 years | 290 years (76% less time than FLEGE) | 77 years (94% less) |
| | OGR-29 | 1,770 years | 495 years (72% less) | 130 years (93% less) |
| | OGR-30 | 47,900 years | 8,880 years (81% less) | 2,110 years (96% less) |

Read these as planning figures: the survey intervals are about +-10% (OGR-29) and +-15% (OGR-30), the rate on a sample of stubs is not exactly the rate on the whole tree (a GPU is slower on
small stubs), and they exclude a second pass for redundancy (the OGR-28 campaign did at least two).

For scale: a project that wanted OGR-29 done in one year on RTX 4070 class GPUs would need about 260 of them; OGR-30 about 4,800. FLEGE needs about 25,000 single performance-core-years for OGR-29 and
680,000 for OGR-30.

## 4. Complete searches of small orders (measured)

Complete exhaustive searches, cut into stubs at depth K, run with the OGR-NG v3 CPU core (`ogr_search`) and with FLEGE (`ogr_search_asm`) on the same machine. FLEGE's node totals are sums of the per-stub counts of one cut, so they depend slightly on K; the node counts of OGR-NG v3 do not (see [SPEC.md](SPEC.md) section 9).

| Order (ceiling) | Cut | FLEGE nodes | OGR-NG v3 nodes | Fewer nodes | Rulers found | Digest (same for both) |
|---|---|---:|---:|---:|---|---|
| 17 (199) | K=2, 781 stubs | 69,310,147,906 | 43,341,871,592 | 1.60x | 1, length 199 | `0xB3BC73A6F04D4567` |
| 18 (216) | K=3, 18,613 stubs | 95,036,960,533 | 42,296,306,463 | 2.25x | 1, length 216 | `0xBE612A9498090DCF` |
| 19 (246) | K=2, 922 stubs | 907,174,242,750 | 399,708,061,333 | 2.27x | 1, length 246 | `0x0C3862782C8EA23D` |

Both found exactly the published optimal ruler and nothing shorter. The node reduction grows with the order (1.6x at 17, 2.2x at 18, 2.3x at 19, 7x to 18x at orders 26 to 30). At these small orders the CPU core is slower per node than FLEGE (215 to 260 Mnodes/s
on 8 to 14 threads against 545 Mnodes/s for FLEGE; the FLEGE figure for order 19 is from an earlier run of the same core), so on a CPU it only pays off from the large orders on; the benchmark in section 2 and the whole-tree estimates in section 3 are for the orders that matter.

## 5. Fixtures and agreement between engines (measured)

- **Golden vectors**: 24 stubs of orders 25 to 30. The CPU engine equals the scalar reference node for node; found, first length and digest equal an independent reference's. Totals: 59,315,237 nodes for the
  twenty vectors of orders 25 to 29 and 1,784,765 for the four OGR-30 vectors, 7 solutions.
- **Fixed cases**: 85 stubs of orders 16 to 30, with and without solutions. CPU and GPU agree on stub nodes, found, first length and digest, and the best known rulers (623 and 680) are found.
- **Complete trees**: the node count of OGR-12, 13 and 14 (486,714; 9,891,862; 90,777,621 nodes) equals an independent brute-force walk and is the same for every way of cutting the work (CPU
  cuts at depth 1 to 4, mixed cuts, GPU cuts at depth 3 and 4). OGR-14 finds one ruler, of length 127, digest `0x26351547372F4DEB`.
- **Node totals do not depend on the cut**: the nodes of each stub include the placements above it that it carries, so the sum over any set of stubs is the same however the work is cut ([SPEC.md](SPEC.md) section 9). FLEGE's counts do depend on the cut.

Test status: [../tests/STATUS.md](../tests/STATUS.md).
