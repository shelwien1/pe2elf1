#!/usr/bin/env python3
"""mkll.py KODAK OUTDIR: the lossless images that ls's trained start is
learnt from (archive version 108: ./mk.sh lsprior 8 OUTDIR/*), made from
the even Kodak images (KODAK/kodim02.png to kodim24.png): lossless JPEG
(SOF3, mkcorpus.py's ljpeg()) and JPEG-LS images (CharLS, libcharls.so.2,
through ctypes): grey and RGB, 8 to 16 bits, a Bayer mosaic of 12 and of
14 bits as a camera's raw holds it, two near-lossless images, a restart
interval, and crops of 4,096 to 1.2 million samples. None of them is in
the test sets PLAN.md measures it on. Needs numpy and Pillow."""
import ctypes as C, os, sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkcorpus import ljpeg


def jpegls(a, bits, near=0, ilv=0):
    '''a JPEG-LS image (CharLS) of a, rows x columns (x components), samples
    below 2^bits; ilv: 0 a scan per component, 1 by line, 2 by sample'''
    lib = C.CDLL('libcharls.so.2')
    lib.charls_jpegls_encoder_create.restype = C.c_void_p

    class FrameInfo(C.Structure):
        _fields_ = [('width', C.c_uint32), ('height', C.c_uint32), ('bits', C.c_int32), ('comps', C.c_int32)]

    def ck(e, what):
        if e:
            sys.exit('mkll.py: charls %s: error %d' % (what, e))
    a = a if a.ndim == 3 else a[:, :, None]
    h, w, nc = a.shape
    ilv = ilv if nc > 1 else 0
    enc = C.c_void_p(lib.charls_jpegls_encoder_create())
    fi = FrameInfo(w, h, bits, nc)
    ck(lib.charls_jpegls_encoder_set_frame_info(enc, C.byref(fi)), 'frame')
    ck(lib.charls_jpegls_encoder_set_near_lossless(enc, C.c_int32(near)), 'near')
    ck(lib.charls_jpegls_encoder_set_interleave_mode(enc, C.c_int32(ilv)), 'ilv')
    src = np.ascontiguousarray(a.transpose(2, 0, 1) if ilv == 0 else a)
    sb = src.astype(np.uint8 if bits <= 8 else np.uint16).tobytes()
    n = C.c_size_t(0)
    ck(lib.charls_jpegls_encoder_get_estimated_destination_size(enc, C.byref(n)), 'size')
    out = C.create_string_buffer(n.value + 4096)
    ck(lib.charls_jpegls_encoder_set_destination_buffer(enc, out, C.c_size_t(len(out))), 'buffer')
    ck(lib.charls_jpegls_encoder_encode_from_buffer(enc, sb, C.c_size_t(len(sb)), C.c_uint32(0)), 'encode')
    ck(lib.charls_jpegls_encoder_get_bytes_written(enc, C.byref(n)), 'written')
    lib.charls_jpegls_encoder_destroy(enc)
    return out.raw[:n.value]


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    kd, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    rng = np.random.default_rng(108)

    def kod(n):
        return np.asarray(Image.open(os.path.join(kd, 'kodim%02d.png' % n)).convert('RGB')).astype(np.int64)

    def luma(a):
        return (a[..., 0] * 299 + a[..., 1] * 587 + a[..., 2] * 114 + 500) // 1000

    def crop(a, w, h, x0=0, y0=0):
        return a[y0:y0 + h, x0:x0 + w]

    def bayer(a, bits, noise):
        '''a camera's mosaic (R G / G B) of the image made linear, of bits,
        with noise growing with the signal'''
        v = (a / 255.0) ** 2.2 * ((1 << bits) - 1)
        v = v + rng.normal(0, noise, v.shape) * np.sqrt(v / (1 << bits) + 0.02)
        l = np.clip(np.rint(v), 0, (1 << bits) - 1).astype(np.int64)
        h, w = l.shape[0] // 2 * 2, l.shape[1] // 2 * 2
        m = np.zeros((h, w), np.int64)
        m[0::2, 0::2], m[0::2, 1::2] = l[0:h:2, 0:w:2, 0], l[0:h:2, 1:w:2, 1]
        m[1::2, 0::2], m[1::2, 1::2] = l[1:h:2, 0:w:2, 1], l[1:h:2, 1:w:2, 2]
        return m

    def wr(name, data):
        open(os.path.join(out, name), 'wb').write(data)

    def sof3(name, planes, prec, sel, rst_rows=0):
        wr(name, ljpeg([p.tolist() for p in planes], prec, 0, sel, rst_rows))

    def rgb(a):
        return [a[..., c] for c in range(3)]

    sof3('t02_rgb_s1.jpg', rgb(kod(2)), 8, 1)
    sof3('t04_g_s7.jpg', [crop(luma(kod(4)), 256, 256, 100, 200)], 8, 7)
    wr('t06_rgb.jls', jpegls(kod(6), 8, ilv=2))
    g = luma(crop(kod(8), 384, 256, 200, 100)) * 16 + rng.integers(0, 16, (256, 384))
    wr('t08_g12.jls', jpegls(g, 12))
    m = bayer(kod(10), 14, 6.0)
    sof3('t10_cfa14.jpg', [m[:, 0::2], m[:, 1::2]], 14, 1)
    g = (crop(luma(kod(12)), 200, 150, 300, 200) / 255.0) ** 2.2 * 65535 + rng.normal(0, 40, (150, 200))
    wr('t12_g16.jls', jpegls(np.clip(np.rint(g), 0, 65535).astype(np.int64), 16))
    sof3('t14_rgb_s6.jpg', rgb(crop(kod(14), 128, 128, 320, 200)), 8, 6)
    g = np.clip(crop(luma(kod(16)), 64, 64, 400, 300) * 257 + rng.integers(-300, 300, (64, 64)), 0, 65535)
    sof3('t16_g16.jpg', [g], 16, 1)
    wr('t18_rgb_p.jls', jpegls(crop(kod(18), 320, 240, 100, 100), 8, ilv=0))
    wr('t20_g.jls', jpegls(luma(kod(20)), 8))
    m = bayer(kod(22), 12, 3.0)
    sof3('t22_cfa12.jpg', [m[0::2, 0::2], m[0::2, 1::2], m[1::2, 0::2], m[1::2, 1::2]], 12, 1)
    sof3('t24_rgb_s4_rst.jpg', rgb(crop(kod(24), 512, 384)), 8, 4, 16)
    wr('t02_g_n2.jls', jpegls(crop(luma(kod(2)), 400, 300, 200, 100), 8, near=2))
    wr('t16_rgb_n1.jls', jpegls(crop(kod(16), 256, 192, 100, 100), 8, near=1, ilv=1))


if __name__ == '__main__':
    main()
