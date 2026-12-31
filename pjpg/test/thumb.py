#!/usr/bin/env python3
"""pjpg c -thumb against Pillow and numpy: python3 -I test/thumb.py ./pjpg A.jpg DIR [JPEG ...]

A.jpg: a colour photograph of 640 pixels or more, from which the cases are
made in DIR. Each JPEG named after them has its thumbnail compared with
a reduction of it by Pillow, and its archive with the one made without -thumb.
"""
import io, math, os, struct, subprocess, sys
import numpy as np
from PIL import Image, ImageOps, ImageChops, ImageStat

EXE, SRC, DIR = os.path.abspath(sys.argv[1]), sys.argv[2], sys.argv[3]
os.makedirs(DIR, exist_ok=True)
bad = n = 0


def check(name, ok, say=""):
    global bad, n
    n += 1
    bad += not ok
    if not ok or say:
        print("%-26s %s %s" % (name, "ok" if ok else "BAD", say))


def put(name, b):
    p = os.path.join(DIR, name)
    open(p, "wb").write(b)
    return p


def run(p, opt="", rc=0):
    """the thumbnail's bytes (None: none written) and what pjpg said"""
    t, a = p + ".t.jpg", p + ".arc"
    for f in (t, a):
        if os.path.exists(f):
            os.remove(f)
    r = subprocess.run([EXE, "c", "-q", "-thumb", t + opt, p, a], capture_output=True, text=True)
    if r.returncode != rc:
        check(p + opt, False, "exit code %d: %s" % (r.returncode, r.stderr[:200]))
    b = open(t, "rb").read() if os.path.exists(t) else None
    return b, r.stderr


def psnr(a, b):
    m = ImageStat.Stat(ImageChops.difference(a.convert("RGB"), b.convert("RGB"))).sum2
    m = sum(m) / (3 * a.width * a.height)
    return 99.0 if not m else 10 * math.log10(65025 / m)


def fit(w, h, W, H):
    if w <= W and h <= H:
        return w, h
    if w * H >= h * W:
        return W, max(1, (2 * h * W + w) // (2 * w))
    return max(1, (2 * w * H + h) // (2 * h)), H


def made(im, s):
    """im reduced to s as pjpg means to: a cubic filter, then its luma sharpened by up to half"""
    r = im.resize(s, Image.BICUBIC)
    d = [a - b for a, b in zip(im.size, s)]
    g = min(8, 8 * max(d) // s[d[0] <= d[1]])
    if g <= 0:
        return r
    a = np.asarray(r.convert("YCbCr") if r.mode != "L" else r, dtype=np.float64).copy()
    y = a if r.mode == "L" else a[..., 0]
    p = np.pad(y, 1, mode="edge")
    m = sum(((1, 2, 1)[i] * (1, 2, 1)[k] / 16) * p[i : i + y.shape[0], k : k + y.shape[1]] for i in range(3) for k in range(3))
    y += g / 16 * (y - m)
    a = Image.fromarray(np.clip(a + 0.5, 0, 255).astype(np.uint8), None if r.mode == "L" else "YCbCr")
    return a if r.mode == "L" else a.convert("RGB")


def rgb(im):
    im = ImageOps.exif_transpose(im)
    return im if im.mode in ("RGB", "L") else im.convert("RGB")


def alike(name, b, im, W, H, least=1.5):
    """b against im reduced by made(): within least dB of what Pillow's own JPEG of that is, or 45 dB (a strip: 40)

    (made() rounds as RGB where pjpg does as YCbCr, and Pillow interpolates 4:2:0's colours otherwise:
    up to 1 dB of a photograph's, 2 of a smooth one or one not reduced; a side of a few blocks reduced
    by the DCT, 5)"""
    t = Image.open(io.BytesIO(b))
    t.load()
    im = rgb(im)
    s = fit(im.width, im.height, W, H)
    r = made(im, s)
    e = io.BytesIO()
    r.save(e, "JPEG", quality=90, subsampling=0)
    p, q = (psnr(t, r), psnr(Image.open(e), r)) if t.size == s else (0, 0)
    ok = t.size == s and p > min(q - least, 40 if min(s) < 20 else 45)
    check(name, ok, "" if ok else "%s want %s, %.2f dB, Pillow's %.2f" % (t.size, s, p, q))
    return p - q


def jpg(im, **k):
    e = io.BytesIO()
    im.save(e, "JPEG", **k)
    return e.getvalue()


def seg(m, b):
    return struct.pack(">BBH", 255, m, len(b) + 2) + b


def exif(o, thumb=b""):
    t = struct.pack(">2sHIH", b"MM", 42, 8, 1) + struct.pack(">HHIHH", 0x112, 3, 1, o, 0) + b"\0\0\0\0"
    return seg(0xE1, b"Exif\0\0" + t + thumb)


src = rgb(Image.open(SRC)).convert("RGB")
src = src.resize((800, max(1, src.height * 800 // src.width)), Image.LANCZOS)
W0, H0 = src.size
base = jpg(src, quality=90)

# sizes, boxes, samplings, kinds
for o in (":64x128", ":200x50", ":1x1", ":8x8", ":37x91", ":%dx%d" % (W0, H0), ":2000x2000", ":160X120,1x1"):
    b, _ = run(put("box.jpg", base), o)
    w, h = [int(x) for x in o[1:].lower().split(",")[0].split("x")]
    alike("box " + o, b, Image.open(io.BytesIO(base)), w, h, 10 if w < 8 else 3 if w < 20 else 2.0)
for i, k in enumerate((dict(subsampling=0), dict(subsampling=1), dict(subsampling=2), dict(progressive=True), dict(quality=30), dict(quality=100, subsampling=0), dict(restart_marker_blocks=3))):
    for s in ((W0, H0), (W0 // 2 + 1, H0 // 2 - 1), (321, 199), (161, 121), (99, 77), (17, 640), (640, 3), (1, 1)):
        k.setdefault("quality", 90)
        j = jpg(src.resize(s, Image.BICUBIC), **k)
        alike("kind %d %dx%d" % (i, *s), run(put("kind.jpg", j))[0], Image.open(io.BytesIO(j)), 160, 120, 5 if min(s) < 20 else 2.5)
j = jpg(src.convert("L"), quality=90)
p = put("grey.jpg", j)
b, _ = run(p)
check("grey is grey", Image.open(io.BytesIO(b)).mode == "L")
# (the filter and the sharpening alone: no DCT but the whole one, no colours)
for w, h in ((700, 500), (500, 375), (420, 420), (401, 301)):
    alike("grey %dx%d" % (w, h), run(p, ":%dx%d" % (w, h))[0], Image.open(io.BytesIO(j)), w, h, 0.3)
p = put("same.jpg", jpg(src.resize((150, 100), Image.BICUBIC), quality=95, subsampling=0))
alike("4:4:4, its own size", run(p)[0], Image.open(p), 160, 120, 0.3)

# orientations, with and without a thumbnail of the size
for o in range(1, 9):
    j = base[:2] + exif(o) + base[2:]
    b, _ = run(put("o%d.jpg" % o, j))
    alike("orientation %d" % o, b, Image.open(io.BytesIO(j)), 160, 120, 1.5)
    # (the thumbnail's own pixels show that it was the one taken: another picture)
    im = Image.linear_gradient("L").resize(fit(W0, H0, 160, 120)).convert("RGB")
    im.paste((200, 30, 30), (0, 0, 40, 30))
    t = jpg(im, quality=80)
    j = base[:2] + exif(o, t) + base[2:]
    w, h = im.size if o < 5 else im.size[::-1]
    b, m = run(put("h%d.jpg" % o, j), ":%dx%d" % (w, h))
    check("held %d said" % o, "its own" in m)
    if o == 1:
        check("held, its bytes", b == t)
    e = Image.Exif()
    e[0x112] = o
    alike("held %d" % o, b, Image.open(io.BytesIO(jpg(im, quality=80, exif=e))), w, h, 2.0)
    x = j.replace(t, t[: len(t) * 2 // 3] + b"\xff\xd9" + t[len(t) * 2 // 3 + 2 :])
    alike("held %d, damaged" % o, run(put("h%d.jpg" % o, x), ":%dx%d" % (w, h))[0], Image.open(io.BytesIO(j)), w, h, 2.0)
    b, m = run(put("h%d.jpg" % o, j), ":%dx%d" % (w * 2 // 3, h * 2 // 3))
    check("held %d, another size" % o, "own" not in m)

# sheets
c = [src.crop((x * W0 // 4, y * H0 // 4, (x + 1) * W0 // 4 + 3 * y, (y + 1) * H0 // 4 + 2 * x)) for y in range(4) for x in range(4)]
js = [jpg(x, quality=92) for x in c]
import base64

blob = b"".join(b"some text %d\n" % i + (b"data: " + base64.b64encode(j) + b"\n" if i % 5 == 2 else j + b"\0" * 37) for i, j in enumerate(js))
p = put("many.bin", blob)
for nx, ny in ((1, 1), (3, 2), (2, 5), (16, 1), (16, 8), (5, 3), (1, 7)):
    b, m = run(p, ":80x60,%dx%d" % (nx, ny))
    t = Image.open(io.BytesIO(b))
    k = min(16, nx * ny)
    X = min(k, nx)
    Y = (k + X - 1) // X
    if k == 1:
        alike("sheet 1x1", b, Image.open(io.BytesIO(js[0])), 80, 60, 2.5)
        continue
    r = Image.new("RGB", (80 * X, 60 * Y), (128, 128, 128))
    for i in range(k):
        x = Image.open(io.BytesIO(js[i])).convert("RGB")
        s = fit(x.width, x.height, 80, 60)
        r.paste(made(x, s), (i % X * 80 + (80 - s[0]) // 2, i // X * 60 + (60 - s[1]) // 2))
    q = psnr(Image.open(io.BytesIO(jpg(r, quality=90, subsampling=0))), r)
    ok = t.size == r.size and psnr(t, r) > q - 1.5
    check("sheet %dx%d" % (nx, ny), ok, "" if ok else "%s want %s, %.2f of %.2f dB" % (t.size, r.size, psnr(t, r) if t.size == r.size else 0, q))
    check("sheet %dx%d said" % (nx, ny), ", %d images, " % k in m)

# what is not counted: an MPF index's images, smaller copies; what is: others of the same size or shape
half = jpg(src.resize((W0 // 2, H0 // 2), Image.BICUBIC), quality=85)
gain = jpg(ImageOps.invert(src.convert("L")).resize((W0 // 4, H0 // 4)), quality=80)


def mpf(first, others):
    ent = 0
    for _ in range(2):  # (the offsets from the MPF block's start, which is after its marker, length and "MPF\0")
        e = struct.pack(">IIIHH", 0x20030000, ent, 0, 0, 0)
        at = ent - (2 + 8)
        for t, o in others:
            e += struct.pack(">IIIHH", t, len(o), at & 0xFFFFFFFF, 0, 0)
            at += len(o)
        d = struct.pack(">2sHIH", b"MM", 42, 8, 3) + struct.pack(">HHI4s", 0xB000, 7, 4, b"0100")
        d += struct.pack(">HHII", 0xB001, 4, 1, 1 + len(others)) + struct.pack(">HHII", 0xB002, 7, len(e), 50) + b"\0\0\0\0" + e
        j = first[:2] + seg(0xE2, b"MPF\0" + d) + first[2:]
        ent = len(j)
    return j + b"".join(o for _, o in others)


two = mpf(base, [(0, gain), (0x10001, half)])
other = js[5]
for name, blob, want in (("MPF", two + other, 2), ("copies", half + base + other + gain, 3), ("copy after", base + other + half, 2), ("twice", base + base, 2), ("near sizes", base + jpg(src.resize((W0 * 3 // 4, H0 * 3 // 4)), quality=85), 2)):
    b, m = run(put("c.bin", blob), ":160x120,4x4")
    check("counted: " + name, ", %d image" % want in m, m.split("\n")[1] if ", %d image" % want not in m else "")
b, m = run(put("mpf.jpg", two), ":%dx%d" % (W0 // 2, H0 // 2))
check("an MPF preview taken", b == half)

# no image; damage
b, m = run(put("none.bin", bytes(range(256)) * 50 + b"\xff\xd8\xff\xdb nothing"))
check("no image", b is None and "no image" in m)
b, _ = run(put("cut.jpg", base[: len(base) * 2 // 3]))
im = Image.open(io.BytesIO(b))
r = made(src, im.size)
w = (0, 0, im.width, im.height // 2)
check("cut, its top", psnr(im.crop(w), r.crop(w)) > 28)
b, m = run(put("empty.bin", b""))
check("empty", b is None)

# options
p = put("opt.jpg", base)
a = p + ".arc"
for o, ok in (("x.jpg", 1), ("x.jpg:80x60", 1), ("x.jpg:80x60,2x2", 1), ("x.jpg:,2x2", 1), ("a:b.jpg", 1), ("a:b.jpg:80x60", 1), ("x.jpg:80", 0), ("x.jpg:80x", 0), ("x.jpg:0x60", 0), ("x.jpg:80x60,", 0), ("x.jpg:80x60,0x1", 0), ("x.jpg:80x60,2", 0), ("x.jpg:80x60,1x2,3", 0), ("x.jpg:70000x1", 0), ("x.jpg:4096x4096,16x16", 0), ("x.jpg:99999999999x1", 0), (":80x60", 0), ("", 0)):
    r = subprocess.run([EXE, "c", "-q", "-thumb", o, p, a], capture_output=True, cwd=DIR)
    check("option " + o, r.returncode == (0 if ok else 2))
check("same file", subprocess.run([EXE, "c", "-thumb", a + ":80x60", p, a], capture_output=True).returncode == 2)
check("not for d", subprocess.run([EXE, "d", "-thumb", "x.jpg", a, p + ".out"], capture_output=True).returncode == 2)
r = subprocess.run([EXE, "c", "-thumb", os.path.join(DIR, "no", "x.jpg"), p, a], capture_output=True)
check("cannot write", r.returncode == 2 and os.path.exists(a))
r = subprocess.run([EXE, "a", "-thumb", os.path.join(DIR, "y.jpg"), a, p], capture_output=True)
check("a", r.returncode == 0 and os.path.exists(os.path.join(DIR, "y.jpg")))

# the files named
worst = []
for p in sys.argv[4:]:
    q = os.path.join(DIR, os.path.basename(p))
    if os.path.abspath(p) != os.path.abspath(q):
        open(q, "wb").write(open(p, "rb").read())
    b, m = run(q)
    subprocess.run([EXE, "c", "-q", q, q + ".arc0"], capture_output=True)
    check("archive of " + os.path.basename(p), open(q + ".arc", "rb").read() == open(q + ".arc0", "rb").read())
    try:
        im = Image.open(q)
        if im.format not in ("JPEG", "MPO"):
            raise ValueError(im.format)
        im.load()
    except Exception as e:
        print("%-26s %s: Pillow: %s" % (os.path.basename(p), "none" if b is None else Image.open(io.BytesIO(b)).size, str(e)[:60]))
        continue
    if b is None:
        check(os.path.basename(p), False, "no thumbnail: " + m[-80:])
    elif "own" not in m:
        worst.append((alike(os.path.basename(p), b, im, 160, 120, 1.5), os.path.basename(p)))
worst.sort()
print("%d checks, %d bad; farthest below Pillow's own: %s" % (n, bad, ", ".join("%.2f dB %s" % x for x in worst[:4])))
sys.exit(bad != 0)
