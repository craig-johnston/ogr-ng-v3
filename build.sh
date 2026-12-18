#!/bin/sh
# Usage: ./build.sh [tool ...]    tools: ogr_tables ogr_verify ogr_survey ogr_search ogr_search_asm ogr_ranges ogr_dist ogr_bench   (default: all)
here=$(cd "$(dirname "$0")" && pwd)
tools="$*"
[ -z "$tools" ] || [ "$tools" = "all" ] && tools="ogr_tables ogr_verify ogr_survey ogr_search ogr_search_asm ogr_ranges ogr_dist ogr_bench"
failed=""
for t in $tools; do
  if [ ! -f "$here/tools/$t/build.sh" ]; then echo "unknown tool $t"; failed="$failed $t"; continue; fi
  echo "=== building $t"
  (cd "$here/tools/$t" && sh build.sh) || failed="$failed $t"
done
if [ -n "$failed" ]; then echo "FAILED:$failed"; exit 1; fi
echo "ALL BUILDS OK"
