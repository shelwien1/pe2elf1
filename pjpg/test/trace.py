#!/usr/bin/env python3
# trace.py FILE... -- pjpg's predictions against komla-jpeg -3's, block by
# block (PLAN.md section 12, "trace"). Builds pjpg with the floating-point
# reference fits at komla-jpeg's solve interval (-DPJ_REF_FLOAT -DJOLS_IV=32)
# and -DPJ_TRACE, and ../komla-jpeg with -DKJ_TRACE; both write, for each
# block, the same lines:
#
#   B ci bx by       the block                    N npr spr     expected nonzeros
#   L j pls          a 7x7 coefficient's fit       E edge i pls blend   an edge's
#   D pdc            the DC prediction
#
# and this compares them per kind: how many are equal, and the largest
# difference. The order of the blocks and the kinds must be the same.
# A file must hold one image (pjpg keeps its model from one image to the
# next, komla-jpeg starts again) of one komla-jpeg stripe (2^17 blocks).
# pjpg's integer steps (its DCT, the fits' Q16 output, inputs saturated to
# +-32767, 16-bit pixels) make a few values differ by 1, and many in images
# whose values exceed those ranges.
#
#   python3 -I test/trace.py FILE...      (CXX picks the compiler)
import os, shutil, subprocess, sys, tempfile

here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
kjdir = os.path.join(os.path.dirname(here), 'komla-jpeg')
cxx = os.environ.get('CXX') or (shutil.which('clang++') and 'clang++') or 'g++'
tmp = tempfile.mkdtemp()

def compare(fa, fb):
    a, b = open(fa).read().split('\n'), open(fb).read().split('\n')
    if len(a) != len(b):
        return 'different lengths (%d, %d lines)' % (len(a), len(b)), False
    st = {}
    for x, y in zip(a, b):
        if not x and not y:
            continue
        xs, ys = x.split(), y.split()
        key = {'B': 4, 'L': 2, 'E': 3}.get(xs[0], 1)  # the fields that name the value
        if xs[:key] != ys[:key]:
            return 'the order differs: "%s" and "%s"' % (x, y), False
        s = st.setdefault(xs[0], [0, 0, 0])
        d = max(abs(int(p) - int(q)) for p, q in zip(xs[key:], ys[key:])) if len(xs) > key else 0
        s[0] += 1
        s[1] += d == 0
        s[2] = max(s[2], d)
    return ', '.join('%s %d/%d equal (%.3f%%) max %d' % (k, st[k][1], st[k][0], 100.0 * st[k][1] / st[k][0], st[k][2])
                     for k in 'NLED' if k in st), True

try:
    pj, kj = os.path.join(tmp, 'pj'), os.path.join(tmp, 'kj')
    subprocess.run([cxx, '-O2', '-std=c++20', '-fwrapv', '-fno-exceptions', '-fno-rtti', '-nostdinc++', '-Wno-format',
                    '-ILib3', '-DPJ_REF_FLOAT', '-DJOLS_IV=32', '-DPJ_TRACE', '-o', pj, 'pjpg.cpp', '-nostdlib++', '-lm'],
                   cwd=here, check=True)
    subprocess.run([cxx, '-O2', '-std=c++17', '-fwrapv', '-ffp-contract=off', '-fno-strict-aliasing', '-fno-exceptions',
                    '-fno-rtti', '-nostdinc++', '-DKJ_TRACE', '-o', kj, 'komla-jpeg.cpp', '-nostdlib++', '-lm'],
                   cwd=kjdir, check=True)
    bad = 0
    for f in sys.argv[1:]:
        kt, pt = os.path.join(tmp, 'k.tr'), os.path.join(tmp, 'p.tr')
        for x in (kt, pt):
            if os.path.exists(x): os.remove(x)
        subprocess.run([kj, 'c', '-3', f, os.path.join(tmp, 'k.out')], env=dict(os.environ, KJ_TRACE_OUT=kt),
                       capture_output=True)
        subprocess.run([pj, 'c', f, os.path.join(tmp, 'p.out')], env=dict(os.environ, PJ_TRACE_OUT=pt), capture_output=True)
        if not os.path.exists(kt) or not os.path.exists(pt):
            print('%s: no blocks coded by %s: skipped' % (f, 'either' if not os.path.exists(kt) else 'pjpg'))
            continue
        msg, ok = compare(kt, pt)
        bad += not ok
        print('%s: %s' % (f, msg))
    sys.exit(1 if bad else 0)
finally:
    shutil.rmtree(tmp)
