#!/bin/sh
# jpegdiff's parameters: MOD/ of IDX/, and builds of it (Linux; gc.bat is for Windows).
#
#   ./mk.sh mod              MOD/ in the shipping form, all parameters folded
#   ./mk.sh release [OUT]    that, and then ./jpegdiff
#   ./mk.sh tuning [OUT]     every parameter live (!MAP! patterns): ./jpegdiff-tune
#   ./mk.sh jdtune [OUT]     the same for IDX/jdtune.cpp, which codes dumps: ./jdtune
#   ./mk.sh dump OUT         a jpegdiff that writes them ($JPEGDIFF_DUMP, jpgcore.inc)
#   ./mk.sh check a b ...    both builds make the same .dif of each pair, and restore it
#
# MOD/ is a build input that is kept as it is made by "mod", so that a build needs
# no perl.  Run it after editing IDX/.
set -e
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
CXX=${CXX:-clang++}
FLAGS="${CXXFLAGS:--O2} -std=c++17 -w -I$here/Lib3 -I$here"

# $1 where to, $2 UseNew (0: tables are arrays), $3 1 to fold all
gen() {
  mkdir -p "$1"
  for f in "$here"/IDX/*.idx; do
    b=$(basename "$f" .idx)
    IDX_NOCONST=$3 perl "$here/IDX/idx2inc.pl" "$f" "$2" >/dev/null
    mv -f "$here/IDX/${b}_h.inc" "$here/IDX/${b}_p.inc" "$1/"
  done
}
# $1 source, $2 executable: with live parameters.  These are in MOD/ of a directory of their own.
live() {
  t=$(mktemp -d); trap 'rm -rf "$t"' EXIT; gen "$t/MOD" 1 0
  for f in "$here"/*.inc "$here"/*.cpp; do ln -s "$f" "$t/"; done
  ln -s "$here/Lib3" "$t/"; mkdir "$t/IDX"; ln -s "$here"/IDX/*.cpp "$t/IDX/"      # (not IDX itself: its .. is here)
  $CXX ${CXXFLAGS:--O2} -march=haswell -std=c++17 -w -I"$t/Lib3" -I"$t" -o "$2" "$t/$1"
  [ "$(grep -a -c '!MAP!' "$2")" -gt 0 ] || { echo "mk.sh: $2 has no live parameters" >&2; exit 1; }
}
case "$1" in
mod)     gen "$here/MOD" 0 1 ;;
release) gen "$here/MOD" 0 1; $CXX $FLAGS "$here/jpegdiff.cpp" -o "${2:-jpegdiff}" ;;
tuning)  live jpegdiff.cpp "${2:-jpegdiff-tune}" ;;
jdtune)  live IDX/jdtune.cpp "${2:-jdtune}" ;;
dump)    $CXX $FLAGS -DJPEGDIFF_DUMP "$here/jpegdiff.cpp" -o "$2" ;;
check)
  shift; t=$(mktemp -d); "$here/mk.sh" release "$t/r"; "$here/mk.sh" tuning "$t/t"
  while [ $# -gt 1 ]; do
    "$t/r" c "$1" "$2" "$t/1"; "$t/t" c "$1" "$2" "$t/2"; "$t/t" d "$1" "$t/1" "$t/3"
    cmp "$t/1" "$t/2" && cmp "$t/3" "$2" && echo "$2: the same, $(wc -c <"$t/1") bytes"; shift 2
  done; rm -rf "$t" ;;
*) sed -n '2,/^set/p' "$0" | grep '^#'; exit 2 ;;
esac
