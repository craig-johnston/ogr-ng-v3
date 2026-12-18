# ogr_dist design notes

## 1. Identity and stub space
A unit of work is a **prefix** `N/d1-d2-...-dk` (difference list), never an index. Legality is exactly the stub generator's rule (distinct differences,
mark + OGR(remaining) <= L). `ogr_dist space` enumerates all legal depth-K prefixes in DFS (= lexicographic) order. Engines accept any prefix length, so
completed work may be coarser or finer than K. A range is `[start, end)` by lexicographic prefix bounds (or `idx:N@manifest-sha`, resolved to prefixes);
a stub coarser than a boundary belongs to the earlier range.

## 2. Files
* `config.txt`: key/value lines (`sample_config.txt`). `manifests.txt`: registry `<sha256> <path> <role>` of every plan manifest results may refer to.
* Result file `results/<id>.res` (text, LF): `OGRDIST_RES_1` (node counts are 128-bit decimals), header keys (kind chunk|ingest, order, id, plan_manifest_sha256, source, engine, engine_detail =
  full command line, binary_sha256, machine, host_info, start_utc, end_utc, wall_sec, list_hash), `stubs n`, `aggregate 0|1`, `totals nodes= found= first_len= digest=`,
  rows `S <prefix> <nodes> <found> <first_len> <digest-hex>`; last line `CRC32 0x........` over all earlier bytes (zlib CRC-32). Written temp + fsync + rename, never overwritten.
  FLEGE results are `aggregate 1`: rows have `-`, only chunk totals exist.
* `plan.txt`: plan manifest sha, ranges, chunks (`id range machine i j n w est_nodes est_sec lh`); chunk id = `o<N>_<first prefix>_n<count>_<hash6 of the stub list>`.
* Engine files read: stub-queue text (`OGR_NG3_CHECKPOINT_V1` / `_V2`: `REC` lines; `INFL` lines skipped), `OLDCKPT_V1` (done-bitmap + totals).

## 3. Chunk protocol
Worker: for each planned chunk of its machine in order: skip if its result verifies; else write `running/<id>.run`, write a chunk manifest, run the engine
(own process, killed with the worker: Windows job object, Linux PDEATHSIG), check the engine checkpoint (CRC, queue digest / manifest fnv, all stubs present, status ok),
write ONE result file atomically, log. A kill loses at most the current chunk when the engine has no state of its own (stale `{ckpt}`, `.prev`, `.tmp` are kept as `.partial_*`, never resumed); with the `ogr_search` template the engine resumes the chunk from `{ckpt}.work` (a kill loses at most one `--checkpoint-sec`), and the worker removes the `.work` files after the chunk. Two consecutive failures abort the worker (exit 5).

## 4. Coverage proof (merge)
1. Every row must be a legal prefix (else FATAL). 2. Sort lexicographically; equal prefixes must have identical found/first_len/digest (and nodes for the same engine family), else FATAL.
3. Disjointness: in sorted order an ancestor is immediately followed by its descendants, so checking adjacent pairs proves pairwise disjointness (else FATAL overlap).
   Why this is sound: let a be a strict prefix of c and a < b < c in lexicographic order. If b differed from a at some position i < |a| it would be larger than a there, hence larger than c (c agrees with a on
   that position), a contradiction; so b has a as a prefix. Hence whenever a has any descendant in the (deduplicated, sorted) list, the entry right after a is one, and the adjacent test finds it.
4. Coverage: walk the legal tree; a node is covered iff a completed prefix equals it, or it has legal children and all are covered. COMPLETE only if the root is covered and there is no FATAL/ERROR.
   Gaps = maximal uncovered subtrees, consolidated to ranges. Corrupt files and unknown manifest hashes are ERRORs; their rows are ignored.
   Dead ends: a legal prefix of depth < K without a legal extension (`C_EMPTY`) counts as covered. This is sound for the search result: a solution of length <= L extends only legal prefixes (every legal step is a
   necessary condition: distinct differences, and mark + OGR(remaining segments) <= L, with the spec's L and proven lower bounds), so a node without legal children holds no solution and no depth-K stub; every depth-K legal prefix
   (= every stub the generator can produce) still has to be covered by a completed prefix at or below it, and a depth >= K node without a legal child that no row covers is reported as a gap, not as empty. Dead ends are
   NOT harmless for node counts: their placement may be counted by the parent search without being in any stub or ancestor list, so the canonical total is reported as n/a for a cut with dead ends (section 6).
   The proof assumes every row is a legal prefix (checked, else FATAL) and that rows from different sources for the same prefix agree (checked, else FATAL).
5. `refine` re-verifies done + pending = full space, disjoint, before writing.

## 5. Weight proxy (load balancing)
weight(p) = sum over legal depth-P descendants (P = K+2) of exp(gamma * maxd), maxd = remaining room at that node; beyond depth P a conditional share. gamma = 0 (plain counts) is poor:
real nodes per weight fall ~100x across the order-20 space and 2 equal-weight ranges have max/mean 1.64-1.77. The decay term fixes it, with gamma fitted per order (`ogr_ranges fit`).

| order (K=3) | gamma | max/mean real nodes for 2 / 4 / 8 / 16 / 64 / 256 equal-weight ranges |
|---|---|---|
| 20 (68,218 stubs, real) | 0.19 | 1.006 / 1.046 / 1.056 / 1.157 / 1.411 / 1.646 |
| 18 (18,613 stubs, real) | 0.22 | 1.013 / 1.046 / - / 1.080 / - / 1.760 |
| 17 (30,730 stubs, real, re-measured with ogr_ranges fit) | 0.22 | 1.009 / 1.040 / 1.048 / 1.095 / 1.430 / 1.582 |
| 14 (16,361 stubs, real, re-measured) | 0.29 | 1.026 / 1.031 / 1.075 / 1.132 / 1.494 / 2.115 |

"Roughly even" means within about 5% for up to 8 ranges once gamma is fitted; worse for many small ranges (a stub is the granularity, and per-stub prediction error does not average out).
gamma drifts with order (0.29, 0.22, 0.19, ~0.12) and across the space, so re-fit from the first results of each order. The planner is static; leftovers are re-planned (`gaps` -> `plan`).
Chunk time estimates are worse than range estimates: chunks are a progress unit, not a timing promise.

## 6. Node counts

The nodes of a stub include the placements above its root that it carries (docs/SPEC.md section 9), so the total of any set of results is the sum of their per-stub nodes. There is nothing to reconcile between machines, chunks or ranges. Totals are 128-bit unsigned (`U128` in the tool; per-stub counts of the engines are 64-bit, only the sums need the extra word: OGR-29/30 reach 1e19..1e20 nodes).

Dead-end prefixes (a legal prefix shorter than K with no legal extension) are in no stub, and their placements and the ancestors on their chain are carried by no stub, so the total is `n/a` for a cut that has any; none exist for realistic cuts. found / first_len / XOR digest are partition independent (0 mismatches in 17,000+ parent/child comparisons).

## 7. Refine
Top-down over the legal tree skipping completed prefixes; a pending node is emitted when its weight <= Wmax (stub-sec x rate / nodes-per-weight), at max depth (default K+4), or when it
has no legal children; otherwise it is split into its legal children. The output covers exactly the pending space (verified).

## 8. Input hardening
Every parser (result files, the three checkpoint formats, plan.txt, config.txt, manifests, ranges files) is strict: numbers are digit-only and range-checked, sizes taken from a file (bitmap length, record counts, stub ranges `i..j`) are checked
against the bytes/lines actually present before anything is allocated or indexed, chunk ids and machine names are limited to `[A-Za-z0-9_.-]` (they become file names), prefixes have at most N-1 differences. A damaged file is an
ERROR finding / a clean refusal (exit 1..5), never a crash; `tests/dist/fuzz.sh` mutates every input kind (with the CRC footer re-sealed so that the damage reaches the parser) and fails on exit codes >= 64.
Not protected: a file that was edited consistently including its CRC (see section 6 on trust). config.txt is trusted input (it names the programs `run` starts).

## 9. Limitations
Static ranges (no stealing); proxy gamma per order; FLEGE results are aggregate per chunk; `status` does not detect a stale running marker after a kill (shows it as running with its pid);
in-chunk progress only through the engine's own checkpoint (`ogr_search`); an ancestor stub spanning a range boundary goes to the earlier range; orders <= 30 (the walker takes the search ceilings 623 / 680 of OGR-29 / OGR-30 from the spec; `selfcheck` compares them); `ingest` of a live checkpoint is a plain read, CRC-verified.
