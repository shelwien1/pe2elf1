#!/usr/bin/env python3
# prior.py [--base PRIOR] OUT DUMP...: pjpg's trained start from the dumps of
# a trainer's build (./mk.sh prior ROUNDS FILE...: built with
# -DPJ_PRIOR_DUMP, each training image compressed with PJ_PRIOR_DUMP=its
# dump; a round's models start from the round before's table, the first's
# from the plain start, -DPJ_PRIOR_PLAIN). Without --base, the whole start
# (prior.inc, archive version 29's); with it, version 45's (prior45.inc):
# the main set's value families' weights as their differences from PRIOR's
# (16 bits, clamped), jq_FAM, and the fits' weights, jq_fits; the count
# families keep PRIOR's.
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
# The start of each is the mean over the dumps' lines (rounded down; a fit's
# to the nearest, halves to even); a slot or node no image moved has the
# plain start. The count families and the main set's value families
# (PJ_VMAIN) each row its own (a row no image moved, its node's or slot's);
# the other set's (PJ_VALT: finely quantized planes, a sequence's frames)
# none, its plain start (its slots' means lost more than they gained, PLAN.md
# section 16). The families and their nodes from famvars.inc.
import re, sys, os

NIN = 24          # a mixer's inputs (jfam.inc's JV_NIN, fam.inc's TC_MIXN)
WINIT, WFINIT = 1 << 13, 18000  # a value family's plain start (JV_WINIT, JV_WFINIT)

def main():
    args = sys.argv[1:]
    base = None
    if args[:1] == ["--base"] and len(args) > 1:
        base, args = args[1], args[2:]
    if len(args) < 2:
        sys.exit("usage: prior.py [--base PRIOR] OUT DUMP...")
    outfn, dumps = args[0], args[1:]
    bjp = {}
    if base:
        bt = open(base).read()
        for m in re.finditer(r"constexpr i32 (jp_\w+)\[(\d+)\] = \{(.*?)\};", bt, re.S):
            bjp[m.group(1)] = [int(x) for x in m.group(3).replace("\n", " ").split(",") if x.strip()]
            if len(bjp[m.group(1)]) != int(m.group(2)):
                sys.exit("prior.py: %s: %s of %d values" % (base, m.group(1), len(bjp[m.group(1)])))
    here = os.path.dirname(os.path.abspath(__file__))
    fv = open(os.path.join(here, "..", "famvars.inc")).read()
    fams = re.search(r"#define PJ_FAMS\(X\) (.*)", fv).group(1)
    vfams = re.search(r"#define PJ_VFAMS\(X\) (.*)", fv).group(1)
    fams = re.findall(r"X\((\w+)\)", fams)
    vfams = re.findall(r"X\((\w+)\)", vfams)
    vmain = re.findall(r"X\((\w+)\)", re.search(r"#define PJ_VMAIN\(X\) (.*)", fv).group(1))
    fm = open(os.path.join(here, "..", "fam.inc")).read()
    cst = {m.group(1): int(m.group(2)) for m in re.finditer(r"constexpr int (\w+) = (\d+);", fm)}
    nd = {m.group(1): int(m.group(2)) if m.group(2).isdigit() else cst[m.group(2)]
          for m in re.finditer(r"H_(\w+)_ND = (\w+)", fv)}
    only = os.environ.get("PRIOR_FAMS")  # (experiments: the families primed)
    skip = set(fams + vfams) - set(only.split()) if only else set()

    acc, geo = {}, {}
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
        return [sum(r[j] for r in v) // len(v) for j in range(len(v[0]))]

    out = []
    if base:
        out.append("// pjpg's trained start of archive version 45 on (Model::start(); PLAN.md")
        out.append("// section 16), written by IDX/prior.py from the dumps of %d images" % len(dumps))
        out.append("// (./mk.sh prior ROUNDS FILE...). Not to be edited: the archives depend on it.")
        out.append("//   jq_FAM, a value family's of the main set: each weight less jp_FAM's")
        out.append("//     (%s's), clamped to 16 bits (jv_fam::prime() adds them); of the" % os.path.basename(base))
        out.append("//     other set: none")
        out.append("//   jq_fits: each fit (ls, els, dls in order) as its inputs n and n weights,")
        out.append("//     Q16 (JModel::fits_prime())")
        out.append("// The count families keep jp_FAM's. A family without them: nullptr.")
        fams = []
    else:
        out.append("// pjpg's trained start (archive version 29 on: Model::start(); PLAN.md")
        out.append("// section 16), written by IDX/prior.py from the dumps of %d images" % len(dumps))
        out.append("// (./mk.sh prior ROUNDS FILE...). Not to be edited: the archives depend on it.")
        out.append("//   jp_FAM, a value family's of the main set: mixers 1-4, every row of %d" % NIN)
        out.append("//     weights (a context's 16 rows, by context), then the final mixer's rows")
        out.append("//     of 8 (jv_fam::prime()); of the other set: none")
        out.append("//   jp_FAM, a count family's: mixers 1-3, every row of %d weights (a" % NIN)
        out.append("//     context's ND rows, by context), then the final mixer's rows (node * 5")
        out.append("//     + hs) of 4 (tc_fam::prime())")
        out.append("//   jp_fits: each fit (ls, els, dls in order) as its inputs n and n weights,")
        out.append("//     Q16 (JModel::fits_prime())")
        out.append("// A family without them: nullptr.")
    pre = "jq_" if base else "jp_"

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
        if f in skip or f not in vmain or not any(k[0] == "v" and k[1] == f for k in acc) or \
                (base and "jp_" + f not in bjp):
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
            for r in range(ctx[i] * 16):
                k = ("r", f, i, r)
                if k in acc:
                    m = mean(k)
                    if len(m) != n:
                        sys.exit("prior.py: %s's mixer %d: row %d of %d weights" % (f, i, r, len(m)))
                    rows += m
                else:
                    rows += vals[so + (r % 16) * n:so + (r % 16 + 1) * n]
        if base:
            b = bjp["jp_" + f]
            if len(b) != len(rows):
                sys.exit("prior.py: %s's jp_%s of %d weights, not %d" % (base, f, len(b), len(rows)))
            table("jq_" + f, [max(-32767, min(32767, x - y)) for x, y in zip(rows, b)], "i16")
        else:
            table("jp_" + f, rows)

    fits = sorted(k for k in acc if k[0] == "f")
    vals = []
    for s in range(3):
        ks = [k for k in fits if k[1] == s]
        if [k[2] for k in ks] != list(range(len(ks))) or not ks:
            sys.exit("prior.py: the fits of set %d are not each there once" % s)
        for k in ks:
            vals += [k[3]] + mean(k)
    table(pre + "fits", vals)

    open(outfn, "w", newline="\n").write("\n".join(out) + "\n")
    print("prior.py: %s from %d dumps" % (outfn, len(dumps)))

main()
