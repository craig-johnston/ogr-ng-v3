# Interval and gap-shape study (code)

Programs that test bounds on where the next marks can lie (conflict, history and price bounds, interval coverage) on samples of search nodes, and check them against exhaustive
enumeration. `lab.cpp` runs a bound over a panel of nodes, `check.cpp` and `refute.cpp` are the independent checkers, `panel.js`, `walks.inc` and `tree.js` generate the samples.
None of the bounds paid for itself inside the search; the results are summarised in [../../EXPERIMENTS.md](../../EXPERIMENTS.md).
