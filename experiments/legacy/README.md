# Older source tree (variants kept for reference)

This is a larger, older copy of the source tree. It still contains the code of the rule variants and GPU engine designs that are described in
[../EXPERIMENTS.md](../EXPERIMENTS.md) and were left out of the final cores: earlier rule sets, the experimental rules, the GPU tuning copies, and
the optional rule C2 in its original form. Use it to rebuild a variant when revisiting one of those ideas.

It is not maintained and its tools and tests may differ from the ones in the main tree. Build it with `build.cmd` (Windows) or `build.sh` (Linux)
from this folder; the table cache it needs is built with its own `tools/ogr_tables`.
