# Node counting: how the engines implement it

The rule and its reason are in [../../docs/SPEC.md](../../docs/SPEC.md) (section 9). This file describes the implementation.

## What the engines count

A node is counted when a mark is placed at depth `d < M` (`M = nMarks - 1` segments), at the moment the position is found free and within the loop limit, *before* the child is evaluated. Placements at depth `M` (completed rulers) are not counted. A placement rejected by the central pair test is not counted. Every engine counts at the same place:

* CPU (`kernel.h`, `engine.h`): the `++nodes` in the four stage loops (`s0_384`, `s1_320`, `s2_192`, `s2_128`) and the popcount accounting in `leaf_m1` (every free position of segment `M-1`).
* CUDA (`cuda_engine.cu`): `++task_nodes` in the persistent kernel and `++split_nodes` in the host streamer.

The count of the search *below* a stub root is what the golden vectors pin (`tests/engine/golden.h`).

## The placements above a stub

For a stub with prefix `d1..dk`, `prefix_nodes` is the number of placements above the stub root that it carries (SPEC.md section 9): its own root if the search of its parent counts it, plus each ancestor placement (prefix levels 2 to k - 1) that is counted by its own parent and for which the stub lies on the chain of lowest free children. With `count_prefix` set in the work unit, the engine adds `prefix_nodes` to `nodes` when the stub completes; all tools set it, and the tests that compare with the reference solver read it separately (`StubResultRecord::prefix_nodes`).

* `ChampionEngine::counted_children(nMarks, parent_diffs, counted[1024])` runs the parent prefix in the kernel's probe mode (the same search code, which records the placement at each node-accounting site and does not descend). The cost is one level of the parent, never its subtree. `counted[m]` is 1 for absolute mark `m`.
* `ogr_spec::lowest_free_gap(diffs)` (`src/spec/stub_count.h`) is the smallest gap that repeats no distance. It is pure Golomb freeness: it does not depend on the search limits, so the chain is defined the same way whatever enumerates the stubs.
* `ChampionEngine::prefix_nodes(nMarks, diffs, allow_custom_order, out)` runs one probe per prefix level (2 to k), takes `counted` for the placement of that level, and combines it with the lowest-free-gap chain. It returns false if a probe was rejected by validation, which cannot happen for a validated stub; the stub is then reported with a rejected status and the totals are refused.
* CUDA path (`host_count.h`, pure host code): `host_count::counted_children` and `host_count::prefix_nodes` replay the parent with the specification's rules (the same replay the host streamer uses) and add the result to the node count of each completed stub, in all four places where the CUDA engine completes a stub.

The probe is a template instantiation of the production kernel (no copy of the search code), so it cannot drift from the counting sites; the hot path is the ordinary code.

## Tests

`engine_tests counts <order>` runs the CPU engine over the uniform cuts K = 1..4, three random mixed-depth cuts, and a partial set (every third K=2 stub) re-expressed as K=2, K=3, K=4 and a random mixed cut of the same union. It requires the node total, `found`, `first_len` and the digest to be identical across cuts, `prefix_nodes` to equal an independent count of the distinct counted prefixes above the stubs, the CUDA-path host replay to equal the CPU probe on every stub, and (`--empty`) the uninterrupted root search to equal the total plus the depth-1 placements.

`engine_tests probex <order>` checks, on random mixed-depth cuts, the nodes below each stub and the carried prefix nodes against a reference that shares no counting code with the engines: a plain recursive walk with explicit marks and a used-difference set, which rebuilds the bit maps from their definition at every node and takes only the per-node limit function from the specification. One prefix of the optimal ruler itself is added to every cut, because random walks rarely reach the last levels. `--whole` compares the total of the whole tree with the brute-force count. `engine_tests probefail` checks that a prefix whose parent fails validation is reported, never silently counted as zero.

Order 14, CPU engine (every cut gives the same total):

| Cut | Stubs | Nodes below the stubs | Carried by the stubs | Total |
|---|---:|---:|---:|---:|
| K=1 | 21 | 90,777,621 | 0 | 90,777,621 |
| K=2 | 630 | 90,777,136 | 485 | 90,777,621 |
| K=3 | 16,361 | 90,766,008 | 11,613 | 90,777,621 |
| K=4 | 434,317 | 90,589,988 | 187,633 | 90,777,621 |

The totals of orders 12, 13 and 14 (486,714; 9,891,862; 90,777,621) equal the independent brute-force walk. The uninterrupted search from the root counts the 21 depth-1 placements of order 14 as well.

## FLEGE counts

FLEGE's own node counts depend on the cut: a stub starts at its root without counting it, and FLEGE has no equivalent of the rule above. It also prunes less, so FLEGE totals are not comparable with OGR-NG v3 totals even for one identical stub; any FLEGE / OGR-NG v3 node ratio is a per-workload measurement.

## Limitation: dead-end prefixes

The totals equal the uninterrupted search only if the cut has no dead-end prefixes: legal prefixes shorter than the cut depth with no legal extension. Such a prefix is counted by its parent but has no stub below it, and the ancestors whose chain of lowest free children leads into it are lost with it. The tools report `n/a` instead of a wrong total when they detect one (`ogr_dist space` prints the number of dead ends of a cut). Realistic cuts have none (orders of 14 and up with K of 5 or less; orders 29 and 30 with K of 4 or less).
