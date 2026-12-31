#!/usr/bin/env python3
# planes.py FILE... -- the coefficient planes pjpg captures equal komla-jpeg's
# (PLAN.md section 12, "planes"): builds pjpg with -DPJ_PLANES (it writes
# the planes of each image it codes) and test/kjplanes.cpp (komla-jpeg's
# parse() and decode_scans() of the file's first image), then compares them.
# komla-jpeg's image must be one of those pjpg codes from the file.
#
#   python3 -I test/planes.py FILE...      (CXX picks the compiler)
import os, shutil, struct, subprocess, sys, tempfile

here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
cxx = os.environ.get('CXX') or (shutil.which('clang++') and 'clang++') or 'g++'
tmp = tempfile.mkdtemp()

def build(out, src, flags):
    subprocess.run([cxx] + flags + ['-o', out, src, '-nostdlib++', '-lm'], cwd=here, check=True)

def images(b):
    # the images of a planes file: (components, bytes) each
    out, i = [], 0
    while i < len(b):
        j = i
        nc = struct.unpack_from('<I', b, j)[0]; j += 4
        for _ in range(nc):
            w, h = struct.unpack_from('<II', b, j); j += 8 + w * h * 128
        out.append(b[i:j]); i = j
    return out

try:
    build(os.path.join(tmp, 'pj'), 'pjpg.cpp', ['-O2', '-std=c++20', '-fwrapv', '-fno-exceptions', '-fno-rtti',
          '-nostdinc++', '-Wno-format', '-ILib3', '-DPJ_PLANES'])
    build(os.path.join(tmp, 'kj'), 'test/kjplanes.cpp', ['-O1', '-std=c++17', '-fwrapv', '-ffp-contract=off',
          '-fno-exceptions', '-fno-rtti', '-nostdinc++'])
    same = differ = skipped = 0
    for f in sys.argv[1:]:
        k, p = os.path.join(tmp, 'k'), os.path.join(tmp, 'p')
        for x in (k, p):
            if os.path.exists(x): os.remove(x)
        r = subprocess.run([os.path.join(tmp, 'kj'), f, k], capture_output=True)
        if r.returncode:
            print('%s: komla-jpeg does not decode it: skipped' % f); skipped += 1; continue
        subprocess.run([os.path.join(tmp, 'pj'), 'c', f, os.path.join(tmp, 'o')], env=dict(os.environ, PJ_PLANES_OUT=p),
                       capture_output=True)
        pi = images(open(p, 'rb').read()) if os.path.exists(p) else []
        if not pi:
            print('%s: pjpg codes no image of it: skipped' % f); skipped += 1; continue
        kb = open(k, 'rb').read()
        if kb in pi:
            print('%s: the same (%d bytes of planes; pjpg coded %d image%s)' % (f, len(kb), len(pi), 's' if len(pi) > 1 else ''))
            same += 1
        else:
            print('%s: DIFFERENT' % f); differ += 1
    print('planes: %d the same, %d different, %d skipped' % (same, differ, skipped))
    sys.exit(1 if differ else 0)
finally:
    shutil.rmtree(tmp)
