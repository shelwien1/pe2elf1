#!/bin/bash
# tb.sh -- the mixer stages of mixstage.inc side by side: mix2 (the default), MixN of
# 2, 3 and 4 inputs, SSE2.
#
#   ./tb.sh [files...]          (default: book1 wcc386)
#
# Builds each as shipping and as tuning version in a temporary directory, codes every
# file with both and decodes it.  Checks: round trip; tuning = shipping; MixN of 2
# inputs = mix2.  Prints the sizes and the time of the shipping build.
# JOBS (default 4) run at a time, each with up to 2.5 GB of address space.
cd "$(dirname "$0")" || exit 1
JOBS=${JOBS:-4}
[ $# -gt 0 ] || set -- book1 wcc386
for f in "$@"; do [ -r "$f" ] || { echo "$f: no such file" >&2; exit 2; }; done
T=$(mktemp -d "${TMPDIR:-/tmp}/tb.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT

cat > "$T/list" <<END
mix2
mixN-2 -DUSE_MIXN=2
mixN-3 -DUSE_MIXN=3
mixN-4 -DUSE_MIXN=4
sse2 -DUSE_SSE2=1
END
build() { # name, release|tune, flags
  local d="$T/$1.$2" n=$1 k=$2; shift 2
  mkdir "$d" && cp -r *.inc *.hpp coder0i.cpp gc.sh IDX "$d" &&
  CXXEXTRA="$*" OUT=exe "$d/gc.sh" "$k" > "$d/log" 2>&1 || { echo "$n, $k: build failed: $(tail -1 "$d/log")"; touch "$T/failed"; }
}
one() { # name, file, its number
  local r="$T/$1.release" t="$T/$1.tune" b="f$3"
  local t0; t0=$(date +%s%N); "$r/exe" c "$2" "$r/$b.o"; t0=$(( ($(date +%s%N)-t0)/10000000 ))
  "$t/exe" c "$2" "$t/$b.o"; cmp -s "$r/$b.o" "$t/$b.o" || { echo "$1, $2: the tuning build DIFFERS"; touch "$T/failed"; }
  "$r/exe" d "$r/$b.o" "$r/$b.d"; cmp -s "$2" "$r/$b.d" || { echo "$1, $2: decoding FAILED"; touch "$T/failed"; }
  rm -f "$r/$b.d"; echo "$t0" > "$r/$b.t"
}
export -f build one; export T
while read -r n fl; do printf '%s\0%s\0' "build $n release $fl" "build $n tune $fl"; done < "$T/list" | xargs -0 -P "$JOBS" -I{} bash -c '{}'
[ -e "$T/failed" ] && { echo FAILED; exit 1; }
cut -d' ' -f1 "$T/list" | while read -r n; do i=0; for f in "$@"; do i=$((i+1)); printf '%s\0%s\0%s\0' "$n" "$f" $i; done; done | xargs -0 -P "$JOBS" -n3 bash -c 'one "$0" "$1" "$2"'
for n in $(cut -d' ' -f1 "$T/list"); do
  tot=0; line=; i=0
  for f in "$@"; do i=$((i+1)); b=f$i; s=$(wc -c < "$T/$n.release/$b.o"); tot=$((tot+s)); line="$line  $(basename "$f") $s $(printf '%d.%02ds' $(($(cat "$T/$n.release/$b.t")/100)) $(($(cat "$T/$n.release/$b.t")%100)))"; done
  printf '%-7s %9d %s\n' "$n" "$tot" "$line"
done
i=0; for f in "$@"; do i=$((i+1)); b=f$i; cmp -s "$T/mix2.release/$b.o" "$T/mixN-2.release/$b.o" || { echo "$f: MixN of 2 inputs DIFFERS from mix2"; touch "$T/failed"; }; done
if [ -e "$T/failed" ]; then echo FAILED; exit 1; else echo OK; fi
