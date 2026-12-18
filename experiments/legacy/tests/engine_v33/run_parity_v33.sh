#!/bin/bash
# v3.3 CPU/GPU parity on the 85 fixed cases of tests/engine_v32/cases (stubs of orders 16..30 incl. solution-bearing ones): stub_nodes, found, first_len and digest
# of ogr_search33 --engine cpu must equal --engine gpu for every case file. Usage: run_parity_v33.sh <cache-dir> [orders...]
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
exe="$root/tools/ogr_search33/bin/ogr_search33.exe"; [ -x "$exe" ] || exe="$root/tools/ogr_search33/bin/ogr_search33"
cache=$1; shift
orders="$@"; [ -z "$orders" ] && orders="16 17 18 19 20 21 22 23 24 25 26 27 28 29 30"
fail=0
for n in $orders; do
  f="$root/tests/engine_v32/cases/queue_n$n.txt"
  c=$("$exe" --order $n --manifest "$f" --allow-overlap --engine cpu --threads 4 --normal --cache-dir "$cache" --quiet 2>&1 | grep "^RESULT" | sed 's/ wall_sec=.*//; s/engine=cpu //')
  g=$("$exe" --order $n --manifest "$f" --allow-overlap --engine gpu --quota 262144 --normal --cache-dir "$cache" --quiet 2>&1 | grep "^RESULT" | sed 's/ wall_sec=.*//; s/engine=gpu //')
  if [ -n "$c" ] && [ "$c" = "$g" ]; then echo "order $n: CPU == GPU: $c" | cut -c1-200; else echo "order $n: MISMATCH"; echo "  cpu: $c"; echo "  gpu: $g"; fail=1; fi
done
[ $fail = 0 ] && echo "PASS parity" || echo "FAILED parity"
exit $fail
