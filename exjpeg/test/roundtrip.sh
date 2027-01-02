#!/bin/bash
# Round trip of BMP files through exjpeg, with the metainfo inside of the JPEG and as a separate .dif
#   test/roundtrip.sh [exjpeg options] file.bmp...
# Test files: decode JPEGs with any decoder, for example
#   djpeg -bmp x.jpg > x.bmp      python3 -c 'from PIL import Image; Image.open("x.jpg").save("x.bmp")'
X="$(cd "$(dirname "$0")/.." && pwd)/exjpeg"; opt=()
while [[ "$1" == -* ]]; do opt+=("$1"); shift; done
[ $# -gt 0 ] && [ -x "$X" ] || { echo "usage: make && test/roundtrip.sh [exjpeg options] file.bmp..."; exit 2; }
T=$(mktemp -d) || exit 2
clean() { rm -f "$T"/a.jpg "$T"/b.jpg "$T"/b.dif "$T"/a.bmp "$T"/b.bmp; rmdir "$T"; }
trap clean EXIT
bad=0; printf '%10s %10s %10s %8s  %s\n' bmp "jpg+meta" jpg dif file
for f in "$@"; do
  s=OK
  if "$X" c "${opt[@]}" "$f" "$T/a.jpg" >/dev/null && "$X" c "${opt[@]}" "$f" "$T/b.jpg" "$T/b.dif" >/dev/null; then
    "$X" d "$T/a.jpg" "$T/a.bmp" >/dev/null && cmp -s "$f" "$T/a.bmp" || s=FAILED
    "$X" d "$T/b.jpg" "$T/b.dif" "$T/b.bmp" >/dev/null && cmp -s "$f" "$T/b.bmp" || s=FAILED
    printf '%10d %10d %10d %8d  %s %s\n' "$(stat -c%s "$f")" "$(stat -c%s "$T/a.jpg")" "$(stat -c%s "$T/b.jpg")" "$(stat -c%s "$T/b.dif")" "$f" $s
  else s=FAILED; echo "$f: not converted"; fi
  [ $s = OK ] || bad=$((bad+1))
done
echo "$(($#-bad)) of $# files ok"; [ $bad = 0 ]
