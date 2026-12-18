# OGR-NG v3: specification for implementers

This document fixes what a compliant engine must do. Two engines that follow it, given the same order, ceiling and stop policy, return the same status, the same node count and the same set of solutions. The reference code is `src/spec` (rules and tables), `tools/ogr_verify/ref_engine.h` (a simple scalar solver) and the two production engines `src/cpu` and `src/gpu`. Statements are labelled **proved** (a mathematical proof, usually machine-checked), **measured** (a deterministic computation or a timing), **estimated** (a statistical estimate) or **assumed** (a premise listed in [ASSUMPTIONS.md](ASSUMPTIONS.md)). What is proved, and what is not, is in [PROOFS.md](PROOFS.md).

The search combines three kinds of rule: a table-based limit on the next mark at every node, the **late price rule** (after the middle of the ruler, when 7 to 14 marks remain), and the **central pair test G1** at one fixed depth. Rules that were tried and not adopted are in [../experiments/EXPERIMENTS.md](../experiments/EXPERIMENTS.md).

## 1. Scope

- Final cores: **OGR-29** (ceiling 623) and **OGR-30** (ceiling 680). Other orders 4..30 build through the same code with their default or a custom ceiling (`DEFAULT_TARGET_LEN`); they are the test beds of the rules (orders 12 to 28 are the regression and calibration orders; the suites cover orders 12 to 30).
- Ceilings are **inclusive**: a ruler of length equal to the ceiling is found. The ceilings 623 and 680 are the lengths of the best known rulers, not proved bounds. Maximum ceiling 768; larger values are refused (`InvalidTargetLength`).
- One table set: 16-bit difference-mask tables (B16).

## 2. Proven lower bounds are separate from search ceilings

`PROVEN_OGR_LB[s]` for a ruler of s segments is the exact optimum OGR(s+1) for 0 <= s <= 27 (OGR(28) = 585) and 585 + (s - 27) for s >= 28. These are published results (assumption **A1**). The unproven witnesses 623 and 680 are never used inside a table or lookup; the ceiling `target_len[n]` is only the upper search horizon m_M <= L_max.

## 3. Canonical form (reflection)

Reflection maps (m_0..m_M) to (0, m_M - m_{M-1}, ..., m_M - m_0). Let midseg = 2 - (M mod 2), p = (M - midseg)/2, q = p + midseg. The canonical representative satisfies

    m_p + m_q <= m_M - 1

(compared with the actual length m_M). For M >= 3 and 1 <= p <= q = M - p, `m_p + m_q = m_M` is impossible for a Golomb ruler, so exactly one of a ruler and its mirror is canonical (**proved**, machine-checked in Lean). At OGR-29 (M = 28) p = 13, q = 15; at OGR-30 (M = 29) p = 14, q = 15.

## 4. Bitmaps and width

After placing P = m_{d-1} the engine holds three bitmaps over offsets r >= 1 (bit 1 is the most significant bit of word 0):

- LIST[r] = 1 iff r = P - m_j for some j <= d-2.
- DIST[r] = 1 iff r is a difference of two placed marks.
- COMP[r] = 1 iff some forward offset r would repeat a tracked difference: m_c + (m_b - m_a) - P = r.

**Protocol width** W_bmap = max(320, 64 * ceil(ceil(L_max/2) / 64)): 320 bits (5 x u64) for ceilings up to 640 (OGR-29), 384 bits for 641..768 (OGR-30). **Width equivalence** (proved, machine-checked for the active-offset parts): for any valid prefix with P < L_max, LIST and DIST agree with the unbounded bitmaps on [1, W_bmap]; COMP agrees on [1, min(W_bmap, L_max - P)]; once P >= L_max - H the engine may shrink the active words to H in {320, 192, 128, 64}, which is lossless and node-identical (paper).

## 5. Tables

| Table | Contents | Use |
|---|---|---|
| `choose16` | exact minimum length of an s-segment ruler avoiding a 16-bit difference mask, s <= 15 (`data/tables/choose16.bin`, 2 MiB, Fletcher-16 `0x4328E149`; mathematics, see [ASSUMPTIONS.md](ASSUMPTIONS.md) for how much of it was regenerated here) | seed of everything below |
| `minlen_tbl` | lower bound for s = 0..29 segments avoiding a mask (CRC `0xE70CEC54`) | rules (a), (b), (d) |
| `pchoose_u8_16[n]`, `pchoose_u16[n]` | per-order rows for n = 29, 30 (28..30 cold) | rule (a) |
| `wt_minlen`, `wt_cut`, `wt_flat`, `et_pack*` | window-energy tables (lower bounds on the remaining length from the unused distances inside a window of offsets) | not used by the search; they are part of the container, and their checksums are part of the profile fingerprint |
| late bank | 64 integer rows, 8 per k = 7..14 (`data/profile/late_bank.cert`, embedded as `src/spec/late_bank.inc`, CRC-32 of the text `0x578EF464`) | late price rule |

The table container is `ogr_b16.tables` (magic `OGRTBL32`, container version 32, protocol CRC `0x35A8243D`, 67.4 MiB); the name and magic are fixed identifiers of the container format. It is built by `ogr_tables build` from `choose16.bin` and verified at every load (all section CRCs, structural checks, a per-order rebuild). Derived device tables (`d_wt_flat`, `minlen32`, constants) are rebuilt from the verified primaries at load time, never read from the file.

## 6. Per-node rules

At child depth d in [2, M] after placing P = m_{d-1}: k = M - d + 1 marks remain and r_max = L_max - P. Every rule is a lower bound on the remaining span or an upper bound on the next placement.

- **(a) PostMark / outer, at-midpoint and pre-midpoint limits.** For d - 1 <= p the sub-rulers from P to m_p and m_q avoid the updated DIST word: limit = floor((L_max - 1 - ml(p-d, D) - ml(q-d, D)) / 2) (toward zero, then clamp to 0). For d - 1 > p only the suffix bound L_max - ml(M - (d-1), D). At the midpoint (p < d <= q): m_d <= (L_max - 1) - m_p - [d < q] * firstblank32_top(nd[0]) (1..32, or 33 when all 32 leading bits are set).
- **(b) ExactRem1 (k = 2):** m_{M-1} <= L_max - firstblank_{W_bmap}(nd).
- **(c) Lookahead1:** prune when P + fb_nc > next_limit.
- **(d) Active span (1 <= r_max <= W_bmap).** h_k = prev_avail_{W_bmap}(nc, r_max); m_M <= P + h_k; the next gap cannot exceed the k-th largest zero slot of nc[1..h_k].
- **(e) late price rule** (section 7), for every child with next_d > half_depth2 (past the canonical midpoint) and 7 <= k <= 14. Children outside this range are limited by (a) to (d) only.
- **(G1) central pair test** (section 8), at the node of depth d* only.

(a) to (d) are **proved** sound (machine-checked in Lean relative to the table premises, [PROOFS.md](PROOFS.md)). Rules (a) to (d) run first; (e) and G1 see exactly their values of `hk`, `fb_nc` and `next_limit`. Order 29: (e) applies for k = 7..13, order 30 for k = 7..14.

## 7. The late price rule

Inputs of one child (exact integers): `k`, `H = hk`, `mark = P`, `fb = fb_nc`, the true DIST bits of offsets 1..128 (`nd[0]` = 1..64, `nd[1]` = 65..128, no horizon mask), and `g = min(P - previous mark, 129)`.

Capacities for W_j = 17 + 16 j, j = 0..7: `C_j = sum over t in [1, W_j - 1], t not in DIST, of (W_j - t)`. A bank row (one per lane, 8 per k) is `(v, b, a, profit, c_0..c_7)`: `right = v*H + a*g + sum_j c_j*C_j - profit + [b == 0]`. If `b == 0` the row only rejects (steps = 769 if right >= 1, else 0); otherwise `z = clamp(right, 0, 769 b)` and `steps = floor(z * ceil(2^20 / b) / 2^20)`. The child's limit becomes `min(next_limit, mark + min over the 8 rows of steps)`; the child is rejected if that minimum is below `fb`.

The bank text has 64 lines (line `8*(k-7) + lane`): `k history count` followed by `count` subsets `multiplier W size id...`, ids indexing the pairs `(i, j)`, `j = 1..k`, `i = -history..j-1`. The loader recomputes `v`, `b`, `a`, `profit`, `c_j` from the subsets and rejects anything outside the ranges that make the 32-bit AVX2 and GPU arithmetic exact (multipliers <= 270, `v <= 3000`, `profit <= 10^7`, `769*b*ceil(2^20/b) < 2^31`); nothing the file says is trusted beyond the subset lists.

**Soundness (proved on paper and machine-checked in `lean/OgrLean/Late.lean`).** Premise: A1. After placing P the remaining marks give gaps z_1..z_k >= 1 with sum <= H; D is the set of used differences, g_1 = P - previous mark.

*Lemma 1 (hinge capacity).* For a set A of pairs, each pair's distance being `s_j - s_i` or `s_j + g_1`, no pair repeated, and a width W: `sum over A of dist >= W|A| - C(W)`. Proof: terms with dist >= W contribute <= 0 to `sum (W - dist)`; the others are distinct elements of [1, W-1] \ D (all differences of a Golomb ruler are distinct and avoid D), so their positive parts sum to at most C(W). A pair `s_j + g_1` is capped at 129: for W <= 129 a distance >= 129 has no positive hinge value, so the replacement only lowers the left side.

*Lemma 2 (combination and next-gap limit).* Take a nonnegative integer combination of Lemma 1 instances. With `l_j` the load on gap z_j, `a` the load on g_1, `c_j` the multiplier mass at W_j, `R = sum mult*W*|A|`, `v = max l_j > 0`, `b = v - l_1`, `R' = R + sum_{j>=2}(v - l_j)`: since z_j >= 1 and sum z_j <= H, `b * z_1 <= v H + a g_1 + sum c_j C_j - R'`. A negative right side is infeasible; for b > 0, `z_1 <= floor(right / b)`; the rounded-up reciprocal never gives a smaller value, and clamping right to [0, 769 b] only loosens it (no legal gap exceeds 768); for b = 0 only the sign test is valid. Every ruler that completes the prefix within the ceiling satisfies every row, so the limit never excludes the real next mark.

**Measured:** 265,775 rulers of 8..16 marks (every ruler up to optimum + 15, both orientations), 1,080,274 prefix states with 7 <= k <= 14, 0 lost continuations (a bank made 4 units stronger loses 1: the test has power); `ogr_verify rules` repeats the check for 9..11 (--full: 12) marks and the known optimal rulers; AVX2 gate == scalar gate on 12,000,000 random states.

## 8. The central pair test G1

The canonical condition `m_p + m_q <= T - 1` (T = the ceiling) fixes how the middle of the ruler can look. Let `d* = q - 2` (13 at OGR-29 and OGR-30), P = m_{d*} and `B = T - 2P - 1`. The next two marks of the ruler, at offsets u < v from P, must satisfy the canonical condition: for even M (q = p + 2, P = m_p) it reads `v <= B`; for odd M (q = p + 1, the two marks are m_p and m_q) it reads `u + v <= B`. Both marks must be free landings (not blocked by COMP/DIST), and the distance `w = v - u` between them must be new: `w` is not in DIST, `w != u` and `w != u + a` for every a in LIST (those distances are created by the first landing). G1 enumerates at most two first positions u (the lowest free ones) against all partners v and **rejects the node only if every possible first position was examined, every window involved was complete (B <= 65 for even M, B <= 129 for odd M; otherwise the test abstains) and no partner exists**. It reads the child's DIST word 0, COMP word 0 and the LIST word 0 of P.

**Proof status:** exact, no table premise: a ruler that passes the canonical condition and completes within the ceiling always has such a pair, so G1 never rejects a state on the way to a solution. Machine-checked in Lean ([PROOFS.md](PROOFS.md)); additionally tested by an independent integer oracle (`ogr_verify rules`: all rulers of 9..11 marks, both orientations, three ceilings, 0 rejections, and the test rejects when the ceiling is lowered), by `tests/engine/rule_tests` (known optimal rulers, an exhaustive pair oracle on random prefixes, engine against reference node for node).

A placement rejected by G1 is **not counted** and has no subtree.

## 9. Counting, stubs, solutions

**Node counting.** A node is an interior placement: every placement m_d <= limit_d (1 <= d <= M - 1) that passes G1 adds one to `nodes` immediately before the child is evaluated; a placement that G1 rejects is not counted. All engines count at the same place.

**Node totals do not depend on how the work is cut.** Large searches are cut into stubs: prefixes of marks (a difference list such as `20/1-4-68`) from which the search starts. A stub does not search the placements that built its prefix (its own root and the ancestors above it); the search of its parent counts them. OGR-NG v3 therefore lets each stub carry its share of them, so that the `nodes` of a stub are the placements below its root plus the following:
- its own root placement, if the search of its parent counts it;
- every ancestor placement A (prefix levels 2 to k - 1) that the search of A's own parent counts, if the stub lies on the chain of lowest free children below A (at each level the stub takes the smallest gap that repeats no distance). Exactly one stub of any complete cut lies on that chain.

Depth-1 placements are never counted. With this rule the node counts of any set of stubs can simply be added: the sum equals the count of one uninterrupted search of the same work, for every cut, machine split, restart or mixture of depths, and results of different ranges add up without any correction. The only exception is a cut that contains a legal prefix with no legal extension (it sits inside an already pruned subtree; it happens only at tiny orders with deep cuts), for which the tools print `n/a`. Found rulers, the first length and the XOR digest never depend on the cut. FLEGE's own counts depend on the cut and have no such rule. **Measured:** the totals are identical for every cut at orders 12, 13 and 14 (486,714; 9,891,862; 90,777,621), equal to an independent brute-force walk, for uniform cuts of depth 1 to 4, mixed cuts, partial sets re-cut at depth 3, 4 and mixed, and on CPU and GPU (OGR-20 sample range at depths 5, 6 and 7). Implementation: [../src/cpu/COUNTING.md](../src/cpu/COUNTING.md).

**Stub contract.** `validate_stub` runs before any addition, lookup or shift and rejects with an identical status on CPU and GPU: uninitialised tables, unsupported order, ceiling out of range, more than M gaps (`StubTooLong`), a gap <= 0 (`NonPositiveGap`) or > L_max - m_{i-1} (`SpanOverflow`). It checks syntax and range only, not Golomb collisions; every emitted ruler is verified (`verify_canonical_golomb_marks`) but a coordinator must keep witnesses and deduplicate. Stubs of any depth are supported (a replayed prefix that violates a rule is an empty stub).

**Stop policy and solutions.** Production work units use `stop_on_first = false`. Solutions combine by a commutative XOR digest of FNV-1a ruler hashes (a regression checksum, not a cryptographic proof). GPU workers with fixed solution buffers retry with a smaller slice instead of clamping.

**128-bit totals.** A u64 node counter is per work unit; whole-tree totals (OGR-27 and up) are accumulated in checked 128-bit integers.

## 10. Result files

Result files, checkpoints and table caches carry a checksum of the rule set and the tables they were made with. `ogr_search --merge` and `ogr_dist` refuse files with a different checksum, files of a different order, and overlapping stubs, so results of different rule sets (for example with and without the optional rule C2) cannot be mixed by mistake. `ogr_tables info` prints the checksum of each core.

## 11. Golden counts and fixtures

`tests/engine/golden.h` (24 vectors of orders 25..30; engine = scalar reference node for node; found, first length and XOR digest of every vector equal those of an independent reference): golden-20 total **59,315,237**, the four OGR-30 vectors **1,784,765**, 7 solutions. `tests/engine/cases/` holds 85 fixed stub cases of orders 16..30 with and without solutions (CPU == GPU on stub nodes, found, first length, digest; witnesses 623 and 680 found). Order 14 whole tree (canonical): 90,777,621, digest `0x26351547372F4DEB`, first length 127.

## 12. Proved, measured, estimated

- **Proved (machine-checked in Lean, [PROOFS.md](PROOFS.md) has the exact scope and the gaps):** reflection canonicality; width equivalence; soundness of rules (a) to (d) relative to the table premises; the late rule (Lemmas 1 and 2 and the integer arithmetic, for any valid bank); G1; and the composition of all of them into one complete search.
- **Assumed:** published optima up to 28 marks (A1); correctness of the compiled tables (checked by standalone verifiers and the independent rebuild in `ogr_tables verify`, not inside Lean).
- **Measured:** node, solution and digest agreement of reference, CPU engine and CUDA engine on the fixtures, the panels (384 / 622 stubs) and complete orders; pinned checksums; zero false prunes in replays; throughput ([RESULTS.md](RESULTS.md), [../tests/STATUS.md](../tests/STATUS.md)).
- **Estimated:** whole-tree sizes and everything projected from them.
