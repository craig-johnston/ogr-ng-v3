# OGR-NG v3

A faster exhaustive search for Optimal Golomb Rulers (OGR), with a CPU core and a GPU core, built on the line of the FLEGE 2.0 core of the distributed.net client.

An Optimal Golomb Ruler with n marks is the shortest ruler whose marks have all-different pairwise distances. The only way to prove a ruler optimal is to search every
candidate. distributed.net did this up to OGR-28, which took 3,198 days of its whole network. OGR-29 and OGR-30 have not been searched: with the existing core they were out of reach.

## What it changes

OGR-NG v3 makes OGR-29 cheaper than OGR-28 was, and brings OGR-30 within reach of GPUs. Two things combine to give that.

**1. It searches far less.** A *node* is one trial placement of a mark; the size of the search is the number of nodes. OGR-NG v3 cuts off branches that cannot lead to a
ruler much earlier than FLEGE does, so the same complete search visits about a tenth of the nodes or fewer:

| | FLEGE | OGR-NG v3 | Fewer nodes |
|---|---:|---:|---:|
| OGR-28 | 58.8 Exa | 4.8 Exa | **91.8%** fewer |
| OGR-29 | 84.2 Exa | 8.2 Exa | **90.3%** fewer |
| OGR-30 | 2,276 Exa | 125.4 Exa | **94.5%** fewer |

Nodes in one complete pass of the search tree; 1 Exa = 10^18. These are estimates from a statistical survey of the tree (`ogr_survey`), not counts.

**2. The cores do more useful work per second.** A CPU core of OGR-NG v3 does more checking at each node, so it visits fewer nodes per second than FLEGE's hand-tuned assembly (171 million against
516 million per second on the machine below). But each node it visits stands for much more of the search, so a complete search still finishes sooner. And there is now a GPU core: one RTX 4070 visits about a billion
nodes per second, almost six times as many as all 18 threads of the CPU.

### Estimated time for one complete pass

Reference machine: Intel i5-13500 with an NVIDIA RTX 4070. **"CPU" means all 18 threads of the i5-13500 working together; "GPU" means one RTX 4070.** Time is in years of continuous running.

| | FLEGE (CPU) | OGR-NG v3 (CPU) | OGR-NG v3 (GPU) |
|---|---:|---:|---:|
| OGR-28 | 3,610 years | 890 years (75% less time than FLEGE) | **155 years** (96% less time than FLEGE) |
| OGR-29 | 5,170 years | 1,510 years (71% less time than FLEGE) | **260 years** (95% less time than FLEGE) |
| OGR-30 | 139,800 years | 26,900 years (81% less time than FLEGE) | **4,770 years** (97% less time than FLEGE) |

FLEGE finished OGR-28 in what would be 3,610 years on this CPU. Compared with that pass:

- OGR-29 on the CPU: 1,510 years, 58% less time than FLEGE needed for OGR-28.
- OGR-29 on the GPU: 260 years, 93% less time than FLEGE needed for OGR-28.
- OGR-30 on the CPU: 26,900 years, 7.4 times as long as FLEGE needed for OGR-28.
- OGR-30 on the GPU: 4,770 years, 32% more time than FLEGE needed for OGR-28.

So OGR-29 now costs less than OGR-28 did, even on CPUs alone. OGR-30 is about seven times the OGR-28 effort on CPUs alone, but only about a third more with GPUs: from out of reach to a project of the size of OGR-28.

How the figures are made: time = nodes in the whole tree divided by nodes per second. The node counts are the survey estimates above. The rates are measured by `ogr_bench`, which runs FLEGE, the CPU core and the GPU core to
completion on the same stubs of the OGR-29 and OGR-30 trees (a *stub* is a prefix of marks, the unit of work; `data/bench`, results in [tests/bench/results](tests/bench/results)). OGR-28 uses the rates measured on
OGR-29, and FLEGE's OGR-29 rate is used for OGR-30 because its assembly cores stop at order 29. `node tests/bench/readme_tables.js` regenerates these tables.

Read them as planning figures. The survey intervals are about +-10% (OGR-29) and +-15% (OGR-30), the rate on a sample of stubs is not exactly the rate on the whole tree, and the figures do not include a second pass for
redundancy (the OGR-28 campaign did at least two). No new Golomb ruler or lower bound is claimed. Other machines (including an H200) and fleet projections are in [docs/RESULTS.md](docs/RESULTS.md).

## How it works

[docs/OPTIMISATIONS.md](docs/OPTIMISATIONS.md) explains what FLEGE does and what OGR-NG v3 adds, in two parts.

- **Pruning** (fewer nodes): limits that use the forward-exclusion bit map as well as the used distances; the late price rule, which bounds the remaining gaps together in the second half of the ruler; the
  central pair test at one fixed depth; and screening of work units that cannot contain a ruler.
- **Engines** (faster nodes, more hardware): a C++/AVX2 CPU core that narrows its bit maps as the room left shrinks and counts the last level with a population count; a GPU core with a persistent kernel, small thread
  groups per search and on-device expansion of each work unit; exact checkpoints and resume on both.

The rules are specified in [docs/SPEC.md](docs/SPEC.md); every idea that was tried and left out is in [experiments/EXPERIMENTS.md](experiments/EXPERIMENTS.md).

## Evidence

- The CPU core, the GPU core and a simple reference implementation return identical solutions, checksums and node counts on fixed test cases, on 384 (OGR-29) and 622 (OGR-30) sample stubs, on complete trees of orders
  12 to 14 compared with an independent brute-force walk, and across splits and suspend/resume.
- Complete searches of small orders with the CPU core agree with FLEGE: OGR-17, OGR-18 and OGR-19 each give exactly one ruler, of the published length (199, 216 and 246), with the same solution checksum as FLEGE. OGR-NG v3 needs 43.3, 42.3
  and 399.7 billion nodes against FLEGE's 69.3, 95.0 and 907.2 billion ([docs/RESULTS.md](docs/RESULTS.md)).
- Survey estimates of the full OGR-26 to OGR-30 trees and the benchmark results are in [docs/RESULTS.md](docs/RESULTS.md). What each test covers: [tests/STATUS.md](tests/STATUS.md).

## What is assumed and what is proved

- **Published optimal lengths up to 28 marks.** The pruning tables use them. Most come from distributed.net's own exhaustive searches, which this project did not repeat; it did re-run OGR-17 to OGR-21, and the
  stub holding each known ruler for 20 to 28 marks. See [docs/ASSUMPTIONS.md](docs/ASSUMPTIONS.md).
- **Correctness of the pruning.** The pruning rules (table-based limits, late price rule, central pair test), the reflection symmetry, and the completeness of the search that uses them together are machine-checked in
  Lean 4 ([lean/](lean/)), assuming the lookup tables and the rule data are correct. The 64-bit implementation of the pair test and all the engines are tested against references, not proved.
  [docs/PROOFS.md](docs/PROOFS.md) lists every claim with its status and the known weak points.
- **The seed table.** The 2 MiB table everything is derived from has a checksum. Its entries for up to 15 marks were regenerated here and match; the 16-mark entries are being rechecked
  ([data/tables/VERIFICATION.md](data/tables/VERIFICATION.md)).
- **Lower bounds.** [lean/bounds/](lean/bounds/) proves lower bounds on the length of Golomb rulers (for example, 30 marks need length at least 631) by a different method, independent of the search. Each proof can be re-checked from an archive of its Lean modules attached to the release `bounds-v1`.

## Repository layout

| Path | Contents |
|---|---|
| `src/` | the search cores: specification, CPU engine, CUDA engine, and the FLEGE assembly core used for comparison |
| `tools/` | search, work distribution, verification, tables, tree-size survey, benchmark |
| `tests/` | the test suite and the benchmark against FLEGE |
| `docs/` | specification, optimisations, assumptions, proofs, results, building |
| `lean/` | machine-checked proofs |
| [`experiments/`](experiments/EXPERIMENTS.md) | the ideas that were tried and not adopted, with results, and the code behind them |

## Build and run

See [docs/BUILDING.md](docs/BUILDING.md) (Windows and Linux).

## Credits

The Shift Algorithm (McCracken, Duke University; Dollas, Rankin and McCracken 1998), GVANT (Garry and Vanderschel), GARSP (Garry and Adorni), FLEGE (Feiri and Levet), and distributed.net's FLEGE
core are the starting point. The pruning rules, the GPU engine and the code optimisation here are new.
