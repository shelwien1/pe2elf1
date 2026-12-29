#!/bin/sh
# gputest.sh [file]: a test of the decoder on a Linux machine with a GPU:
# builds gstt2, lists the devices, compresses the file (enwik8, downloaded, by
# default) with the bank alone, and decodes it in turn
#   gpu     on the device
#   both    on the host and the device (-d -1,N)
#   full    the same, without the host's threads kept free for the device
#   gpus    on all GPUs, if there are several, and allhost: and on the host
#   host    on the host, once
# Every output is compared with the file.  The logs, the summary and the GPU's
# load go to gputest-logs.tgz.  Nothing is installed: what is missing is said.
# Settings: DEV (the device: the first GPU), T (threads: all), ROUNDS (3),
# OUT (./gputest: the files, 250 MB), CXX (clang++ or g++), OPT (compression),
# SIZE (only the file's first SIZE bytes).  With 4 processors enwik8 takes about
# 12 minutes to compress, once: arc.g is used again.
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-$PWD/gputest}
T=${T:-$(nproc)}
ROUNDS=${ROUNDS:-3}
OPT=${OPT:--a bank -S 5373952}
fail() { echo "gputest.sh: $*" >&2; exit 1; }
CXX=${CXX:-$(command -v clang++ || command -v g++)}
[ -n "$CXX" ] && echo '#include <CL/cl.h>' | "$CXX" -E -x c++ - >/dev/null 2>&1 ||
  fail "a C++ compiler and OpenCL's headers and loader are needed: sudo apt-get install -y g++ opencl-headers ocl-icd-libopencl1 curl unzip"
in=${1:-}
case $in in ''|/*) ;; *) in=$PWD/$in;; esac
mkdir -p "$OUT/logs" && cd "$OUT" || fail "cannot use $OUT"
rm -f logs/*.txt logs/*.csv

{ uname -srm; (. /etc/os-release; echo "$PRETTY_NAME"); lscpu | grep -E 'Model name|^CPU\(s\)|Thread|Core|MHz|L[23]'; free -g | head -2; nvidia-smi; "$CXX" --version | head -1
  git -C "$here" log -1 --format='%h %s'; } >logs/system.txt 2>&1
echo "== build"
(cd "$here" && CXX="$CXX" sh gc.sh -o "$OUT/gstt2") >logs/build.txt 2>&1 || { tail -20 logs/build.txt; fail "the build failed"; }
[ -x gstt2 ] || fail "no gstt2 was built"
./gstt2 l >logs/devices.txt 2>&1
gpus=$(sed -n 's/^ *-d \([0-9]*\) *\[GPU\].*/\1/p' logs/devices.txt | tr '\n' ' ')
DEV=${DEV:-${gpus%% *}}
[ -n "$DEV" ] || { cat logs/devices.txt; ls /etc/OpenCL/vendors 2>&1; fail "OpenCL has no GPU here: the NVIDIA driver's OpenCL (libnvidia-opencl.so.1, /etc/OpenCL/vendors/nvidia.icd) is not installed"; }
grep -e '^ *-d ' logs/devices.txt

if [ -z "$in" ]; then
  in=$OUT/enwik8
  [ -f enwik8 ] || { echo "== enwik8"; curl -fsSLO http://mattmahoney.net/dc/enwik8.zip && unzip -q enwik8.zip && rm enwik8.zip; } || fail "cannot download enwik8; give a file"
fi
[ -f "$in" ] || fail "no $in"
if [ -n "${SIZE:-}" ]; then head -c "$SIZE" "$in" >part && in=$OUT/part || fail "no room in $OUT"; fi
echo "== compression ($OPT)"
[ -f arc.g ] && [ "$(cat arc.of 2>/dev/null)" = "$in ${SIZE:-} $OPT" ] || {
  ./gstt2 c -v -K cl -d "$DEV" $OPT "$in" arc.g >logs/compress.txt 2>&1 || { tail -5 logs/compress.txt; fail "compression failed"; }
  echo "$in ${SIZE:-} $OPT" >arc.of; tr '\r' '\n' <logs/compress.txt | grep -a ' -> [0-9]* bytes' | tail -1; }

smi=
command -v nvidia-smi >/dev/null && { nvidia-smi --query-gpu=timestamp,index,utilization.gpu,utilization.memory,clocks.sm,power.draw --format=csv -lms 200 >logs/load.csv 2>/dev/null & smi=$!; }
# name, options: one decoding
run() {
  n=$1; shift
  echo "$(date +%T) $n: $*" >>logs/load_at.txt
  ./gstt2 d -v -K cl "$@" arc.g out >"logs/$n.txt" 2>&1 || echo "$n: exit $?" >>logs/bad.txt
  cmp -s out "$in" || echo "$n: the output DIFFERS" >>logs/bad.txt
  rm -f out
  printf '%-10s %s\n' "$n" "$(tr '\r' '\n' <"logs/$n.txt" | grep -a 'MB/s on' | tail -1)"
}
k=$((T+1)); [ $((T-1)) -ge 8 ] && k=$((T+2))
echo "== decoding, $T threads"
run warm -d "$DEV" -t "$T"
r=1
while [ $r -le "$ROUNDS" ]; do
  run gpu$r -d "$DEV" -t "$T"
  run both$r -d "-1,$DEV" -t "$T"
  run full$r -d "-1,$DEV" -t $k
  set -- $gpus
  if [ $# -gt 1 ]; then
    all=$(echo $gpus | tr ' ' ,)
    run gpus$r -d "$all" -t "$T"
    run allhost$r -d "-1,$all" -t "$T"
  fi
  r=$((r+1))
done
run host -d -1 -t "$T"
[ -n "$smi" ] && kill $smi

{ cat logs/system.txt; echo; cat logs/bad.txt 2>/dev/null || echo "every output is right"
  for f in logs/gpu*.txt logs/both*.txt logs/full*.txt logs/allhost*.txt logs/host.txt; do
    [ -f "$f" ] && { echo "== $f"; tr '\r' '\n' <"$f" | grep -aE '^threads|MB/s|bk_code W=|opencl: (.*fail|.*again)|closed in'; }
  done; } >logs/summary.txt
tar czf gputest-logs.tgz logs
echo "== done: $(cat logs/bad.txt 2>/dev/null || echo 'every output is right')"
echo "send $OUT/gputest-logs.tgz"
