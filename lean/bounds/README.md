# Lower bounds on the length of Golomb rulers: Lean proofs

This is **separate from the search** and is not used by it. It proves, in Lean 4, that every Golomb ruler with n marks has two marks at least L apart (the statement
`LeapsInBounds.Golomb.LowerBound n L`), by checking an integer proof tree produced by a search over shifted-rank relaxations.

| Marks n | Length bound L | Lean theorem | Modules | Bundle (release asset) |
|---:|---:|---|---:|---|
| 11 | 69 | `Pure11L69.lower_11` | 159 | `bounds-Pure11L69.tar.gz` |
| 11 | 72 | `Pure11L72.lower_11` | 939 | `bounds-Pure11L72.tar.gz` |
| 12 | 85 | `Pure12L85.lower_12` | 984 | `bounds-Pure12L85.tar.gz` |
| 13 | 101 | `Pure13L101.lower_13` | 2,173 | `bounds-Pure13L101.tar.gz` |
| 14 | 118 | `Pure14L118.lower_14` | 1,050 | `bounds-Pure14L118.tar.gz` |
| 15 | 137 | `Pure15L137.lower_15` | 310 | `bounds-Pure15L137.tar.gz` |
| 16 | 158 | `Pure16L158.lower_16` | 228 | `bounds-Pure16L158.tar.gz` |
| 17 | 181 | `Pure17L181.lower_17` | 1,329 | `bounds-Pure17L181.tar.gz` |
| 18 | 205 | `Pure18L205.lower_18` | 30 | `bounds-Pure18L205.tar.gz` |
| 19 | 231 | `Pure19L231.lower_19` | 20 | `bounds-Pure19L231.tar.gz` |
| 20 | 259 | `Pure20L259.lower_20` | 385 | `bounds-Pure20L259.tar.gz` |
| 23 | 352 | `Pure23L352.lower_23` | 8 | `bounds-Pure23L352.tar.gz` |
| 25 | 423 | `Pure25L423.lower_25` | 14 | `bounds-Pure25L423.tar.gz` |
| 26 | 461 | `Pure26L461.lower_26` | 8 | `bounds-Pure26L461.tar.gz` |
| 27 | 501 | `Pure27L501.lower_27` | 21 | `bounds-Pure27L501.tar.gz` |
| 29 | 586 | `Pure29L586.lower_29` (does not use the published optimum for 28 marks) | 328 | `bounds-Pure29L586.tar.gz` |
| 30 | 631 | `Pure30L631.lower_30` | 242 | `bounds-Pure30L631.tar.gz` |

Each theorem has no hypothesis and depends only on the axioms `propext`, `Classical.choice` and `Quot.sound` (`FinalCheck.lean` in each bundle prints them). They were checked with Lean 4.37.0-rc1
and Mathlib `903b0b6f8adcb9254cd914395f1e1c7902548c2b`. The method and the shifted-rank checker are K. Hashimoto's (Leaps-in-Bounds, MIT licence); the proof trees and the exporters are new here.
For 16 and 17 marks the bound is one more than the value verified in the Leaps-in-Bounds registry. For 21, 22, 24 and 28 marks only weaker bounds or conditional bounds were checked, and they are not included.

## How to check a bound

The generated Lean modules (about 360 MB of text for all bounds, 42 MB compressed) are not in git. They are attached to the repository's **release `bounds-v1`**, one archive per bound. Each archive holds the
import closure of the theorem (the generated modules, the support module `SignedFrontier`, and the five upstream files it needs, with their licence), `SHA256SUMS`, `FinalCheck.lean` and a checker.

    tar xzf bounds-Pure30L631.tar.gz && cd Pure30L631
    sha256sum -c SHA256SUMS                                  # the same hashes as manifests/Pure30L631.sha256 in this repository
    node check.js <path to lean/ of this repository> --workers 8     # needs `lake exe cache get` there first

`check.js` compiles every module in dependency order in parallel, runs `FinalCheck.lean` and prints the axioms of the theorem. A large closure needs about 1.5 GB of memory per worker; the 30-mark bound
takes a few CPU-hours. Bundles re-checked with `check.js` on a clean Mathlib project: 11 marks (length 69), 15, 18, 19, 23, 25, 26 and 27 marks. When the modules were first built, the bounds for 11 to 19, 23, 25 to 27 and 30 marks were also rebuilt in a clean directory and every module was replayed with `leanchecker`.

## Where the modules come from

`generator/` holds the tools that write the modules from an integer proof tree, and `bounds-trees.tar.gz` (same release) the trees. Fourteen of the bounds (13 to 20, 23, 25 to 27, 29, 30) and the 11-mark bound of length 69
were regenerated from their trees on a clean checkout and are byte for byte the modules in the bundles; see `generator/README.md` (the 11-mark bound of length 72 and the 12-mark bound could not be regenerated
exactly). `certificates/*.dag.json` are the dependency graphs of the generated modules, `manifests/<Name>.sha256` the hashes of every file of a bundle.

The names of some modules (`SignedFrontier`, `CertHelpers`) are fixed by the hashes of the files that import them.

## Limits

- Not complete: for 21, 22, 24 and 28 marks the full proof trees were not closed, and there are no bounds for them here.
- The Lean statement is `LowerBound n L` of Leaps-in-Bounds. Nothing here connects it to the search, which does not use it.
