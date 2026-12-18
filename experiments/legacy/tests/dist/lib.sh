# Shared helpers for the ogr_dist tests (bash; Git Bash on Windows or Linux). Source me.
# The engine is ogr_search (tools/ogr_search, build it first). Environment:
#   OGR_TEST_ENGINE     engine exe (default: tools/ogr_search/bin/ogr_search)
#   OGR_TEST_CACHE_DIR  table cache directory holding ogr_v31_b16.tables (default: $OGR_CACHE_DIR, else <repo>/build/cache). If the tables are missing the
#                       directory must hold choose16.bin, or set OGR_TEST_CHOOSE16=<file> (test input only, never committed); the first run builds the tables.
#   OGR_TEST_TMP        scratch dir (default: <repo>/build/dist_tests)
#   OGR_TEST_THREADS    threads per simulated machine (default 2; two machines run at once, idle priority)
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
EXE=""; case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) EXE=".exe";; esac
DIST="$ROOT/tools/ogr_dist/bin/ogr_dist$EXE"
RANGES="$ROOT/tools/ogr_ranges/bin/ogr_ranges$EXE"
PROBE="$ROOT/tools/ogr_dist/bin/probe_children$EXE"
OGR_TEST_ENGINE="${OGR_TEST_ENGINE:-$ROOT/tools/ogr_search/bin/ogr_search$EXE}"
[ -x "$DIST" ] && [ -x "$RANGES" ] || { echo "build tools/ogr_dist and tools/ogr_ranges first (build.cmd / build.sh)"; exit 2; }
[ -x "$OGR_TEST_ENGINE" ] || { echo "engine not found: $OGR_TEST_ENGINE (build tools/ogr_search, or set OGR_TEST_ENGINE)"; exit 2; }
native() { if command -v cygpath >/dev/null 2>&1; then cygpath -m "$1"; else echo "$1"; fi; }
S="${OGR_TEST_TMP:-$ROOT/build/dist_tests}"; mkdir -p "$S"; S="$(cd "$S" && pwd)"
CD="${OGR_TEST_CACHE_DIR:-${OGR_CACHE_DIR:-$ROOT/build/cache}}"
if [ ! -f "$CD/ogr_v31_b16.tables" ]; then
  [ -n "$OGR_TEST_CHOOSE16" ] || [ -f "$CD/choose16.bin" ] || { echo "no table cache in $CD: put choose16.bin there or set OGR_TEST_CHOOSE16=<file>"; exit 2; }
  echo "building the table cache in $CD (first run only)"
  "$OGR_TEST_ENGINE" --order 14 --depth 1 --cache-dir "$(native "$CD")" ${OGR_TEST_CHOOSE16:+--choose16 "$(native "$OGR_TEST_CHOOSE16")"} --quiet >/dev/null || { echo "table build failed"; exit 2; }
fi
ENGINE="$(native "$OGR_TEST_ENGINE")"; CACHE="$(native "$CD")"
TH="${OGR_TEST_THREADS:-2}"
PASS=0; FAILN=0
check() { if [ "$2" = "$3" ]; then echo "  PASS  $1 ($2)"; PASS=$((PASS+1)); else echo "  FAIL  $1: got '$2' expected '$3'"; FAILN=$((FAILN+1)); fi; }
checkre() { if echo "$2" | grep -Eq "$3"; then echo "  PASS  $1"; PASS=$((PASS+1)); else echo "  FAIL  $1: '$2' does not match /$3/"; FAILN=$((FAILN+1)); fi; }
summary() { echo "RESULT: $PASS passed, $FAILN failed"; [ $FAILN -eq 0 ]; }
# expected values come from data/golden/frozen_values.txt (found = 1 for orders 14..20; digests / lengths / canonical totals by key)
GOLD="$ROOT/data/golden/frozen_values.txt"
gold() { sed -n "s/^$1[ 	]*=[ 	]*\([^ 	#]*\).*/\1/p" "$GOLD" | tr -d ',_' | head -1; }
known() { local l; l=$(gold ogr$1_length); [ -n "$l" ] && echo "1 $l $(gold ogr$1_xor_digest)"; }   # "found first_len xor_digest" of order $1
known_canon() { gold ogr$1_canonical_nodes; }                                                    # exact canonical node total of order $1
# canon_of "<merge output>" -> the canonical node total
canon_of() { echo "$1" | sed -n 's/^canonical nodes: \([0-9]*\).*/\1/p' | head -1; }
raw_of() { echo "$1" | sed -n 's/^totals[^:]*: nodes(raw sum)=\([0-9]*\).*/\1/p' | head -1; }
# mkcfg DIR ORDER K GAMMA : config with two simulated CPU machines m1 and m2 (TH threads each, checkpoint every CKPT_SEC=3 s)
mkcfg() { mkdir -p "$1"; cat > "$1/config.txt" <<CFG
order $2
space_depth $3
weight_gamma $4
template search {bin} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --threads {threads} --checkpoint-sec {ckpt_sec} --cache-dir {cache} {normal}
machine m1 template=search engine=newcpu threads=$TH ckpt_sec=${CKPT_SEC:-3} bin=$ENGINE cache=$CACHE rate_mnps=1 normal_arg=--normal
machine m2 template=search engine=newcpu threads=$TH ckpt_sec=${CKPT_SEC:-3} bin=$ENGINE cache=$CACHE rate_mnps=1 normal_arg=--normal
CFG
}
# gamma by order for the tests
gam() { case $1 in 17|18) echo 0.22;; 19) echo 0.205;; *) echo 0.19;; esac; }
# planrun DIR ORDER K PARTS NCHUNKS : write config, ogr_ranges -> ogr_dist plan (no workers started)
planonly() {
  local D=$1 O=$2 K=$3 P=$4 NCH=$5; rm -rf "$D"; mkcfg "$D" $O $K $(gam $O)
  "$RANGES" split --order $O --depth $K --parts $P --gamma $(gam $O) --out "$D/ranges.txt" >/dev/null || return 1
  "$DIST" plan --dir "$D" --ranges "$D/ranges.txt" --machines m1,m2 --npw 1 --chunks $NCH | tail -5
}
# fullrun DIR ORDER K PARTS NCHUNKS : plan and run both machines to completion (idle priority)
fullrun() {
  local D=$1
  planonly "$@" || return 1
  "$DIST" run --dir "$D" --machine m1 --idle > "$D/m1.out" 2>&1 &
  "$DIST" run --dir "$D" --machine m2 --idle > "$D/m2.out" 2>&1
  wait
}
