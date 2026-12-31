#!/usr/bin/env python3
"""damage.py archive|input PJPG FILE...   damage tests (PLAN.md section 12)

archive: compresses each file, then flips bits 0x01, 0x10 and 0x80 of every
  byte of the archive (env STEP=n: every n-th byte) and cuts it short.
  `pjpg d` must either fail and leave no output file, or restore the exact
  original (a flip the format does not read). Anything else is reported.
input: damages each file (a byte flipped, the file cut, bytes inserted, at
  N places, env N default 200, seeded) and round-trips the damaged copy:
  `pjpg c` then `pjpg d` must give it back exactly.

A run that takes longer than env TIMEOUT seconds (default 60), ends by a
signal or prints a sanitizer's report is a failure. Exit status 1 if any case failed."""
import os, random, subprocess, sys, tempfile


def run(cmd, timeout):
    try:
        r = subprocess.run(cmd, capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return 'timeout'
    # (a sanitizer's report is a failure, whatever the exit status)
    if b'Sanitizer' in r.stderr or b'runtime error' in r.stderr:
        return 'sanitizer'
    return r.returncode


def archive(pj, files, tmp, timeout):
    p = lambda n: os.path.join(tmp, n)
    step = int(os.environ.get('STEP', '1'))
    bad = 0
    for f in files:
        orig = open(f, 'rb').read()
        if run([pj, 'c', f, p('c')], timeout) != 0:
            print(f'FAIL {f}: compress failed')
            bad += 1
            continue
        c = open(p('c'), 'rb').read()
        cases = [(f'flip {b:#04x} at {i}', c[:i] + bytes([c[i] ^ b]) + c[i + 1:])
                 for i in range(0, len(c), step) for b in (1, 0x10, 0x80)]
        cases += [(f'cut {k}', c[:len(c) - k]) for k in (1, 3, len(c) // 2) if k <= len(c)]
        rejected = wrong = 0
        for what, d in cases:
            open(p('d'), 'wb').write(d)
            if os.path.exists(p('o')):
                os.remove(p('o'))
            rc = run([pj, 'd', p('d'), p('o')], timeout)
            out = open(p('o'), 'rb').read() if os.path.exists(p('o')) else None
            if isinstance(rc, int) and rc > 0 and out is None:
                rejected += 1
            elif rc == 0 and out == orig and not what.startswith('cut'):
                pass
            else:
                wrong += 1
                if wrong <= 5:
                    o = 'no output' if out is None else 'output differs' if out != orig else 'output equals the original'
                    print(f'FAIL {f}: {what}: exit {rc}, {o}')
        bad += wrong
        print(f'{f}: {len(c)} bytes, {len(cases)} damaged archives, {rejected} rejected, '
              f'{len(cases) - rejected - wrong} harmless, {wrong} wrong')
    return bad


def damage_input(pj, files, tmp, timeout):
    p = lambda n: os.path.join(tmp, n)
    n = int(os.environ.get('N', '200'))
    bad = 0
    for f in files:
        src = open(f, 'rb').read()
        rnd = random.Random(f'{os.path.basename(f)}:{len(src)}')
        wrong = 0
        for k in range(n):
            if not src:
                break
            i = rnd.randrange(len(src))
            kind = k % 3
            if kind == 0:
                d = src[:i] + bytes([src[i] ^ (1 << rnd.randrange(8))]) + src[i + 1:]
                what = f'flip at {i}'
            elif kind == 1:
                d = src[:i]
                what = f'cut at {i}'
            else:
                ins = bytes(rnd.choice((0x00, 0xFF, 0xD8, 0xD9, rnd.randrange(256))) for _ in range(rnd.randrange(1, 5)))
                d = src[:i] + ins + src[i:]
                what = f'insert {ins.hex()} at {i}'
            open(p('d'), 'wb').write(d)
            for x in ('c', 'o'):
                if os.path.exists(p(x)):
                    os.remove(p(x))
            rc = run([pj, 'c', p('d'), p('c')], timeout)
            rd = run([pj, 'd', p('c'), p('o')], timeout) if rc == 0 else None
            out = open(p('o'), 'rb').read() if os.path.exists(p('o')) else None
            if rc != 0 or rd != 0 or out != d:
                wrong += 1
                if wrong <= 5:
                    print(f'FAIL {f}: {what}: c exit {rc}, d exit {rd}, ' + ('no output' if out is None else 'output differs'))
        bad += wrong
        print(f'{f}: {n} damaged copies, {wrong} wrong')
    return bad


def main():
    if len(sys.argv) < 4 or sys.argv[1] not in ('archive', 'input'):
        sys.exit(__doc__)
    mode, pj, files = sys.argv[1], os.path.abspath(sys.argv[2]), sys.argv[3:]
    timeout = float(os.environ.get('TIMEOUT', '60'))
    with tempfile.TemporaryDirectory() as tmp:
        bad = (archive if mode == 'archive' else damage_input)(pj, files, tmp, timeout)
    sys.exit(1 if bad else 0)


main()
