# Measurement code and analysis studies

Code kept for the experiments summarised in [../EXPERIMENTS.md](../EXPERIMENTS.md). Nothing here is needed to build or run the search.

| Folder | What it is |
|---|---|
| `measurement/` | Panel generators, guarded CPU and GPU timing runners, and the programs used to time each variant against a control build. |
| `variant_generators/` | Scripts that derived each experimental build from the reference sources (for example the gap-cap and position-box tables). |
| `early_rules/` | Code of the early pruning variants (window tables, the larger second bank, the table extension, dispatcher screens). |
| `cover/` | The conflict-cover study: a per-node rule that removes 20% to 55% of the nodes but costs more than it saves. |
| `intervals/` | The interval and gap-shape study: conflict, history and price bounds, with the checkers used to test them. |

The programs are research code. They were written against an older copy of the source tree (`../legacy/`) and expect its headers and table cache.
