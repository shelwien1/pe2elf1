#!/bin/bash
# Usage: compare.sh <reference komla-jpeg> <tested komla-jpeg> <file>... 
# For every file and mode (MODES, default "s f m"): the tested `c` output must equal the
# reference's byte for byte; the tested `d` must restore the original from the reference's
# container, and the reference `d` must restore it from the tested one. Env CROSS=0 skips the
# reference-side decode; EXTRA=1 also checks `c -t` and KOMLA_JPEG_NOAVX2=1 (SSE2 paths, both
# directions) on the tested tool. Prints one line per failure and a summary; exit 1 on failure.
ref=$1; tst=$2; shift 2
modes=${MODES:-s f m}
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
fail=0; n=0
for f in "$@"; do
  b=$(basename "$f")
  for m in $modes; do
    n=$((n+1))
    "$ref" c -$m "$f" "$tmp/r.kml" > /dev/null 2>"$tmp/r.err" || { echo "REF-C-FAIL $b -$m: $(cat $tmp/r.err)"; fail=1; continue; }
    if ! "$tst" c -$m "$f" "$tmp/t.kml" > "$tmp/t.out" 2>"$tmp/t.err"; then echo "C-FAIL $b -$m: $(head -c 300 $tmp/t.err)"; fail=1; continue; fi
    cmp -s "$tmp/r.kml" "$tmp/t.kml" || { echo "C-DIFF $b -$m: $(stat -c %s $tmp/r.kml) vs $(stat -c %s $tmp/t.kml), first diff at $(cmp $tmp/r.kml $tmp/t.kml 2>&1 | head -1 | sed 's/.*byte //')"; fail=1; }
    rm -f "$tmp/t.jpg"
    if ! "$tst" d "$tmp/r.kml" "$tmp/t.jpg" > /dev/null 2>"$tmp/t.err"; then echo "D-FAIL $b -$m: $(head -c 300 $tmp/t.err)"; fail=1;
    else cmp -s "$f" "$tmp/t.jpg" || { echo "D-DIFF $b -$m"; fail=1; }; fi
    if [ "${EXTRA:-0}" = 1 ]; then
      "$tst" c -$m -t "$f" "$tmp/tt.kml" > /dev/null 2>&1 && cmp -s "$tmp/r.kml" "$tmp/tt.kml" || { echo "T-DIFF $b -$m (c -t)"; fail=1; }
      KOMLA_JPEG_NOAVX2=1 "$tst" c -$m "$f" "$tmp/ts.kml" > /dev/null 2>&1 && cmp -s "$tmp/r.kml" "$tmp/ts.kml" || { echo "SSE-C-DIFF $b -$m"; fail=1; }
      rm -f "$tmp/ts.jpg"; KOMLA_JPEG_NOAVX2=1 "$tst" d "$tmp/r.kml" "$tmp/ts.jpg" > /dev/null 2>&1 && cmp -s "$f" "$tmp/ts.jpg" || { echo "SSE-D-DIFF $b -$m"; fail=1; }
    fi
    if [ "${CROSS:-1}" = 1 ] && [ -f "$tmp/t.kml" ] && ! cmp -s "$tmp/r.kml" "$tmp/t.kml"; then
      rm -f "$tmp/x.jpg"
      "$ref" d "$tmp/t.kml" "$tmp/x.jpg" > /dev/null 2>&1 && cmp -s "$f" "$tmp/x.jpg" || { echo "XD-FAIL $b -$m (reference cannot restore tested output)"; fail=1; }
    fi
  done
done
echo "checked $n file/mode pairs: $([ $fail = 0 ] && echo all OK || echo FAILURES)"
exit $fail
