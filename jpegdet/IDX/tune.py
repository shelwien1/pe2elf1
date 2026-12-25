#!/usr/bin/env python3
"""tune.py -- finds better patterns for a family of parameters, from dumps.

usage: tune.py JDTUNE FAMILY LIST [-o EXPORT] [-i EXPORT] [-m MINUTES] [-j JOBS]
               [-l LAMBDA] [-c LIST] [-s REGEX] [-r SEED] [-b BLOCKS]

JDTUNE is the replayer with live parameters (../mk.sh jdtune), FAMILY cm1, cm2 or
hd, LIST what it codes: "weight path-without-extension" a line, of dumps that
../mk.sh dump makes.  What gets smaller is the weighted sum of bytes, and LAMBDA
of these (0.5) for each 1 in the patterns of an Index: a context has to be worth it.

Moves, in random order: a bit of a pattern changes; a 1 goes one place to the left
or right, that is, a threshold moves; a pattern becomes all 0; a Number changes by 1,
1/16, 1/4 or is doubled or halved.  Each is tried on an eighth of the files after the
other, and no further once it is clearly worse; JOBS (4) moves at once.  What makes it
smaller is kept.  A pass is all moves; it stops after one that gains less than 0.02%,
or after MINUTES.  Tables larger than the limits below are not tried.

EXPORT ("export.!!!") gets all patterns of the family as they are at each gain: as
mdesc lines, for import.pl.  -i starts from such a file, -c tells after each pass what
another list comes to (one that is not used for anything else).  -s leaves the
patterns whose names it matches as they are, -b is for JDTUNE.  Progress goes to
stdout.
"""
import argparse, errno, os, random, re, shutil, signal, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor

ap = argparse.ArgumentParser(usage=__doc__)
ap.add_argument('exe'); ap.add_argument('fam', choices=['cm1', 'cm2', 'hd']); ap.add_argument('list')
ap.add_argument('-o', default='export.!!!'); ap.add_argument('-i'); ap.add_argument('-m', type=float, default=1e9)
ap.add_argument('-j', type=int, default=4); ap.add_argument('-l', type=float, default=0.5); ap.add_argument('-c')
ap.add_argument('-s'); ap.add_argument('-b', default='0'); ap.add_argument('-r', type=int, default=1)
O = ap.parse_args()
random.seed(O.r)
PREFIX = {'cm1': 'C1_', 'cm2': 'C2_', 'hd': 'HD_'}[O.fam]
PARTS = 8
LOSS = 0.3e-5                           # what a move may lose on the parts so far and still be tried on the others
VOLUME, MIXER = 1 << 15, 1 << 11        # the most rows of a table, and sets of weights of a mixer
MIXERS = re.compile(r'_(.[a-e]|bx|sx)$')  # indexes of the latter

data = bytearray(open(O.exe, 'rb').read())
pats = {}                               # name: (address, length, base)
for m in re.finditer(rb'!MAP!(.*?)!(.*?)\x00(.*?)\x00', data, re.S):
    k = m.group(1).decode()
    if k.startswith(PREFIX): pats[k] = (m.start(3), len(m.group(3)), m.group(2).decode())
if not pats: sys.exit('tune.py: there are no live parameters of %s in %s' % (O.fam, O.exe))
number = lambda k: k.endswith('_')
cur = {k: data[a:a + l].decode() for k, (a, l, b) in pats.items()}
masks = set(k for k in pats if pats[k][2] == '0' and not number(k))
if O.i:
    n = 0
    for m in re.finditer(r'm(?:desc|mask)\(\s*(\S+?)\s*,(?:\s*(?:\S+?)\s*,)?\s*"([01]*)"\s*\)', open(O.i).read()):
        if m.group(1) in cur and len(m.group(2)) == pats[m.group(1)][1]: cur[m.group(1)] = m.group(2); n += 1
    print('tune.py: %d patterns from %s' % (n, O.i))
index_of = lambda k: k[:k.rindex('_')]

def volume(c, ix):
    v = 1
    for k in c:
        if not number(k) and index_of(k) == ix:
            n = c[k].count('1'); v *= (1 << n) if k in masks else n + 1
    return v

tmp = tempfile.mkdtemp(prefix='tune'); spawn = threading.Lock()
exes = [os.path.join(tmp, 'w%d' % i) for i in range(O.j)]
for e in exes: open(e, 'wb').write(data); os.chmod(e, 0o755)

def run(w, lst, part, parts):
    # (a child that is made while a copy is open for writing keeps it so until it runs its program:
    # one at a time)
    for t in range(100):
        try:
            with spawn: p = subprocess.Popen([exes[w], '-b', O.b, O.fam, lst, str(part), str(parts)], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            break
        except OSError as e:
            if e.errno != errno.ETXTBSY or t == 99: raise
            time.sleep(0.05)
    out, err = p.communicate()
    return float(out) if p.returncode == 0 else float('inf')

def load(w, c):
    with spawn, open(exes[w], 'r+b') as f:
        for k, (a, l, b) in pats.items(): f.seek(a); f.write(c[k].encode())

def ones(c): return sum(c[k].count('1') for k in c if not number(k))

def measure(w, c, was=None, base=None):
    """What each part comes to; None once it is clearly not better than what was."""
    load(w, c); r = []; d = O.l * (ones(c) - ones(was)) if base else 0
    for p in range(PARTS):
        r.append(run(w, O.list, p, PARTS))
        if base:
            d += r[p] - base[p]
            if d > sum(base) * LOSS: return None
    return r

def parts_at_once(lst, c):
    for w in range(O.j): load(w, c)
    with ThreadPoolExecutor(O.j) as ex: return list(ex.map(lambda p: run(p, lst, p, O.j), range(O.j)))

def moves(k):
    v, l = cur[k], pats[k][1]
    if number(k):
        return [('n', d) for d in ('+1', '-1', '+16', '-16', '+4', '-4', '*2', '/2')]
    r = [('f', i) for i in range(l)]
    if k not in masks: r += [('l', i) for i in range(1, l)] + [('r', i) for i in range(l - 1)]
    return r + [('z', 0)]

def apply(c, k, m):
    """c with that move, or None if it changes nothing or is not possible"""
    v, l = c[k], pats[k][1]; t, a = m
    if t == 'n':
        n = int(v, 2); o = n; s = a[0]; d = int(a[1:])
        if s in '+-': d = 1 if d == 1 else max(2, n // d); n = n + d if s == '+' else n - d
        else: n = n * 2 if s == '*' else n // 2
        n = max(0, min((1 << l) - 1, n))
        v = format(n, '0%db' % l)
    elif t == 'f': v = v[:a] + '10'[int(v[a])] + v[a + 1:]
    elif t == 'z': v = '0' * l if v.count('1') > 1 else v
    else:
        b = a - 1 if t == 'l' else a + 1
        if v[a] == '1' and v[b] == '0': x = list(v); x[a] = '0'; x[b] = '1'; v = ''.join(x)
    if v == c[k]: return None
    n = dict(c); n[k] = v
    if not number(k):
        ix = index_of(k)
        if v.count('1') > c[k].count('1') and volume(n, ix) > (MIXER if MIXERS.search(ix) else VOLUME): return None
    return n

def export():
    with open(O.o + '.tmp', 'w') as f:
        for k in sorted(cur): f.write('mdesc( %s, %s, "%s" );\n' % (k, pats[k][2], cur[k]))
    os.replace(O.o + '.tmp', O.o)

t0 = time.time()
def stop(*a): O.m = 0                   # what runs now is the last
signal.signal(signal.SIGTERM, stop)
def say(s): print('%7.0fs %s' % (time.time() - t0, s), flush=True)
score = lambda r, c: sum(r) + O.l * ones(c)

lock = threading.Lock()                 # of all that follows
q, kept, tried, version = [], 0, 0, 0

def worker(w):
    global cur, base, kept, tried, version
    while time.time() - t0 < O.m * 60:
        with lock:
            c = None
            while q and not c: k, m = q.pop(); c = apply(cur, k, m)
            if not c: return
            was, b, v = cur, base, version; tried += 1
        r = measure(w, c, was, b); d = score(r, c) - score(b, was) if r else 0
        if d > -1e-6: continue
        with lock:
            if version != v: q.append((k, m)); continue     # (something else was kept meanwhile)
            cur, base = c, r; version += 1; kept += 1
            say('%-12s %-32s %+7.1f  %.1f' % (k, cur[k] if not number(k) else int(cur[k], 2), d, sum(base))); export()

try:
    base = measure(0, cur); first = sum(base)
    if not first < float('inf'): sys.exit('tune.py: it does not run')
    held0 = sum(parts_at_once(O.c, cur)) if O.c else 0
    say('%d patterns, %d bits (%d are 1): %.1f bytes%s' % (len(pats), sum(p[1] for p in pats.values()), ones(cur), first, '; the other list %.1f' % held0 if O.c else ''))
    for p in range(99):
        before = score(base, cur); q = [(k, m) for k in pats if not (O.s and re.search(O.s, k)) for m in moves(k)]; random.shuffle(q)
        kept = tried = 0
        with ThreadPoolExecutor(O.j) as ex: list(ex.map(worker, range(O.j)))
        now = score(base, cur)
        say('pass %d: %d of %d kept; %d are 1; %.1f bytes (%+.2f%%)%s' % (p, kept, tried, ones(cur), sum(base), (sum(base) / first - 1) * 100,
            '; the other list %+.2f%%' % ((sum(parts_at_once(O.c, cur)) / held0 - 1) * 100) if O.c else ''))
        if before - now < 2e-4 * before or time.time() - t0 >= O.m * 60: break
    export()
finally:
    shutil.rmtree(tmp)
