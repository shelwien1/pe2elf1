#!/bin/sh
# dectime.sh gstt2 archive original [runs] < variants: times decoding on device 0
# (DEVS=-1,0: on the host and device 0 together).
# A variant is a line of environment settings (GSTT2_CL_SEGS=4 ...; - for none).
# For each: the best of the runs, the kernels' times of the last one, and
# whether the output is the original.
G=$1; A=$2; O=$3; N=${4:-2}; T=${TMPDIR:-/tmp}/dectime.$$
while read -r V; do
  case "$V" in '') continue;; -) E=;; *) E=$V;; esac
  B=0; C=same
  for i in $(seq "$N"); do
    rm -f "$T.out"
    env $E timeout 300 "$G" d -d "${DEVS:-0}" -v "$A" "$T.out" >"$T.log" 2>&1
    cmp -s "$O" "$T.out" || C=DIFFERENT
    R=$(sed -n 's/.*(\([0-9.]*\) MB\/s.*/\1/p' "$T.log" | head -1)
    B=$(echo "$B ${R:-0}" | awk '{print ($1>$2 ? $1 : $2)}')
  done
  echo "== $V: $B MB/s, $C"
  grep -E "registers|bm_code|bk_|besides|kernel builds|host" "$T.log" | cut -c1-150
done
rm -f "$T.out" "$T.log"
