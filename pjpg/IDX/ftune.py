#!/usr/bin/env python3
"""ftune.py -- opt.pl's hill-climb, a family at a time against its dumps, by races.

usage: ftune.py FAMTUNE DUMPDIR [passes] [family...]

FAMTUNE is the replayer (./mk.sh famtune), DUMPDIR what ./mk.sh dump
wrote: a directory per file, in each a <family>.dump, and of a split
image's chroma states a <family>.c.dump and .r.dump (versions 77, 125).
Each family is tuned in a copy of FAMTUNE, a bit of its patterns flipped at
a time, every bit once a pass in random order, until a pass gains less than
0.01 % of the family's size ($FTUNE_MINPASS; or `passes` of them).

A flip races over the files, in a random order drawn once: first over a
quarter of them (4 at least), on over the rest only where it has gained
there or lost no more than noise (the mean of the files' relative gains
under 0.3 of its standard errors), and it is kept where all of them
together take a byte less or more and the mean gain is 1.5 standard errors
or more: a gain of one file alone, which other files would not have, is
none (version 152: of the gain on the 49 files tuned on, 27 others had two
thirds; and three of four trials end at the quarter). Under 4 files the
sum alone decides. A trial that fails counts as the worst.

The families do not interact: one after another, the largest first, J
processes (default 4) at once. Writes the winners to export.!!! (mdesc
lines, for IDX/import.pl; every pattern of the level) at each gain, and the
progress to ftune.log, both in the current directory; with
FTUNE_FROM=EXPORT it starts from that export's patterns.
FTUNE_SKIP=REGEX leaves the patterns whose names it matches as they are
(pjpg: the mixers' contexts, whose rows the trained start has:
'_m[0-9]?_|_svn$|_pc$|_tm$'). The trial binaries are in $FTUNE_TMP
(default the current directory; a memory file system is best).
"""
import glob, math, os, random, re, subprocess, sys, threading, time
from concurrent.futures import ThreadPoolExecutor

exe, ddir = sys.argv[1], sys.argv[2]
passes = int(sys.argv[3]) if len(sys.argv) > 3 else 9
only = sys.argv[4:]
minrel = float(os.environ.get('FTUNE_MINPASS', '1e-4'))
tmp = os.environ.get('FTUNE_TMP', '.')
skip = os.environ.get('FTUNE_SKIP')
data = bytearray(open(exe, 'rb').read())
pats = {}  # name: (address, length, offset field)
for m in re.finditer(rb'!MAP!(.*?)!(.*?)\x00(.*?)\x00', data, re.S):
    pats[m.group(1).decode()] = (m.start(3), len(m.group(3)), m.group(2).decode())
if os.environ.get('FTUNE_FROM'):
    n = 0
    for m in re.finditer(r'mdesc\(\s*(\S+?)\s*,\s*(\S+?)\s*,\s*"([01]*)"\s*\)', open(os.environ['FTUNE_FROM']).read()):
        k, b = m.group(1), m.group(3).encode()
        if k in pats and len(b) == pats[k][1]:
            data[pats[k][0]:pats[k][0] + len(b)] = b
            n += 1
    print('ftune.py: %d patterns from %s' % (n, os.environ['FTUNE_FROM']), file=sys.stderr)
fams = {}
for k in pats:
    m = re.match(r'H\d+_([a-z0-9]+)_', k)
    if m and not (skip and re.search(skip, k)):
        fams.setdefault(m.group(1), []).append(k)

INF = float('inf')
log = open('ftune.log', 'a')
t0 = time.time()
ex = ThreadPoolExecutor(int(os.environ.get('J', '4')))
# a trial's binary written, or a process started, one at a time: a child
# forked while the binary is open for writing would hold it open
spawn = threading.Lock()
trials = 0

def say(s):
    print('%8.0fs %s' % (time.time() - t0, s), file=log, flush=True)

def export():
    with open('export.!!!', 'w') as f:
        for k in sorted(pats):
            a, l, o = pats[k]
            f.write('mdesc( %s, %s, "%s" );\n' % (k, o, data[a:a + l].decode()))

# data as a binary: two names in turn (all of the last trial's processes have ended)
def binary(fam):
    global trials
    trials += 1
    b = os.path.join(tmp, 'ftune_%s_%d' % (fam, trials & 1))
    with spawn:
        if os.path.exists(b):
            os.remove(b)
        with open(b, 'wb') as f:
            f.write(data)
        os.chmod(b, 0o755)
    return os.path.abspath(b)

def replay(b, fam, dumps):
    with spawn:
        p = subprocess.Popen([b, fam] + dumps, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out, err = p.communicate()
    try:
        return float(out) if p.returncode == 0 else INF
    except ValueError:
        return INF

# the mean of the files' relative changes, in its standard errors
def score(new, old):
    r = [(x - y) / y for x, y in zip(new, old)]
    m = sum(r) / len(r)
    v = sum((x - m) ** 2 for x in r) / max(1, len(r) - 1)
    return m / math.sqrt(v / len(r) + 1e-24)

def tune(fam):
    files = [sorted(glob.glob(os.path.join(d, fam + '*.dump'))) for d in sorted(glob.glob(os.path.join(ddir, '*')))]
    files = [f for f in files if f]
    random.shuffle(files)
    b = binary(fam)
    base = list(ex.map(lambda f: replay(b, fam, f), files))
    ok = [i for i in range(len(files)) if base[i] >= 1.0]  # (a file with no decisions of the family)
    files, base = [files[i] for i in ok], [base[i] for i in ok]
    start = sum(base)
    if not files or not start < INF:
        say('%s: nothing to tune on: left as it is' % fam)
        return 0.0, 0.0
    n = len(files)
    q = max(4, n // 4) if n > 4 else n
    run = lambda b, i, j: list(ex.map(lambda f: replay(b, fam, f), files[i:j]))
    say('%s: %d patterns, %d bits, %d files, %.1f bytes' % (fam, len(fams[fam]), sum(pats[k][1] for k in fams[fam]), n, start))
    for p in range(passes):
        before = sum(base)
        for k, i in random.sample([(k, i) for k in fams[fam] for i in range(pats[k][1])], sum(pats[k][1] for k in fams[fam])):
            a = pats[k][0] + i
            data[a] ^= 1
            b = binary(fam)
            new = run(b, 0, q)
            good = max(new) < INF and any(abs(x - y) > 1e-6 for x, y in zip(new, base)) and (n < 4 or score(new, base[:q]) < 0.3)
            if good:
                new += run(b, q, n)
                good = max(new) < INF and sum(new) < sum(base) - 1.0 and (n < 4 or score(new, base) < -1.5)
            if not good:
                data[a] ^= 1
                continue
            base = new
            say('%s %-26s %s  %.1f' % (fam, k, data[pats[k][0]:pats[k][0] + pats[k][1]].decode(), sum(base)))
            export()
        say('%s: pass %d done, %.1f bytes (%+.4f %%)' % (fam, p, sum(base), 100 * (sum(base) - start) / start))
        if before - sum(base) < max(1.0, minrel * start):
            break
    return start, sum(base)

size = lambda f: sum(os.path.getsize(d) for d in glob.glob(os.path.join(ddir, '*', f + '*.dump')))
export()
tot0 = tot1 = 0.0
for fam in sorted((f for f in fams if not only or f in only), key=size, reverse=True):
    a, b = tune(fam)
    if a:
        tot0, tot1 = tot0 + a, tot1 + b
        print('%-4s %12.1f -> %12.1f  (%+.1f)' % (fam, a, b, b - a), flush=True)
for f in glob.glob(os.path.join(tmp, 'ftune_*_[01]')):
    os.remove(f)
export()
s = 'all: %.1f -> %.1f bytes (%+.1f)' % (tot0, tot1, tot1 - tot0)
say(s)
print(s)
