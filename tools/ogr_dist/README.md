# ogr_dist - run one big OGR search on several machines, with a proof of coverage

`ogr_dist` is a coordinator. It contains no search code. It
* enumerates the **stub space** of an order (all legal canonical prefixes of depth K) and cuts it into **ranges** (one per machine) and **chunks** (the unit of progress),
* runs a **worker** per machine/GPU that executes the chunks one by one with any search engine (command template in the config), writing one CRC-protected result file per chunk,
* **merges** result files from all machines, proves that every stub of the space was searched exactly once (or lists the gaps), and prints the final totals, including the **node count** (the sum of the per-stub nodes, which does not depend on how the space was cut, on the machines or on the chunks),
* helps with the follow-up: `status`, `gaps` (what is missing), `refine` (cut the leftovers finer), `ingest` (import a finished checkpoint).

There is no server: the work folder is plain files that you copy between machines by hand (USB stick, `scp`, shared drive).
Use `ogr_ranges` (../ogr_ranges) to decide the cut and `ogr_search` (../ogr_search) as the engine on every machine; `ogr_dist` accepts the ranges file directly and reads the engine's `--out` file.

## Build

    build.cmd            Windows, MSVC (finds the VS developer environment itself)  -> bin\ogr_dist.exe
    ./build.sh           Linux, g++ >= 9 (C++17)                                     -> bin/ogr_dist

`ogr_dist selfcheck` (Windows build only) verifies the embedded `PROVEN_OGR_LB` and `DEFAULT_TARGET_LEN` tables, the maximum order (30) and CRC-32 against `src/spec/canonical_spec.h`.
Orders 4..30 are supported end to end (the walker uses the spec's search ceilings 623 / 680 for OGR-29 / OGR-30). **Node totals are 128-bit** (OGR-29/30 searches exceed 2^64 nodes): sums are
overflow-checked (a total above 2^128-1 is a FATAL finding, never a wrapped number) and printed in decimal with the scientific form next to it.


## The workflow (several machines)

    # on the coordinating machine
    ogr_ranges split --order 20 --depth 3 --parts 4 --out work/ranges.txt        1. cut the space (see ../ogr_ranges/README.md)
    (write work/config.txt: order, space_depth, weight_gamma, template + one machine line per machine)
    ogr_dist plan --dir work --ranges work/ranges.txt --machines boxA,boxB,gpuC --chunks 400   2. ranges -> machines -> chunks  (writes plan.txt, space_o20_d3.txt)
    # copy work/ (config.txt, plan.txt, space_*.txt, manifests.txt) and the engine + its table cache to each machine
    # on each machine
    ogr_dist run --dir work --machine boxA                                        3. one worker per CPU box / GPU; Ctrl+C or work/STOP_boxA stops it cleanly
    # any time, anywhere
    ogr_dist status --dir work                                                    4. progress per range (done/running/pending/problem chunks)
    # copy work/results/*.res (and logs/) of every machine back into one folder
    ogr_dist merge --dir work                                                     5. coverage proof + totals; exit 0 = complete
    ogr_dist gaps  --dir work                                                     6. if incomplete: ranges still missing (gaps.txt, same format as ogr_ranges output)
    ogr_dist plan  --dir work --ranges work/gaps.txt --machines ... --chunks 100   7. re-plan the gaps with smaller chunks (old plan kept as plan.txt.*.bak), run, merge again

A worker that dies loses at most its current chunk: start it again with the same command, finished chunks are skipped (a chunk whose result file fails its CRC is quarantined and redone;
a stale `<ckpt>.work.stop` / `<ckpt>.stop` left by an earlier stop request is removed before the chunk starts, otherwise the engine would stop at once).
Result files are idempotent: the same chunk run on two machines gives two identical files, `merge` keeps one and counts a duplicate; a different result is a FATAL mismatch.

### Commands

| command | what it does |
|---|---|
| `space --order N --depth K [--out M] [--check M]` | enumerate the depth-K stub space; write/compare a manifest (`id prefix 0` lines) |
| `plan --dir D [--ranges FILE] [--auto m1,m2] [--machines m1,m2] [--chunks N] [--target-sec S] [--npw X] [--rate MNPS] [--manifest M]` | ranges -> chunks; `--auto` makes one range per listed machine with equal work per machine rate; ranges without `machine=` are given to the least loaded machine |
| `run --dir D --machine NAME [--max-chunks N] [--idle \| --normal] [--stop-file F]` | worker (default priority: below normal / nice 10; `--idle` lowest; `--normal` full) |
| `status --dir D [--v]` | per range: done / running / pending / problem chunks, remaining estimate; overall `total nodes` of everything done so far |
| `merge --dir D` | coverage proof, findings, `total nodes`, found/length/digest. Exit 0 complete, 1 incomplete, 2 errors present, 3 fatal (overlap, mismatch, invalid prefix) |
| `gaps --dir D [--out F]` | maximal uncovered subtrees consolidated to ranges |
| `refine --dir D --stub-sec S --rate MNPS [--preview 1,2,4]` | split the still-pending space into stubs of about S seconds (writes `refined_manifest.txt`, verified to cover exactly the pending space) |
| `ingest --dir D --manifest M --src CKPT [--machine NAME]` | import a finished/partial engine checkpoint (the text result file of `ogr_search --out`) as a result source |

| `calib`, `proxy`, `relate`, `compare` | nodes-per-weight calibration, weight-proxy validation against a checkpoint, parent/child node reconciliation, compare two result files |

Common options: `--dir` (work folder, default `.`), `--threads` (weight computation, default 4), `--gamma/--p/--delta` (override the proxy), `--order/--depth` (when there is no config).

## Config (`work/config.txt`, one per work folder; see `sample_config.txt`)

    order 20
    space_depth 3
    weight_gamma 0.19
    template search  {bin} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --threads {threads} --checkpoint-sec {ckpt_sec} --cache-dir {cache} {normal}
    template searchgpu  {bin} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --engine gpu --gpu {gpu} --quota {quota} --pool {pool} --checkpoint-sec {ckpt_sec} --cache-dir {cache} {normal}
    machine boxA template=search engine=newcpu threads=8 bin=engines/ogr_search cache=engines/cache rate_mnps=400 normal_arg=--normal
    machine gpuC template=searchgpu engine=newgpu gpu=0 pool=32 quota=262144 bin=engines/ogr_search cache=engines/cache rate_mnps=1000      # GPU engine: tested on an H200

**The config file is trusted input**: it names the engine binaries and command templates that `run` executes, exactly as a shell script would. `ogr_dist` still checks its shape (numbers in range,
machine names `[A-Za-z0-9_.-]`, manifest hashes of 8..64 hex characters, ranges_file nesting) and refuses to substitute a value that contains a double quote or a control character into a template
(so a value cannot break the quoting of the command line). Values with spaces stay one argument.

Engines are plugged in by a **command template** (`template NAME <argv>`), chosen per machine with `template=NAME`. Placeholders `{key}` are replaced by the machine line's `key=value`,
plus `{manifest}` (chunk manifest written by the worker), `{ckpt}` (= `{state}`, the engine's state/checkpoint file), `{bin}`, `{threads}` (default 4), `{ckpt_sec}` (default 20) and `{normal}`
(the machine's `normal_arg` when `run --normal` is given, empty otherwise; empty arguments are dropped). `env.NAME=value` sets an environment variable for the engine. Quote with `"..."`.
Relative `bin`/`cache` paths are relative to the work folder. Another engine is one more `template` line and `template=NAME` on the machine (see `sample_config.txt`).

The `search` template: `{ckpt}.work` is `ogr_search`'s own resumable state (a worker that was killed starts the chunk again with the same command and the engine continues from it; `--cleanup` and the
worker remove it after the chunk), `{ckpt}` is the finished `--out` file that `ogr_dist` reads. A kill therefore loses at most one `--checkpoint-sec` of the running chunk.

Contract with an engine: it is called once per chunk with a manifest of the chunk's stubs, runs them all, and exits 0 after leaving a file `ogr_dist` can read: the text result file that `ogr_search --out` writes (`OGR_NG3_CHECKPOINT_V1` / `_V2`, `REC` lines) with per-stub nodes, found, first length and digest. The per-stub nodes must already include the placements above each stub that it carries (`ogr_search` does this), so that the totals add up for any cut. Binary GPU checkpoints and the output of `ogr_search_asm` (FLEGE) are not accepted in a campaign folder. `rate_mnps` is only used for time estimates.
`ranges_file FILE` in the config (or `plan --ranges FILE`) pulls `range` lines (and order/depth/gamma) from an `ogr_ranges` or `gaps` file; `range NAME start=P end=P machine=M` lines can also be written by hand.
Range bounds are prefixes (`20/4-3-10`), `-` (open end) or `idx:N@<manifest-sha256>` (the hash must have at least 8 hex characters, must match exactly one `manifest <sha> <file>` line of the config - an ambiguous prefix is an error - and the file's real hash is always re-checked); ranges are `[start, end)` in DFS order and must not overlap (`plan` refuses overlaps, warns about uncovered stubs).

## Files in the work folder

| path | content |
|---|---|
| `config.txt`, `plan.txt`, `space_*.txt` / `refined_manifest.txt`, `manifests.txt` | what to do (copy to every machine): config, ranges+chunks, stub lists, registry of manifest hashes |
| `results/<chunk-id>.res` | one text file per finished chunk (`OGRDIST_RES_1`: node counts are 128-bit decimals): header (engine command line, binary sha256, machine, start/end UTC), per-stub rows `S prefix nodes found first_len digest`, totals, CRC32 |
| `running/<chunk-id>.run` | marker of the chunk a worker is on (`machine pid since`); stale after a kill |
| `logs/worker_<machine>.log`, `logs/chunks/*.log` | append-only worker events and raw engine output |
| `work/<machine>/` | chunk manifests and engine state of the running chunk (`<chunk>.ckpt.work`: `ogr_search`'s resumable state, reused when the worker restarts; other stale state is kept as `.partial_<utc>`, never reused) |
| `weights_o<N>_p<P>_...txt` | runtime cache of the weight proxy (reproducible, do not publish) |

## Example: order 14 on two (simulated) machines

Both "machines" are processes on one PC (2 threads each); with real machines you copy `work/` and the engine to each one and run one `run` per machine. `ENGINE` is `ogr_search`, `CACHE` its table cache directory
(see `../ogr_search/README.md`).

    mkdir work
    # work/config.txt:
    #   order 14
    #   space_depth 3
    #   weight_gamma 0.29
    #   template search {bin} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --threads {threads} --checkpoint-sec {ckpt_sec} --cache-dir {cache} {normal}
    #   machine m1 template=search threads=2 bin=ENGINE cache=CACHE rate_mnps=1 normal_arg=--normal
    #   machine m2 template=search threads=2 bin=ENGINE cache=CACHE rate_mnps=1 normal_arg=--normal
    ogr_ranges split --order 14 --depth 3 --parts 2 --gamma 0.29 --out ranges.txt
    ogr_dist plan --dir work --ranges ranges.txt --machines m1,m2 --npw 1 --chunks 4
    ogr_dist run --dir work --machine m1 --idle &          # terminal / machine 1
    ogr_dist run --dir work --machine m2 --idle            # terminal / machine 2
    ogr_dist status --dir work
    ogr_dist merge --dir work

(`--npw 1` just means "estimates in weight units": time estimates need a calibrated nodes-per-weight, which `ogr_ranges fit` prints after a first run. Order 14 takes seconds, so the estimates here are meaningless.)

Output (real run; lines shortened):

    $ ogr_dist merge --dir work
    === MERGE order 14, space depth 3 (16361 canonical prefixes, weight proxy P=5) ===
    sources: 6 valid result files, 16361 unique completed stub prefixes
    coverage: 16361 / 16361 depth-3 prefixes fully covered (100.0000%), ... gaps: 0 subtree(s) in 0 range(s)
    VERDICT: COMPLETE (coverage 100%)
    total nodes: 90777621 (9.07776e+07)  (sum of the per-stub nodes; independent of the cut)
    totals: nodes=90777621 (9.07776e+07) found=1 first_len=127 xor_digest=0x26351547372F4DEB

(`weight proxy P=5` is the depth to which the work estimate of a stub is evaluated; see DESIGN.md.) The same space cut at depth 2 or 4 gives the same total, 90,777,621, which is also what one uninterrupted search reports.

## Node counts

The nodes of a stub include the placements above it that it carries (see [../../docs/SPEC.md](../../docs/SPEC.md) section 9), so the per-stub numbers of any set of stubs can simply be added: the total is the same for every cut, chunking and machine split, and ranges add up. `merge` and `status` print it as `total nodes`. A chunk searched with `stop_on_first` stops early and its count is partial.

**Dead-end prefixes.** A legal prefix shorter than the space depth K that has no legal extension holds no stub, and its placement (and the ancestors that its chain would have carried) is in no stub. `ogr_dist space` prints the number of dead ends of a cut, and `merge`/`status` print `total nodes: n/a` for such a cut. Realistic cuts have none (orders >= 14 with K <= 5, orders 29 and 30 with K <= 4); `found`/`first_len`/digest and the coverage proof are not affected.

## Other engines

No engine code is linked into `ogr_dist`; a new engine needs a template and a result format `ogr_dist` can read (`ck_read` in `dist_core.h`). Another engine that writes the `ogr_search --out` format can be driven by one more `template` line.

## Tests and design

`tests/engine/run_tools_tests.sh` runs an order-12 campaign with `ogr_dist` (plain and screened) and checks that results made with another rule set are refused. See `DESIGN.md` for the protocol, the coverage proof and the weight proxy.

`--profile v3` is accepted; it is the only rule set and is recorded in work folders.
