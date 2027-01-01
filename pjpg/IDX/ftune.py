#!/usr/bin/env python3
"""ftune.py -- opt.pl's hill-climb, a family at a time against its dumps.

usage: ftune.py FAMTUNE DUMPDIR [passes] [family...]

FAMTUNE is the replayer (./mk.sh famtune), DUMPDIR what ./mk.sh dump
wrote (a directory per file, a <family>.dump in each, and a
<family>.c.dump of a split image's chroma state: version 77).  Each family is
tuned in a copy of FAMTUNE of its own, its patterns flipped a bit at a
time, a flip kept when the family codes its dumps smaller (or as small with
the bit now 0, but such ties only with a pattern that gains, as opt.pl
commits only a gain), pattern after pattern in random order, pass after
pass until a pass gains less than 0.01% of the family's size, or a byte
($FTUNE_MINPASS; or `passes` of them).  A family whose dumps code to less
than a byte (no decisions: pcm without I_PCM) is left as it is, not
zeroed; a trial that fails counts as the worst (logged).  The families do not
interact, so J (default 4) are tuned at once, the largest first, each trial a
process per dump directory.  Writes the
winners to export.!!! (mdesc lines, for IDX/import.pl; every pattern of
the level) at each gain, and the progress to ftune.log, both in the
current directory; with FTUNE_FROM=EXPORT it starts from that export's
patterns. FTUNE_SKIP=REGEX leaves the patterns whose names it matches as
they are (pjpg: the mixers' contexts, whose rows the trained start has).
With $FTUNE_LEARN, another such directory, of other images, each trial first
learns the family's counters' start of its dumps (famtune's "--"), which a
flip of a context changes, and codes DUMPDIR's from it; a trial is then one
process, J flips are tried at once, each in a copy, the best of them kept and
the others that gain tried again on it, and the families take turns.  Without
it a flip that changes a table's size loses the counters' start that the rest
have, and so nearly always loses: tune contexts with it, or with FT_PLAIN=1,
where every trial codes from the plain start.
"""
import errno, glob, os, random, re, shutil, subprocess, sys, threading, time, traceback
from concurrent.futures import ThreadPoolExecutor

exe, ddir = sys.argv[1], sys.argv[2]
passes = int(sys.argv[3]) if len(sys.argv) > 3 else 9
only = sys.argv[4:]
minrel = float(os.environ.get('FTUNE_MINPASS', '1e-4'))  # a pass that gains less (of the size; a byte at least) ends a climb
data = bytearray(open(exe, 'rb').read())
pats = {}  # name: (address, length, offset field)
for m in re.finditer(rb'!MAP!(.*?)!(.*?)\x00(.*?)\x00', data, re.S):
    pats[m.group(1).decode()] = (m.start(3), len(m.group(3)), m.group(2).decode())
# $FTUNE_FROM: an export to start from (that of a run cut short, say): its patterns go into the binary first
if os.environ.get('FTUNE_FROM'):
    n = 0
    for m in re.finditer(r'mdesc\(\s*(\S+?)\s*,\s*(\S+?)\s*,\s*"([01]*)"\s*\)', open(os.environ['FTUNE_FROM']).read()):
        k, b = m.group(1), m.group(3).encode()
        if k in pats and len(b) == pats[k][1]:
            data[pats[k][0]:pats[k][0] + len(b)] = b
            n += 1
    with open(exe, 'r+b') as f:
        f.write(bytes(data))
    print('ftune.py: %d patterns from %s' % (n, os.environ['FTUNE_FROM']), file=sys.stderr)
jobs = int(os.environ.get('J', '4'))
fams = {}
for k in pats:
    m = re.match(r'H\d+_([a-z0-9]+)_', k)
    if m and os.environ.get('FTUNE_SKIP') and re.search(os.environ['FTUNE_SKIP'], k):
        continue  # ($FTUNE_SKIP: left as they are)
    if m:
        fams.setdefault(m.group(1), []).append(k)
lock = threading.Lock()
# writes to the binaries and process starts, one at a time: a child forked
# while another thread holds its binary open for writing keeps that
# descriptor until its exec, and running the binary then fails (ETXTBSY);
# Popen returns after the child's exec, so under this lock no child holds one
spawn = threading.Lock()
log = open('ftune.log', 'a')
t0 = time.time()

def say(s):
    with lock:
        print('%8.0fs %s' % (time.time() - t0, s), file=log, flush=True)

def export():
    with lock, open('export.!!!', 'w') as f:
        for k in sorted(pats):
            a, l, o = pats[k]
            f.write('mdesc( %s, %s, "%s" );\n' % (k, o, data[a:a + l].decode()))

# a family's dumps: of each run, its own (<fam>.dump) and, of an image whose
# chroma planes a second state coded (version 77), that state's (<fam>.c.dump)
def fam_dumps(fam, d=ddir):
    return sorted(glob.glob(os.path.join(d, '*', fam + '.dump')) + glob.glob(os.path.join(d, '*', fam + '.c.dump')))

def tune(fam):
    dumps = fam_dumps(fam)
    if not dumps:
        return fam, None, None
    mine = 'ftune_' + fam
    shutil.copy(exe, mine)
    img = bytearray(data)

    def write(a, b):
        with spawn, open(mine, 'r+b') as f:
            f.seek(a)
            f.write(bytes(b))

    def launch(d):
        for t in range(100):
            try:
                with spawn:
                    return subprocess.Popen(['./' + mine, fam, d], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            except OSError as e:
                if e.errno != errno.ETXTBSY or t == 99:
                    raise
                time.sleep(0.05)

    learn = os.environ.get('FTUNE_LEARN')
    args = fam_dumps(fam, learn) + ['--'] + dumps if learn else None

    def measure():
        return many([None])[0] if learn else one()

    # the sizes with each of the flips (pattern's address, bytes), a copy each
    def many(flips):
        ps = []
        for j, x in enumerate(flips):
            n = '%s.%d' % (mine, j)
            with spawn, open(n, 'wb') as f:
                f.write(img if x is None else img[:x[0]] + x[1] + img[x[0] + len(x[1]):])
            os.chmod(n, 0o755)
            with spawn:
                ps.append(subprocess.Popen(['./' + n, fam] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE))
        r = []
        for p in ps:
            out, err = p.communicate()
            try:
                r.append(float(out) if not p.returncode else float('inf'))
            except ValueError:
                r.append(float('inf'))
            if p.returncode:
                say('%s: a trial failed (%s): the worst' % (fam, err.decode().strip()))
        return r

    # pattern after pattern, its bits in random order, J at a time
    def climb(names, s):
        for k in names:
            a, l, o = pats[k]
            was = s
            todo = random.sample(range(l), l)
            while todo:
                now, todo = todo[:jobs], todo[jobs:]
                c = []
                for i in now:
                    b = bytearray(img[a:a + l])
                    b[i] ^= 1
                    c.append((a, bytes(b)))
                v = many(c)
                g = [i for i, x in zip(now, v) if x < s - 1e-6]
                if g:
                    m = min(range(len(v)), key=lambda j: v[j])
                    img[a:a + l] = c[m][1]
                    s = v[m]
                    todo = [i for i in g if i != now[m]] + todo
            if s < was - 1e-6:
                with lock:
                    data[a:a + l] = img[a:a + l]
                say('%s %-26s %s  %.1f' % (fam, k, img[a:a + l].decode(), s))
                export()
        return s

    def one():
        # a process per stream, at once: the cores the small families leave go to the large ones
        ps = [launch(d) for d in dumps]
        tot = 0.0
        for p in ps:
            out, err = p.communicate()
            try:
                if p.returncode:
                    raise ValueError(err.decode().strip())
                tot += float(out)
            except ValueError as e:
                say('%s: a trial failed (%s): the worst' % (fam, e))
                tot = float('inf')
        return tot

    start = best = measure()
    if not start < float('inf') or start < 1.0:
        say('%s: %.1f bytes in its dumps: left as it is' % (fam, start))
        for n in [mine] + glob.glob(mine + '.[0-9]*'):
            os.remove(n)
        return fam, None, None
    say('%s: %d patterns, %d bits, %.1f bytes' % (fam, len(fams[fam]), sum(pats[k][1] for k in fams[fam]), best))
    for p in range(passes):
        before = best
        names = sorted(fams[fam])
        random.shuffle(names)
        if learn:
            best, names = climb(names, best), []
        for k in names:
            a, l, o = pats[k]
            cur = bytearray(img[a:a + l])
            s = best
            changed = True
            while changed:
                changed = False
                for i in random.sample(range(l), l):
                    cur[i] ^= 1
                    write(a, cur)
                    cs = measure()
                    # keep the flip if smaller, or as small and the bit is now 0
                    if cs < s - 1e-6 or (abs(cs - s) <= 1e-6 and not (cur[i] & 1)):
                        if cs < s - 1e-6:
                            changed = True
                        s = cs
                    else:
                        cur[i] ^= 1
                        write(a, cur)
            if s < best - 1e-6:
                img[a:a + l] = cur
                best = s
                with lock:
                    data[a:a + l] = cur
                say('%s %-26s %s  %.1f' % (fam, k, cur.decode(), best))
                export()  # (a run cut short resumes from here: FTUNE_FROM)
            else:
                write(a, img[a:a + l])  # (no gain: its ties go too)
        export()
        say('%s: pass %d done, %.1f bytes (%+.1f)' % (fam, p, best, best - start))
        if best > before - max(1.0, minrel * start):
            break
    for n in [mine] + glob.glob(mine + '.[0-9]*'):
        os.remove(n)
    return fam, start, best

def tune_logged(fam):
    # (a thread's exception would otherwise wait unseen in its future)
    try:
        return tune(fam)
    except Exception:
        say('%s: failed, left where it stood:\n%s' % (fam, traceback.format_exc()))
        return fam, None, None

order = sorted((f for f in fams if not only or f in only),
               key=lambda f: -sum(os.path.getsize(d) for d in fam_dumps(f)))
export()
tot0 = tot1 = 0.0
with ThreadPoolExecutor(max_workers=1 if os.environ.get('FTUNE_LEARN') else jobs) as ex:
    for fam, a, b in ex.map(tune_logged, order):
        if a is not None:
            tot0 += a
            tot1 += b
            print('%-4s %12.1f -> %12.1f  (%+.1f)' % (fam, a, b, b - a), flush=True)
export()
say('all: %.1f -> %.1f bytes (%+.1f)' % (tot0, tot1, tot1 - tot0))
print('all: %.1f -> %.1f bytes (%+.1f)' % (tot0, tot1, tot1 - tot0))
