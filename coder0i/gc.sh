#!/bin/sh
# gc.sh -- Linux build script for coder0i.
#
#   ./gc.sh            shipping build: every IDX knob folded            -> ./coder0i
#   ./gc.sh tune       tuning build: "Const 0" knobs stay live "!MAP!"
#                      objects that IDX/opt.pl patches in the binary   -> ./coder0it
#
# Both write the same stream (t1.sh checks it), and so does any other C++20
# compiler with any flags: the program holds no floating point.
#
# Overridable from the environment:
#   CXX       compiler         (default: g++)
#   TARG      -march target    (default: haswell; "none" = the compiler's own)
#   CXXEXTRA  extra flags
#   OUT       output name      (default: coder0i / coder0it)
#   SRC       source file      (default: coder0i.cpp)

set -e
cd "$(dirname "$0")"
CXX=${CXX:-g++}
TARG=${TARG:-haswell}
SRC=${SRC:-coder0i.cpp}
case "${1:-release}" in
  release) NOCONST=1; USENEW=0; DEF=;       EXE=${OUT:-coder0i} ;;
  tune)    NOCONST=0; USENEW=1; DEF=-DTUNE; EXE=${OUT:-coder0it} ;;
  *) echo "usage: $0 [release|tune]" >&2; exit 1 ;;
esac

# MOD/*.inc from IDX/*.idx (IDX-FORMAT.md): IDX_NOCONST=1 folds every knob; the
# second argument is USE_NEW, 1 = the tables are allocated, 0 = fixed arrays
genmod() {
  mkdir -p MOD
  for f in IDX/*.idx; do
    b=$(basename "$f" .idx)
    IDX_NOCONST=$1 perl IDX/idx2inc.pl "$f" "$2" >/dev/null
    mv -f "IDX/${b}_h.inc" "IDX/${b}_p.inc" MOD/
  done
}
# MOD/ ships in git: it is left in the shipping state whatever ran last, also when
# interrupted (sh runs the EXIT trap on a signal only if that has a trap too)
[ $NOCONST = 1 ] || { trap 'genmod 1 0' EXIT; trap 'exit 130' INT TERM HUP; }
genmod $NOCONST $USENEW

[ "$TARG" = none ] && ARCH= || ARCH="-march=$TARG"
FLAGS="-std=c++23 -DNDEBUG -D_FILE_OFFSET_BITS=64 $DEF -O3 $ARCH -fomit-frame-pointer -fno-stack-protector -flto=auto -Wall $CXXEXTRA"
echo $CXX $FLAGS $SRC -static -s -o "$EXE"
$CXX $FLAGS $SRC -static -s -o "$EXE"
ls -l "$EXE"
