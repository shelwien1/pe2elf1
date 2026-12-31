#!/usr/bin/env python3
# prior.py OUT DUMP...: pjpg's trained start (prior.inc) from the dumps of a
# trainer's build (./mk.sh prior [+]ROUNDS FILE...: built with -DPJ_PRIOR_DUMP,
# each training image compressed with PJ_PRIOR_DUMP=its dump; a round's
# models start from the round before's table, the first's from the plain
# start, -DPJ_PRIOR_PLAIN): the count families', the main set's value
# families' and the fits' weights.
#
# A dump's lines, as each model ended (fam.inc's tc_prior_dump(), jfam.inc's
# and jmodel.inc's Quit()):
#   v FAM MIXER SLOT ROWS W...   a value family's mixer (0-3, 4 the final
#                                one): the mean of a slot's rows that moved
#                                from their start
#   r FAM MIXER ROW 1 W...       a row of it that moved: its weights
#   g FAM M0 M1 M2               its mixers' contexts (16 rows each; the
#                                fourth mixer's 16, the final one's M0)
#   s FAM MIXER NODE ROWS W...   a count family's mixer (0-2; 3 the final
#                                one, keyed by its row, node * 5 + hs)
#   q FAM MIXER ROW 1 W...       a row of mixers 0-2 that moved: its weights
#   h FAM KM KW KS               its mixers' contexts (ND rows each)
#   f SET FIT N W...             a fit's weights (ls, els, dls), Q16
#   i FAM S0 S1 P...             a value family's APMs: a0's and a1's
#                                contexts (16 rows each; the third's 32 x
#                                16), and a row's 33 points at the plain start
#   a FAM APM ROW P...           a row of an APM (0-2) that moved: its points
# The start of each is the mean over the dumps' lines (rounded down; a fit's
# to the nearest, halves to even, and an APM row's to the nearest, halves
# up); a slot or node no image moved has the plain start, as has an APM row
# (version 92: the main set's value families' APMs). The count families and the main set's value families
# (PJ_VMAIN, PJ_VLL) each row its own (a row no image moved, its node's or slot's);
# the other set's (PJ_VALT: finely quantized planes, a sequence's frames)
# none, its plain start (its slots' means lost more than they gained, PLAN.md
# section 16). The families and their nodes from famvars.inc.
#
# From version 78 a main-set value family's mixers m0, m1 and m2 (and the
# final mixer, by m0's context) whose first field (IDX/l3v/FAM.idx) is tm
# hold two halves of rows: tm 0, and tm 1, a plane that takes a kept part's
# blocks as context (a frame after another, an image after its smaller
# copy), which none of the photographs has: their rows of tm 1 that no image
# moved start as their counterparts of tm 0.
# prior.py --kept OUT DUMP... (./mk.sh kprior ROUNDS FILE...: files that take
# kept images) rewrites those rows alone in OUT, each that moved to its mean
# (the rest of OUT as it is); with no dumps, it gives a table of a family
# without its halves (a mixer's contexts before tm was added) its halves, tm 1
# rows its counterparts'.
#
# From version 108 the lossless family's (PJ_VLL: ls) mixers have a start
# of their own, learnt from lossless images alone (the photographs have
# none): prior.py --ls OUT DUMP... (./mk.sh lsprior ROUNDS FILE..., after
# ./mk.sh prior and ./mk.sh kprior, which leave it out) rewrites that table
# alone in OUT, the rest of OUT as it is. Its APMs keep their plain start
# (their trained rows, 0.47 MB, gained a tenth of what the mixers' did:
# PLAN.md section 16).
#
# Version 130 alone codes an edge's places one by one in every plane (each
# value with its zero decision, no count first), its ed's mixers and APMs
# started from tables of their own, jp_ed130 and ja_ed130: prior.py --ed130
# OUT [DUMP...] (version 130's ./mk.sh eprior ROUNDS FILE...) rewrites those
# alone from version 130's dumps, the rest of OUT as it is; with no dumps, it
# gives OUT a jp_ed130 and ja_ed130 that are jp_ed's and ja_ed's where it has
# none. (Later versions' ed is jp_ed's.)
#
# From version 134 the 7x7 count's tree starts with a question whether the
# count is 2^k or more (JModel::etree(), nodes 64 to 68), and its other nodes
# are reached otherwise: the dumps' nz is version 134's, and jp_nz133 (older
# archives') stays as OUT has it. PRIOR_FAMS=nz ./mk.sh prior +ROUNDS FILE...
# rewrites jp_nz alone (as version 134's was), the rest of OUT as it is.
#
# From version 151 the mixers of ed and dc (ZX) take a value's eight
# predictions in their last four inputs (jv_fam::forms()); jp_ed150 and
# jp_dc150 are older archives'. prior.py --zx OUT [DUMP...] (./mk.sh zprior
# ROUNDS FILE...) rewrites jp_ed and jp_dc alone, each row a dump moved its
# mean, the others and the rest of OUT (the two families' APMs too) as they
# are; with no dumps, it gives OUT, where it has none, a jp_ed150 and jp_dc150
# that are its jp_ed and jp_dc, whose last four inputs' weights are then 0.
# Their rows of tm 1 come from PRIOR_FAMS="ed dc" ./mk.sh kprior after it.
#
# The tables of older archives' that OUT has (jp_FAM and ja_FAM with a
# version after the name, and jp_ne, older archives' too) stay as they are,
# whatever is rewritten.
import re, sys, os

NIN = 24          # a mixer's inputs (jfam.inc's JV_NIN, fam.inc's TC_MIXN)
WINIT, WFINIT = 1 << 13, 18000  # a value family's plain start (JV_WINIT, JV_WFINIT)

def kept_mixers(here, f):
    """The mixers (0-2, and 4, the final one, with 0) of family f whose
    first field is tm (IDX/l3v/f.idx)."""
    s, cur, first = set(), None, False
    for ln in open(os.path.join(here, "l3v", f + ".idx")):
        m = re.match(r"Index m([0-2])\s*$", ln)
        if m:
            cur, first = int(m.group(1)), True
            continue
        if cur is not None and first and ln.strip():
            if re.match(r"\s*m%d_tm:\s*tm," % cur, ln):
                s.add(cur)
            first = False
        if not ln.strip():
            cur = None
    if 0 in s:
        s.add(4)
    return s

def main():
    args = sys.argv[1:]
    kept = bool(args) and args[0] == "--kept"
    lsm = bool(args) and args[0] == "--ls"
    fit = bool(args) and args[0] == "--fits"
    e130 = bool(args) and args[0] == "--ed130"
    zxm = bool(args) and args[0] == "--zx"
    if kept or lsm or fit or e130 or zxm:
        args = args[1:]
    if len(args) < (1 if kept or fit or e130 or zxm else 2):
        sys.exit("usage: prior.py OUT DUMP... | prior.py --kept OUT [DUMP...] | prior.py --ls OUT DUMP... | "
                 "prior.py --fits OUT [DUMP...] | prior.py --ed130 OUT [DUMP...] | prior.py --zx OUT [DUMP...]")
    outfn, dumps = args[0], args[1:]
    if fit:
        return fits_main(outfn, dumps)
    if e130 and not dumps:
        return ed130_copy(outfn)
    if zxm and not dumps:
        return zx_copy(outfn)
    here = os.path.dirname(os.path.abspath(__file__))
    fv = open(os.path.join(here, "..", "famvars.inc")).read()
    fams = re.search(r"#define PJ_FAMS\(X\) (.*)", fv).group(1)
    vfams = re.search(r"#define PJ_VFAMS\(X\) (.*)", fv).group(1)
    fams = re.findall(r"X\((\w+)\)", fams)
    vfams = re.findall(r"X\((\w+)\)", vfams)
    vll = re.findall(r"X\((\w+)\)", re.search(r"#define PJ_VLL\(X\) (.*)", fv).group(1))
    vmain = re.findall(r"X\((\w+)\)", re.search(r"#define PJ_VMAIN\(X\) (.*)", fv).group(1)) + vll
    fm = open(os.path.join(here, "..", "fam.inc")).read()
    cst = {m.group(1): int(m.group(2)) for m in re.finditer(r"constexpr int (\w+) = (\d+);", fm)}
    nd = {m.group(1): int(m.group(2)) if m.group(2).isdigit() else cst[m.group(2)]
          for m in re.finditer(r"H_(\w+)_ND = (\w+)", fv)}
    only = os.environ.get("PRIOR_FAMS")  # (experiments: the families primed)
    skip = set(fams + vfams) - set(only.split()) if only else set()
    if lsm:  # (the lossless family's alone; else theirs left out: version 108)
        skip = set(fams + vfams) - set(vll)
    elif not only:
        skip = set(vll)

    acc, geo, ageo = {}, {}, {}
    for fn in dumps:
        for ln in open(fn):
            t = ln.split()
            if not t:
                continue
            if t[0] in "gh":
                g = tuple(int(x) for x in t[2:5])
                if geo.setdefault(t[1], g) != g:
                    sys.exit("prior.py: %s: %s's mixers of other contexts" % (fn, t[1]))
                continue
            if t[0] == "i":
                g = tuple(int(x) for x in t[2:])
                if len(g) != 2 + 33 or ageo.setdefault(t[1], g) != g:
                    sys.exit("prior.py: %s: %s's APMs of another shape" % (fn, t[1]))
                continue
            if t[0] == "a":
                key, w = ("a", t[1], int(t[2]), int(t[3])), [int(x) for x in t[4:]]
                if len(w) != 33:
                    sys.exit("prior.py: %s: an APM row of %d points" % (fn, len(w)))
                acc.setdefault(key, []).append(w)
                continue
            if t[0] in "vsrq":
                key, w = (t[0], t[1], int(t[2]), int(t[3])), [int(x) for x in t[5:]]
            elif t[0] == "f":
                key, w = ("f", int(t[1]), int(t[2]), int(t[3])), [int(x) for x in t[4:]]
                if len(w) != key[3]:
                    sys.exit("prior.py: %s: a fit of %d weights with %d" % (fn, key[3], len(w)))
            else:
                sys.exit("prior.py: %s: a line of kind %r" % (fn, t[0]))
            acc.setdefault(key, []).append(w)

    def mean(key):
        v = acc[key]
        if key[0] == "f":
            return [round(sum(r[j] for r in v) / len(v)) for j in range(len(v[0]))]
        if key[0] == "a":
            return [(sum(r[j] for r in v) + len(v) // 2) // len(v) for j in range(33)]
        return [sum(r[j] for r in v) // len(v) for j in range(len(v[0]))]

    def kept_rows(f, i, ctx):
        """The first row of mixer i's tm 1 half, or None."""
        return ctx[i] // 2 * 16 if i in kmix[f] else None

    kmix = {f: kept_mixers(here, f) for f in vmain if f in vfams and
            os.path.exists(os.path.join(here, "l3v", f + ".idx"))}
    if zxm:
        return zx_main(outfn, len(dumps), acc, geo, mean)
    if kept:
        if only:  # (PRIOR_FAMS: the families named alone, the others' rows as they are)
            kmix = {f: v for f, v in kmix.items() if f in only.split()}
        return kept_main(here, outfn, dumps, acc, geo, kmix, mean, kept_rows)

    out = []
    out.append("// pjpg's trained start (archive version 92: Model::start(); PLAN.md")
    out.append("// section 16), written by IDX/prior.py from the dumps of %d images" % len(dumps))
    out.append("// (./mk.sh prior [+]ROUNDS FILE...). Not to be edited: the archives depend on it.")
    out.append("//   jp_FAM, a value family's of the main set: mixers 1-4, every row of %d" % NIN)
    out.append("//     weights (a context's 16 rows, by context), then the final mixer's rows")
    out.append("//     of 8 (jv_fam::prime()); of the other set: none")
    out.append(KEPT_UNTRAINED)
    out.append("//   jp_FAM, a count family's: mixers 1-3, every row of %d weights (a" % NIN)
    out.append("//     context's ND rows, by context), then the final mixer's rows (node * 5")
    out.append("//     + hs) of 4 (tc_fam::prime())")
    out.append("//   jp_fits: each fit (ls, els, dls in order) as its inputs n and n weights,")
    out.append("//     Q16 (JModel::fits_prime())")
    out.append(FITS_HEAD.rstrip("\n"))
    out.append(ED130_HEAD.rstrip("\n"))
    out.append(NZ134_HEAD.rstrip("\n"))
    out.append(ZX_HEAD.rstrip("\n"))
    out.append("//   ja_FAM, a value family's of the main set (version 92): its three APMs,")
    out.append("//     every row of 33 points (a0's and a1's contexts' 16 rows, the third's")
    out.append("//     32 x 16, by context; jv_fam::prime_apm())")
    out.append("// A family without them: nullptr.")
    pre = "jp_"

    def table(name, vals, ty="i32"):
        out.append("alignas(32) constexpr %s %s[%d] = {" % (ty, name, len(vals)))
        line = " "
        for x in vals:
            s = " %d," % x
            if len(line) + len(s) > 118:
                out.append(line)
                line = " "
            line += s
        out.append(line)
        out.append("};")

    for f in fams:
        if f in skip or not any(k[0] == "s" and k[1] == f for k in acc):
            out.append("constexpr decltype(nullptr) jp_%s = nullptr;" % f)
            continue
        n = nd[f]
        vals = [0] * (n * (3 * NIN + 5 * 4))
        for k in acc:
            if k[0] != "s" or k[1] != f:
                continue
            m = mean(k)
            if k[2] < 3:
                if len(m) != NIN or k[3] >= n:
                    sys.exit("prior.py: %s's mixer %d: node %d of %d weights" % (f, k[2], k[3], len(m)))
                o = (k[2] * n + k[3]) * NIN
            else:
                if len(m) != 4 or k[3] >= n * 5:
                    sys.exit("prior.py: %s's final mixer: row %d of %d weights" % (f, k[3], len(m)))
                o = 3 * n * NIN + k[3] * 4
            vals[o:o + len(m)] = m
        # each row its own: one that moved, its mean; else its node's
        if f not in geo:
            sys.exit("prior.py: no contexts of %s's mixers" % f)
        rows = []
        for i in range(3):
            for r in range(geo[f][i] * n):
                k = ("q", f, i, r)
                if k in acc:
                    m = mean(k)
                    if len(m) != NIN:
                        sys.exit("prior.py: %s's mixer %d: row %d of %d weights" % (f, i, r, len(m)))
                    rows += m
                else:
                    o = (i * n + r % n) * NIN
                    rows += vals[o:o + NIN]
        vals = rows + vals[3 * n * NIN:]
        table("jp_" + f, vals)

    for f in vfams:
        if f in skip or f not in vmain or not any(k[0] == "v" and k[1] == f for k in acc):
            out.append("constexpr decltype(nullptr) %s%s = nullptr;" % (pre, f))
            continue
        vals = [WINIT] * (4 * 16 * NIN) + [WFINIT] * (16 * 8)
        for k in acc:
            if k[0] != "v" or k[1] != f:
                continue
            m = mean(k)
            if k[2] > 4 or k[3] >= 16 or len(m) != (NIN if k[2] < 4 else 8):
                sys.exit("prior.py: %s's mixer %d: slot %d of %d weights" % (f, k[2], k[3], len(m)))
            o = (k[2] * 16 + k[3]) * NIN if k[2] < 4 else 4 * 16 * NIN + k[3] * 8
            vals[o:o + len(m)] = m
        # each row its own: one that moved, its mean; else its slot's
        if f not in geo:
            sys.exit("prior.py: no contexts of %s's mixers" % f)
        g = geo[f]
        ctx = [g[0], g[1], g[2], 16, g[0]]
        rows = []
        for i in range(5):
            n = NIN if i < 4 else 8
            so = i * 16 * NIN
            base, h = len(rows), kept_rows(f, i, ctx)
            for r in range(ctx[i] * 16):
                k = ("r", f, i, r)
                if k in acc:
                    m = mean(k)
                    if len(m) != n:
                        sys.exit("prior.py: %s's mixer %d: row %d of %d weights" % (f, i, r, len(m)))
                    rows += m
                elif h is not None and r >= h:  # (tm 1: its counterpart's)
                    rows += rows[base + (r - h) * n:base + (r - h + 1) * n]
                else:
                    rows += vals[so + (r % 16) * n:so + (r % 16 + 1) * n]
        table("jp_" + f, rows)

    # the APMs' rows: one that moved, its mean; else the plain start
    for f in vfams:
        if f in skip or f not in vmain or f not in ageo or f in vll:
            out.append("constexpr decltype(nullptr) ja_%s = nullptr;" % f)
            continue
        g = ageo[f]
        nr = (g[0] * 16, g[1] * 16, 32 * 16)
        if any(k[0] == "a" and k[1] == f and not 0 <= k[3] < nr[k[2]] for k in acc):
            sys.exit("prior.py: %s: an APM row past its APM's" % f)
        rows = []
        for i in range(3):
            for r in range(nr[i]):
                k = ("a", f, i, r)
                rows += mean(k) if k in acc else list(g[2:])
        table("ja_" + f, rows, "u16")

    if lsm:
        return ls_main(outfn, out, vll, len(dumps))
    # (version 120: the dumps' fits are version 120's, jp_fits120; jp_fits,
    # older archives', as it was)
    m = re.search(FITS_PAT % "jp_fits", open(outfn).read(), re.S)
    if not m:
        sys.exit("prior.py: %s has no jp_fits" % outfn)
    out.append(m.group(0))
    table(pre + "fits120", fits_vals(acc, mean))

    new, src = "\n".join(out) + "\n", open(outfn).read()
    if e130:  # (jp_ed130 and ja_ed130 alone: the dumps' ed's)
        for name in ED130:
            m, o = tab_find(new, name), tab_find(src, name + "130")
            if not m or "nullptr" in m.group(0):
                sys.exit("prior.py: no dump moved %s" % name)
            if not o:
                sys.exit("prior.py: %s has no %s130 (prior.py --ed130 OUT gives it one)" % (outfn, name))
            src = src[:o.start()] + tab_named(m.group(0), name + "130") + src[o.end():]
        open(outfn, "w", newline="\n").write(src)
        print("prior.py: %s's jp_ed130 and ja_ed130 from %d dumps" % (outfn, len(dumps)))
        return
    if only:  # (PRIOR_FAMS: the families named alone, the rest of OUT as it is)
        for f in only.split():
            for name in (pre + f, "ja_" + f):
                m, o = tab_find(new, name), tab_find(src, name)
                if m and o and "nullptr" not in m.group(0):
                    src = src[:o.start()] + m.group(0) + src[o.end():]
                elif name.startswith(pre):
                    sys.exit("prior.py: no dump moved %s" % name)
        open(outfn, "w", newline="\n").write(src)
        print("prior.py: %s's %s from %d dumps" % (outfn, only, len(dumps)))
        return
    # (older archives' tables OUT's: each after the dumps' of its family; the
    # edges' counts' jp_ne, coded now only where a candidate block gives it)
    for name in OLDER:
        m, o = tab_find(new, name.rstrip("0123456789")), tab_find(src, name)
        if not o:
            sys.exit("prior.py: %s has no %s" % (outfn, name))
        if name == "jp_ne":
            new = new[:m.start()] + o.group(0) + new[m.end():]
        else:
            new = new[:m.end()] + "\n" + o.group(0) + new[m.end():]
    open(outfn, "w", newline="\n").write(new)
    print("prior.py: %s from %d dumps" % (outfn, len(dumps)))

OLDER = ("jp_nz133", "jp_ne", "jp_ed130", "ja_ed130", "jp_ed150", "jp_dc150")
ED130 = ("jp_ed", "ja_ed")
ED130_HEAD = ("//   (version 130) jp_ed130, ja_ed130: ed's, learnt for an edge's places\n"
              "//     coded one by one in every plane, as version 130 alone does\n"
              "//     (./mk.sh eprior)\n")

def tab_find(src, name):
    """NAME's table (or nullptr) in src, a match, or None."""
    return re.search(r"(constexpr decltype\(nullptr\) %s = nullptr;|alignas\(32\) constexpr \w+ %s\[\d+\] = \{.*?\};)"
                     % (name, name), src, re.S)

def tab_named(tab, name):
    """A table's text, named NAME."""
    return re.sub(r"constexpr (\w+) \w+\[", lambda m: "constexpr %s %s[" % (m.group(1), name), tab, count=1)

def ed130_copy(outfn):
    """OUT given jp_ed130 and ja_ed130, jp_ed's and ja_ed's, where it has none."""
    src = open(outfn).read()
    for name in ED130:
        if tab_find(src, name + "130"):
            continue
        m = tab_find(src, name)
        if not m or "nullptr" in m.group(0):
            sys.exit("prior.py: %s has no %s" % (outfn, name))
        src = src[:m.end()] + "\n" + tab_named(m.group(0), name + "130") + src[m.end():]
    if ED130_HEAD not in src:
        a = src.find("//   ja_FAM, a value family's of the main set (version 92)")
        if a < 0:
            sys.exit("prior.py: %s's header is not prior.py's" % outfn)
        src = src[:a] + ED130_HEAD + src[a:]
    open(outfn, "w", newline="\n").write(src)
    print("prior.py: %s's jp_ed130 and ja_ed130 as they are" % outfn)

NZ134_HEAD = ("//   (version 134) jp_nz, the 7x7 count's, learnt with its first questions\n"
              "//     whether it is 2^k or more (JModel::etree(), nodes 64 to 68); jp_nz133\n"
              "//     older archives' (version 133's, its rows of nodes 64 to 71 node 1's)\n")

ZX = ("ed", "dc")
ZX_HEAD = ("//   (version 151) jp_ed, jp_dc: learnt with a value's predictions as the\n"
           "//     mixers' last four inputs (./mk.sh zprior: them alone); jp_ed150 and\n"
           "//     jp_dc150 older archives'\n")

def tab_vals(outfn, src, name):
    """NAME's table in src: its match and its weights."""
    m = tab_find(src, name)
    if not m or "nullptr" in m.group(0):
        sys.exit("prior.py: %s has no %s" % (outfn, name))
    return m, [int(x) for x in m.group(0).split("{")[1].split("}")[0].split(",") if x.strip()]

def tab_text(name, vals):
    """A table of weights, as prior.inc has it."""
    body, line = [], " "
    for x in vals:
        s = " %d," % x
        if len(line) + len(s) > 118:
            body.append(line)
            line = " "
        line += s
    body.append(line)
    return "alignas(32) constexpr i32 %s[%d] = {\n%s\n};" % (name, len(vals), "\n".join(body))

def zx_copy(outfn):
    """OUT given jp_ed150 and jp_dc150 where it has none, jp_ed's and jp_dc's,
    whose last four inputs' weights are then 0."""
    src = open(outfn).read()
    for f in ZX:
        name = "jp_" + f
        if tab_find(src, name + "150"):
            continue
        m, vals = tab_vals(outfn, src, name)
        # (the final mixer's rows of 8 as many as mixer 1's contexts': the
        # rows of NIN before them by the family's contexts)
        n = len(vals) - idx_contexts(os.path.dirname(os.path.abspath(__file__)), f)[0] * 16 * 8
        if n % NIN:
            sys.exit("prior.py: %s's table in %s is not its mixers'" % (f, outfn))
        for o in range(0, n, NIN):
            vals[o + NIN - 4:o + NIN] = [0] * 4
        src = src[:m.start()] + tab_text(name, vals) + "\n" + tab_named(m.group(0), name + "150") + src[m.end():]
    if ZX_HEAD not in src:
        a = src.find("//   ja_FAM, a value family's of the main set (version 92)")
        if a < 0:
            sys.exit("prior.py: %s's header is not prior.py's" % outfn)
        src = src[:a] + ZX_HEAD + src[a:]
    open(outfn, "w", newline="\n").write(src)
    print("prior.py: %s's jp_ed150 and jp_dc150 as they are" % outfn)

def zx_main(outfn, ndumps, acc, geo, mean):
    """OUT's jp_ed and jp_dc: each row a dump moved its mean."""
    src = open(outfn).read()
    for f in ZX:
        name = "jp_" + f
        if not tab_find(src, name + "150"):
            sys.exit("prior.py: %s has no %s150 (prior.py --zx OUT gives it one)" % (outfn, name))
        m, vals = tab_vals(outfn, src, name)
        if f not in geo:
            sys.exit("prior.py: no contexts of %s's mixers" % f)
        g = geo[f]
        o, moved = 0, 0
        for i, c in enumerate((g[0], g[1], g[2], 16, g[0])):
            n = NIN if i < 4 else 8
            for r in range(c * 16):
                k = ("r", f, i, r)
                if k in acc:
                    w = mean(k)
                    if len(w) != n:
                        sys.exit("prior.py: %s's mixer %d: row %d of %d weights" % (f, i, r, len(w)))
                    vals[o:o + n] = w
                    moved += 1
                o += n
        if o != len(vals):
            sys.exit("prior.py: %s's table in %s: %d weights, not its mixers'" % (f, outfn, len(vals)))
        src = src[:m.start()] + tab_text(name, vals) + src[m.end():]
        print("prior.py: %s's %s from %d dumps: %d rows moved" % (outfn, name, ndumps, moved))
    open(outfn, "w", newline="\n").write(src)

LS_HEAD = ("//   (version 108) jp_ls, the lossless family's mixers: from the dumps of\n"
           "//     %d lossless images alone (./mk.sh lsprior); its APMs (ja_ls) none\n")

def ls_main(outfn, out, vll, ndumps):
    """OUT's tables of the lossless family (vll) replaced by those in out."""
    src, new = open(outfn).read(), "\n".join(out)
    for f in vll:
        for name in ("jp_" + f, "ja_" + f):
            pat = (r"(constexpr decltype\(nullptr\) %s = nullptr;|alignas\(32\) constexpr \w+ %s\[\d+\] = \{.*?\};)"
                   % (name, name))
            m, old = re.search(pat, new, re.S), re.findall(pat, src, re.S)
            if not m or (name[1] == "p" and "nullptr" in m.group(0)):
                sys.exit("prior.py: no dump moved %s" % name)
            if len(old) != 1:
                sys.exit("prior.py: %s has %d tables %s" % (outfn, len(old), name))
            src = re.sub(pat, lambda _: m.group(0), src, count=1, flags=re.S)
    src = re.sub(r"//   \(version 108\) jp_ls.*?\n//     .*?\n", "", src)
    a = src.find("// A family without them: nullptr.\n")
    if a < 0:
        sys.exit("prior.py: %s's header is not prior.py's" % outfn)
    src = src[:a] + LS_HEAD % ndumps + src[a:]
    open(outfn, "w", newline="\n").write(src)
    print("prior.py: %s's tables of %s from %d dumps" % (outfn, " ".join(vll), ndumps))

FITS_HEAD = ("//   (version 120) jp_fits120: the same with each ls and els fit's inputs of\n"
             "//     the directional prediction and it by its coherence, its last two,\n"
             "//     and each dls fit's of its DC, its last (./mk.sh fprior: jp_fits120\n"
             "//     alone)\n")
# (the inputs version 120 adds to each ls, els and dls fit)
DIR_N = (2, 2, 1)
FITS_PAT = r"alignas\(32\) constexpr i32 %s\[(\d+)\] = \{(.*?)\};"

def fits_vals(acc, mean):
    """The fits' table: each fit's inputs n and its mean weights, by set."""
    fits = sorted(k for k in acc if k[0] == "f")
    vals = []
    for s in range(3):
        ks = [k for k in fits if k[1] == s]
        if [k[2] for k in ks] != list(range(len(ks))) or not ks:
            sys.exit("prior.py: the fits of set %d are not each there once" % s)
        for k in ks:
            vals += [k[3]] + mean(k)
    return vals

def fits_main(outfn, dumps):
    """OUT's jp_fits120 (version 120) replaced: the dumps' fits' means; with
    no dumps, jp_fits with DIR_N weights 0 after each fit's, by set."""
    src = open(outfn).read()
    if dumps:
        acc = {}
        for fn in dumps:
            for ln in open(fn):
                t = ln.split()
                if t and t[0] == "f":
                    key, w = (int(t[1]), int(t[2]), int(t[3])), [int(x) for x in t[4:]]
                    if len(w) != key[2]:
                        sys.exit("prior.py: %s: a fit of %d weights with %d" % (fn, key[2], len(w)))
                    acc.setdefault(("f",) + key, []).append(w)
        vals = fits_vals(acc, lambda k: [round(sum(r[j] for r in acc[k]) / len(acc[k])) for j in range(k[3])])
    else:
        m = re.search(FITS_PAT % "jp_fits", src, re.S)
        if not m:
            sys.exit("prior.py: %s has no jp_fits" % outfn)
        old = [int(x) for x in m.group(2).replace(",", " ").split()]
        vals, p = [], 0
        for s, cnt in enumerate((2 * 49, 2 * 2 * 8, 2)):
            for _ in range(cnt):
                n = old[p]
                vals += [n + DIR_N[s]] + old[p + 1:p + 1 + n] + [0] * DIR_N[s]
                p += 1 + n
        if p != len(old):
            sys.exit("prior.py: %s's jp_fits is not 98, 32 and 2 fits" % outfn)
    tab = tab_text("jp_fits120", vals)
    m = re.search(FITS_PAT % "jp_fits120", src, re.S)
    if m:
        src = src[:m.start()] + tab + src[m.end():]
    else:
        m = re.search(FITS_PAT % "jp_fits", src, re.S)
        if not m:
            sys.exit("prior.py: %s has no jp_fits" % outfn)
        src = src[:m.end()] + "\n" + tab + src[m.end():]
    if FITS_HEAD not in src:
        a = src.find("//   ja_FAM, a value family's of the main set (version 92)")
        if a < 0:
            sys.exit("prior.py: %s's header is not prior.py's" % outfn)
        src = src[:a] + FITS_HEAD + src[a:]
    open(outfn, "w", newline="\n").write(src)
    print("prior.py: %s's jp_fits120 from %d dumps" % (outfn, len(dumps)))

KEPT_UNTRAINED = ("//     (version 78: by tm, the rows of a plane that takes a kept part's blocks,\n"
                  "//     tm 1, those of tm 0)")
KEPT_HEAD = ("//     (version 78: by tm, the rows of a plane that takes a kept part's blocks,\n"
             "//     tm 1, from the dumps of %d files that take kept images: ./mk.sh kprior)")

def idx_contexts(here, f):
    """Mixers m0-m2's contexts of family f, from MOD/l3/f_h.inc (./mk.sh mod)."""
    h = open(os.path.join(here, "..", "MOD", "l3", f + "_h.inc")).read()
    return tuple(int(re.search(r"_%s_m%d_Volume = .*; // (\d+)" % (f, i), h).group(1)) for i in range(3))

def kept_main(here, outfn, dumps, acc, geo, kmix, mean, kept_rows):
    src = open(outfn).read()
    for f in sorted(kmix):
        if not kmix[f]:
            continue
        tn = "jp_" + f
        m = re.search(r"alignas\(32\) constexpr i32 %s\[(\d+)\] = \{(.*?)\};" % tn, src, re.S)
        if not m:
            sys.exit("prior.py: no table of %s in %s" % (f, outfn))
        vals = [int(x) for x in m.group(2).split(",") if x.strip()]
        if f not in geo:
            if dumps:
                sys.exit("prior.py: no contexts of %s's mixers" % f)
            g = idx_contexts(here, f)
        else:
            g = geo[f]
        ctx = [g[0], g[1], g[2], 16, g[0]]
        width = [NIN, NIN, NIN, NIN, 8]
        size = [ctx[i] * 16 * width[i] for i in range(5)]
        if len(vals) == sum(size):
            half = set()
        elif len(vals) == sum(s // 2 if i in kmix[f] else s for i, s in enumerate(size)):
            half = kmix[f]
        else:
            sys.exit("prior.py: %s's table in %s: %d weights, not its mixers'" % (f, outfn, len(vals)))
        parts, o = [], 0
        for i in range(5):
            n = size[i] // 2 if i in half else size[i]
            p = vals[o:o + n]
            o += n
            parts.append(p + p if i in half else p)
        moved = 0
        for i in sorted(kmix[f]):
            h, n = kept_rows(f, i, ctx), width[i]
            for r in range(h, ctx[i] * 16):
                k = ("r", f, i, r)
                if k in acc:
                    w = mean(k)
                    if len(w) != n:
                        sys.exit("prior.py: %s's mixer %d: row %d of %d weights" % (f, i, r, len(w)))
                    parts[i][r * n:(r + 1) * n] = w
                    moved += 1
        vals = sum(parts, [])
        src = src[:m.start()] + tab_text(tn, vals) + src[m.end():]
        print("prior.py: %s's rows of tm 1: %d moved%s" % (f, moved, ", halves given" if half else ""))
    if "//     (version 78: by tm," not in src:  # (a table of before version 78)
        a = src.find("of the other set: none\n")
        if a < 0:
            sys.exit("prior.py: %s's header is not prior.py's" % outfn)
        a += len("of the other set: none\n")
        src = src[:a] + KEPT_UNTRAINED + "\n" + src[a:]
        src = re.sub(r"\(archive version \d+:", "(archive version 78:", src, count=1)
    if dumps:
        old = re.search(r"//     \(version 78: by tm, .*?\n//     .*?\n", src)
        if not old:
            sys.exit("prior.py: %s has no line on its rows of tm 1" % outfn)
        src = src[:old.start()] + KEPT_HEAD % len(dumps) + "\n" + src[old.end():]
    open(outfn, "w", newline="\n").write(src)

main()
