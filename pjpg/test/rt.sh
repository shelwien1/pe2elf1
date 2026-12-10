#!/bin/sh
#  rt.sh PJPG FILE...   round trip (PLAN.md section 12)
#
#  Compresses each file with PJPG, decompresses the archive and compares the
#  result with the file. Prints sizes and times per file and the totals;
#  exit status 1 if a file did not come back. A directory stands for the
#  files in it. With env REF=OTHER_PJPG, OTHER_PJPG compresses each file too
#  and its archive must be the same bytes (two builds, one format).
pj=${1:?usage: rt.sh PJPG FILE...}
shift
case $pj in /*) ;; *) pj=$(pwd)/$pj ;; esac
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
ms() { date +%s%N | cut -c1-13; }
bad=0 n=0 tin=0 tout=0 tc=0 td=0
for a in "$@"; do
  if [ -d "$a" ]; then set -- "$a"/*; else set -- "$a"; fi
  for f in "$@"; do
    [ -f "$f" ] || continue
    t0=$(ms)
    "$pj" c "$f" "$tmp/c" 2>/dev/null
    rc=$?
    t1=$(ms)
    "$pj" d "$tmp/c" "$tmp/d" 2>/dev/null
    rd=$?
    t2=$(ms)
    in=$(wc -c < "$f")
    out=$(wc -c < "$tmp/c" 2>/dev/null || echo 0)
    st=ok
    if [ $rc != 0 ] || [ $rd != 0 ] || ! cmp -s "$f" "$tmp/d"; then st=FAIL; bad=1; fi
    if [ -n "$REF" ]; then
      "$REF" c "$f" "$tmp/r" 2>/dev/null
      cmp -s "$tmp/c" "$tmp/r" || { st="$st, $REF differs"; bad=1; }
    fi
    printf "%-44s %10d %10d %7d ms %7d ms  %s\n" "$(basename "$f")" "$in" "$out" $((t1 - t0)) $((t2 - t1)) "$st"
    n=$((n + 1)) tin=$((tin + in)) tout=$((tout + out)) tc=$((tc + t1 - t0)) td=$((td + t2 - t1))
    rm -f "$tmp/c" "$tmp/d" "$tmp/r"
  done
done
printf "%-44s %10d %10d %7d ms %7d ms  %d files\n" total $tin $tout $tc $td $n
exit $bad
