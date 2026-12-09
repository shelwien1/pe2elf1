#!/usr/bin/env python3
"""damage.py <komla-jpeg> <small jpeg>...   (T6)

Compresses each file at every level, then flips bits 0x01, 0x10 and 0x80 of every byte of the result
and truncates it: `komla-jpeg d` must either fail and leave no output file, or restore the exact
original. Any other outcome is reported; exit status 1 if there was one. Meant for files of a few
kB: it runs the tool three times per container byte. Env LEVELS (default 123) picks the levels,
FLAGS adds options to `c` (FLAGS=-z: containers without the priors)."""
import os, subprocess, sys, tempfile

def main():
    if len(sys.argv) < 3: sys.exit(__doc__)
    kj, files = sys.argv[1], sys.argv[2:]
    levels, flags = os.environ.get('LEVELS', '123'), os.environ.get('FLAGS', '').split()
    tmp = tempfile.mkdtemp(); bad = 0
    p = lambda n: os.path.join(tmp, n)
    for f in files:
        orig = open(f, 'rb').read()
        for m in levels:
            if subprocess.run([kj, 'c', '-' + m, *flags, f, p('c')], capture_output=True).returncode != 0:
                print(f'FAIL {f} -{m}: compress failed'); bad += 1; continue
            c = open(p('c'), 'rb').read()
            cases = [(f'flip {b:#04x} at {i}', c[:i] + bytes([c[i] ^ b]) + c[i + 1:]) for i in range(len(c)) for b in (1, 0x10, 0x80)]
            cases += [(f'cut {k}', c[:len(c) - k]) for k in (1, 3, len(c) // 2)]
            rejected = wrong = 0
            for what, d in cases:
                open(p('d'), 'wb').write(d)
                if os.path.exists(p('o')): os.remove(p('o'))
                rc = subprocess.run([kj, 'd', p('d'), p('o')], capture_output=True).returncode
                out = open(p('o'), 'rb').read() if os.path.exists(p('o')) else None
                if rc != 0 and out is None: rejected += 1
                elif rc == 0 and out == orig and not what.startswith('cut'): pass
                else:
                    wrong += 1
                    if wrong <= 5: print(f'FAIL {f} -{m}: {what}: exit {rc}, ' + ('no output' if out is None else 'output differs' if out != orig else 'output equals the original'))
            bad += wrong
            print(f'{f} -{m}: {len(c)} bytes, {len(cases)} damaged copies, {rejected} rejected, {len(cases) - rejected - wrong} harmless, {wrong} wrong')
    sys.exit(1 if bad else 0)

main()
