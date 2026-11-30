#!/bin/sh
#  Download the public DTS samples into DIR (default ./dts) and make dtsdpack's inputs from them:
#    - fate-suite.ffmpeg.org/dts/: FATE's dts_es.dts, dtsx_7.1.4_24bit.dts (DTS:X),
#      master_audio_7.1_24bit.dts and the dcadec suite (7-frame streams of each extension: XCH,
#      XXCH, X96, XBR, XLL);
#    - samples.ffmpeg.org/A-codecs/DTS/dts/: 5 MB pieces of DTS, DTS-ES, 96/24 and DTS-HD MA
#      streams, and the DTS-in-WAV files (DTS CDs' 14-bit words, and 16-bit ones);
#  each checked against dts_samples.md5 beside this script. Then, for each stream, its core
#  (dtssplit's NAME.dtsc, split/NAME.*: built from ../dtssplit) and FFmpeg's 24-bit decode
#  (NAME_full.wav, as dtsdpack's README makes it); the DTS-in-WAV files as they are (NAME.wav,
#  dtsdpack reads their words) with their decodes (NAME.d24.wav); 16-bit decodes of three
#  (NAME_16.wav); and empty.wav, a WAV of no samples, for the runs without the audio.
#  Needs curl, ffmpeg and a C++ compiler.
#
#      ./get_dts_samples.sh [DIR]
set -e
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
dir=${1:-dts}
mkdir -p "$dir/dl" "$dir/split"
cd "$dir"

get() {  # url file: with retries, resumed
  [ -s "$2" ] && return 0
  for i in 1 2 3 4 5 6; do
    if curl -sS -f -m 900 -C - -o "$2" "$1"; then return 0; fi
    echo "get_dts_samples.sh: retry $i: $2" >&2
    sleep $((i * 3))
  done
  return 1
}

F=https://fate-suite.ffmpeg.org/dts
for f in dts_es.dts dtsx_7.1.4_24bit.dts master_audio_7.1_24bit.dts; do get "$F/$f" "dl/$f"; done
for f in core_51_24_48_768_0 core_51_24_48_768_1 x96_51_24_96_1509 x96_xch_61_24_96_3840 \
         x96_xxch_71_24_96_3840 xbr_51_24_48_3840 xbr_xch_61_24_48_3840 xbr_xxch_71_24_48_3840 \
         xch_61_24_48_768 xll_51_16_192_768_0 xll_51_16_192_768_1 xll_51_24_48_768 xll_51_24_48_none \
         xll_71_24_48_768_0 xll_71_24_48_768_1 xll_71_24_96_768 xll_x96_51_24_96_1509 \
         xll_xch_61_24_48_768 xxch_71_24_48_2046; do
  get "$F/dcadec-suite/$f.dtshd" "dl/$f.dtshd"
done
M=https://samples.ffmpeg.org/A-codecs/DTS
for f in "3-1.dts" "96-24.dts" "ES 6.1 16bit.dts" "Master Audio 5.0 96khz.dts" "Master Audio 7.1.dts" \
         "open bitrate.dts" "padded.dts" dtswavsample14.wav dtswavsample16.wav; do
  get "$M/dts/$(printf '%s' "$f" | sed 's/ /%20/g')" "dl/$f"
done
get "$M/Fire__VooDoo_Studio_30_sec.wav" dl/Fire__VooDoo_Studio_30_sec.wav

#  the MD5s of the downloads, against dts_samples.md5
bad=0
while read -r want f; do
  case "$want" in '#'*|'') continue ;; esac
  got=$(md5sum "dl/$f" | cut -d' ' -f1)
  if [ "$got" != "$want" ]; then echo "get_dts_samples.sh: $f: MD5 differs" >&2; bad=1; fi
done < "$here/dts_samples.md5"
[ $bad = 0 ] || exit 1

#  dtsdpack's inputs
[ -x split/dtssplit ] || g++ -O2 -o split/dtssplit "$here/../dtssplit/dtssplit.cpp"
ff() { ffmpeg -nostdin -hide_banner -loglevel error -y "$@"; }
for f in dl/*.dts dl/*.dtshd; do
  b=$(basename "$f")
  n=$(printf '%s' "${b%.*}" | tr ' ' _)
  ff -i "$f" -c:a pcm_s24le "${n}_full.wav" || echo "get_dts_samples.sh: $b: no decode" >&2
  split/dtssplit c -q "$f" "split/$n"
  [ -s "split/$n.dtsc" ] && cp "split/$n.dtsc" "$n.dtsc"
done
cp dl/padded.dts padded.dts  # (as it is too: its frames padded to 2048 bytes)
for n in dts_es "ES 6.1 16bit" "open bitrate"; do
  f=dl/$n.dts
  ff -i "$f" -c:a pcm_s16le "$(printf '%s' "$n" | tr ' ' _)_16.wav"
done
for n in dtswavsample14 dtswavsample16 Fire__VooDoo_Studio_30_sec; do
  cp "dl/$n.wav" "$n.wav"
  ff -i "dl/$n.wav" -c:a pcm_s24le "$n.d24.wav"
done
printf 'RIFF\044\000\000\000WAVEfmt \020\000\000\000\001\000\002\000\200\273\000\000\000\145\004\000\006\000\030\000data\000\000\000\000' > empty.wav
echo "get_dts_samples.sh: $(ls *.dtsc | wc -l) cores in $dir"
