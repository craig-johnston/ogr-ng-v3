# Conflict cover (study code)

A per-node rule that finds sets of future marks that cannot all be placed without repeating a distance. It removes 20% to 24% of the nodes on a CPU and 52% to 55% on a GPU, but one
call costs 7 to 8 placements and saves about 2, so the run time goes up by 4% to 5% on a CPU and does not improve on a GPU. Details: [../../EXPERIMENTS.md](../../EXPERIMENTS.md).

`colab.cpp` and `rules.h` are the experiment and the rule; `timed.ps1` and `gpurun.ps1` run the guarded timings (they refuse to run on a loaded machine); `build.cmd` builds with
the older source tree.
