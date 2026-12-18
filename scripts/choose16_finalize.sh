#!/bin/bash
# Collects the result files of scripts/choose16_verify.sh from several machines (copy their OUTDIRs next to each other) and says which columns are fully verified.
#   scripts/choose16_finalize.sh TABLE DIR [DIR...]
# For every column NS found in the directories: the slices PARTS (from the file names) must all have an .ok file and no .FAILED file may exist.
T=${1:?table}; shift
[ $# -ge 1 ] || { echo "usage: $0 TABLE DIR..."; exit 2; }
echo "table: $T  sha256 $(sha256sum "$T" | cut -d' ' -f1)"
status=0
for ns in $(ls "$@" 2>/dev/null | grep -o '^ns[0-9]*' | sort -u | tr -d ns | sort -n | uniq); do
  parts=$(ls "$@" 2>/dev/null | grep -o "^ns${ns}_p[0-9]*of[0-9]*" | sed 's/.*of//' | sort -u)
  for P in $parts; do
    ok=0; missing=""; failed=0
    for ((p = 0; p < P; ++p)); do
      f=$(ls "${@/%//ns${ns}_p${p}of${P}.ok}" 2>/dev/null | head -1)
      if [ -n "$f" ]; then ok=$((ok + 1)); else missing="$missing $p"; fi
      ls "${@/%//ns${ns}_p${p}of${P}.FAILED}" >/dev/null 2>&1 && failed=$((failed + 1))
    done
    if [ $failed -gt 0 ]; then echo "column ns=$ns ($P slices): FAILED in $failed slice(s)"; status=1
    elif [ $ok -eq $P ]; then echo "column ns=$ns ($P slices): VERIFIED, all $P slices OK, no mismatch"
    else echo "column ns=$ns ($P slices): $ok of $P slices done, missing:$missing"; status=1; fi
  done
done
exit $status
