# Prerequisites and trust assumptions

Some statements in this repository are only as reliable as published results that were not reproduced here. They are listed so that any result that depends on them can say so (A1, A2, ...). The sources are believed to be reliable, but that is an assumption and not something that has been established.

## A1. The published optimal lengths for 2 to 28 marks

**Statement.** The shortest Golomb ruler with n marks has the lengths of OEIS A003022 for n up to 28 (the last, 585 for 28 marks, announced by distributed.net on 2022-11-23 after an exhaustive search of 524,091,443 stubs, each completed at least twice with identical node counts).

**Source.** Orders up to 19 come from earlier exhaustive searches (for example Dollas, Rankin and McCracken, IEEE Trans. Inform. Theory 44, 1998). Orders 20 to 28 come from distributed.net's OGR projects (OGR-24 to OGR-28 completed in 2004, 2008, 2009, 2014 and 2022).

**What we reproduced ourselves.**
- Orders 17, 18 and 19 were searched to completion with the OGR-NG v3 CPU core, and orders 20 and 21 with the GPU core on an earlier configuration that used only the table-based part of the pruning. Each found exactly one ruler, of the published length, and no shorter one.
- For orders 20 to 28 we also searched completely the stub that contains the known ruler (GPU engine, stub = the first five differences, one H200), counting every ruler at or below the published length. Each holds exactly one:

| Order | Stub | Nodes | Rulers found | Length |
|---:|---|---:|---:|---:|
| 20 | 24-6-13-12-16 | 198,338 | 1 | 283 |
| 21 | 2-22-32-21-5 | 7,383,351 | 1 | 333 |
| 22 | 1-8-5-29-27 | 154,773,612 | 1 | 356 |
| 23 | 3-4-10-44-5 | 44,640,876 | 1 | 372 |
| 24 | 9-24-4-1-59 | 148,256,298 | 1 | 425 |
| 25 | 12-17-10-33-19 | 5,452,735,744 | 1 | 480 |
| 26 | 5-12-11-8-16 | 17,117,971,906 | 1 | 492 |
| 27 | 3-12-26-25-29 | 55,273,568,582 | 1 | 553 |
| 28 | 3-12-26-25-29 | 114,446,143,751 | 1 | 585 |

  Orders 22 to 28 as a whole were **not** re-searched here.

**Where the repository depends on it.**
- `PROVEN_OGR_LB[s]` in `src/spec/canonical_spec.h` is the exact optimum for 0 <= s <= 27 and is used inside the pruning tables and per-node limits (and in input checks such as `PROVEN_OGR_LB[M] <= L_max`). The soundness of the pruning for orders 29 and 30 is stated *relative to these table premises* (SPEC.md sections 2 and 6). If a published optimum were too long, a shorter ruler would exist, and a bound derived from it could discard a branch that contains such a ruler.
- Any lower bound on 29 or 30 marks that deletes a mark and uses a smaller-order optimum (G(29) >= 587 from G(28) = 585, and the gap caps built on it) inherits A1.
- Tests that use the published optimal rulers as positive cases check only that those rulers are found; they do not rely on A1. Their optimality is the premise only in the statements above.

**Effect of a failure.** The explicit rulers can be checked directly, so the premise is only that nothing shorter exists. If that were false for some order up to 28, results that rely on the table bounds would need re-examination (the profile's exhaustive-search claims for orders 29 and 30 in particular).

## A2. Published history figures

The comparison figures for earlier distributed.net projects (project durations, the single-pass count of 22.70 Exa for OGR-27, the 115.57 Exa received for OGR-28, participant counts, current RC5-72 rates) are taken from distributed.net's published statistics and announcements and have not been independently checked. They are used only to put the projections in context. They do not enter any search result.

## A3. The seed table choose16

**Statement.** `data/tables/choose16.bin` holds, for every set of blocked differences among 1..16 (65,536 sets) and ns = 0..15 segments, the exact minimum length of an (ns+1)-mark ruler avoiding that set (at the unblocked set: OGR-1 to OGR-16). Every table of the search is derived from it.

**Status.** It is a table of mathematical facts, so its origin does not matter, only its correctness. Evidence: (1) its Fletcher-16 is the pinned `0x4328E149`, checked at every load; (2) columns ns = 0 to 13 (rulers of up to 14 marks) were regenerated from scratch by this repository's generator (`ogr_tables choose-gen`, exact branch and bound, an 11-hour run on 4 threads) and agree with the shipped table in all 65,536 entries each; (3) column ns = 14 (15 marks) was verified by recomputation split over three machines (all slices agree), and column ns = 15 (16 marks) is being verified the same way: see [../data/tables/VERIFICATION.md](../data/tables/VERIFICATION.md) for what has completed.

**Effect of a failure.** The table is used as a lower bound. An entry that is too large would make every profile prune unsoundly for the affected sets (FLEGE reads the same kind of table); an entry that is too small only weakens the pruning.
