# Ideas that were tried

This is a summary of the pruning rules and engine designs that were built and measured during development: what each idea does, what it changed, and why it is or is not in the final code.
It is written so that choices can be revisited and dead ends are not repeated.

The search code (`src/`, `tools/`, `tests/`) contains only the ideas marked **adopted**. The code of the others is kept as it was when it was measured:

| Folder | Contents |
|---|---|
| [`legacy/`](legacy/) | A self-contained copy of the source tree that still contains the variants below (alternative rule sets, the experimental rules, the GPU tuning copies, the optional rule C2). It builds with its own `build.cmd` / `build.sh`. |
| [`studies/`](studies/) | Measurement code (panel generators, timing runners, the scripts that built each variant) and two analysis studies, `cover` and `intervals`. |

## 1. How to read the numbers

A **node** is one placement of a mark that the search tries. A **stub** is a prefix of marks; the search is cut into stubs, which are the units of work.

Every number is a **ratio against a named comparison design, on the same stubs**. The comparison designs are the stages the final design went through; each row says which one it uses:

| Name | What it is |
|---|---|
| **FLEGE** | the reference core of the distributed.net client |
| **Tables only** | FLEGE plus limits that use the forward-exclusion bit map and a window lookup table (section 2) |
| **Tables + late rule** | Tables only, with the window lookup replaced by the late price rule |
| **Final design** | Tables + late rule, plus the central pair test |

- **Nodes**: nodes visited with the idea divided by nodes visited by the comparison design. 1.00 means no change; 0.84 means 16% fewer nodes.
- **CPU time / GPU time**: whole-run time with the idea divided by the time of the comparison design. Below 1.00 is faster.
- Time is roughly nodes times cost per node. An idea can remove many nodes and still lose time, because every node became more expensive, or because the nodes it removed were cheap ones that die at once.
- "29 / 30" means the values are for OGR-29 and OGR-30; a single value is for the order named.
- CPU timings are one pinned performance core of an i5-13500; GPU timings are an RTX 4070 unless the H200 is named. Two builds of the same code can differ by about 4% from code layout alone, so an idea is
  judged against a control build that carries the same code but ignores the idea, and gains under 1% are treated as noise.

The measurements used samples of stubs that represent the whole tree (three size classes, each draw weighted by the inverse of its probability), with paired runs, rotated order and a control arm.

## 2. How the final design is built

The columns show the share of FLEGE's nodes that each stage still visits (FLEGE = 1.00), from the whole-tree surveys. The stage-by-stage ratios in later sections were measured on stub samples, so multiplying them gives
only approximately the values here (for example 0.12 x 0.84 = 0.10 against 0.097).

| Stage | What it adds | Share of FLEGE's nodes, OGR-29 | OGR-30 |
|---|---|---:|---:|
| FLEGE | limit for the next mark from the lowest 16 bits of the used-distance bit map | 1.00 | 1.00 |
| Tables only | limits that also use the forward-exclusion bit map, and a window lookup table (a lower bound on the remaining length from the unused distances inside a window of offsets) | 0.14 | 0.085 |
| Tables + late rule | after the middle of the ruler, the window lookup is replaced by the late price rule | 0.12 | 0.060 |
| Final design | the central pair test at one depth | 0.097 | 0.055 |

So the final design visits about a tenth of FLEGE's nodes at OGR-29 and about an eighteenth at OGR-30. Each node costs more than a FLEGE node on a CPU, so the saving in time is smaller than the saving in nodes
([../docs/RESULTS.md](../docs/RESULTS.md)). On the GPU the engine design (sections 5 and 6) matters as much as the pruning. [../docs/OPTIMISATIONS.md](../docs/OPTIMISATIONS.md) describes what FLEGE does and what was added.

Also adopted: inclusive ceilings (the best known length is allowed, so a second ruler of that length would be found), and a work screen that removes stubs that cannot contain a solution.

## 3. Summary of every idea

Pruning ideas change how many nodes are visited. Engine ideas change how fast nodes are processed (and leave the node count unchanged).

### 3a. Pruning ideas

| Idea | Compared with | Nodes | CPU time | GPU time | Verdict |
|---|---|---|---|---|---|
| Limits using the forward-exclusion map, plus a window lookup table | FLEGE | 0.59 to 0.75 on complete OGR-17 to 20; about 0.14 / 0.085 at OGR-29 / 30 (survey) | each node costs 3.1x as much | not measured | **adopted** (the lookup was later replaced) |
| Late price rule (and removing the window lookup) | Tables only | 0.80 / 0.70 | 0.63 / 0.61 | 0.83 / 0.81 | **adopted** |
| Central pair test (G1) | Tables + late rule | 0.84 / 0.91 | 0.95 / 0.94 | 1.00 / 1.01 | **adopted** |
| Work screen at the dispatcher | Tables + late rule | 0.95 / 0.98 of placements | free | free | **adopted** |
| The same screen inside the worker | Tables + late rule | 0.95 / 0.98 | 0.98 / 1.04 | not built | not adopted |
| Larger second bank around the middle | Tables + late rule | 0.92 (29) | 0.97 (29), 1.02 (30) | not built | not adopted |
| Table extension for marks 15 to 19 | Tables + late rule | 0.9999 / 0.9993 | none | none | not adopted |
| Exact bound for the last two marks | Tables + late rule | 1.00 | none | none | not adopted |
| Strict ceiling | Final design | 0.92 / 0.91 | not measured | not measured | not adopted |
| Conflict cover | Tables only | 0.76 to 0.80 (CPU), 0.45 to 0.48 (GPU) | 1.04 to 1.05 | 1.00 to 1.03 | not adopted |
| Pinning the end marks | Tables only | 0.985 / 0.979 | 1.00 / 1.01 | not built | not adopted |
| Terminal-gap bound | Tables only | fewer visits | 1.01 | not built | not adopted |
| Colouring and adaptive-slot checks | Tables only | fewer probes | slower | not built | not adopted |
| Forced small differences, hole counts | Tables only | removes nothing | none | not built | not adopted |
| G1 on positions only | Tables + late rule | 0.89 / 0.93 | 0.96 / 0.96 | 1.02 / 1.03 | not adopted |
| G1 counted after the node instead of before | Tables + late rule | 0.94 / 0.97 | 0.96 / 0.95 | no better | not adopted |
| G1 with a second test on mark 14 | Tables + late rule | 0.79 / 0.89 (with G1) | 0.97 / 0.95 (with G1) | not built | not adopted |
| k-th selection shortcut | Tables + late rule | identical | 0.99 / 0.99 | not measured | deferred (under 1%) |
| Packed gap floors in the late rule | Tables + late rule | 0.98 / 0.97 | 0.99 / 1.00 | not measured | deferred (under 1%) |
| Per-position gap caps | Tables + late rule | 0.99 (29), 1.00 (30) | under 1% | in noise | not adopted |
| Suffix span screen (C2), OGR-29 | Final design | 0.9975 | not resolvable | not resolvable | optional, off |
| Long-gap counter | Tables + late rule | 0.99998 | not built | not built | not adopted |
| Hole budget | Tables + late rule | 1.0000 | not built | not built | not adopted |
| Position boxes | Tables + late rule | slightly fewer | 1.17 | not built | not adopted |

### 3b. Engine ideas (CPU and GPU)

| Idea | Compared with | Nodes | CPU time | GPU time | Verdict |
|---|---|---|---|---|---|
| GPU: split work on the host in parallel | host-fed GPU engine | identical | | no speed-up | not adopted |
| GPU: deeper device stack | host-fed GPU engine | identical | | 4x to 7x slower | not adopted |
| GPU: coarser stubs | host-fed GPU engine | identical | | 1.08 (2.55 against 2.37 ns per node) | not adopted |
| GPU: expand each stub on the device | host-fed GPU engine | identical | | 0.45 | **adopted** |
| GPU: tuning on top of that | device expansion, untuned | identical | | 0.93 to 0.96 (4070), 0.74 to 0.81 (H200) | **adopted** |
| GPU: shallower stack, shared-memory carve-out | device expansion | identical | | 1.25 to 1.6 / 1.0 | not adopted |
| CPU: separate 320- and 384-bit builds | one 384-bit build | identical | 0.94 (OGR-29) | | **adopted** |
| CPU: AVX2 for the last level | scalar last level | identical | 1.11 | | not adopted |
| CPU: thread placement and largest stubs first | default placement | identical | 0.94 to 0.97 | | launch option |

## 4. Pruning ideas, one by one

Notation used below: a ruler has n marks and M = n - 1 gaps; P is the position of the last placed mark; k is the number of marks still to place; L is the ceiling (the largest length allowed). DIST is the set of distances already used, COMP the set of
offsets from P where a new mark would repeat a used distance (so the free offsets are the zero bits of COMP). The exact rules of the adopted ideas are in [../docs/SPEC.md](../docs/SPEC.md), and what is proved about them in
[../docs/PROOFS.md](../docs/PROOFS.md) and [../lean/](../lean/).

### Adopted

**Limits that use the forward-exclusion map, plus a window lookup table** (compared with FLEGE). FLEGE limits the next mark with one table value: the shortest length the remaining segments can have given the 16 smallest used distances. This
step adds three rules that look at where the remaining marks can actually go (SPEC.md section 6). *Active span*: all k remaining marks must land on free offsets of COMP, so the last mark cannot lie beyond the highest free offset (called hk),
and, because the k marks need k different free offsets, the next mark cannot lie beyond the k-th highest free offset. *Lookahead*: if the first free offset of COMP is already beyond the limit, there is no legal placement and the node is rejected at
once. *Exact last two marks*: with two marks left, the last one needs a distance that is not yet used, so the second to last mark must leave at least the first unused distance (taken from the whole bit map, not only its low 16 bits) before the
ceiling. A window lookup table, indexed by both bit maps, added a lower bound from the unused distances inside a window of up to 161 offsets. These rules never reject a ruler: the first three follow from "marks occupy free offsets and
differences are distinct", and the table entries are certified lower bounds ([../lean/OgrLean/Rules.lean](../lean/OgrLean/Rules.lean), [../lean/OgrLean/Wt.lean](../lean/OgrLean/Wt.lean)). Result: complete searches of OGR-17 to 20 need
1.34x, 1.39x, 1.49x and 1.71x fewer nodes than FLEGE, and the surveys give 5.7x (OGR-26) up to 8.2x (OGR-28) fewer. A node costs 3.1x as much as a FLEGE node on one CPU core, so on a CPU this stage alone pays only where the node
reduction exceeds 3.1x: at the large orders, not at 17 to 20. Adopted; the window lookup was later replaced (next item).

**Late price rule** (compared with Tables only). After the middle of the ruler, when 7 to 14 marks remain, the future gaps z_1..z_k are bounded together instead of one at a time. Any set of pairs of marks has pairwise distances that are all
different and all new, so their sum is at least what the smallest unused distances would give; written out, each set of pairs gives an inequality "sum of the distances in the set >= W times the number of pairs minus a capacity C(W)", where C(W)
only depends on which distances below W are already used (SPEC.md section 7, Lemma 1). A weighted combination of such inequalities, with the gaps as the unknowns and the ceiling as a bound on their sum, gives an upper limit for the next gap
(Lemma 2); eight such combinations are evaluated at every node, one per lane of an AVX2 register. The combinations are fixed data (64 rows), chosen offline. Both lemmas and the integer arithmetic of the implementation are proved in Lean
([../lean/OgrLean/Late.lean](../lean/OgrLean/Late.lean)). The window lookup was expensive before the middle of the ruler and pruned little there, so it was removed when the late rule replaced it. Result: 20% (OGR-29) and 30% (OGR-30) fewer
nodes than Tables only, 1.6x faster on a CPU core at both orders and 17% to 19% faster on the GPU. Raising the lower end of the 7 to 14 range changes nothing; dropping k = 14 at OGR-30 raises the nodes from 0.71 to 1.07 of Tables only. Adopted.

**Central pair test, G1** (compared with Tables + late rule). At the node at depth 13 (the same at OGR-29 and OGR-30) the next two marks, at offsets u < v from P, must satisfy four conditions: both offsets are free (not in COMP), the distance v - u is
new (not in DIST and not equal to the distance from a new mark to an old one), and the symmetry condition of the canonical form allows them (v + 2P + 1 <= L for an even number of gaps, u + v + 2P + 1 <= L for an odd number). If no pair exists
the node is rejected before it is counted. The test examines at most the two lowest free first positions u against all v, and gives up (keeps the node) whenever its window of offsets is incomplete, so it only ever rejects when it has seen
everything it needs. It is exact: SPEC.md section 8 gives the argument and [../lean/OgrLean/G1.lean](../lean/OgrLean/G1.lean) proves that every ruler within the ceiling has such a pair; the 64-bit implementation was also checked against an
independent integer test on all rulers of 9 to 11 marks and against brute-force node totals. Result: 16% fewer nodes at OGR-29 and 9% at OGR-30, about 5% faster on a CPU. On the first, host-fed GPU engine it was slower, because the nodes it removes
die at once and cost a GPU thread group about what the test costs; once the GPU no longer depended on the host (section 5) it became neutral (1.00 / 1.01), so one rule set serves every engine. Adopted.

**Work screen at the dispatcher** (compared with Tables + late rule). Before work is handed out, two lower bounds on the length of any ruler that completes a stub are computed on the host. The *prefix key* assigns the cheapest unused
distances to the heaviest pair weights (a rearrangement bound on the total of all distances); the *all-anchor key* evaluates, for each mark of the prefix, eight packed capacity inequalities in integer arithmetic. Both come from certificate files
(`data/profile/*.cert`, protected by checksums) and neither calls a solver. A stub whose bound exceeds the ceiling cannot hold a solution; it is recorded with a receipt and not searched. They remove 5.0% of the placements at OGR-29 and 2.3% at
OGR-30 and cost about 0.4 microseconds per stub on the host, so the workers pay nothing. Adopted for the dispatcher only (see "The same screen inside the worker").

**Inclusive ceilings.** The best known length is itself allowed (623 at OGR-29, 680 at OGR-30), so a second ruler of that length would be found and the search finds the known ruler as an end-to-end check. Adopted; see "Strict ceiling".

### Variants of adopted ideas

**The same screen inside the worker** (compared with Tables + late rule). The two screen bounds were also tried as a test in the worker's inner loop, applied at the level where the stub is cut. They remove the same 5% / 2% of the placements but gave
nothing reliable: time 0.98 at OGR-29 and 1.04 at OGR-30, because the late rule already prices the same quantities and the test costs about as much as the nodes it saves. A key-ordered schedule (cheap-to-close regions first) saves no work at a fixed
ceiling and only helps to reach partial results sooner; it remains available as an optional dispatcher mode. Not adopted in the worker.

**Larger second bank around the middle** (compared with Tables + late rule). The late rule is only used from the middle of the ruler onward. A second set of inequalities (216 rows, 1,074 pair sets, against 64 and 272) was fitted for the levels
just before the middle and for k = 5 and 6. It visited 8% fewer nodes at OGR-29 (0.72 against 0.78 of Tables only) and 2.5% to 2.9% less time there, but 1.7% more time at OGR-30, where it visited only 2.5% fewer nodes; the two builds also differ by
about 3% from code layout alone, so the sign of a 2% difference cannot be trusted. On the GPU it would add a gate at the most numerous levels, where the late rule currently does nothing and costs nothing, with a 3.9 times larger table. More data, more
checking and no consistent gain: not adopted. It would be worth reopening only with a cheaper form.

**Table extension for marks 15 to 19** (compared with Tables + late rule). The lower-bound tables are exact up to 15 segments and weaker beyond; this idea raised unused cells for 15 to 19 remaining marks using a flow argument over three blocks of
marks and a closure rule on neighbouring ranks. It raised 27,147 cells by 2 to 20 and added 0.02% to the table size. The effect on the node count was nil at OGR-29 and OGR-30 (0.00000), 0.99998 at order 26 and 0.99981 at order 28, because more than 99%
of the visited nodes have 14 or fewer marks left and the raised cells are reached at the levels the rules already prune. The cost is that every raised cell has to be checked. Not adopted.

**Exact bound for the last two marks** (compared with Tables + late rule). The bound is the one described under the first adopted idea, but in a stronger form: the trim of the outer limit at k = 2 used the exact first unused distance of the full bit
map instead of the 16-bit table value. The node counts were identical on 2,048 survey draws at both orders, because the rule that is already in the search (the exact last-two-marks rule) enforces the same limit one level earlier. Not adopted
because it changes nothing.

**Strict ceiling** (compared with Tables + late rule at the same ceiling as the final design). A ceiling one below the best known length (622 and 679) would prove that the best known length is optimal, but it cannot find a second ruler of that length and
removes the end-to-end check that the search finds the known ruler. It saves 8% (OGR-29) and 9% (OGR-30) of the placements, about 23 and 460 RTX 4070 years. The inclusive ceiling was chosen; the strict figures remain as the cost of that choice.

### Not adopted: other rules

**Conflict cover** (compared with Tables only). When k marks remain, they must land on k free offsets that are pairwise compatible: the difference between any two of them must not be a used distance. Draw the free offsets as the vertices of a graph and
join two offsets whenever their difference is a used distance; the remaining marks form an independent set of size k. Cover the vertices with cliques: an independent set can contain at most one vertex of each clique, so if k - 1 cliques cover all free
offsets, no completion exists and the node is rejected. The cliques are built greedily from the lowest free offset by intersecting shifted copies of DIST. A variant also bounds the next mark by the k-th largest clique maximum. The rule is exact (it only
rejects states without an independent set of size k; checked against brute force on 200,000 random states per variant and on millions of prefixes of known rulers). It removes 20% to 24% of the placements on a CPU and 52% to 55% on a GPU, but one call costs
7 to 8 placements and saves about 2, so the run time rises by 4% to 5% on a CPU (best policy: only at k = 12, only when at least four free offsets lie below the limit) and by up to 3% on a GPU. Reusing the cliques of the parent saved 4% of the work, and an exact
independent-set solver was 13 to 100 times slower. It would need a cost per call three to four times lower. Not adopted. Code: `studies/cover/`.

**Pinning the end marks** (compared with Tables only). In a ruler of length close to the ceiling, deleting one end mark leaves a ruler of n - 1 marks, which needs at least the optimal length G(n - 1); so both end gaps are at most L - G(n - 1) (for OGR-29 at 623: at most
38) and different from each other. The pin applies this to states where an end mark is still to be placed and rejects those that cannot reach a legal end position. It fires on about 10% of eligible states and rejects 60% of those at once, removing 1.5% (OGR-29) and
2.1% (OGR-30) of the placements, but the extra work leaves the time unchanged to slightly worse (1.003 / 1.008). Not adopted. Code: `studies/intervals/`.

**Terminal-gap bound** (compared with Tables only). A bound on the last gap from the spacing of the free offsets near the end of the ruler (the last mark must land on a free offset, and the gap before it cannot be smaller than the first unused distance); a
second form also used the 16 smallest used distances. Fewer nodes were visited, but the time went up by 1% and 2% to 3%, because the bound costs more than the nodes it removes. Not adopted.

**Colouring and adaptive-slot checks** (compared with Tables only). *Colouring*: put the free offsets into classes of mutually compatible offsets and check that at least k classes exist. It probed 28% fewer states (5.62 against 7.85 million) but took 16% longer
(0.887 s against 0.766 s). *Adaptive slot search*: branch on the remaining mark with the fewest possible positions, charging each trial position for the differences it would create with fixed marks, and reject when even the cheapest choice exceeds the slack. It is a
proper search of its own; on one hard OGR-30 state it reached its cap of 105,000 states after 13.5 s. Both were slower and not adopted.

**Forced small differences and hole counts** (compared with Tables only). A ruler with n marks has C(n, 2) different distances, all at most L, so almost every small distance must occur. For instance, at 29 marks and length at most 587 every distance from 1 to 98
occurs; at the ceilings (622 and 679) the guarantee is weaker, allowing up to 4 or 5 missing distances among 1 to 16. The rule rejects states in which too many small distances are missing and the remaining marks cannot create them (a "hole budget" per window of
offsets, see below). The inequalities hold at the ceilings but removed nothing there, and no gain in the inner loop was demonstrated. Deferred.

**G1 variants** (compared with Tables + late rule). *Positions only*: test only that two free landing offsets exist, without testing the new distance between them. It is cheaper and weaker: 0.89 / 0.93 of the nodes and 0.96 / 0.96 of the CPU time against 0.84 / 0.91 and 0.95 / 0.94 for
the pair test, and 2% to 3% slower on the GPU. *Counting the node first and then skipping its children*, so that a "node" keeps its old meaning at this depth: 0.94 / 0.97 of the nodes and about the same CPU gain within noise; the test before counting prunes more at the same speed. *A second test on mark 14*, using a shifted window (the first mark's mate): 0.79 / 0.89 of the nodes together with G1, but CPU time 0.97 / 0.95, no better than G1 alone (0.95 / 0.94), and its cost-only control was +1.9% / +0.5%; the nodes it removes are
the ones that die immediately. None adopted.

**k-th selection shortcut** (compared with Tables + late rule). Finding the k-th highest free offset needs a bit-deposit instruction or a lane selection at every node. The shortcut skips it when a word-aligned test shows that the k-th free offset is not needed for the limit; this covers
93% (OGR-29) and 91% (OGR-30) of the calls and does not change the node counts. The time gain was 0.9925 / 0.9884 of the time, under the 1% threshold, and the GPU effect was not measured. Deferred.

**Packed gap floors in the late rule** (compared with Tables + late rule). The late rule's inequalities treat all gaps as at least 1. A floor per gap can be raised when the first free offsets of COMP are known (the next gap cannot be smaller than the first free offset, and the one after that not smaller than the next one). Packing
these floors into the existing AVX2 operation gave 0.98 / 0.97 of the nodes and 0.99 / 1.00 of the time, with 0.7% to 1.2% as an add-on to the pair test. A first build skipped the 384-bit stage and was caught only at OGR-30 by the test of the engine against the reference. At or below the 1%
threshold; deferred.

**Per-position gap caps** (compared with Tables + late rule). Upper bounds on every gap at every position, from a computer-assisted structural study of rulers of 29 and 30 marks (for example, gap number 14 of a ruler of at most 623 cannot exceed a stated value). A placement over its cap is rejected, and
whole subtrees below such a placement disappear. About 0.44% of the nodes lie below a violating placement at OGR-29 and 0.03% to 0.05% at OGR-30; pruning measured 0.9956 and 0.9997, and the time effect was not resolvable against the control (0.985 against 0.991 for a null table). The caps depend on a table that has not
been replicated, and the gain is under 1%, so they are not used. Code: `studies/variant_generators/`.

**Long-gap counter** (compared with Tables + late rule). A hand-proved bound on how many long gaps a ruler within the ceiling can contain; the counter rejects states that already exceed it. It removed 0.0024% / 0.0042% of the nodes at OGR-29 and none at OGR-30, below the 0.1% bar for building it. Not built.

**Hole budget** (compared with Tables + late rule). For several window sizes W (16 to 192), a computer-assisted table gives the largest number of missing distances in 1..W that a ruler within the ceiling can have (at OGR-29: 4 for W = 16, 5 for W = 27 to 37, 8 for 64, 44 for 192). At a node with r marks still to place and q old marks near the end, the missing count minus the most the
remaining marks could still fill, C(r, 2) + r * q, must not exceed the budget. The allowance is too generous for the rule to bind inside the pruned tree: zero nodes removed in every window at both orders, though the test fires if all budgets are lowered by 5. A tighter allowance would be needed. Not built.

**Position boxes** (compared with Tables + late rule). Width limits for pairs of marks: the span of s consecutive gaps must lie between a lower and an upper limit (the single-gap boxes equal the gap caps exactly). Four classes were built for ranks up to 17 on the CPU: upper limits for one gap, two gaps and the prefix, and a lower limit
for spans of 6 to 9. It removed 1.3% of the nodes at OGR-29, but every placement at those ranks (about 80% of all nodes) pays several table loads, and a data-dependent branch is added: time rose by 16.7%. At OGR-30 the gain was 0.08%. Not adopted. The part that might pay (a lower bound for compact prefixes, 0.33%) would need a cheaper encoding than a lookup.

### Optional: the suffix span screen (C2)

After placing one of the first five marks of an OGR-29 ruler, the remaining 24 to 28 marks form a ruler of their own and need at least the published shortest length for that many marks; the tables already use that length.
C2 adds one unit to it (426, 481, 493, 554, 586 for 24 to 28 marks). That is valid only under two extra assumptions: that the known optimal rulers for 24 to 28 marks are the only ones of their length (distributed.net
states this for 24 to 27 marks but not for 28), and that none of them can occur inside a 29-mark ruler of length at most 623 (a computer-assisted result, not checked in Lean and not replicated). If either failed, a
search with C2 could discard a branch that contains a ruler.

C2 acts only on the first five marks, so it is never reached in the hot loop. Against the final design it removes 0.2% to 0.6% of the nodes at OGR-29 (depending on the sample of stubs), none at OGR-30, with no
measurable time effect. That does not justify two extra assumptions, so it is off. To build it in, compile with `-DOGR_C2_OPTION=1` (`set CL=/DOGR_C2_OPTION=1` for MSVC, `CXX="g++ -DOGR_C2_OPTION=1"`, and
`NVCC_APPEND_FLAGS=-DOGR_C2_OPTION=1` for the CUDA engine; the rule is in `src/spec/rules.h`). The CPU and CUDA builds were tested (rule and witness tests; CPU equals GPU on the fixed cases of orders 16 to 30 and
on the 384-stub OGR-29 sample, with 0.63% fewer nodes there); the full test suite was not run with it. The same +1 cannot be written into the shared table, because at OGR-25 the optimal ruler itself would be pruned.

### Candidates estimated prior to building

Estimated from samples before any code was written; several of them turned into the ideas above.

| Candidate | What it would do | Estimated saving | Outcome |
|---|---|---|---|
| Short central pair support | the pair test at depth 13 | 15.1% / 9.5% of nodes avoided before placement | became G1 |
| Mark-14 mate and reuse | a second test one level deeper, reusing a successful mask | 22.7% / 12.1%, all cheap deaths | built, not adopted (G1 variants) |
| Threshold instead of k-th selection | skip the selection when a cheaper test already decides | no node saving | built as the shortcut, deferred |
| Distinct gap floors in the late rule | a floor for each gap from the first free offsets | 2.0% / 2.9% of calls | built, deferred |
| Endpoint and tail charge | charge the last gap and the end of the ruler in the late rule | covers 2.5% / 3.7%; the test would have to cost under 1 to 2 ns | deferred |
| Carrying a parent's price to the child | reuse the late-rule price of the parent | 0.15% / 0.21% | deferred |
| Sorted sibling intervals, position prices | bound the positions of consecutive marks as intervals | 4.3% / 1.5% at depth 18 | not built |
| Richer late relaxations | more kinds of inequality in the late rule | 7.5% / 10.7% avoided, 1 to 1.4 points of descendants | deferred |
| Linear gap certificates | certificates of linear conditions on the gaps | cover 0.38% / 0.04% of the remaining paths | deferred (useful for proof partitions) |
| Empirical shape restrictions | restrict the shape of the ruler to what good rulers look like | would remove 10.7% / 16.2% | **excluded**: they are false (a rule "first gap at most n" loses the OGR-20 optimum) |
| Cyclic (modular) family | search rulers that are modular perfect difference sets | none | excluded: modular distinctness is not sound as a linear rule |

### Smaller table-side refinements

Compared with Tables only, on 24 fixed test cases / 800 random stubs of OGR-27 to 30, with no false prune in any case:

| Candidate | Nodes | Speed of the CPU core | Result |
|---|---|---|---|
| Use the second-highest free slot and a forced-endpoint distance bit map | -0.014% / -0.004% | 0.92x to 0.95x | failed |
| Clamp the floating limit on the k-1 lookups | -0.013% / -0.020% | 0.88x to 0.90x | failed |
| Leave out the compulsory first-landing difference in the floating lookups | -1.7% / -2.7% | 0.97x to 0.99x | not worth it (the extra dependent loads crowd the GPU register budget) |
| All of the above together | -1.7% / -2.8% | 0.84x | failed |

The hardware bit-deposit lookup of the k-th free slot already captures nearly all of the structure after the middle of the ruler; extra scans cost 6% to 12% of CPU time and double the GPU's butterfly scans.
Removing each remaining rule in turn raises the node count (OGR-29 / OGR-30) by: the k-th free slot limit 0.9% / 1.6%; the floor from the active span `hk` (the deepest offset a completion can still reach) 1.6% / 2.5%; the
trim of `hk` 6.5% / 9.9%; the late rule x13.7 / x20.2; the outer trim and midpoint bounds 0.002% / 0.04% (they prune almost nothing but read the same table row as another rule, so they cost nothing).

## 5. GPU engine ideas

The first GPU engine split each stub on the host and fed small tasks to the kernel. On the RTX 4070 it needed 2.37 ns per node at OGR-29 and 3.65 ns at OGR-30, against about 1.2 ns when the kernel is saturated. The cause
was the host: it spent about 30 ns per node it enumerated and 0.7 ms of launch overhead per slice, and 40% (OGR-29) to 64% (OGR-30) of the work is in stubs of at most a million nodes. All ideas below are compared with this
host-fed engine unless stated; node counts are identical in every case.

**Split the work on the host in parallel.** The host-side enumeration of each stub was spread over a pool of 2 to 12 threads (fork-join and spin-wait variants). There was no speed-up: each item became 2.8 times slower under parallel load, because the host enumeration is limited by memory latency, not by arithmetic. It is
kept as a launch option only. Not adopted.

**Deeper device stack.** The kernel keeps the search stack in shared memory; giving it 19 or 21 frames instead of fewer lets the device go deeper before the host has to split, so the host enumerates far less (63 million host nodes fell to 0.59 million). But the kernel became 4 to 7 times slower: tasks became coarse, so a few huge tasks end the run, and only 3 blocks fit per
multiprocessor because the stack takes the shared memory. Not adopted.

**Coarser stubs.** Cutting the work into stubs of 7 instead of 8 gaps at OGR-29 gives the GPU bigger units. It needed 2.55 ns per node against 2.37 ns: no gain, because the host still enumerates every node from the stub root down to depth 12, which is 5% to 10% of all nodes at about 30 ns each against 1.2 ns on the GPU. Not adopted.

**Expand each stub on the device.** A kernel variant expands each stub from its root to the task depth on the GPU and writes task records for the persistent kernel, so there is no host search and no task copy; node accounting is unchanged. A second pass (stubs, then middle tasks, then final tasks) keeps the expansion
itself parallel. The whole tree takes 0.45 of the time of the host-fed engine (2.2x), and per-stub nodes, solutions and checksums are identical on 384 (OGR-29) and 622 (OGR-30) stubs on both GPUs, with the sanitizer clean. **Adopted.**

**Tuning on top of device expansion.** Kernel slice length 262,144 nodes per slot (large stubs rise from 817 to 890 Mnodes/s at a slice of 1,024 to about 1,000 on the 4070); stub group size 2,048 (no effect above 1,024);
task buffer from 196,608 to 4,194,304 tasks (0.93 and 0.96 of the time on the 4070, 0.76 and 0.74 on the H200, at OGR-29); and the two-pass expansion, which cuts the H200 expansion time from 97 to 31 ms. Overall the engine needs 0.83 ns per node (OGR-29)
and 1.13 ns (OGR-30) on the 4070 and 0.42 / 0.55 ns on the H200, which is 0.37 / 0.32 and 0.18 / 0.13 of the time of the host-fed engine. **Adopted.**

**Shallower stack and shared-memory carve-out.** A device stack of 14 or 16 frames fits 5 blocks per multiprocessor but is 25% to 60% slower, because tasks that need more depth are cut early and recreated; moving shared memory to the cache on the H200 changes the time by 1% to 2%, so the kernel is not limited by occupancy.
Not adopted. Not built: overlapping the expansion and run phases (at most 10% / 14% on the H200) and a variant of the kernel that works on 8 threads per group instead of 16 on Hopper. Code: `legacy/src/gpu/` (the device-expansion variants, the rule hooks, and the rejected host-split and deep-stack options).

**GPU registers and shared memory.** Each thread of a GPU multiprocessor has a limited number of fast registers, and the whole multiprocessor has limited shared memory; the more of each a thread group uses, the fewer groups can be resident at once (lower *occupancy*), and
a GPU hides memory delays by switching between resident groups. Forcing 40 registers per thread makes the compiler spill values to slow memory (-11.5%) without raising occupancy; 48 registers has no spills (adopted). The search stack (frames holding the three 512-bit bit maps)
could be kept whole in shared memory, but that halved occupancy (-21.5% for the 16-lane kernel, -36% for the 8-lane one); keeping only the width that is active at the current depth is adopted. Slices of about 25 ms of work are friendly to a desktop display driver and 18% faster end
to end than 78 ms slices, because a stop or a reordering of the queue then takes effect sooner. A hybrid CPU+GPU run in which all CPU workers have the lowest priority starves the thread that feeds the GPU (0.51 Gnodes/s, below the GPU alone); a feeder thread above the workers reaches 0.88.

## 6. CPU engine ideas

**Separate 320-bit and 384-bit builds.** The bit maps need 320 bits up to OGR-29 and 384 bits for OGR-30. A single build that handles both pays for the wider maps everywhere; compiling orders up to 29 separately from OGR-30 saves 5.9% of CPU time at OGR-29. Adopted.

**AVX2 for the last level.** The one-mark-from-the-end batch counts the free positions of the final gap. A vector version ran at 0.90x on the CPU: moving data between general and vector registers is too slow for short irregular loops. The scalar 64-bit bitmask version with a lowest-bit shortcut is faster. Not adopted.

**Thread placement.** On the hybrid i5-13500 the operating system fills the second hardware thread of each performance core before the efficiency cores (12 unpinned threads: 259 Mnodes/s; 14 threads: 282). Eighteen threads
pinned to everything except two sibling threads reach 322 to 328 Mnodes/s (98% of the 20-thread rate), and starting with the largest stubs adds 2.7%. `studies/measurement/cpu_pin_order.cpp` prints the fill order and the
affinity mask. This is a launch option, not a change to the queue code.

## 7. Search order, sampling and structure

**Alternating left and right placement** visits 1.2x to 1.4x more nodes at 12 to 14 marks and 2.6x to 2.9x more at 18 to 20. Failed.

**Uniform random dives to estimate the tree size** land almost only in tiny stretched subtrees and miss the compact prefixes that hold over 95% of the nodes. Failed; the survey stratifies instead. A local-move sampler for
ruler counts freezes (a single mark has almost no alternative position) and is biased low. Failed.

**Structure of good rulers** (no effect on the search; no new ruler or bound is claimed). A branch and bound over 118 modular (Singer, Bose-Chowla, Ruzsa) lattices, with a few marks allowed off the lattice, did not produce
better rulers. Linear-capacity lower bounds have a hard ceiling: exact integer certificates show that a fractional 29-mark ruler of diameter 586 exists, so any bound of that kind stops there. Other Sidon constructions lose
about a factor of two when embedded in the integers. See also `lean/bounds/`.

## 8. Reproducing a measurement

1. Build the older tree (`legacy/build.cmd` or `legacy/build.sh`), or the measurement binaries with `studies/measurement/build_ph0.cmd` and `studies/measurement/gpu/build_gpu.cmd`.
2. The panel files and the guarded runners are in `studies/measurement/` (`timed3.ps1` for the CPU, `gpu3.ps1` and `gpu3h.ps1` for the GPU).
3. Check that a timing is meaningful by running the control build (same code, rule ignored) next to the real one.
