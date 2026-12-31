#!/bin/sh
# tm.sh -- measure only: compress every file with the given exe, files in
# parallel, print the sizes and the total.  Used for hand experiments on a
# tuning build patched with IDX/setp.pl.
#
#   ./tm.sh [exe] [files...]        (default ./coder0i, book1 wcc386)

cd "$(dirname "$0")"
EXE=${1:-./coder0i}
case "$EXE" in */*) ;; *) EXE="./$EXE" ;; esac
[ $# -gt 0 ] && shift
[ $# -gt 0 ] || set -- book1 wcc386
tmp=${TMPDIR:-/tmp}/tm.$$
n=0; for f in "$@"; do n=$((n+1)); ( o="$tmp.$n"; "$EXE" c "$f" "$o" >/dev/null 2>&1 && : > "$o.ok" ) & done
wait
total=0; line=""; bad=0; n=0
for f in "$@"; do
  n=$((n+1)); o="$tmp.$n"
  if [ -f "$o.ok" ]; then s=$(wc -c < "$o"); else s=0; bad=1; echo "tm.sh: $EXE failed on $f" >&2; fi
  rm -f "$o" "$o.ok"
  total=$((total + s)); line="$line$(printf '%s %d  ' "$f" "$s")"
done
[ $bad = 0 ] && echo "$line total $total" || echo "$line total FAILED"
exit $bad
