#!/usr/bin/env python3
"""mkcorpus.py SRC.jpg OUTDIR [FIXTURES]   the test corpus (PLAN.md section 12)

Writes into OUTDIR, from one photograph SRC.jpg (re-encoded with Pillow):
sequential and progressive images, 4:2:0, 4:2:2, 4:4:4, grey, CMYK,
restart intervals, optimized Huffman tables, an odd size, a large and a
small image; and the cases around images: two images back to back (also
two with optimized tables), an image with an Exif thumbnail, an image with
trailing bytes, cut images (sequential, progressive, with restarts), a lone SOI, random bytes after an SOI, text, an
empty file. FIXTURES, if given, is a directory of small JPEGs (e.g.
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
    # a progressive image and one with restart markers, cut inside a scan
    # (pjpg recodes them up to the cut)
    for n in ('a10_prog_420.jpg', 'a10_rst_420.jpg'):
        d = open(os.path.join(out, n), 'rb').read()
        w('x_cut_' + n, d[: len(d) * 3 // 5])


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


main()
