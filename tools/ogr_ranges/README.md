# ogr_ranges - "give me N roughly even splits of order K"

`ogr_ranges` cuts the stub space of an OGR order into N contiguous **ranges** of about equal estimated work and writes them as a plain text file that
`ogr_dist` (multi-machine coordinator) and the search tool both read. It also fits the weight proxy to finished work (`fit`), which is what makes the
estimate accurate. It is a separate executable that shares `dist_common.h` / `dist_core.h` with `ogr_dist` (same prefixes, same proxy, same file formats).

## Build

    build.cmd            Windows, MSVC  -> bin\ogr_ranges.exe
    ./build.sh           Linux, g++     -> bin/ogr_ranges

## Commands

    ogr_ranges split --order N [--depth K=3] (--parts P | --stub-sec S --rate MNPS)
                     [--gamma G | --results WORKDIR | --src CKPT --manifest M] [--npw X]
                     [--p P] [--threads T=4] [--weights-cache FILE] [--out ranges.txt]
    ogr_ranges fit   --order N [--depth K=3] (--results WORKDIR | --src CKPT --manifest M) [--gammas lo:hi:step] [--v]

**split**: enumerates the legal depth-K prefixes of order N (order 20, K=3: 68,218 stubs, order 21, K=3: 179,520), weighs every stub with the proxy and cuts the DFS-ordered list into
P pieces of equal total weight. `--parts P` gives the number of pieces directly; `--stub-sec S --rate MNPS` derives P from a target of S seconds of work per piece at MNPS Mnodes/s
(needs nodes per weight: `--npw X` or the calibration from `--results`/`--src`). Output: the ranges file, plus a summary on stdout:

    order 20 depth 3: 68218 stubs, total weight 2.55504e+15 (proxy P=5 gamma=0.19)
    8 parts: stubs per part min 1433 max 33870 mean 8527.2; weight per part min 3.18912e+14 max 3.19864e+14 mean 3.19381e+14; weight imbalance max/mean 1.0015 (min/mean 0.9985)
    expected real imbalance (max/mean node count over the 8 parts): about 1.06

Weight imbalance is how even the *predicted* weights are (limited only by the size of single stubs); the **expected real imbalance** is what to expect for the actual node counts.
`--gamma` sets the proxy decay explicitly; without it a built-in per-order value is used (measured on complete real runs of orders 14, 17, 18, 20; interpolated or guessed otherwise, and
the summary says which). `--results`/`--src` fit gamma (and nodes per weight) from finished work first. The first run for an order takes a few seconds (order 20, 68k stubs: under 1 s with 4 threads);
`--weights-cache FILE` keeps the per-stub weights between runs (the same file format `ogr_dist` uses).
Orders 4..30 are accepted (order 29, K=3: 157,394 stubs; order 30, K=3: 267,116 stubs, about 7 s); for 29 and 30 the walker uses the spec's search ceilings 623 / 680, and there is no measured gamma yet (the summary says
"GUESS": fit it from the first finished stubs). Estimated node counts are doubles (only for planning); the exact 128-bit totals are `ogr_dist merge`'s job.

**fit**: reads per-stub node counts of finished work (raw per-stub counts; `--results WORKDIR`: an `ogr_dist` work folder with `results/*.res`; or `--src CKPT --manifest M`: an engine checkpoint and its stub list)
and searches gamma (default 0 to 0.5 in 0.01 steps) for the best balance: the value that minimises the max/mean real node count when the finished stubs are cut into 2, 4, 8 and 16 pieces of
equal predicted weight. It prints that gamma, `nodes_per_weight` (nodes per unit of weight, for time estimates), the balance table over these stubs, and the options to pass to `split`:

    $ ogr_ranges fit --order 17 --depth 3 --results work17
    fit: 30730 finished stubs (of 30730 in the space) used, depth<=5, weight proxy P=5
      best gamma = 0.220 (Spearman 0.9341; ...)
        2 ranges of equal predicted weight over these stubs: real nodes max/mean 1.009, min/mean 0.991
        4 ranges ...: 1.040     8: 1.048     16: 1.095     64: 1.430     256: 1.582
    use with split:  --gamma 0.220 --npw 0.000351068

With a partial run the fit describes the finished subset only (heavy stubs come first; gamma drifts across the space), so re-fit as results arrive. Results that only have aggregate totals
(FLEGE aggregate results) cannot be used.

## How accurate is "even"? (read this before relying on it)

The weight of a stub is a proxy: the number of legal descendants down to depth K+2, each weighted by exp(gamma x remaining room). It predicts the *real* node count of a stub with a rank
correlation of 0.88 to 0.94, not exactly. Measured on complete real runs (max/mean of real node counts over ranges of equal predicted weight, gamma fitted):

| parts | 2 | 4 | 8 | 16 | 64 | 256 |
|---|---|---|---|---|---|---|
| order 20 (68,218 stubs, K=3) | 1.006 | 1.046 | 1.056 | 1.157 | 1.411 | 1.646 |
| order 17 (30,730 stubs) | 1.009 | 1.040 | 1.048 | 1.095 | 1.430 | 1.582 |
| order 14 (16,361 stubs) | 1.026 | 1.031 | 1.075 | 1.132 | 1.494 | 2.115 |

So: **within about 5% for up to 8 equal ranges once gamma is fitted** (and a little worse with the built-in gamma); noticeably worse for many small ranges - about 1.4 at 64 parts and 1.6 at 256,
because the prediction error of single stubs does not average out and each part contains few stubs. `ogr_ranges` prints the number it expects for the number of parts you ask for, never better than
these measurements, and never better than the heaviest single stub allows (for 1000 parts of order 20 at K=3 some stubs are heavier than a mean part, 9 parts come out empty and the weight imbalance is 1.89:
use a larger `--depth`). Treat many small ranges as **work units** for dynamic scheduling, not as a promise that they take equal time; the multi-machine workflow below corrects the tail by re-planning leftovers.
The proxy was fitted on orders 14-20. Order 21 has since been run to completion, and its chunks planned at 1,500 s took about 2,100 to 2,300 s on the H200: the proxy underestimates the heavy region of the space by roughly 40 to 50%. It has not been refitted on the complete order-21 results. The gamma drifts with the order
(0.29 at 14, 0.22 at 17/18, 0.19 at 20), so fit it per order as soon as there are results.

## Ranges file format

Plain text; `ogr_dist` parses it as a config fragment, `ogr_search --ranges FILE --range R0002` runs one of the ranges directly.

    # ogr_ranges: order 18, depth 3 (18613 stubs), 2 parts, weight proxy P=5 gamma=0.22 ...
    order 18
    space_depth 3
    weight_gamma 0.22
    nodes_per_weight 0.000351068            (only when known)
    range R0001 start=18/1-2-4 end=18/4-18-2 stubs=5192 weight=1.70946e+14 est_nodes=...   (est_nodes only when nodes per weight is known)
    range R0002 start=18/4-18-2 end=- stubs=13421 weight=1.7091e+14

A range is `[start, end)` in DFS (lexicographic) order of depth-K difference prefixes `N/d1-d2-d3`; `end=-` means "to the end of the space". Ranges are contiguous and cover the whole space
(each `end` is the next `start`); `stubs` and `weight` (proxy units) are informational. Prefix order is the order of the depth-K stub list (`ogr_dist space`, `gen_stubs`).

## Using it with ogr_dist and the search tool

1. `ogr_ranges split --order 20 --depth 3 --parts 4 --out work/ranges.txt` (with `--results`/`--gamma` when you have a fit).
2. Write `work/config.txt` (machines with an engine template, see `../ogr_dist/README.md`), then
   `ogr_dist plan --dir work --ranges work/ranges.txt --machines boxA,boxB,gpuC --chunks 400`. Each range is assigned to the least loaded machine (load / rate_mnps) and cut into chunks.
   With one range per machine give them directly: `--parts 3` and `--machines boxA,boxB,gpuC`, or write `machine=` into the range lines.
3. Copy `work/` (and the `ogr_search` binary with its table cache) to each machine; `ogr_dist run --dir work --machine NAME` on each (or let `ogr_search` take a range straight from `ranges.txt`: `ogr_search --ranges ranges.txt --range R0002 --checkpoint r2.ck --out r2.out`; one range = one run, and `ogr_search --merge r1.out r2.out ...` combines such runs exactly).
4. `ogr_dist status`, `ogr_dist merge` (coverage proof, found/length/digest, and the total node count; the nodes of ranges simply add up), `ogr_dist gaps` for what is missing, rerun the gaps with smaller chunks (`ogr_dist plan --ranges work/gaps.txt`), merge again.
5. Once a part of the space is done, `ogr_ranges fit --results work` gives a gamma that fits this order; use it for the next split of the leftovers (`ogr_ranges split ... --results work`).

Order 20 at K=3, 1000 parts of equal weight in 0.5 s (4 threads) - with the caveats above.

`--profile v3` is accepted; it is the only rule set and is recorded in work folders.
