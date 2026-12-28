#!/usr/bin/env python3
# mkstarts.py a.gsn b.gsn ... > starts.inc: the encoder's built-in starts,
# from networks written by `gstt2 c -N`.  One start a class; the class is the
# one in the file.
#
# The weights are packed to 8 bits: blocks of 64, each with a power of two
# for its scale.  A start is only where training begins, and the decoder
# never sees it, so this changes no archive's format.
#
# mkstarts.py -r in.gsn out.gsn: in.gsn as the encoder unpacks it (to check
# what packing costs).
import base64, math, struct, sys

def var(b, i):
    x = s = 0
    while True:
        c = b[i]; i += 1; x |= (c & 127) << s; s += 7
        if c < 128: return x, i

def parse(b):
    if b[:4] != b'GSN1': sys.exit('not a network written by -N')
    i = 4
    h, i = var(b, i); e, i = var(b, i); c, i = var(b, i)
    i += 257 + 256
    if (len(b) - i) % 4 or c < 1: sys.exit('not a network written by -N')
    return h, e, c - 1, b[4:i], struct.unpack('<%df' % ((len(b) - i) // 4), b[i:])

def pack(hdr, w):
    o = bytearray(b'GSQ1') + hdr
    n = len(w); x = n
    while x >= 128: o.append(x & 127 | 128); x >>= 7
    o.append(x)
    for a in range(0, n, 64):
        blk = w[a:a+64]; m = max(abs(v) for v in blk)
        s = math.ceil(math.log2(m / 127)) if m > 0 else -128
        s = max(-128, min(127, s))
        while m > 0 and round(m / 2.0**s) > 127: s += 1
        o.append(s + 128)
        o += bytes((max(-127, min(127, round(v / 2.0**s))) & 255) for v in blk)
    return bytes(o)

def unpack(p, n_hdr):
    hdr = p[4:4+n_hdr]; i = 4 + n_hdr
    n, i = var(p, i); w = []
    while len(w) < n:
        s = p[i] - 128; i += 1; k = min(64, n - len(w))
        w += [math.ldexp(q - 256 if q > 127 else q, s) for q in p[i:i+k]]; i += k
    return b'GSN1' + hdr + struct.pack('<%df' % n, *w)

if len(sys.argv) == 4 and sys.argv[1] == '-r':
    h, e, c, hdr, w = parse(open(sys.argv[2], 'rb').read())
    open(sys.argv[3], 'wb').write(unpack(pack(hdr, w), len(hdr)))
    sys.exit(0)

names = {0: 'text', 1: 'x86', 2: 'other'}
print('// the built-in starts: tools/mkstarts.py %s' % ' '.join(a.split('/')[-1] for a in sys.argv[1:]))
seen = []
for k, a in enumerate(sys.argv[1:]):
    h, e, c, hdr, w = parse(open(a, 'rb').read())
    if c in seen: sys.exit('two starts of class %d' % c)
    seen.append(c)
    t = base64.b64encode(pack(hdr, w)).decode()
    print('static const char* const kStart%d[] = {   // %s, h%d e%d' % (k, names.get(c, c), h, e))
    for j in range(0, len(t), 76): print('  "%s",' % t[j:j+76])
    print('  0};')
print('static const char* const* const kStarts[] = {%s};' % ', '.join('kStart%d' % k for k in range(len(sys.argv) - 1)))
