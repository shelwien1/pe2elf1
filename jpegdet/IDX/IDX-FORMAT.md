# IDX, as jpegdiff uses it

IDX is a small language for the two things that a context-mixing coder is made of:
**context indices** (how some variables become a row of a table) and **tunable
parameters** (every number that an optimizer may move). `IDX/idx2inc.pl` makes C++ of
an `.idx` declaration and an `.inc` template. The generator and this format are pjpg's
(its `IDX/IDX-FORMAT.md` says more about their history); what is about jpegdiff is in
sections 7 to 10.

One source gives both a build in which every parameter is an object that an optimizer
can change in the executable, and one in which the same parameters are literals that
the compiler folds. The code that uses them is the same.

## 1. `Debug` and `Const`

They are two flags, not two modes:

| flag | question | `0` | `1` |
|---|---|---|---|
| `Const` | is the value a literal? | a `mapping` object, and `static const int N = N_.value * mult`: a value at run time | `static const int N = (pattern+base) * mult`: a constant expression |
| `Debug` | can an optimizer see it? | `mdesc(...)`, `mmask(...)`: the same object, but nothing marks its pattern | `pdesc(...)`, `pmask(...)`: the pattern is in the executable after `!MAP!`, where it can be found and changed |

`Debug` only matters with `Const 0`. So there are

| build | flags | made by |
|---|---|---|
| tuning | `Debug 1`, `Const 0` | `./mk.sh jdtune`, `./mk.sh tuning` |
| shipping | `Const 1` | `./mk.sh mod`, which writes `MOD/`; `./mk.sh release` |

The `.idx` files say `Debug 1`, `Const 0`; for the shipping build `mk.sh` sets
`IDX_NOCONST=1`, which overrides `Const` for all lines.

**Both builds must make the same .dif.** `./mk.sh check a b ...` is the test.

## 2. Directives

```
Prefix <name>      # of every generated name: C1 -> C1_N_lz
Debug <0|1>        # for the lines that follow
Const <0|1>        # for the lines that follow
```

A line that starts with `!` has the other `Debug` (with `Debug 1` it is frozen: see 6),
one that starts with `-` the other `Const`; `#` starts a comment.

## 3. Indices

```
Index z1
 z1_ci: ci, 1!10
 z1_dq: dq, 1!110101010101
 z1_k:  k,  &111111
```

`Index` starts one. Each line after it is a factor of it: `tag: variable, pattern`.
Tags are names of the module, so they start with that of the index here.

* **Thresholds, `base!pattern`.** A `1` at place j (from 0) is a threshold at
  j+base-1, so `1!111` is `(x>0)+(x>1)+(x>2)`: 4 rows. What is beyond the pattern is in
  the last row. A pattern of zeros is a variable that is not used, yet.
* **A mask, `&pattern`.** The bits of x that are `1`, put together. For what is
  numbered by bits, as places in a block are: `&111000` is the row of k alone.

For small numbers thresholds are the better choice: they can put any neighbours
together, and they cannot get beyond the end.

## 4. Numbers

```
Number lz, 1, 0!0001111000      # (pattern+base)*multiplier: 120
```

The first bit is the highest one. **What uses a number must limit it**: an optimizer
gets to both ends of what a pattern can be. Here the templates do so, with `N( name,
lowest, highest )` lines at their end, and the code uses `C1_N_lz` and so on.

## 5. Templates

`foo.inc` goes to `MOD/foo_p.inc` with `%M%` replaced by the prefix and `_`, and

| line | becomes |
|---|---|
| `MakeIndex a,b` | code that computes these indices, in int variables of the same names |
| `Table( T, %M%NAME, size );` | a member of the struct of `MOD/foo_h.inc` |

For each index there is `static const long long C1_z1_Volume`, how many rows it has: a
constant expression in the shipping build only. It is made by `tc_vmul`, which stays at
2^60 instead of wrapping around, so that a table that is too large is refused.

The struct, `C1_T`, has the tables, `C1_Init()` and `C1_Quit()`. With 1 as the second
argument of `idx2inc.pl` (the tuning build) tables are pointers to what `C1_Init()`
allocates; with 0 (the shipping build) they are arrays in the struct.

`mapping.inc` is what the generated code needs at run time: `mapping`, `masking`,
`pdesc`, `pmask`, `mdesc`, `mmask`, `tc_vmul`, `tc_clamp`, `tbl_n`, `tc_map`, `tc_unmap`.

## 6. To freeze a line

`!` at its start: it is compiled as it is and no optimizer finds it. For what matters
little, so that a search has less to do.

## 7. The families of jpegdiff

| file | prefix | what | used in |
|---|---|---|---|
| `cm1.idx` | `C1` | coefficients by their distance to a good prediction | `CoefModel`, jpgcm.inc |
| `cm2.idx` | `C2` | coefficients that are badly predicted or not at all | `CoefModel2`, jpgcm2.inc |
| `hd.idx` | `HD` | header bytes, steps of measured positions, displacements, what becomes of colours, which MCUs are not from file1, small numbers | `ByteModel`, `StepModel`, `TintModel`, jpgcore.inc |

What the variables are is at the top of each `.idx`. jpgcore.inc is compiled twice, in
the namespaces `plain` and `avx2`, and each has the whole `MOD/`. For the tuning build
there may be one place only where a pattern is, so `mk.sh` makes it with
`-march=haswell`, which leaves `avx2` alone.

All that the parameters lead to is integer and the same in both: with AVX2, products
have to fit 32 bits where the code says so. Limits in the templates are such that they
do; do not widen those without a look at the code.

The parameters are part of the format: a .dif can be restored only by a jpegdiff with
the same ones.

## 8. To tune them

To find how file2 is made of file1 takes seconds, and does not depend on these
parameters. So that is done once: a jpegdiff that `./mk.sh dump` makes writes what its
models get to code, and `jdtune.cpp` codes only that again.

```sh
./mk.sh dump ./jpegdiff-dump
JPEGDIFF_DUMP=d/01 ./jpegdiff-dump c a.jpg b.jpg d/01.dif     # d/01.cf, .hd, .pm; for each pair
ls d/*.pm | sed 's/\.pm$//;s/^/1 /' >list                     # "weight name" a line

./mk.sh jdtune ./jdtune
IDX/tune.py ./jdtune cm1 list -c other-list                   # writes export.!!!

perl IDX/import.pl IDX/cm1.idx export.!!! >t && mv t IDX/cm1.idx
./mk.sh mod && ./mk.sh check a.jpg b.jpg
```

* `$JPEGDIFF_BLOCKS` limits how many blocks of an image are dumped (8000; 0 for
  headers and parameters only).
* `jdtune -v` tells what each pair takes, `jdtune -p` also decodes it.
* Weights: with 1 for each, a few large pairs decide everything. size^-0.5 is a
  middle way between that and what a pair gains in %.
* `tune.py` moves bits and thresholds, and Numbers by steps; `-l` is what a context has
  to gain to be used. `-c` is a list that it only measures: if that does not get
  smaller too, the parameters learn these files and not their kind.
* A long image is not only more of a short one: what is learnt slowly only matters
  there, and what is nearly certain costs only there. Dump some whole
  (`JPEGDIFF_BLOCKS=100000000`), and write `name@N` in the list to code about N blocks
  of that one, where `-b` limits the others.
* `opt.pl` is pjpg's optimizer, for the same dumps: only bits, one at a time.
* Files must reach all that the parameters are about: thumbnails and copies of other
  quality, turned, edited, gray; and what cannot be predicted, for `cm2`.

## 9. To add a variable or a table

A variable: compute it in the code, add it to the arguments of the template's function
(or to those that it passes on), and add lines with patterns of zeros to the indices
where it may help. The .dif stays as it was; the optimizer finds out where it is of use.

A table: an `Index`, a `Table` line, and a `MakeIndex` for it in the template.

## 10. What goes wrong

* `MOD/` is an input of the build that is kept with the sources, so that perl is not
  needed. If it is older than `IDX/` it compiles, and codes differently: `./mk.sh mod`.
* A tuning build has to have live parameters: `mk.sh` looks for `!MAP!` in what it
  made. (`#include "../x.inc"` through a link to a directory is relative to where the
  link points to, and so finds the shipping `MOD/`.)
* The generated headers need `tc_clamp` and so on before them, and what they give is
  for what comes after.
