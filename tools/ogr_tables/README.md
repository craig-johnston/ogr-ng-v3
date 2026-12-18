# ogr_tables

Builds, verifies and inspects the **table cache** (`ogr_b16.tables`, 67 MiB) used by every engine and tool, and can regenerate the 16-bit **choose** seed table
from first principles. The cache is computed once (30 to 45 s from the seed) and then loaded and verified in about 60 to 100 ms; table construction and GPU upload
are start-up cost and never part of a timed region.

## Build

    toolsogr_tablesuild.cmd        (Windows, MSVC)
    tools/ogr_tables/build.sh         (Linux, g++)

## Commands

    ogr_tables build      [--cache-dir D] [--choose16 FILE] [--threads N] [--force] [--generate]
    ogr_tables verify     [--cache-dir D] [--choose16 FILE] [--quick]
    ogr_tables info       [--cache-dir D]
    ogr_tables choose-gen [--max-ns N] [--threads N] [--cache-dir D] [--out FILE] [--compare FILE]
    ogr_tables choose-gen --claims FILE --from NS --max-ns NS [--part I --parts P] [--threads N]

* `build` creates or refreshes the cache (skipped if the file already verifies; `--force` rebuilds). Use the seed shipped in `data/tables/choose16.bin`:
  `ogr_tables build --choose16 data/tables/choose16.bin --cache-dir cache`. It builds all tables with the spec code (`src/spec/canonical_spec.h`, which aborts unless every
  pinned CRC matches), writes the file atomically and reloads it with the strictest verification. Without a complete seed it stops (exit 2) and never starts the hours-long
  generator on its own (that is `choose-gen`, or `build --generate`).
* `verify` re-checks the cache: all section CRCs, the pinned constants, the protocol CRC, structural relations, a rebuild of the per-order tables, and (without `--quick`)
  a bit-for-bit comparison with an independent build by the spec code (needs the seed). Exit code is non-zero on any mismatch.
* `info` prints the file, the protocol CRC, every section with size and CRC, the load time and the **rule-set checksum of each of the two cores**.
* `choose-gen` runs the seed-table generator (resumable). With `--claims FILE` it instead *verifies* an existing seed table: it recomputes one slice (`--part I --parts P`) of the masks of the columns `--from` to `--max-ns` and compares them with the table, so the work can be spread over machines (`scripts/choose16_verify.sh`; how far this has got for the shipped table: [../../data/tables/VERIFICATION.md](../../data/tables/VERIFICATION.md)). `--threads` accepts up to 256.

## Cache location

`--cache-dir`, else `$OGR_CACHE_DIR`, else `cache/` next to the executable. Files: `ogr_b16.tables` (the cache; the name and the magic `OGRTBL32` are those of the container
format version 32; it holds the B16 table set, the 16-bit blocked-difference tables built from `choose16`, that the engines use) and `choose16.bin` (the seed, 2 MiB). The cache can live on read-only media. Engines
create a missing file on first use when `choose16.bin` is next to it; a file that fails any check is rejected, rebuilt and replaced atomically.

## The choose16 seed table

`choose16[16 * set + ns]` is pure mathematics: the minimum length of a Golomb ruler with `ns + 1` marks none of whose
differences lies in the blocked distance set `set` (distance `d` blocked <=> bit `16 - d`), for `ns = 0..15` and all
65,536 sets. It is not copied from anywhere: `choose_gen.h` computes it with an exact branch and bound, column by column
(column `ns` prunes with the exact columns below it, evaluated on the differences used so far; masks run in decreasing
popcount for monotone lower bounds, upper bounds extend the previous column's optimal ruler, mirror symmetry is used). The
only external inputs are the optimal ruler lengths OGR-1..16.

Status: the generator is exact and was compared entry by entry with the shipped seed table (comparison only,
nothing copied): columns 0 to 13 (917,504 entries) have 0 mismatches; see ../../data/tables/VERIFICATION.md. Cost grows about 7-8x per column
(column 9: ~5 s, column 10: ~36 s with 4 threads on a loaded machine), so the last columns are a long run:
extrapolated roughly 4 min (col 11), 30 min (12), 3-4 h (13), 1 day (14) and 6-8 days (15) on 4 threads.
`choose-gen` therefore stores progress after every column in `choose16.bin` (columns done in the header) and resumes
where it stopped; `build` does **not** start it by itself (use `choose-gen`, or `build --generate`), and refuses to use any table
whose Fletcher-16 is not `0x4328E149`. `choose-gen --compare FILE` checks columns against a reference file column by column.

Until the run has finished, supply the table with `--choose16 FILE` (any complete file passing the Fletcher-16 check).

## Profile

The engines use the B16 tables only (`docs/SPEC.md` section 5). The window-energy sections of the container are present and checked at load but not read by the search.
