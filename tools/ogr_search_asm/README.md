# ogr_search_asm - the production FLEGE assembly cores behind the `ogr_search` interface

`ogr_search_asm` runs the same part of the same stub space as `ogr_search`, but with the **old algorithm**: the hand-written FLEGE-pruning x86-64
assembly cores of distributed.net's OGR-NG client (`src/asm`). It is the baseline against which the OGR-NG v3 pruning is measured: same stubs, same
rulers, same digest, different node counts. It uses the same options, checkpoint behaviour, stub ids and `--out` format as `ogr_search`, so it
plugs into the same workflow (`ogr_ranges`, `ogr_dist`).

    ogr_search_asm --order 17 --depth 2 --threads 8 --checkpoint o17.ck
    ogr_search_asm --order 20 --ranges ranges.txt --range R0002 --checkpoint o20_R0002.ck --out o20_R0002.out --core sse2

Credit: the assembly cores (`src/asm/ogrng64-cj1-*.asm`) were written by Craig Johnston (2009) for the distributed.net OGR-NG client; they implement
FLEGE 2.0 (Feiri and Levet), the search described in the main README. Everything else here (interface header, driver, tables, tests) is new code.

## Build

    build.cmd        Windows: MSVC build tools + NASM 2.x            -> bin\ogr_search_asm.exe
    ./build.sh       Linux x86-64: g++ + NASM 2.x                    -> bin/ogr_search_asm

NASM must be **2.x** (2.16.03 tested). **NASM 3.x does not work.** `build.cmd` uses `%NASM%` if set, else `nasm` from PATH, and checks the version. The
three cores are assembled to `obj\`, `src/asm/ogrng64-cj1-base.asm` is `%include`d by the two SSE2 cores. x86-64 only.

## The seed table (not part of the timing)

The cores read one table per order: `u16 limit[65536][32]`, 4 MiB, `limit[(dist0 >> 48) * 32 + depth]` = largest allowed position of the mark at that depth, given
the 16 leading bits of the DIST bitmap. `ogr_search_asm` computes it at start (about 10-50 ms) from the **`choose16` seed table** alone:
`choose16[16 * set + ns]` = length of the shortest ruler of `ns` segments avoiding the differences in the 16-bit blocked set `set`, `ns = 0..15`
(2 MiB; it is mathematics, generated from scratch by `ogr_tables choose-gen`, Fletcher-16 `0x4328E149`). For a ruler of `L` = target length
and `n` segments, `limit[set][d] = L - minlen(n - d, set)`, tightened by the middle-segment rule for the first half. Parts of 16 or more
segments are bounded by sums of two shorter parts and the published optimal lengths. A given order needs columns `1..min(15, order - 2)` of `choose16`.
No other data is needed, and nothing of distributed.net's is used.

The seed is looked up in this order: `--choose16 FILE` (use `data/tables/choose16.bin`), `DIR/choose16.bin`, the `choose16` section of an `DIR/ogr_b16.tables` container (which `ogr_tables` of this repository does not produce), where `DIR` is `--cache-dir`,
else `$OGR_CACHE_DIR`, else `cache` next to the executable. A partial file (generator still running) is accepted if it has enough columns for the
order (e.g. orders up to 14 need 12 columns); a complete file is verified by its Fletcher-16.

## Options

Same as `ogr_search` (see `../ogr_search/README.md`): `--order`, `--depth`, `--manifest`, `--ranges/--range`, `--from/--to`, `--write-manifest`, `--list`,
`--threads` (default all logical cores), `--checkpoint`, `--checkpoint-sec`, `--fresh`, `--cleanup`, `--stop-file`, `--out`, `--merge`, `--cache-dir`, `--choose16`,
`--idle`, `--normal`, `--quiet`. Differences:

| option | meaning |
|---|---|
| `--core auto\|generic\|sse2\|sse2-lzcnt` | assembly core. `auto` (default) times `sse2` and `sse2-lzcnt` (two 16.7 M-node probes each on the first stub with enough work; excluded from the search time) and takes the faster; `sse2-lzcnt` is refused on a CPU without LZCNT (it would compute silently wrong shifts); `generic` is plain x86-64 and slower |
| `--engine cpu` | accepted (only engine); `--engine gpu`, `--gpu`, `--quota`, `--pool`, `--cpu-workers` are not available |

Orders 4..29 are supported, with `--depth/--ranges/--from` and `--manifest`. `stop_on_first` stubs in a manifest are honoured; all other stubs, like the engine of
`ogr_search`, continue after a solution (this is what makes the results comparable).

## Results and node counts

    [ogr_search_asm COMPLETE] engine=asm core=sse2 threads=4 | order 14 | stubs 630/630
      stub_nodes      : 115451796   (RAW per-stub FLEGE count ...)
      found           : 1   first_len=127   digest=0x26351547372F4DEB
    RESULT engine=asm core=sse2 order=14 stubs=630 completed=630 stub_nodes=115451796 found=1 first_len=127 digest=0x... wall_sec=0.801 ...

* **`stub_nodes` is a raw FLEGE count and is NOT stub-invariant.** A node is one mark pushed to the next level, counted by the core inside the stub; the
  stub root and everything above it belong to no stub. Cutting the same space finer moves nodes out of the stubs, so the sum depends on the cut (`--depth`,
  or the ranges file). Compare FLEGE and OGR-NG v3 only on the **same cut** (same manifest), or use the node counts of `ogr_search`, which do not depend on the cut.
* FLEGE counts and OGR-NG v3 counts differ mainly because OGR-NG v3 prunes more (counting details: `../../src/cpu/COUNTING.md`). The ratio of the two
  `stub_nodes` on the same cut is what the main README calls the node ratio.
* `found`, `first_len` (shortest length found; per stub, the first ruler found) and `digest` (XOR of the hash of every ruler, the same hash the other tools use) are cut independent
  and equal to `ogr_search`'s. A ruler is accepted only after an independent check that all its differences are distinct.
* `rate` = nodes searched in this session / search wall time, tables and core timing excluded.
* Known results (raw nodes on the cut given): order 17 `--depth 2` 69,310,147,906 (781 stubs), found 1, L=199, digest `0xB3BC73A6F04D4567`; order 18 `--depth 3`
  95,036,960,533 (18,613 stubs), L=216, `0xBE612A9498090DCF`. The 20 golden stubs (orders 25, 27, 28, 29): 499,119,934 nodes.

### Checkpoints, clean exit

Like `ogr_search`: `--checkpoint FILE` is written every `--checkpoint-sec` seconds (temp file + flush + rename, previous generation kept as `FILE.prev`, newest valid
generation resumed automatically); Ctrl+C / Ctrl+Break / SIGTERM or a STOP file (`<checkpoint>.stop`) suspends every running stub, saves, and exits with **130**; a rerun
continues and the final nodes, found and digest are identical to an uninterrupted run (the cores run in node-budgeted slices, 2^23 nodes by default, and
resume exactly where they stopped). A hard kill loses at most one interval. Exit codes: 0 complete, 130 interrupted, 1 usage/selection error, 2 table or checkpoint error, 4 write failure.

Checkpoint format (text, private to this tool, `OGR_ASM_CHECKPOINT_V1`; not interchangeable with `ogr_search`'s): a `HEADER` line (order, selection fingerprint, generation,
totals), one `REC` line per completed stub, one `INFL` line per running stub (counters so far, depth, and the first `32 + 112 * (depth + 1)` bytes of `cj1::State`
in hex: the whole search state, see `src/asm/cj1_core.h`), and a CRC-32 footer. A checkpoint of another selection is refused (`--fresh` discards it).

`--out FILE` writes the completed stubs as `OGR_ASM_CHECKPOINT_V1` (`REC <id> <status> <nodes> <found> <first_len> <digest> <tag>`, CRC-32 footer), the
format `ogr_dist` ingests; `tag` is `0x434A3141` for this engine. After the `REC` lines come `ORDER <n>` and one `PFX <id> <order>/<prefix>`
line per stub (marker lines that older readers ignore, same as in `ogr_search`). `ogr_search_asm --merge a.out b.out ...` sums disjoint ranges (nodes, found,
first_len, digest) and **refuses** (exit 3) the same file twice, overlapping ranges or ancestor/descendant stubs (from the `PFX` lines), different orders and
files of another engine/profile (tag other than `0x434A3141`, e.g. an `ogr_search` result file); files without `PFX` lines only give a warning. The work
list is checked like in `ogr_search` (unique ids, disjoint stubs, malformed manifest lines are errors), and an in-flight state of a checkpoint must be consistent with the order
and the stub it belongs to. `--allow-overlap` runs overlapping stubs anyway (the golden vectors of the `golden20` test are such a list).

## Platforms and status

* Windows / MSVC / NASM 2.16.03: built and tested (`ogr_bench` and `tests/engine/run_tools_tests.sh` run it against the other engines).
* Linux (x86-64, g++ + NASM 2.16.03, elf64): built and tested. Order 17 gives 69,310,147,906 nodes and digest `0xB3BC73A6F04D4567`, the same as on Windows; order 19 gives found 1, length 246 and digest `0x0C3862782C8EA23D`, the same as the GPU engine.
* CPU: x86-64 with SSE2 (all of them). The LZCNT core needs LZCNT (Intel Haswell and later, AMD Barcelona and later).
