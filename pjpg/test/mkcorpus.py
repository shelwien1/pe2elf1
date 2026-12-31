#!/usr/bin/env python3
"""mkcorpus.py SRC.jpg OUTDIR [FIXTURES]   the test corpus (PLAN.md section 12)

Writes into OUTDIR, from one photograph SRC.jpg (re-encoded with Pillow):
sequential and progressive images, 4:2:0, 4:2:2, 4:4:4, grey, CMYK,
restart intervals, optimized Huffman tables, an odd size, a large and a
small image; and the cases around images: two images back to back (also
two with optimized tables), an image with an Exif thumbnail, Motion JPEG
frames without DHT segments, a TIFF's JPEG strips without their tables, an image with
trailing bytes, cut images (sequential, progressive, with restarts), a lone SOI, random bytes after an SOI, text, an
empty file; lossless (SOF3) images: RGB, a camera's 12-bit Bayer mosaic as
two components (as a CR2 or DNG holds one), 16-bit grey with a point
transform and restarts, a Canon sRAW's YCbCr with Y sampled 2x1, and the Bayer
mosaic cut short. FIXTURES, if given, is a directory of small JPEGs (e.g.
komla-jpeg's test fixtures), copied in as fx_*.jpg, dmg_*.jpg for those
under a directory named 'damaged'; the derived cases then use tiny_420.jpg,
tiny_progressive_444.jpg and tiny_meta.jpg when present."""
import io, os, random, shutil, struct, sys

from PIL import Image


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    src, out = sys.argv[1], sys.argv[2]
    fx = sys.argv[3] if len(sys.argv) > 3 else None
    os.makedirs(out, exist_ok=True)
    w = lambda name, data: open(os.path.join(out, name), 'wb').write(data)
    shutil.copy(src, os.path.join(out, 'A10.jpg'))
    if fx:
        for root, _, files in os.walk(fx):
            for f in files:
                if f.endswith('.jpg'):
                    tag = 'dmg_' if 'damaged' in root else 'fx_'
                    shutil.copy(os.path.join(root, f), os.path.join(out, tag + f))
    im = Image.open(src)
    im.load()
    im = im.convert('RGB')

    def save(name, img, **kw):
        img.save(os.path.join(out, name), 'JPEG', **kw)

    save('a10_q90_420.jpg', im, quality=90, subsampling=2)
    save('a10_q75_422.jpg', im, quality=75, subsampling=1)
    save('a10_q95_444_opt.jpg', im, quality=95, subsampling=0, optimize=True)
    save('a10_prog_420.jpg', im, quality=85, subsampling=2, progressive=True)
    save('a10_prog_444.jpg', im, quality=92, subsampling=0, progressive=True)
    save('a10_gray.jpg', im.convert('L'), quality=88)
    save('a10_gray_prog.jpg', im.convert('L'), quality=80, progressive=True)
    save('a10_cmyk.jpg', im.convert('CMYK'), quality=85)
    try:
        save('a10_rst_420.jpg', im, quality=85, subsampling=2, restart_marker_blocks=7)
        save('a10_rstrows_prog.jpg', im, quality=85, subsampling=2, progressive=True, restart_marker_rows=1)
    except Exception as e:  # (older Pillow)
        print('restart markers unsupported:', e)
    save('a10_odd_size.jpg', im.crop((3, 5, 3 + min(1001, im.width - 3), 5 + min(677, im.height - 5))),
         quality=90, subsampling=2)
    big = im.resize((4096, 3072), Image.LANCZOS)
    save('big_420.jpg', big, quality=90, subsampling=2)
    save('big_444_prog.jpg', big, quality=85, subsampling=0, progressive=True)
    save('big_gray.jpg', big.convert('L').resize((6000, 4000)), quality=85)
    save('small_q30.jpg', im.resize((97, 61)), quality=30)

    # the cases around images
    a10 = open(src, 'rb').read()
    def fixture(name, default):
        p = os.path.join(out, 'fx_' + name)
        return open(p, 'rb').read() if os.path.exists(p) else default
    small = open(os.path.join(out, 'small_q30.jpg'), 'rb').read()
    t420 = fixture('tiny_420.jpg', small)
    p444 = fixture('tiny_progressive_444.jpg', small)
    meta = fixture('tiny_meta.jpg', small)
    w('x_nested.jpg', t420 + p444)
    w('x_meta_tail.jpg', meta + b'plain trailing bytes ' * 20)
    w('x_trunc23.jpg', t420[: len(t420) * 2 // 3])
    w('x_a10_trunc.jpg', a10[: len(a10) // 2])
    w('x_4bytes.bin', b'\xff\xd8\xff\xe0')
    r = random.Random(1)
    w('x_ffd8_rand.bin', b'\xff\xd8\xff' + bytes(r.randrange(256) for _ in range(5000)))
    w('x_text.txt', open(__file__, 'rb').read())
    w('x_empty.bin', b'')
    w('x_a10_twice.jpg', a10 + a10[:200000])
    # two images back to back, both with libjpeg's optimal Huffman tables
    # (each image's tables its own: the second must not take the first's)
    b = io.BytesIO()
    im.resize((im.width // 8, im.height // 8)).save(b, 'JPEG', quality=80, optimize=True, progressive=True)
    w('x_two_opt.jpg', open(os.path.join(out, 'a10_q95_444_opt.jpg'), 'rb').read() + b.getvalue())
    # an Exif thumbnail as cameras write one (IFD1, baseline, no APP0): a
    # nested image
    t = im.copy()
    t.thumbnail((160, 120))
    b = io.BytesIO()
    t.save(b, 'JPEG', quality=85)
    th = b.getvalue()
    th = th[:2] + th[4 + (th[4] << 8 | th[5]):] if th[2:4] == b'\xff\xe0' else th
    w('x_exif_thumb.jpg', a10[:2] + exif_app1(th) + a10[2:])
    # Motion JPEG frames as a camera's AVI holds them (chunks '00dc'): the
    # standard Huffman tables, and no DHT (the decoder takes those)
    fr = b''
    for k in range(3):
        b = io.BytesIO()
        im.crop((8 * k, 4 * k, 8 * k + 320, 4 * k + 240)).save(b, 'JPEG', quality=80, subsampling=1)
        d = no_dht(b.getvalue())
        fr += b'00dc' + struct.pack('<I', len(d)) + d + b'\0' * (len(d) & 1)
    w('x_mjpeg_frames.bin', fr)
    # a TIFF of JPEG strips as libtiff writes one: the strips without their
    # tables, which a tables-only stream (its JPEGTables) after them holds
    b = io.BytesIO()
    im.crop((0, 0, 480, 320)).save(b, 'TIFF', compression='jpeg', quality=80)
    w('x_tiff_jpeg.tif', b.getvalue())
    # a progressive image and one with restart markers, cut inside a scan
    # (pjpg recodes them up to the cut)
    for n in ('a10_prog_420.jpg', 'a10_rst_420.jpg'):
        d = open(os.path.join(out, n), 'rb').read()
        w('x_cut_' + n, d[: len(d) * 3 // 5])
    # lossless images (pjpg recodes them; komla-jpeg stores them)
    s = im.resize((512, 384), Image.LANCZOS)
    rgb = [list(s.tobytes()[b::3]) for b in range(3)]
    w('ll_rgb_p4.jpg', ljpeg([[c[y * 512:(y + 1) * 512] for y in range(384)] for c in rgb], 8, 0, 4, 0))
    # the mosaic: R G / G B at 12 bits, with noise; component 0 the even columns
    s = im.resize((768, 512), Image.LANCZOS)
    px = s.load()
    nz = random.Random(2)
    cfa = [[[0] * 384 for _ in range(512)] for _ in range(2)]
    for y in range(512):
        for x in range(768):
            ch = (y & 1) + (x & 1)  # 0 R, 1 G, 2 B
            v = 256 + px[x, y][ch] * 14 + int(nz.gauss(0, 6))
            cfa[x & 1][y][x >> 1] = min(max(v, 0), 4095)
    w('ll_cfa12.jpg', ljpeg(cfa, 12, 0, 1, 0))
    # the same cut short inside its scan, as a raw file whose copy stopped
    # (pjpg recodes it up to the cut)
    d = ljpeg(cfa, 12, 0, 1, 0)
    w('ll_cut_cfa12.jpg', d[: len(d) * 3 // 5])
    g = big.convert('L').resize((300, 200), Image.LANCZOS)
    gd = list(g.tobytes())
    gray = [[gd[y * 300 + x] * 257 for x in range(300)] for y in range(200)]
    w('ll_gray16_pt1_rst.jpg', ljpeg([gray], 16, 1, 6, 16))
    # Canon's sRAW: Y Cb Cr at 15 bits, with noise, Y sampled 2x1, one
    # interleaved scan (an MCU Y Y Cb Cr); an odd width, so the last MCUs
    # hold a dummy Y
    s = im.resize((391, 260), Image.LANCZOS).convert('YCbCr')
    yc = [list(s.tobytes()[b::3]) for b in range(3)]
    nz = random.Random(3)
    sv = lambda v: min(max(v * 120 + 900 + int(nz.gauss(0, 20)), 0), 32767)
    sraw = [[[sv(yc[0][y * 391 + x]) for x in range(391)] for y in range(260)]]
    sraw += [[[sv(yc[b][y * 391 + x]) for x in range(0, 391, 2)] for y in range(260)] for b in (1, 2)]
    w('ll_sraw15.jpg', ljpeg(sraw, 15, 0, 1, 0, [(2, 1), (1, 1), (1, 1)]))


def no_dht(d):
    """a JPEG without its DHT segments (those before the first scan)"""
    out, i = bytearray(d[:2]), 2
    while d[i + 1] != 0xDA:
        n = 2 + (d[i + 2] << 8 | d[i + 3])
        if d[i + 1] != 0xC4:
            out += d[i:i + n]
        i += n
    return bytes(out + d[i:])


def huffman(freq):
    '''a JPEG Huffman table (bits, values) for the counts freq, no code over
    16 bits (libjpeg's jpeg_gen_optimal_table)'''
    freq = list(freq) + [0] * (257 - len(freq))
    freq[256] = 1
    size, others = [0] * 257, [-1] * 257
    while True:
        live = sorted((f, -i) for i, f in enumerate(freq) if f)
        if len(live) < 2:
            break
        c1, c2 = -live[0][1], -live[1][1]
        freq[c1] += freq[c2]
        freq[c2] = 0
        size[c1] += 1
        while others[c1] >= 0:
            c1 = others[c1]
            size[c1] += 1
        others[c1] = c2
        size[c2] += 1
        while others[c2] >= 0:
            c2 = others[c2]
            size[c2] += 1
    bits = [0] * 33
    for n in size:
        if n:
            bits[n] += 1
    for i in range(32, 16, -1):
        while bits[i] > 0:
            j = i - 2
            while bits[j] == 0:
                j -= 1
            bits[i] -= 2
            bits[i - 1] += 1
            bits[j + 1] += 2
            bits[j] -= 1
    i = 16
    while bits[i] == 0:
        i -= 1
    bits[i] -= 1
    return bits[1:17], [s for n in range(1, 33) for s in range(256) if size[s] == n]


def ljpeg(planes, prec, pt, sel, rst_rows, samp=None):
    '''a lossless JPEG (SOF3, Huffman) of planes (lists of rows, samples below
    2^prec), one interleaved scan: point transform pt, predictor sel, a
    restart every rst_rows rows of MCUs (0: none). samp: each component's
    sampling (H, V), 1x1 by default (all planes one size); the frame is the
    first plane's size, and each plane is padded to whole MCUs (its last
    column and row repeated), as an MCU holds H x V samples of each'''
    nc = len(planes)
    samp = samp or [(1, 1)] * nc
    hm, vm = max(H for H, _ in samp), max(V for _, V in samp)
    h, w = len(planes[0]), len(planes[0][0])
    mw, mh = -(-w // hm), -(-h // vm)  # MCUs across and down
    pl = []
    for p, (H, V) in zip(planes, samp):
        rows = [[v >> pt for v in row] + [row[-1] >> pt] * (mw * H - len(row)) for row in p]
        pl.append(rows + [rows[-1]] * (mh * V - len(rows)))
    def pred(p, x, y, first):
        if first:
            return p[y][x - 1] if x else 1 << (prec - pt - 1)
        if x == 0:
            return p[y - 1][0]
        a, b, c = p[y][x - 1], p[y - 1][x], p[y - 1][x - 1]
        return (a, b, c, a + b - c, a + ((b - c) >> 1), b + ((a - c) >> 1), (a + b) >> 1)[sel - 1]
    def sym(p, x, y, first):  # (category, its bits)
        d = (p[y][x] - pred(p, x, y, first)) & 0xFFFF
        d = d - 0x10000 if d > 0x8000 else d
        n = abs(d).bit_length() if d != 0x8000 else 16
        return n, (d - 1 if d < 0 else d) & ((1 << n) - 1) if n < 16 else 0
    syms = []
    for my in range(mh):
        for mx in range(mw):
            for p, (H, V) in zip(pl, samp):
                for y in range(my * V, my * V + V):
                    # a component's first row of the scan or of a restart interval
                    first = y == 0 or (rst_rows and y % (rst_rows * V) == 0)
                    for x in range(mx * H, mx * H + H):
                        syms.append(sym(p, x, y, first))
    freq = [0] * 17
    for n, _ in syms:
        freq[n] += 1
    bits, vals = huffman(freq)
    code, c, k = {}, 0, 0
    for n in range(16):
        for _ in range(bits[n]):
            code[vals[k]] = (c, n + 1)
            k += 1
            c += 1
        c <<= 1
    o = bytearray(b'\xff\xd8\xff\xc3' + struct.pack('>HBHHB', 8 + 3 * nc, prec, h, w, nc))
    o += b''.join(bytes([i + 1, H << 4 | V, 0]) for i, (H, V) in enumerate(samp))
    o += b'\xff\xc4' + struct.pack('>HB', 19 + len(vals), 0) + bytes(bits) + bytes(vals)
    if rst_rows:
        o += b'\xff\xdd' + struct.pack('>HH', 4, rst_rows * mw)
    o += b'\xff\xda' + struct.pack('>HB', 6 + 2 * nc, nc) + b''.join(bytes([i + 1, 0]) for i in range(nc))
    o += bytes([sel, 0, pt])
    acc, na, rst = 0, 0, 0
    per = rst_rows * mw * sum(H * V for H, V in samp) if rst_rows else 0
    def out(v, n):
        nonlocal acc, na
        acc, na = acc << n | v, na + n
        while na >= 8:
            na -= 8
            b = acc >> na & 255
            o.append(b)
            if b == 255:
                o.append(0)
        acc &= (1 << na) - 1
    for i, (n, v) in enumerate(syms):
        if per and i and i % per == 0:
            if na:
                out((1 << (8 - na)) - 1, 8 - na)
            o += bytes([0xFF, 0xD0 + (rst & 7)])
            rst += 1
        out(*code[n])
        if 0 < n < 16:
            out(v, n)
    if na:
        out((1 << (8 - na)) - 1, 8 - na)
    return bytes(o + b'\xff\xd9')


def exif_app1(th):
    '''an Exif APP1 segment: IFD0 with a Make, IFD1 the JPEG thumbnail th'''
    make = b'pjpg test\x00'
    ifd1 = 8 + 2 + 12 + 4
    mk = ifd1 + 2 + 3 * 12 + 4
    t = b'II*\x00' + struct.pack('<I', 8)
    t += struct.pack('<H', 1) + struct.pack('<HHII', 0x010F, 2, len(make), mk) + struct.pack('<I', ifd1)
    t += struct.pack('<H', 3) + struct.pack('<HHIHH', 0x0103, 3, 1, 6, 0)
    t += struct.pack('<HHII', 0x0201, 4, 1, mk + len(make)) + struct.pack('<HHII', 0x0202, 4, 1, len(th))
    t += struct.pack('<I', 0) + make + th
    p = b'Exif\x00\x00' + t
    return b'\xff\xe1' + struct.pack('>H', len(p) + 2) + p


if __name__ == '__main__':
    main()
