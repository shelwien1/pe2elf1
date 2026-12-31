#!/bin/sh
#  pjpg's build: regenerate pjpg0j.inc and MOD/ and compile (PLAN.md section 3).
#
#      ./mk.sh fsm            pjpg0.inc -> pjpg0i.inc (preprocessed) -> pjpg0j.inc
#                             (coro_fsm.pl); build nothing
#      ./mk.sh mod            regenerate MOD/l3 in the shipping form, build nothing
#      ./mk.sh release        fsm, mod, then ./pjpg (every parameter folded)
#      ./mk.sh tuning         tuning build: Debug 1, Const 0, every knob of IDX/l3
#                             and IDX/l3v live (!MAP! patterns): ./pjpg-tune
#      ./mk.sh check [FILE...]
#                             the tuning build, the release build and the release
#                             build without AVX2 (the plain C++ paths) compress
#                             each file (default: test/corpus/*) to the same
#                             bytes, and decompress it again
#      ./mk.sh dump DIR FILE...
#                             what each family codes, a directory of dumps per
#                             file in DIR (built with -DPJPG_DUMP; fam.inc)
#      ./mk.sh famtune        ./famtune against the tuning tables (IDX/famtune.cpp)
#      ./mk.sh prior [+]ROUNDS FILE...
#                             the trained start, in ROUNDS rounds: each file
#                             compressed by a build that dumps its mixers' and
#                             fits' weights and its APMs' rows as it ends
#                             (-DPJ_PRIOR_DUMP), the first round from the plain
#                             start, each after from the round before's; their
#                             means written to prior.inc (IDX/prior.py: the
#                             count families', the value families' and the
#                             fits'; -t 1: the luma's and the chroma's model
#                             states write their dumps in turn; as many files
#                             at once as there are CPUs); +ROUNDS: every
#                             round from the one before's, the first from
#                             prior.inc as it is. Changes every archive: a new
#                             archive version
#      ./mk.sh kprior ROUNDS FILE...
#                             after it, the value families' mixer rows of a plane
#                             that takes a kept part's blocks (tm 1, version 78)
#                             trained alone, in ROUNDS rounds, on FILE..., files
#                             that take kept images (IDX/prior.py --kept: those
#                             rows of prior.inc that moved, their means; a table
#                             of before version 78 first given its rows of tm 1)
#      ./mk.sh fprior ROUNDS FILE...
#                             (version 120) the fits' start alone, jp_fits120
#                             of prior.inc: as prior, each round from the one
#                             before's (the first from jp_fits with the
#                             directional prediction's weights 0), the rest of
#                             prior.inc as it is (IDX/prior.py --fits)
#      ./mk.sh eprior ROUNDS FILE...
#                             (version 130's sources) version 130's start of
#                             ed alone, jp_ed130 and ja_ed130 of prior.inc: as
#                             prior, each round from the one before's (the
#                             first from jp_ed and ja_ed where prior.inc has no
#                             jp_ed130), the rest of prior.inc as it is
#                             (IDX/prior.py --ed130)
#      ./mk.sh zprior ROUNDS FILE...
#                             (version 151) the mixers' start of ed and dc
#                             alone, jp_ed and jp_dc of prior.inc: as prior,
#                             each round from the one before's (the first from
#                             theirs before version 151, jp_ed150 and jp_dc150,
#                             the predictions' weights 0), the rest of
#                             prior.inc as it is (IDX/prior.py --zx); their
#                             rows of tm 1 then from PRIOR_FAMS="ed dc" kprior
#                             (those two's alone)
#      ./mk.sh lsprior ROUNDS FILE...
#                             after them, the lossless family's (ls) mixers
#                             trained alone, in ROUNDS rounds, each from
#                             prior.inc as it is, on FILE..., lossless images
#                             (version 108; test/mkll.py makes them; IDX/prior.py
#                             --ls: that table of prior.inc, their means)
#      ./mk.sh tables         rebuild tools/gentab with the host compiler and
#                             rewrite tables.inc (only when a table's
#                             definition changes)
#      ./mk.sh qtables        rebuild tools/genqt with the host compiler and
#                             rewrite qtab.inc (mozjpeg's and jpegli's
#                             quantization tables; version 96)
#      ./mk.sh ref            test build with the floating-point reference fits
#                             (-DPJ_REF_FLOAT): ./pjpg-ref
#
#  The IDX sources are IDX/l3/<family>.idx (stock shape, template
#  IDX/l3/family.inc) and IDX/l3v/<family>.idx (value shape, template
#  IDX/l3v/family.inc); IDX/idx2inc.pl turns each into MOD/l3/<family>_h.inc
#  and _p.inc. MOD/ and pjpg0j.inc are build inputs kept in the tree, so that
#  `make` needs no perl. Run ./mk.sh mod after editing IDX/, ./mk.sh fsm after
#  editing pjpg0.inc or a tag_*.inc.

set -e
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
orig=$(pwd)
cd "$here"

CXX=${CXX:-clang++}
CXXFLAGS=${CXXFLAGS:--O3}
PARCH=${PARCH--march=x86-64-v3}
LDFLAGS=${LDFLAGS:-}
FAMS=$(sed -n 's/^#define PJ_FAMS(X) //p' famvars.inc | sed 's/X(\([a-z0-9_]*\))/\1/g')
VFAMS=$(sed -n 's/^#define PJ_VFAMS(X) //p' famvars.inc | sed 's/X(\([a-z0-9_]*\))/\1/g')
[ -n "$FAMS" ] || { echo "mk.sh: no PJ_FAMS in famvars.inc" >&2; exit 1; }

cleanup() {
  for d in l3 l3v; do
    for f in $FAMS $VFAMS; do
      rm -f "IDX/$d/$f-const.idx" "IDX/$d/${f}_h.inc" "IDX/$d/${f}_p.inc" \
            "IDX/$d/$f-const_h.inc" "IDX/$d/$f-const_p.inc"
    done
  done
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

count_maps() {
  perl -e 'undef $/; $_ = <>;
           while( /!MAP!(.*?)!(.*?)\x00(.*?)\x00/gs ) { $n++; $b += length $3 }
           printf "mk.sh: %s -- %d tunable bits in %d patterns\n", $ARGV[0], $b, $n;
           exit($n ? 0 : 1)' "$1" "$2"
}

#  one family: $1 its IDX directory, $2 the family, $3 UseNew, $4 1 to fold
gen1() {
  s=$2
  if [ "$4" = 1 ]; then
    sed 's/^Const 0/Const 1/' "IDX/$1/$2.idx" > "IDX/$1/$2-const.idx"
    s=$2-const
  fi
  ( cd "IDX/$1" && IDX_NOCONST=0 perl ../idx2inc.pl "$s.idx" "$3" >/dev/null )
  for o in _h _p; do
    [ -s "IDX/$1/${s}${o}.inc" ] || { echo "mk.sh: no IDX/$1/${s}${o}.inc" >&2; exit 1; }
  done
  mv -f "IDX/$1/${s}_h.inc" "MOD/l3/${2}_h.inc"
  mv -f "IDX/$1/${s}_p.inc" "MOD/l3/${2}_p.inc"
}

#  $1 = UseNew (1 pointers mapped at init, 0 fixed arrays), $2 = 1 to fold
#  every parameter to a literal (IDX-FORMAT.md sec.1)
generate() {
  mkdir -p MOD/l3
  for f in $FAMS; do gen1 l3 "$f" "$1" "$2"; done
  for f in $VFAMS; do gen1 l3v "$f" "$1" "$2"; done
}

fsm() {
  rm -f pjpg0i.inc pjpg0j.inc
  $CXX -x c++ -std=c++20 -E -P pjpg0.inc -o pjpg0i.inc
  perl coro_fsm.pl
  rm -f pjpg0i.inc
  [ -s pjpg0j.inc ] || { echo "mk.sh: coro_fsm.pl wrote no pjpg0j.inc" >&2; exit 1; }
}

#  $1 = the binary, $2... more flags
build() {
  out=$1
  shift
  $CXX $CXXFLAGS $PARCH -std=c++20 -fwrapv -fno-exceptions -fno-rtti -nostdinc++ -Wno-format -ILib3 "$@" \
    -o "$out" pjpg.cpp -pthread -nostdlib++ $LDFLAGS
}

# the trainers' dumps, $tmp/dNNNN.txt, of each file compressed by $tmp/pjpg
# (built with -DPJ_PRIOR_DUMP), as many at once as the machine has CPUs
prior_dumps() {
  rm -f "$tmp"/d*.txt
  n=0
  for s in "$@"; do
    case $s in /*) ;; *) s=$orig/$s ;; esac
    printf 'd%04d\n%s\n' $n "$s"
    n=$((n + 1))
  done | xargs -d '\n' -n 2 -P "$(nproc)" sh -c \
    'PJ_PRIOR_DUMP=$0/$1.txt "$0/pjpg" c -t 1 "$2" "$0/$1.c" 2>/dev/null || true; rm -f "$0/$1.c"' "$tmp"
}

case "${1:-}" in
  fsm)
    fsm
    ;;
  tuning)
    trap 'generate 0 1; cleanup' EXIT
    generate 1 0
    build ./pjpg-tune -DPJ_TUNING
    count_maps ./pjpg-tune "tuning build"
    ;;
  release)
    fsm
    generate 0 1
    build ./pjpg
    if grep -aq '!MAP!' ./pjpg; then
      echo "mk.sh: the release build still carries !MAP! markers" >&2
      exit 1
    fi
    echo "mk.sh: release build -- every parameter folded"
    ;;
  mod)
    generate 0 1
    ;;
  check)
    shift
    if [ $# = 0 ]; then
      if ! [ -d test/corpus ]; then
        echo "mk.sh: no test/corpus: name the files, or make it with test/mkcorpus.py SRC.jpg test/corpus" >&2
        exit 1
      fi
      set -- "$here"/test/corpus/*
    fi
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"; generate 0 1; cleanup' EXIT
    generate 1 0
    build "$tmp/tuning" -DPJ_TUNING
    generate 0 1
    build "$tmp/release"
    p=$PARCH
    PARCH=
    build "$tmp/plain"
    PARCH=$p
    bad=0
    for s in "$@"; do
      case $s in /*) ;; *) s=$orig/$s ;; esac
      "$tmp/tuning" c "$s" "$tmp/a" 2>/dev/null || true
      "$tmp/release" c "$s" "$tmp/b" 2>/dev/null || true
      "$tmp/plain" c "$s" "$tmp/p" 2>/dev/null || true
      "$tmp/release" d "$tmp/b" "$tmp/r" 2>/dev/null || true
      if cmp -s "$tmp/a" "$tmp/b" && cmp -s "$tmp/b" "$tmp/p" && cmp -s "$s" "$tmp/r"; then
        echo "mk.sh: $s: the same"
      else
        echo "mk.sh: $s: the builds differ, or it does not come back" >&2
        bad=1
      fi
    done
    exit $bad
    ;;
  dump)
    dir=${2:?usage: ./mk.sh dump DIR FILE...}
    case $dir in /*) ;; *) dir=$orig/$dir ;; esac
    shift 2
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"; cleanup' EXIT
    build "$tmp/pjpg" -DPJPG_DUMP
    mkdir -p "$dir"
    n=0
    for s in "$@"; do
      case $s in /*) ;; *) s=$orig/$s ;; esac
      d=$dir/$(printf 's%03d' $n)
      rm -rf "$d"
      mkdir -p "$d"
      PJPG_DUMP=$d "$tmp/pjpg" c "$s" "$tmp/c" 2>/dev/null
      n=$((n + 1))
    done
    echo "mk.sh: dumps of $n files in $dir"
    ;;
  prior)
    rounds=${2:-}
    first=1
    case $rounds in +*) rounds=${rounds#+}; first=0 ;; esac
    case $rounds in [1-9]|[1-9][0-9]|[1-9][0-9][0-9]) ;; *) echo "usage: ./mk.sh prior [+]ROUNDS FILE..." >&2; exit 2 ;; esac
    shift 2
    [ $# -gt 0 ] || { echo "usage: ./mk.sh prior [+]ROUNDS FILE..." >&2; exit 2; }
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"; cleanup' EXIT
    r=1
    while [ $r -le "$rounds" ]; do
      if [ $r = 1 ] && [ $first = 1 ]; then build "$tmp/pjpg" -DPJ_PRIOR_DUMP -DPJ_PRIOR_PLAIN; else build "$tmp/pjpg" -DPJ_PRIOR_DUMP; fi
      prior_dumps "$@"
      python3 IDX/prior.py prior.inc "$tmp"/d*.txt
      echo "mk.sh: prior.inc, round $r of $rounds"
      r=$((r + 1))
    done
    ;;
  kprior)
    rounds=${2:-}
    case $rounds in [1-9]|[1-9][0-9]) ;; *) echo "usage: ./mk.sh kprior ROUNDS FILE..." >&2; exit 2 ;; esac
    shift 2
    [ $# -gt 0 ] || { echo "usage: ./mk.sh kprior ROUNDS FILE..." >&2; exit 2; }
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"; cleanup' EXIT
    python3 IDX/prior.py --kept prior.inc
    r=1
    while [ $r -le "$rounds" ]; do
      build "$tmp/pjpg" -DPJ_PRIOR_DUMP
      prior_dumps "$@"
      python3 IDX/prior.py --kept prior.inc "$tmp"/d*.txt
      echo "mk.sh: prior.inc's rows of tm 1, round $r of $rounds"
      r=$((r + 1))
    done
    ;;
  fprior)
    rounds=${2:-}
    case $rounds in [1-9]|[1-9][0-9]) ;; *) echo "usage: ./mk.sh fprior ROUNDS FILE..." >&2; exit 2 ;; esac
    shift 2
    [ $# -gt 0 ] || { echo "usage: ./mk.sh fprior ROUNDS FILE..." >&2; exit 2; }
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"; cleanup' EXIT
    grep -q 'jp_fits120\[' prior.inc || python3 IDX/prior.py --fits prior.inc
    r=1
    while [ $r -le "$rounds" ]; do
      build "$tmp/pjpg" -DPJ_PRIOR_DUMP
      prior_dumps "$@"
      python3 IDX/prior.py --fits prior.inc "$tmp"/d*.txt
      echo "mk.sh: prior.inc's jp_fits120, round $r of $rounds"
      r=$((r + 1))
    done
    ;;
  eprior)
    rounds=${2:-}
    case $rounds in [1-9]|[1-9][0-9]) ;; *) echo "usage: ./mk.sh eprior ROUNDS FILE..." >&2; exit 2 ;; esac
    shift 2
    [ $# -gt 0 ] || { echo "usage: ./mk.sh eprior ROUNDS FILE..." >&2; exit 2; }
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"; cleanup' EXIT
    python3 IDX/prior.py --ed130 prior.inc
    r=1
    while [ $r -le "$rounds" ]; do
      build "$tmp/pjpg" -DPJ_PRIOR_DUMP
      prior_dumps "$@"
      python3 IDX/prior.py --ed130 prior.inc "$tmp"/d*.txt
      echo "mk.sh: prior.inc's jp_ed130 and ja_ed130, round $r of $rounds"
      r=$((r + 1))
    done
    ;;
  zprior)
    rounds=${2:-}
    case $rounds in [1-9]|[1-9][0-9]) ;; *) echo "usage: ./mk.sh zprior ROUNDS FILE..." >&2; exit 2 ;; esac
    shift 2
    [ $# -gt 0 ] || { echo "usage: ./mk.sh zprior ROUNDS FILE..." >&2; exit 2; }
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"; cleanup' EXIT
    python3 IDX/prior.py --zx prior.inc
    r=1
    while [ $r -le "$rounds" ]; do
      build "$tmp/pjpg" -DPJ_PRIOR_DUMP
      prior_dumps "$@"
      python3 IDX/prior.py --zx prior.inc "$tmp"/d*.txt
      echo "mk.sh: prior.inc's jp_ed and jp_dc, round $r of $rounds"
      r=$((r + 1))
    done
    ;;
  lsprior)
    rounds=${2:-}
    case $rounds in [1-9]|[1-9][0-9]) ;; *) echo "usage: ./mk.sh lsprior ROUNDS FILE..." >&2; exit 2 ;; esac
    shift 2
    [ $# -gt 0 ] || { echo "usage: ./mk.sh lsprior ROUNDS FILE..." >&2; exit 2; }
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"; cleanup' EXIT
    r=1
    while [ $r -le "$rounds" ]; do
      build "$tmp/pjpg" -DPJ_PRIOR_DUMP
      prior_dumps "$@"
      python3 IDX/prior.py --ls prior.inc "$tmp"/d*.txt
      echo "mk.sh: prior.inc's ls, round $r of $rounds"
      r=$((r + 1))
    done
    ;;
  famtune)
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"; generate 0 1; cleanup' EXIT
    generate 1 0
    $CXX $CXXFLAGS $PARCH -std=c++20 -fwrapv -fno-exceptions -fno-rtti -ILib3 -o ./famtune IDX/famtune.cpp
    count_maps ./famtune "./famtune"
    ;;
  tables)
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT
    ${HOSTCXX:-g++} -O1 -o "$tmp/gentab" tools/gentab.cpp -lm
    "$tmp/gentab" > tables.inc
    echo "mk.sh: tables.inc written"
    ;;
  qtables)
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT
    ${HOSTCXX:-g++} -O1 -ffp-contract=off -o "$tmp/genqt" tools/genqt.cpp -lm
    "$tmp/genqt" > qtab.inc
    echo "mk.sh: qtab.inc written"
    ;;
  ref)
    build ./pjpg-ref -DPJ_REF_FLOAT
    ;;
  *)
    echo "usage: ./mk.sh fsm | mod | release | tuning | check [FILE...] | dump DIR FILE... | prior [+]ROUNDS FILE... | kprior ROUNDS FILE... | fprior ROUNDS FILE... | eprior ROUNDS FILE... | zprior ROUNDS FILE... | lsprior ROUNDS FILE... | famtune | tables | qtables | ref" >&2
    exit 2
    ;;
esac
