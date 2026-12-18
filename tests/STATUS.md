# Test status

What has been run on this code, and the result. "Not run" means not run, not passed.

| | Windows | Linux |
|---|---|---|
| Machine | i5-13500 (18 worker threads), RTX 4070 | Xeon Platinum 8592+ (22 worker threads), H200 |
| Toolchain | MSVC (VS 2022 Build Tools), CUDA 12.9 (sm_89), NASM 2.16 | g++ 13.3, CUDA 13.1 (sm_90); the FLEGE assembly is assembled with NASM 2.16 (`-f elf64`) |

## Suites

| Suite | Windows | Linux |
|---|---|---|
| Rule-set checksums of the two cores | pass | pass |
| Golden vectors (engine = scalar reference node for node; solution sets = an independent reference) | pass | pass |
| Node counts independent of how the work is split, complete trees of orders 12 to 16 | pass | pass |
| CPU and GPU node totals independent of the cut on a sample range of OGR-20 (stubs of depth 5, 6 and 7 give 3,005,981 nodes on both engines) | pass | not run |
| Suspend / resume chains | pass | pass |
| Probes and carried-prefix node accounting against a brute-force walk | pass | pass |
| Rule tests: unit tests, witnesses, central-pair-test oracle, solutions, probes | pass | pass |
| Sample stubs of the OGR-29 and OGR-30 trees (384 + 622): engine = reference | pass | pass |
| CPU == GPU on 85 fixed cases of orders 16 to 30 | pass | pass |
| Tools: `ogr_tables`, `ogr_verify` (quick), `ogr_bench` (FLEGE = CPU = GPU on the OGR-29 cases), `ogr_search`, `ogr_dist` campaign, results with another rule-set checksum refused | pass (GPU parts included) | pass (GPU parts included) |

Node counts of the parity suite (a different set of stubs from the golden vectors) are identical across the two platforms and the two GPU generations: the OGR-29 cases give 5,295,979 stub nodes and 3 solutions of length 623 (digest
`0x94CA8ABFBC77A5ED`); the OGR-30 cases give 1,784,795 stub nodes and 3 solutions of length 680 (digest `0x18D73D592D0073B8`).

## CUDA checks

| Check | Result |
|---|---|
| `compute-sanitizer` memcheck, synccheck, initcheck and racecheck on the H200: fixed cases of orders 29, 30, 20, 27, 28 and 16 and one order-25 stub | 28 runs, all clean: 0 errors, 0 hazards |
| Issues found and fixed by the sanitizer | Warp-level read-after-write hazards on the frame stack in shared memory (one lane stores, the others read it at backtrack): fixed with `__syncwarp` before the six reads. Whole solution records copied from device memory that was never initialised: the buffer is cleared once. Neither changed a result, and neither changed the speed (RTX 4070 1.00 to 1.02 Gnodes/s, H200 1.96 to 1.97). |
| Compile-only for sm_75, 80, 86, 89, 90, 100, 120 | all compile; only sm_89 (RTX 4070) and sm_90 (H200) were run |
| Not covered | the Windows toolkit has no sanitizer, so the RTX 4070 build was checked by the suites above only |

## Other checks

| Check | Result |
|---|---|
| `ogr_verify rules --quick`: late-rule and G1 oracles, G1 on 3,000,000 random words | pass: 730,291 rejections, 0 of them wrong |
| Lean: full `lake build` and `chk.sh` (all modules, including the late rule, G1 and the composition) | pass: "LEAN CHECK PASSED: 55 headline declarations"; axioms only `propext`, `Classical.choice`, `Quot.sound` |
| Benchmarks (`ogr_bench`, FLEGE against the CPU and GPU cores, OGR-29 and OGR-30 samples) | recorded in [bench/results](bench/results) on both machines |
| Tree-size surveys of OGR-26 to OGR-30 (`ogr_survey`) | recorded in [bench/results](bench/results) |
| Builds of all eight tools and the test programs from a clean tree | pass on both platforms (CUDA engine included) |
| `ogr_verify --full` (complete orders 9 to 12, 40,000,000 random G1 words) | not run |
| `experiments/legacy` | only `ogr_tables` was built |

Not covered by any suite: orders other than 12 to 30 in the GPU engine; more than one GPU; hybrid CPU+GPU runs; a complete search of OGR-29 or OGR-30 (neither has been searched).
