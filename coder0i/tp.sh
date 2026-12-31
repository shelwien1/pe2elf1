#!/bin/bash
# tp.sh -- portability test: one stream from every build.
#
#   ./tp.sh [files...]          both parts below, on generated data, 40 KB of book1 if
#                               it is here, and the given files
#   PART=builds ./tp.sh [files...]      1 and 2 only
#   PART=knobs  ./tp.sh                 3 only
#   DEFS=-DUSE_SSE2=1 ./tp.sh ...       the same of another mixer stage (mixstage.inc)
#
# 1. Builds coder0i with each compiler, option set and target found (g++, clang++;
#    ARM64, ARM32, big-endian PowerPC64 under qemu; Windows under Wine), compresses
#    every file with each and compares the streams; the first build also decodes.
# 2. A build with -fsanitize=undefined and -DCHECKED (fixmath.inc) does the same, and
#    stops at an overflow or a cast that drops bits.
# 3. Random knobs: two tuning builds of this kind with RUNS (default 40) random knob
#    sets: the coder compresses and decodes, stress.cpp drives the components at the
#    limits of their inputs.  The bounds stated in the code hold for whatever a tuner
#    writes, and the covariances stay positive definite.
# Needs about 2 GB of address space per process; JOBS (default 4) run at a time.
cd "$(dirname "$0")" || exit 1
JOBS=${JOBS:-4} RUNS=${RUNS:-40} PART=${PART:-all}
T=$(mktemp -d "${TMPDIR:-/tmp}/tp.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
CHECK="-fsanitize=undefined -fno-sanitize-recover=all -DCHECKED"
SRC="-std=c++23 -DNDEBUG -D_FILE_OFFSET_BITS=64 -w $DEFS coder0i.cpp"

# --- data
perl -e 'srand(5); my $d=shift; sub w { open F,">","$d/$_[0].in"; binmode F; print F $_[1]; close F }
  my $r=sub { join "", map { chr int rand 256 } 1..$_[0] };
  w("zero","\0"x60000); w("alt","\0\xff"x15000); w("random",$r->(30000)); w("empty",""); w("one","x");
  w("jumps",join "", map { $_&1 ? "\0"x3000 : $r->(1500) } 0..15); w("rare",join "", map { rand()<.999 ? "\0" : "\xff" } 1..40000);
  w("period",join "", map { ("ab"x1500).$r->(40) } 1..12);
  w("fftail",(join "", map { "\xff\xff".$r->(1) } 1..6600).("\xff"x40000));' "$T"
[ -f book1 ] && head -c 40000 book1 > "$T/text.in"
i=0; for f in "$@"; do i=$((i+1)); cp "$f" "$T/$i-$(basename "$f" | tr -c 'A-Za-z0-9._\n-' _).in" || exit 1; done

if [ "$PART" != knobs ]; then
# --- builds
b() { # name, runner, compiler and flags
  local n=$1 r=$2; shift 2
  command -v "$1" >/dev/null || return 0
  [ -z "$r" ] || command -v "${r%% *}" >/dev/null || return 0
  if "$@" $SRC -o "$T/$n.exe" 2> "$T/$n.log"; then echo "$r" > "$T/$n.run"; else echo "$n: build failed"; head -5 "$T/$n.log"; touch "$T/failed"; fi
}
WINE="env -i HOME=$T PATH=/usr/lib/wine:/usr/bin:/bin WINEDEBUG=-all wine64"
command -v wine64 >/dev/null || [ ! -x /usr/lib/wine/wine64 ] || PATH=$PATH:/usr/lib/wine
{
echo "00-g++-O3-haswell||g++ -O3 -march=haswell"
echo "g++-O0||g++ -O0"
echo "g++-Ofast-native-lto||g++ -Ofast -march=native -flto"
echo "g++-O2-general-regs-only||g++ -O2 -mgeneral-regs-only"
echo "clang++-O1||clang++ -O1"
echo "clang++-O3-fast-math||clang++ -O3 -ffast-math -march=haswell"
echo "arm64|qemu-aarch64-static|aarch64-linux-gnu-g++ -O2 -static"
echo "arm32|qemu-arm-static|arm-linux-gnueabihf-g++ -O2 -static"
echo "ppc64-big-endian|qemu-ppc64-static|powerpc64-linux-gnu-g++ -O2 -static"
echo "windows|wine64|x86_64-w64-mingw32-g++-posix -O2 -static"
echo "zz-ubsan||g++ -O1 $CHECK"
} > "$T/list"
while IFS='|' read -r n r c; do b "$n" "$r" $c & while [ "$(jobs -r | wc -l)" -ge "$JOBS" ]; do sleep 0.2; done; done < "$T/list"; wait

# --- streams
one() { # build, file
  local r; r=$(cat "$1.run"); [ "$r" = wine64 ] && r=$WINE
  local o="${1%.exe}@$(basename "$2" .in)"
  if ! $r "$1.exe" c "$2" "$o.out" > "$o.log" 2>&1; then echo "$(basename "$o"): failed: $(tail -1 "$o.log")"; touch "$T/failed"; fi
}
export -f one; export T WINE
ls "$T"/*.run | sed 's/\.run$//' | while read -r e; do for f in "$T"/*.in; do echo "$e $f"; done; done | xargs -P "$JOBS" -L1 bash -c 'one "$0" "$1"'
ref="$T/00-g++-O3-haswell"
for f in "$T"/*.in; do
  k=$(basename "$f" .in); n=0
  for e in "$T"/*.run; do e=${e%.run}; if cmp -s "$ref@$k.out" "$e@$k.out"; then n=$((n+1)); else echo "$k: $(basename "$e") DIFFERS"; touch "$T/failed"; fi; done
  "$ref.exe" d "$ref@$k.out" "$T/back" && cmp -s "$f" "$T/back" || { echo "$k: decoding FAILED"; touch "$T/failed"; }
  echo "$k: $(wc -c < "$f") -> $(wc -c < "$ref@$k.out"), $n builds agree, md5 $(md5sum < "$ref@$k.out" | cut -c1-8)"
done
echo "builds: $(ls "$T"/*.run | xargs -n1 basename | sed 's/\.run$//; s/^00-//; s/^zz-//' | tr '\n' ' ')"
rm -f "$T"/*.out
fi

# --- random knobs, in a copy: a tuning build rewrites MOD/
tune() { mkdir "$T/$1.src" && cp -r *.inc *.hpp *.cpp gc.sh IDX "$T/$1.src" && SRC=$2 CXXEXTRA="$DEFS -O1 $CHECK -fno-lto" OUT="$T/$1" "$T/$1.src/gc.sh" tune > "$T/$1.log" 2>&1 ||
  { echo "the tuning build of $2 failed"; tail -3 "$T/$1.log"; touch "$T/failed"; }; }
if [ "$PART" != builds ]; then
  tune knobs coder0i.cpp & tune stress stress.cpp & wait
fi
if [ "$PART" != builds ] && [ ! -e "$T/failed" ]; then
  cat "$T/jumps.in" > "$T/mix"; head -c 8000 "$T/rare.in" >> "$T/mix"; [ -f "$T/text.in" ] && head -c 6000 "$T/text.in" >> "$T/mix"
  # set 0: the knobs as they are.  Of every 4 others one changes all knobs, one half of them, two a fifth; every
  # other set only to their ends
  seq 0 "$RUNS" | xargs -P "$JOBS" -I{} perl -e 'my ($t,$s)=@ARGV; local $/; my $frac = $s==0 ? 0 : $s%4==0 ? 1 : $s%4==1 ? .5 : .2;
    for my $n ("stress","knobs") {
      srand($s); open F,"<","$t/$n"; binmode F; my $x=<F>; close F; my %k; $k{$1}=length $2 while $x =~ /!MAP!(.*?)!.*?\0([01]+)\0/gs;
      for( sort keys %k ) { my $l=$k{$_}; my $r=int rand( $s%2 ? 2 : 5 ); my $b = $r==0 ? "0"x$l : $r==1 ? "1"x$l : join "", map { int rand 2 } 1..$l; $k{$_} = rand()<$frac ? $b : ""; }
      $x =~ s{(!MAP!(.*?)!.*?\0)([01]+)\0}{ $1.($k{$2} || $3)."\0" }ges;
      my $e="$t/k$s"; open F,">","$e.exe"; binmode F; print F $x; close F; chmod 0755,"$e.exe";
      my $r = system( $n eq "stress" ? "$e.exe $s 60000 >$e.log 2>&1" : "$e.exe c $t/mix $e.o 2>$e.log && $e.exe d $e.o $e.d 2>>$e.log && cmp -s $t/mix $e.d" );
      if( $r ) { open F,"<","$e.log"; print "random knobs, seed $s, $n: FAILED ", <F>, "\n"; open F,">","$t/failed"; }
      unlink "$e.exe","$e.o","$e.d","$e.log";
    }' "$T" {}
  echo "random knobs: $RUNS sets"
fi

if [ -e "$T/failed" ]; then echo FAILED; exit 1; else echo OK; fi
