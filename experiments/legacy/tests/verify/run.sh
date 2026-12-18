#!/bin/sh
# Quick end-to-end verification (see run.cmd). Exit code 0 = all passed.
# Tables come from the table cache: OGR_CACHE_DIR (default <repo>/build/cache) must hold the cache files or the seed choose16.bin (or set OGR_CHOOSE16=<seed file>).
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
: "${OGR_CACHE_DIR:=$ROOT/build/cache}"; export OGR_CACHE_DIR
trap 'echo "TESTS VERIFY: FAIL"' EXIT
sh "$ROOT/tools/ogr_verify/build.sh"
sh "$ROOT/tools/ogr_survey/build.sh"
"$ROOT/tools/ogr_verify/bin/ogr_verify" all --quick
"$ROOT/tools/ogr_survey/bin/ogr_survey" --selfcheck --quick
"$ROOT/tools/ogr_survey/bin/ogr_survey" --order 12 --exact --split 4 --threads 2 | grep -q "EXACT order=12 flege_nodes=640467 v31_nodes=488583"
trap - EXIT
echo "TESTS VERIFY: PASS"
