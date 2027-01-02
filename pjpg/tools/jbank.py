#!/usr/bin/env python3
"""jbank.py STAGE DIR TABLE: learns a part of jbankt.inc (PLAN.md section 16,
version 156) from the dumps in DIR of a program built with -DPJPG_JBD
(jbank.inc) and rewrites TABLE with it. ./mk.sh jbank runs the stages, each on
the dumps of a program built with the table as the one before left it:

  bank    *.b  the 96 classes' weights, gains and expected errors (jb_t)
  fits    *.f  the fits' start (jb_fc)
  models  *.v, *.n  the values' scales (jb_w) and the 7x7 count's distribution
               (jb_cw)
  logits  *.z  the values' logits (jb_z, jb_zq, jb_zs)

HELD=1: the last two leave every 8th photograph out (files of a photograph
share a name up to the first _) and print its bits. Needs numpy, and torch for
those two. THREADS: how many (4)."""
import glob, os, re, struct, sys
import numpy as np

NC, NX, QW = 96, 32, 10          # classes, pixels, the weights' fraction bits
KAP = 2000.                      # the blocks that all classes' moments count for in each
RIDGE = {0: 1e-2, 1: 1e-3}       # on a coefficient's diagonal, luma and chroma, of 16 as the pixels' noise


# ---- the table

def i16(a):
    if not np.isfinite(a).all():
        sys.exit('jbank.py: too few images: a place or a class without values; the table is as it was')
    a = np.rint(a)
    if np.abs(a).max() > 32767:
        print('jbank.py: %d values past 16 bits, at most %g: clipped' % ((np.abs(a) > 32767).sum(), np.abs(a).max()))
    return np.clip(a, -32767, 32767).astype(np.int64)


def zrow(t):  # the first of a place's rows in jb_z; what its decision 0 has
    return (10 * t, 4) if t < 49 else (490 + 22 * (t - 49), 16)


def read_table(name):
    t = {}
    for m in re.finditer(r'(\w+)((?:\[\w+\])+) = \{([^}]*)\}', open(name).read()):
        t[m[1]] = np.array([int(v) for v in re.findall(r'-?\d+', m[3])], np.int64)
    t['jb_t'] = t['jb_t'].reshape(2, NC, -1)
    return t


def write_table(name, t):
    def arr(a):
        o, l = [], ' '
        for v in np.asarray(a).ravel().tolist():
            s = '%d,' % v
            if len(l) + len(s) > 150:
                o.append(l)
                l = ' '
            l += s
        return '\n'.join(o + [l]) + '\n'
    row, p = [], 0
    for k in range(63):
        row.append(p)
        p += 64 - (k + 1 & ~7)
    band = [0 if u + v < 4 else min((u + v) // 2 - 1, 4) for v in range(8) for u in range(8)]
    o = "// jbankt.inc -- the bank's tables (jbank.inc), written by tools/jbank.py; not to\n// be edited: the archives depend on them\n"
    o += 'enum { JB_V = %d, JB_T = %d, JB_NC = %d };\n' % (p, t['jb_t'].shape[2], NC)
    o += "// a coefficient's band, by natural index (JbAround)\nstatic const u8 jb_band[64] = {\n" + arr(band) + '};\n'
    o += "// where the gains of a place start in a class's\nstatic const u16 jb_row[63] = {\n" + arr(row) + '};\n'
    o += "// the values' scales (JBank::lscale(), escale()), by kind and place, 1/4096\nalignas(32) static const i16 jb_w[2][64][48] = {\n" + arr(t['jb_w']) + '};\n'
    o += "// the values' logits (jlgt_up(), jlgt_sign()), by kind, 1/4096: of a place's\n// decision 0 by quarters of the values by scale (x[2]), an edge's and a DC's\n// by quarters of the count (x[8]) too; 1 by scale; 2; 3; and of the sign\nalignas(32) static const i16 jb_z[2][820][64] = {\n" + arr(t.get('jb_z', 0)) + '};\n'
    o += '// the quarters of x[2], of x[8]\nstatic const i16 jb_zq[2][64][6] = {\n' + arr(t.get('jb_zq', 0)) + '};\n'
    o += 'alignas(32) static const i16 jb_zs[2][64][32] = {\n' + arr(t.get('jb_zs', 0)) + '};\n'
    o += "// the 7x7 count's distribution (JBank::count()): centre, scale, 1/4096\nalignas(32) static const i16 jb_cw[2][2][64] = {\n" + arr(t['jb_cw']) + '};\n'
    o += "// the fits' start (JModel::fits_start()): of each its inputs, 0 none, its\n// weights, 1/65536, and its inputs' mean products, 1/16, the lower half by rows\n"
    o += 'static const i32 jb_fc[%d] = {\n' % len(t['jb_fc']) + arr(t['jb_fc']) + '};\n'
    o += "// the classes': the pixels' weights (1/1024; the two of each pair of pixels\n// together, by place), the gains of each place known from column (t + 1) & ~7\n"
    o += "// on, the log2 of the errors expected of each given those before it, and alone\n// (1/256)\nalignas(32) static const i16 jb_t[2][JB_NC][JB_T] = {\n" + arr(t['jb_t']) + '};\n'
    open(name, 'w').write(o)
    print('%s: %d bytes' % (name, len(o)))


# ---- the bank: of each class the moments of the pixels and the coefficients
# by place, each block by 1 / its gradients' energy, with the mean of all
# classes' as KAP blocks more. The Cholesky factor of their sum is the joint
# model: its rows from the pixels' on are the coefficients' weights, gains and
# expected errors

def bank(files):
    m = np.zeros((2, NC, NX + 64, NX + 64))
    n = np.zeros((2, NC))
    for f in files:
        a = np.fromfile(f, np.int16).reshape(-1, 104)
        e4 = a[:, 5].astype(np.uint16).astype(np.int64) + (a[:, 6].astype(np.int64) << 16)
        key = a[:, 0].astype(int) * NC + a[:, 4]
        o = np.argsort(key, kind='stable')
        z = a[:, 8:].astype(np.float32) * np.sqrt(16. / e4).astype(np.float32)[:, None]
        z, c, p = z[o], np.bincount(key, minlength=2 * NC), 0
        for k in np.nonzero(c)[0]:
            b = z[p:p + c[k]]
            m[k // NC, k % NC] += b.T @ b
            n[k // NC, k % NC] += c[k]
            p += c[k]
    t = []
    for ch in (0, 1):
        g = m[ch].sum(0) / n[ch].sum()
        r = np.diag(np.r_[np.full(NX, np.diag(g)[:NX].mean() * 1e-3), np.full(64, RIDGE[ch])])
        l = np.linalg.cholesky(m[ch] + KAP * g + (n[ch] + KAP)[:, None, None] * r)
        s = l[:, NX:, NX:]
        d = np.einsum('cii->ci', s)
        w = np.stack([np.linalg.solve(l[c, :NX, :NX].T, l[c, NX:, :NX].T) for c in range(NC)])  # [class][pixel][place]
        v = np.tril(s / d[:, None, :], -1)                                                       # [class][place][known place]
        e = d / np.sqrt(n[ch] + KAP)[:, None] * .8  # (the mean error, of a normal's deviation)
        al = np.sqrt((((v + np.eye(64)) * e[:, None, :]) ** 2).sum(2))
        vt = i16(v.transpose(0, 2, 1) * 2 ** QW)
        t.append(np.concatenate([i16(np.stack([w[:, 0::2], w[:, 1::2]], 3) * 2 ** QW).reshape(NC, -1)] + [vt[:, k, k + 1 & ~7:] for k in range(63)]
                                + [i16(256 * np.log2(e)), i16(256 * np.log2(al))], 1))
        print('bank %d: %d blocks, %d the least of a class, weights to %.2f, gains to %.2f' % (ch, n[ch].sum(), n[ch].min(), np.abs(w).max(), np.abs(v).max()))
    return {'jb_t': np.stack(t)}


# ---- the fits' start: a fit's weights and its inputs' mean products over the
# images, each image's sums by 1 / the variance those weights leave of it

def fits(files):
    r = {}
    for f in files:
        b, o = open(f, 'rb').read(), 0
        while o < len(b):
            t, n, ns, _ = struct.unpack_from('4i', b, o)
            k = (n + 1) ** 2
            if ns >= 16:
                r.setdefault(t, []).append((n, ns, np.frombuffer(b, np.float64, k, o + 16).reshape(n + 1, n + 1).copy()))
            o += 16 + k * 8
    c = []
    for t in range(132):  # (ls, els, dls)
        if t not in r:
            c.append(0)
            continue
        n, w = r[t][0][0], None
        for _ in range(3):
            a, b, ns, ls = np.zeros((n, n)), np.zeros(n), 0, []
            for _, k, m in r[t]:
                ai, bi, yy = m[:n, :n], m[:n, n], m[n, n]
                wi = np.linalg.solve(ai + np.eye(n) * (np.trace(ai) / n * 1e-3 + 1), bi) if w is None else w
                s2 = max((yy - 2 * wi @ bi + wi @ ai @ wi) / k, 1.)
                a += ai / s2
                b += bi / s2
                ns += k
                ls.append(np.log(s2))
            w = np.linalg.solve(a + np.eye(n) * (np.trace(a) / n * 1e-4), b)
        q = np.rint(a / ns * np.exp(np.mean(ls)) * 16).astype(np.int64)
        c += [n] + np.rint(w * 65536).astype(np.int64).tolist()
        for i in range(n):
            c += q[i, :i + 1].tolist()
    c = np.array(c)
    assert np.abs(c).max() < 2 ** 31
    print('fits: %d of 132, without a target: %s' % (len(r), [t for t in range(132) if t not in r]))
    return {'jb_fc': c}


# ---- the models: linear in the logarithms that jbank.inc dumps, by the code
# length of what was coded, L-BFGS on standardized inputs with small ridges

CAP = 400000  # (samples of a place)


def photo(f):
    return os.path.basename(f).split('_')[0]


def left_out(files):
    return set(sorted({photo(f) for f in files})[::8]) if os.environ.get('HELD') == '1' else set()


def learn(x, w0, loss, l1, l2, it, odd=False):  # (odd: no constant x[0], and no means)
    m, sd = x.mean(0), x.std(0)
    sd[sd < 2e-3] = 1e9  # (an input that does not vary)
    if odd:
        m[:] = 0
    else:
        m[0], sd[0] = 0, 1
    z = (x - m) / sd
    w = w0(m, sd).requires_grad_(True)
    o = torch.optim.LBFGS([w], max_iter=it, history_size=12, line_search_fn='strong_wolfe')

    def step():
        o.zero_grad()
        v = loss(z @ w) + l1 * (w[1:] ** 2).sum() + l2 * ((w / sd[:, None])[1:] ** 2).sum()
        v.backward()
        return v
    o.step(step)
    r = w.detach() / sd[:, None]
    if not odd:
        r[0] -= (w.detach()[1:] * m[1:, None] / sd[1:, None]).sum(0) / x[0, 0]
    return r.double().numpy().T


def cells(files, out, ch, n):  # the kind's records by place, of the images learnt from and of those left out
    a = {k: [[] for _ in range(64)] for k in (False, True)}
    for f in files:
        d = np.fromfile(f, np.int16).reshape(-1, 4 + n)
        d = d[d[:, 0] == ch]
        d = d[np.argsort(d[:, 1], kind='stable')]
        for t, e in enumerate(np.split(d, np.cumsum(np.bincount(d[:, 1], minlength=64))[:-1])):
            if len(e):
                a[photo(f) in out][t].append(e.copy())
    return a


def sample(l):
    d = np.concatenate(l)
    if len(d) > CAP:
        d = d[np.random.RandomState(1).permutation(len(d))[:CAP]]
    return d


def models(files):
    out = left_out(files)

    def value_bits(c, mu, s):  # of a Laplace distribution about mu of mean error 2^s, rounded
        b, u = torch.exp2(s.clamp(-6, 10)), (c - mu).abs()
        p = torch.where(u < .5, 1 - .5 * torch.exp((u - .5).clamp(max=0) / b) - .5 * torch.exp(-(u + .5) / b),
                        .5 * (torch.exp(-(u - .5).clamp(min=0) / b) - torch.exp(-(u + .5) / b)))
        return -torch.log2(p.clamp(min=1e-9))

    def count_bits(y, h):  # of a logistic one, of centre h[0], scale 2^h[1]
        k, m = torch.exp2(-h[:, 1].clamp(-8, 8)), 49 * torch.sigmoid(h[:, 0])
        below = lambda t: torch.sigmoid((t - m) * k)
        p = torch.where(y > 48.5, torch.ones_like(m), below(y + .5)) - torch.where(y < .5, torch.zeros_like(m), below(y - .5))
        return -torch.log2((p * .998 + .00004).clamp(min=1e-7))

    jw = np.zeros((2, 64, 48), np.int64)
    for ch in (0, 1):
        a = cells(files, out, ch, 48)
        total = np.zeros(3)
        for t in range(64):
            def data(l):
                d = torch.from_numpy(sample(l)).float()
                return d[:, 4:] / 256, d[:, 3], d[:, 2] / 8
            if sum(map(len, a[False][t])) < 2:  # (too few: the error that the blocks so far had)
                jw[ch, t, :2] = -5 * 4096, 4096
                continue
            x, c, mu = data(a[False][t])

            def start(m, sd):  # (at the error that the blocks so far had, x[1], in 1/32)
                w = torch.zeros(48, 1)
                w[0], w[1] = m[1] - 5, sd[1]
                return w
            jw[ch, t] = i16(learn(x, start, lambda h: value_bits(c, mu, h[:, 0]).mean(), 1e-5 + 10 / len(x), 1e-4, 40)[0] * 4096)
            if a[True][t]:
                x, c, mu = data(a[True][t])
                s = torch.from_numpy(np.floor((x.double().numpy() * 256 @ jw[ch, t]) / 4096) / 256).float()
                total += sum(map(len, a[True][t])) * np.array([float(value_bits(c, mu, v).mean()) for v in (x[:, 1] - 5, x[:, 2], s)])
        if out:
            print('scales %d: held out %.0f bits by the tracked errors, %.0f by the bank\'s, %.0f by the model' % (ch, *total))

    jc = []
    for ch in (0, 1):
        a, rs = {False: [], True: []}, np.random.RandomState(1)
        for f in files:
            d = np.fromfile(f[:-1] + 'n', np.int16).reshape(-1, 66)
            d = d[d[:, 0] == ch]
            k = photo(f) in out
            a[k].append(d if k else d[rs.rand(len(d)) < .35])
        d = torch.from_numpy(np.concatenate(a[False])).float()
        y = d[:, 1]

        def start(m, sd):
            w = torch.zeros(64, 2)
            w[0, 0], w[0, 1] = torch.logit((y.mean() + .5) / 50), 1.
            return w
        jc.append(i16(learn(d[:, 2:] / 256, start, lambda h: count_bits(y, h).mean(), 1e-5, 0, 120) * 4096))
        if out:
            w = torch.from_numpy(jc[-1].T / 4096).float()
            b = [float(count_bits(e[:, 1], e[:, 2:] / 256 @ w).mean()) for e in map(lambda v: torch.from_numpy(v).float(), a[True])]
            print('count %d: held out %.4f bits a block, the mean of the images\'' % (ch, np.mean(b)))
    print('models: weights to %.2f, the count\'s %.2f' % (np.abs(jw).max() / 4096, np.abs(np.stack(jc)).max() / 4096))
    return {'jb_w': jw, 'jb_cw': np.stack(jc)}


# of decision k the logarithm of the odds: 0 that the value is not 0, 1 to 3
# that its magnitude is 2^k or more, given half that or more, 4 that it is
# negative

def logits(files):
    out, jz, js = left_out(files), np.zeros((2, 820, 64), np.int64), np.zeros((2, 64, 32), np.int64)
    jq = np.zeros((2, 64, 6), np.int64)
    bits = lambda h, y: torch.nn.functional.binary_cross_entropy_with_logits(h, y) / np.log(2)
    for ch in (0, 1):
        a, total = cells(files, out, ch, 64), np.zeros((5, 2))
        for t in range(64):
            for k in range(5):
                n = 32 if k == 4 else 64

                def data(l):
                    d = sample([e[e[:, 2] == k] for e in l])
                    v = d[:, 3].astype(int)
                    y = v < 0 if k == 4 else np.abs(v) >= 1 << k
                    return torch.from_numpy(d[:, 4:4 + n]).float() / 256, torch.from_numpy(y.astype(np.float32))

                def rows(k):
                    r, n = zrow(t)
                    return slice(r, r + n) if not k else slice(r + n, r + n + 4) if k == 1 else slice(r + n + k + 2, r + n + k + 3)

                def quarter(x, k):
                    v = (x[:, [2, 8]].numpy() * 256).round()
                    i = (v[:, :1] > jq[ch, t, :3]).sum(1)
                    return torch.from_numpy(i * 4 + (v[:, 1:] > jq[ch, t, 3:]).sum(1) if not k and t >= 49 else i)
                first = slice(0, 8) if k == 4 else slice(45, 46)  # (the forms alone, to start from and for too few)

                def start(m, sd):
                    w = torch.zeros(n, 1)
                    w[first, 0] = sd[first].clamp(max=1e3) / (8 if k == 4 else 1)
                    return w
                if sum(int((e[:, 2] == k).sum()) for e in a[False][t]) < 1000:
                    (js[ch, t] if k == 4 else jz[ch, rows(k)])[..., first] = 4096 / (8 if k == 4 else 1)
                    continue
                x, y = data(a[False][t])
                w = learn(x, start, lambda h: bits(h[:, 0], y), 1e-5 + 10 / len(x), 1e-4, 60, k == 4)[0]
                if k == 4:
                    js[ch, t] = w = i16(w * 4096)
                else:
                    jz[ch, rows(k)] = i16(w * 4096)
                    if not k:
                        jq[ch, t] = np.quantile(x[:, [2, 8]].numpy() * 256, [.25, .5, .75], axis=0).T.ravel().astype(int)
                    if k < 2:  # (a quarter's: what it adds to the whole's)
                        c, o = quarter(x, k), x @ torch.from_numpy(w).float()
                        for i in range(rows(k).stop - rows(k).start):
                            m = c == i
                            if m.sum() >= 1000:
                                d = learn(x[m], lambda *_: torch.zeros(n, 1), lambda h: bits(h[:, 0] + o[m], y[m]), 1e-5 + 10 / int(m.sum()), 1e-4, 60)[0]
                                jz[ch, rows(k).start + i] = i16((w + d) * 4096)
                c = sum(int((e[:, 2] == k).sum()) for e in a[True][t]) if a[True][t] else 0
                if c:
                    x, y = data(a[True][t])
                    w = w[None] if k == 4 else jz[ch, rows(k)][quarter(x, k).numpy() if k < 2 else 0].reshape(-1, 64)
                    s = torch.from_numpy(np.floor((x.double().numpy() * 256 * w).sum(1) / 4096) / 256).float()
                    total[k] += c * np.array([float(bits(x[:, first].mean(1), y)), float(bits(s, y))])
        if out:
            for k in range(5):
                print('logits %d, %d: held out %.0f bits by the closed form, %.0f by the model' % (ch, k, *total[k]))
    print('logits: weights to %.2f, the signs\' %.2f' % (np.abs(jz).max() / 4096, np.abs(js).max() / 4096))
    return {'jb_z': jz, 'jb_zq': jq, 'jb_zs': js}


STAGES = {'bank': ('b', bank), 'fits': ('f', fits), 'models': ('v', models), 'logits': ('z', logits)}


def main():
    if len(sys.argv) != 4 or sys.argv[1] not in STAGES:
        sys.exit(__doc__)
    stage, d, name = sys.argv[1:]
    files = sorted(glob.glob(os.path.join(glob.escape(d), '*.' + STAGES[stage][0])))
    if not files:
        sys.exit('jbank.py: no dumps of the stage in ' + d)
    t = read_table(name)
    if stage in ('models', 'logits'):
        global torch
        import torch
        torch.set_num_threads(int(os.environ.get('THREADS', '4')))
    t.update(STAGES[stage][1](files))
    write_table(name, t)


main()
