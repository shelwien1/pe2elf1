#!/usr/bin/env python3
"""stream.py PJPG JPEG...   the input read and the output written while the run goes
(STREAMING.md)

Made-up inputs (random bytes with the JPEG files between, repeats at all kinds
of distances, an SQLite database and an Ogg stream that hold the files) in a
directory of its own:
frames:  each input there and back through c, d, d -t 1 and t, also with -r,
  with bytes before the archive and as single runs (-s)
outputs: OUT a new name, a file with a mode of its own, a symbolic link, a
  file of two names, a pipe, /dev/null, a directory, a name in no directory;
  the first of these as they were after a run that failed
inputs:  IN and RAW through a pipe, a short and a long one, and as standard
  input at its start and further on; IN written to, and cut short, during the
  run: an error and no OUT
fails:   a write that fails half way (RLIMIT_FSIZE) and SIGINT, SIGTERM and
  SIGKILL during the run: an error, OUT as it was (or, where the signal came
  just after, whole), no other file left (but by SIGKILL)
damage:  archives damaged and cut short: an error and no OUT, or the input
memory:  an input of MB (env, default 200) megabytes, and with a tenth of it
  once more: the peak of the memory pjpg takes (RssAnon) in c, c -s, c -y,
  c by a pipe, t and d, when OUT's first bytes are there, how often the input
  is read from the disk; more than env CMAX and DMAX megabytes (default none)
  is a failure

env ONLY=frames,... runs those alone. Exit status 1 if a case failed."""
import os, random, resource, signal, sqlite3, stat, struct, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor

pj, jpegs = os.path.abspath(sys.argv[1]), [open(f, 'rb').read() for f in sys.argv[2:]]
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('FAIL', what, flush=True)


def run(*a, **k):
    r = subprocess.run([pj, *a], stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=600, **k)
    if b'Sanitizer' in r.stderr or b'runtime error' in r.stderr:
        check(False, f'{a}: {r.stderr[-300:]}')
    return r.returncode


def rd(f):
    with open(f, 'rb') as h:
        return h.read()


def wr(f, b):
    with open(f, 'wb') as h:
        h.write(b)
    return f


def sql(b, tmp):
    """a database of the byte strings b"""
    f = os.path.join(tmp, 'x.db')
    with sqlite3.connect(f) as c:
        c.execute('PRAGMA page_size=4096')
        c.execute('CREATE TABLE t(n INTEGER PRIMARY KEY, b BLOB)')
        c.executemany('INSERT INTO t(b) VALUES(?)', [(x,) for x in b])
    c.close()
    x = rd(f)
    os.remove(f)
    return x


def ogg(b):
    """a stream of the packets b, in pages of 16 segments"""
    tab = []
    for i in range(256):
        c = i << 24
        for _ in range(8):
            c = (c << 1 ^ 0x04C11DB7 if c >> 31 else c << 1) & 0xFFFFFFFF
        tab.append(c)
    out, seq = b'', 0
    for x in b:
        lace = [255] * (len(x) // 255) + [len(x) % 255]
        for i in range(0, len(lace), 16):
            l = lace[i:i + 16]
            y, x = x[:sum(l)], x[sum(l):]
            g = 0 if l[-1] < 255 else 0xFFFFFFFFFFFFFFFF
            h = struct.pack('<4sBBQII', b'OggS', 0, i > 0, g, 7, seq)
            c = 0
            for v in h + bytes(4) + bytes([len(l)]) + bytes(l) + y:
                c = (c << 8 & 0xFFFFFFFF) ^ tab[c >> 24 ^ v]
            out += h + struct.pack('<I', c) + bytes([len(l)]) + bytes(l) + y
            seq += 1
    return out


def inputs(tmp):
    r = random.Random(1)
    j = jpegs
    mix = b''.join(r.randbytes(700000 + 50000 * i) + x for i, x in enumerate(j))
    big = r.randbytes(5 << 20)
    yield 'empty', b''
    yield 'byte', b'x'
    yield 'jpeg', j[0]
    yield 'random', r.randbytes(300000)
    yield 'random9', r.randbytes(9 << 20)
    yield 'mix', mix
    yield 'mixdup', mix + mix[100000:900000] + j[0] + mix[:70000]
    yield 'front', big[:65536] + big[:65536]
    # (the frames of both, the second one's inside the first's, and copies)
    db, og = sql([r.randbytes(9000), *j, j[0], r.randbytes(100)], tmp), ogg([b'OpusHead', b'OpusTags' + j[0][:200000], r.randbytes(300)])
    yield 'sql', r.randbytes(5000) + db
    yield 'ogg', r.randbytes(70000) + og
    yield 'oggsql', og + db + r.randbytes(2 << 20) + og[:50000] + db
    # (repeats of short distances, of 2 to 4 MB, 4 MB and more: Dup::copies()'s
    # steps; long ones over themselves)
    for d in (1, 2, 7, 4095, 4096, 65537, 1 << 20, (2 << 20) + 1, 3000001, 4 << 20, (4 << 20) + 1):
        yield f'every{d}', big[:d] * (((9 << 20) + 12345) // d + 1)
    yield 'two', big[:100000] + big[:3] * 50000 + j[0] + big[:100000] + big[5:12] * 30000 + big[:200000]


def frames(tmp):
    def one(x):
        name, data = x
        p = lambda n: os.path.join(tmp, name + '.' + n)
        wr(p('in'), data)
        for opt in ([], ['-s'], ['-t', '1'], ['-r', p('raw')]):
            raw = opt[:1] == ['-r']
            what = f'{name} {" ".join(opt[:1])}'
            check(run('c', *opt, p('in'), p('pj')) == 0, what + ' c')
            for t in ([], ['-t', '1']):
                check(run('d', *t, *(opt if raw else []), p('pj'), p('out')) == 0 and rd(p('out')) == data,
                      what + ' d ' + ' '.join(t))
                os.remove(p('out'))
            if not opt:
                first = rd(p('pj'))
                if jpegs:
                    wr(p('pre'), jpegs[0] + first)
                    check(run('d', p('pre'), p('out')) == 0 and rd(p('out')) == data, what + ' d after a preview')
                    os.remove(p('pre')), os.remove(p('out'))
                check(run('t', p('in')) == 0, what + ' t')
                check(run('c', '-y', p('in'), p('pj')) == 0 and rd(p('pj')) == first, what + ' c -y')
            elif opt == ['-t', '1']:
                check(rd(p('pj')) == first, what + ' another archive')
            elif raw:
                check(run('t', '-r', 'x', p('in')) == 0, what + ' t')
                check(run('c', '-y', '-r', p('raw2'), p('in'), p('pj2')) == 0 and rd(p('pj2')) == rd(p('pj')) and
                      rd(p('raw2')) == rd(p('raw')), what + ' c -y')
                os.remove(p('raw2')), os.remove(p('pj2'))
        with open(p('in'), 'rb') as h:
            check(run('c', '-', p('pj'), stdin=h) == 0 and rd(p('pj')) == first, name + ' c from standard input')

    with ThreadPoolExecutor(2) as ex:
        list(ex.map(one, inputs(tmp)))
    check(all(f.rsplit('.', 1)[1] in ('in', 'pj', 'raw') for f in os.listdir(tmp)), f'files left: {os.listdir(tmp)}')


def outputs(tmp):
    p = lambda n: os.path.join(tmp, n)
    data = random.Random(2).randbytes(9 << 20) + jpegs[0]
    wr(p('in'), data)
    check(run('c', p('in'), p('pj')) == 0, 'outputs c')
    arc = rd(p('pj'))
    for mode, src, want in (('c', p('in'), arc), ('d', p('pj'), data)):
        d = p(mode)
        os.mkdir(d)
        q = lambda n: os.path.join(d, n)
        check(run(mode, src, q('new')) == 0 and rd(q('new')) == want, mode + ' new')
        um = os.umask(0)
        os.umask(um)
        check(stat.S_IMODE(os.stat(q('new')).st_mode) == 0o666 & ~um, mode + " a new file's mode")
        wr(q('old'), b'old'), os.chmod(q('old'), 0o640)
        check(run(mode, src, q('old')) == 0 and rd(q('old')) == want, mode + ' old')
        check(stat.S_IMODE(os.stat(q('old')).st_mode) == 0o640, mode + " an old file's mode")
        wr(q('tgt'), b'old'), os.symlink('tgt', q('sym'))
        check(run(mode, src, q('sym')) == 0 and rd(q('tgt')) == want and os.path.islink(q('sym')), mode + ' a link')
        wr(q('h1'), b'old'), os.link(q('h1'), q('h2'))
        check(run(mode, src, q('h1')) == 0 and rd(q('h2')) == want, mode + ' two names')
        os.mkfifo(q('fifo'))
        got = []
        t = threading.Thread(target=lambda: got.append(rd(q('fifo'))))
        t.start()
        check(run(mode, src, q('fifo')) == 0, mode + ' a pipe')
        t.join()
        check(got == [want], mode + " a pipe's bytes")
        check(run(mode, src, '/dev/null') == 0, mode + ' /dev/null')
        if mode == 'd':
            x = bytearray(arc)
            x[len(x) * 2 // 3] ^= 4
            wr(p('bad'), x)
            for n in ('old', 'sym', 'h1'):
                check(run(mode, p('bad'), q(n)) == 1 and rd(q(n)) == want, f'{mode} failed: {n} as it was')
        os.mkdir(q('dir'))
        check(run(mode, src, q('dir')) == 2, mode + ' a directory')
        check(run(mode, src, q('none/x')) == 2, mode + ' in no directory')
        left = {'new', 'old', 'tgt', 'sym', 'h1', 'h2', 'fifo', 'dir'}
        check(set(os.listdir(d)) == left, f'{mode} files left: {set(os.listdir(d)) - left}')


def ins(tmp):
    p = lambda n: os.path.join(tmp, n)
    r = random.Random(6)
    for name, data in (('short', r.randbytes(200000) + jpegs[0]), ('long', b''.join(r.randbytes(9 << 20) + x for x in (jpegs * 4)[:4]))):
        d = p(name)
        os.mkdir(d)
        q = lambda n: os.path.join(d, n)
        wr(p('in'), data), wr(p('in7'), b'before ' + data)
        check(run('c', p('in'), p('pj')) == 0 and run('c', '-r', p('raw'), p('in'), p('pjr')) == 0, name + ' c')
        arc, arcr, raw = rd(p('pj')), rd(p('pjr')), rd(p('raw'))
        check(run('c', '-', q('a'), input=data) == 0 and rd(q('a')) == arc, name + ' c, a pipe')
        check(run('t', '-', input=data) == 0, name + ' t, a pipe')
        check(run('d', '-', q('b'), input=arc) == 0 and rd(q('b')) == data, name + ' d, a pipe')
        check(run('d', '-r', '-', p('pjr'), q('b'), input=raw) == 0 and rd(q('b')) == data, name + ' d, RAW a pipe')
        for at in (0, 7):
            with open(p('in7' if at else 'in'), 'rb') as h:
                os.lseek(h.fileno(), at, 0)
                check(run('c', '-', q('c'), stdin=h) == 0 and rd(q('c')) == arc, f'{name} c, standard input from {at} on')
        check(set(os.listdir(d)) == {'a', 'b', 'c'}, f'{name}: files left: {os.listdir(d)}')
    # (enough work to be written to while it goes on)
    data = b''.join(r.randbytes(2 << 20) + x for x in (jpegs * 40)[:40])
    d = p('ch')
    os.mkdir(d)
    for what in ('written to', 'longer', 'cut'):
        for opt in ([], ['-s']):
            wr(p('in'), data)
            q = subprocess.Popen([pj, 'c', *opt, p('in'), os.path.join(d, 'x')], stderr=subprocess.PIPE)
            time.sleep(0.4)
            with open(p('in'), 'r+b') as h:
                if what == 'cut':
                    h.truncate(1 << 20)
                else:
                    h.seek(5000 if what == 'written to' else len(data)), h.write(b'another')
            e = q.communicate()[1]
            check(q.returncode in (1, 2) and not os.listdir(d), f'an input {what} {opt}: {q.returncode} {os.listdir(d)} {e}')


def fails(tmp):
    p = lambda n: os.path.join(tmp, n)
    r = random.Random(3)
    data = b''.join(r.randbytes(6 << 20) + x for x in (jpegs * 40)[:40])
    data += data[:20 << 20]
    wr(p('in'), data)
    tc = time.time()
    check(run('c', p('in'), p('pj')) == 0, 'fails c')
    td = time.time()
    check(run('d', p('pj'), p('x')) == 0, 'fails d')
    tc, td = td - tc, time.time() - td
    check(rd(p('x')) == data, 'fails d: output')
    os.remove(p('x'))
    for mode, src, want in (('c', p('in'), rd(p('pj'))), ('d', p('pj'), data)):
        d = p('f' + mode)
        os.mkdir(d)
        out = wr(os.path.join(d, 'out'), b'as it was')
        for lim in (0, 1000, 70000, 5 << 20, 100 << 20, 200 << 20):
            rc = run(mode, src, out, preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_FSIZE, (lim, lim)))
            check(rc == 2 and rd(out) == b'as it was' and os.listdir(d) == ['out'], f'{mode} a limit of {lim}: {rc} {os.listdir(d)}')
        for sg in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP, signal.SIGKILL):
            for f in (0.02, 0.2, 0.5, 0.8):
                q = subprocess.Popen([pj, mode, src, out], stderr=subprocess.DEVNULL)
                time.sleep((tc if mode == 'c' else td) * f)
                q.send_signal(sg)
                rc = q.wait()
                check(rc == -sg or rc == 0, f'{mode} {sg!r}: {rc}')
                l, o = os.listdir(d), rd(out)
                check((o == b'as it was' and rc or o == want) and (l == ['out'] or sg == signal.SIGKILL), f'{mode} {sg!r} at {f}: {l}')
                wr(out, b'as it was')
                for x in l:
                    if x != 'out':
                        os.remove(os.path.join(d, x))


def damage(tmp):
    r = random.Random(4)
    p = lambda n: os.path.join(tmp, n)
    a = r.randbytes(150000)
    small = {
        'segs': a + jpegs[0] + r.randbytes(8 << 20),
        'dup': a + jpegs[0] + a + a[:9] * 9000 + jpegs[0][:50000],
        'dupsegs': r.randbytes(9 << 20) + jpegs[0] + a + a + jpegs[0],
        'stored': r.randbytes(200000),
    }

    def one(x):
        name, data = x
        rr = random.Random(name)
        q = lambda n: p(name + '.' + n)
        wr(q('in'), data)
        check(run('c', q('in'), q('pj')) == 0, name + ' c')
        arc = rd(q('pj'))
        n = 0
        for i in range(int(os.environ.get('N', '120'))):
            b = bytearray(arc)
            if i % 8 == 7:
                b = b[:rr.randrange(len(b))]
            else:
                # (two of the first four bytes: an archive inside a frame found, arc_find())
                for _ in range(1 + i % 3):
                    b[rr.randrange(4 if i % 3 else 0, min(len(b), 120) if i % 4 else len(b))] ^= 1 << rr.randrange(8)
            wr(q('bad'), b)
            rc = run('d', q('bad'), q('out'))
            there = os.path.exists(q('out'))
            check((rc in (1, 2) and not there) or (rc == 0 and rd(q('out')) == data) or b == arc, f'{name} damage {i}: {rc} {there}')
            n += rc == 0
            if there:
                os.remove(q('out'))
        return n

    with ThreadPoolExecutor(4) as ex:
        print('damage: not noticed, the output right:', list(ex.map(one, small.items())))
    check(all(f.rsplit('.', 1)[1] in ('in', 'pj', 'bad') for f in os.listdir(tmp)), f'files left: {os.listdir(tmp)}')


def memory(tmp):
    p = lambda n: os.path.join(tmp, n)
    r, n = random.Random(5), int(os.environ.get('MB', '200'))
    with open(p('in'), 'wb') as f:
        i = 0
        while f.tell() < n << 20:
            f.write(r.randbytes(24 << 20)), f.write(jpegs[i % len(jpegs)] if i < len(jpegs) else b'')
            i += 1

    def one(what, src, cmd, lim, inp=None):
        """a run on the file src, not in the page cache: its bytes are read from the disk (but on a tmpfs)"""
        size, d = os.path.getsize(p(src)), p('o')
        with open(p(src), 'rb') as f:
            os.fsync(f.fileno()), os.posix_fadvise(f.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)
        os.makedirs(d, exist_ok=True)
        for e in os.scandir(d):
            os.remove(e.path)
        t0 = time.time()
        # (a pipe's input by cat, its own reads not counted)
        c = subprocess.Popen(['cat', p(src)], stdout=subprocess.PIPE) if inp else None
        q = subprocess.Popen([pj, *cmd], stdin=c and c.stdout, stderr=subprocess.DEVNULL)
        if c:
            c.stdout.close()
        peak, read, first = 0, 0, None
        while q.poll() is None:
            try:
                with open(f'/proc/{q.pid}/status') as f:
                    peak = max([peak] + [int(l.split()[1]) for l in f if l.startswith('RssAnon')])
                with open(f'/proc/{q.pid}/io') as f:
                    read = max([read] + [int(l.split()[1]) for l in f if l.startswith('read_bytes')])
                if first is None and any(e.stat().st_size > 4096 for e in os.scandir(d)):
                    first = time.time() - t0
            except OSError:
                pass
            time.sleep(.01)
        t = time.time() - t0
        if c:
            c.wait()
        print(f'memory: {what} {size >> 20} MB: {peak >> 10} MB at most, {t:.1f} s'
              + (f', the first bytes written at {first:.1f} s' if first is not None else '')
              + (f', {read / size:.1f} times its bytes read from the disk' if read else ''), flush=True)
        check(q.returncode == 0, what + ' memory')
        check(peak >> 10 <= int(os.environ.get(lim, '1000000')), f'{what}: {peak >> 10} MB')

    one('c', 'in', ['c', p('in'), p('o/pj')], 'CMAX')
    os.replace(p('o/pj'), p('pj'))
    one('d', 'pj', ['d', p('pj'), p('o/out')], 'DMAX')
    check(subprocess.run(['cmp', p('in'), p('o/out')]).returncode == 0, 'memory: the output differs')
    one('c -s', 'in', ['c', '-s', p('in'), p('o/pj')], 'CMAX')
    one('c -y', 'in', ['c', '-y', p('in'), p('o/pj')], 'CMAX')
    check(subprocess.run(['cmp', p('pj'), p('o/pj')]).returncode == 0, 'memory: -y another archive')
    one('t', 'in', ['t', p('in')], 'CMAX')
    one('c - (a pipe)', 'in', ['c', '-', p('o/pj')], 'CMAX', True)
    check(subprocess.run(['cmp', p('pj'), p('o/pj')]).returncode == 0, 'memory: by a pipe another archive')
    # a tenth of it once more at its end: a copy
    with open(p('in'), 'r+b') as f:
        k = os.path.getsize(p('in'))
        for a in range(0, k // 10, 1 << 24):
            f.seek(a)
            b = f.read(min(1 << 24, k // 10 - a))
            f.seek(k + a), f.write(b)
    one('c, a tenth twice,', 'in', ['c', p('in'), p('o/pj')], 'CMAX')
    os.replace(p('o/pj'), p('pj'))
    one('d of that', 'pj', ['d', p('pj'), p('o/out')], 'DMAX')
    check(subprocess.run(['cmp', p('in'), p('o/out')]).returncode == 0, 'memory: the output with a copy differs')


parts = {'frames': frames, 'outputs': outputs, 'inputs': ins, 'fails': fails, 'damage': damage, 'memory': memory}
only = os.environ.get('ONLY', ','.join(parts)).split(',')
for name, f in parts.items():
    if name in only:
        with tempfile.TemporaryDirectory() as t:
            t0 = time.time()
            f(t)
            print(f'{name}: {time.time() - t0:.1f} s', flush=True)
print('failed:' if bad else 'ok', *bad[:20], sep='\n  ' if bad else '')
sys.exit(bool(bad))
