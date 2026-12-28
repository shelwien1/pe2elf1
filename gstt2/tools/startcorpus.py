#!/usr/bin/env python3
# startcorpus.py dir: the inputs the built-in starts were trained on, cut from
# files downloaded to dir, written to dir/text and dir/x86.
#
#   text: Project Gutenberg's plain-text eBooks 84, 174, 345, 768, 1260, 1342,
#         1661, 2701 (public domain), each from
#         https://www.gutenberg.org/cache/epub/N/pgN.txt, as dir/pgN.txt
#   x86:  libsqlite3.so.0.8.6 of Debian's libsqlite3-0_3.46.1-7+deb13u2_i386.deb
#         (public domain), as dir/libsqlite3.so.0.8.6: its code, up to the
#         tables the segmenter splits off
#
# Then, with the default -H, one segment each and no built-in start:
#   gstt2 c -w none -n -N text.gsn dir/text text.g2
#   gstt2 c -w none -n -N x86.gsn dir/x86 x86.g2
#   python3 tools/mkstarts.py text.gsn x86.gsn > starts.inc
import glob, os, sys

d = sys.argv[1]
text = b''
for f in sorted(glob.glob(os.path.join(d, 'pg*.txt'))):      # in the order of the names
    t = open(f, 'rb').read().replace(b'\r\n', b'\n')
    i = t.find(b'*** START OF'); j = t.find(b'*** END OF')
    if i < 0 or j < 0: sys.exit(f + ': no Project Gutenberg markers')
    t = t[t.find(b'\n', i) + 1:j]
    text += t[2000:2000 + 500000]                                 # past the front matter
open(os.path.join(d, 'text'), 'wb').write(text)
x = open(os.path.join(d, 'libsqlite3.so.0.8.6'), 'rb').read()[100000:1269632]
open(os.path.join(d, 'x86'), 'wb').write(x)
print('text %d bytes, x86 %d bytes' % (len(text), len(x)))
