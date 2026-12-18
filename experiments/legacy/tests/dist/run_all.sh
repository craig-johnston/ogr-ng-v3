#!/bin/bash
# Runs every ogr_dist test (small orders, ogr_search as the engine, idle priority, 2 threads per simulated machine). See lib.sh for the environment (table cache directory).
# validate1 takes minutes (order 17; pass ORDER as the first argument of this script for a shorter run, e.g. 16); reconcile adds a legacy cross-check when the probe is built.
D="$(dirname "$0")"; rc=0
for t in ranges negative big fuzz reconcile; do echo "######## $t"; bash $D/$t.sh || rc=1; done
echo "######## canonical"; bash $D/canonical.sh "14 15" "2 3" || rc=1
echo "######## validate1"; bash $D/validate1.sh ${1:-17} || rc=1
exit $rc
