// famtune.cpp -- a family's dumps coded again (ttf-2's, for pjpg): what
// pjpg, built with -DPJPG_DUMP, wrote of a family as it compressed files
// (fam.inc for the stock families, jfam.inc for the value families), coded
// by the family as this binary has it -- the tuning build, whose "!MAP!"
// patterns IDX/ftune.py patches between runs. A trial of a family's
// parameters then costs a pass over its own decisions, not the compression
// of the files. Prints the coded size, in bytes (the ideal code length, as
// pjpg -v counts it).
//
//   ./mk.sh famtune             (the binary, ./famtune)
//   famtune FAMILY DUMP...      e.g. famtune ac dump/*/ac.dump
//   famtune FAMILY DUMP... -- DUMP...
//
// Dumps before a "--" are not counted: the family's counters' start is
// learnt of them (pjpg p's way, ptab.inc), its mixers' and SSEs' too in
// $FT_ROUNDS rounds (0) from prior.inc's, or, with $FT_PLAIN set, from the
// plain one (a mixer's contexts changed: its rows are others), and the others
// coded from it. So a context is judged with the start that it would have,
// on images that start has not seen. Without "--", a context whose tables
// are of another size than prior.inc's counters' start is coded with none;
// with $FT_PLAIN every one is, the mixers' and SSEs' too: on a par.
//
// Each dump file holds one or more archives (R), each coded from a fresh
// state, as pjpg codes each archive.

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <pthread.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#else
#include <io.h>
#include <windows.h>
#endif
#if defined(__AVX2__)
#include <immintrin.h>
#endif

#define PJ_TUNING  // (the families' parameters are no constants here)
#define PJ_CELLS_ONLY  // (the counters' pass codes nothing: fam.inc, jfam.inc)
// (the coder's bytes go through a coroutine's output, rcio.inc)
#include "../Lib3/common.inc"
#include "../Lib3/coro3b.inc"

#include "../err.inc"
#include "../mem.inc"
#include "../thr.inc"
#include "../cmbase.inc"
#include "../rcio.inc"
#include "../rc.inc"
namespace pjpg_fw {
#include "../tables.inc"
}
#include "../cm.inc"
#include "../mapping.inc"
#include "../kalman.inc"
#include "../acnt.inc"
#include "../ptab.inc"
#include "../fam.inc"
#include "../bm.inc"
// the level's families, inside the namespace as pjpg.inc includes them
namespace pj {
using namespace pjpg_fw;
using pjpg_fw::byte;
using pjpg_fw::word;
using pjpg_fw::uint;
using pjpg_fw::Min;
using pjpg_fw::Max;
#include "../famvars.inc"
#include "../jfam.inc"
// (version 156: a value's learnt logits, jbank.inc's, are the dump's)
struct jlgt {
  i32 sign;
};
static i32 jlgt_up(jlgt&, int) { return 0; }  // (a decompressor's)
static i32 jlgt_sign(const i16*, int, const jzx& z) { return z.l->sign; }
#include "../levels.inc"
#include "../prior.inc"
typedef LvDefault FtLv;
}  // namespace pj

using namespace pjpg_fw;
using namespace pj;

namespace {

// the file fn's bytes, into d
void slurp(const char* fn, Buf<char>& d) {
  FILE* f = fopen(fn, "rb");
  if (!f) err_raise("cannot read %s", fn);
  d.clear();
  char buf[1 << 16];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) d.append(buf, n);
  fclose(f);
}

// a hint's state from a dump (0-4: the rows of 5 it picks in Z, ZM and the
// final mixer's)
int hint_state(const char*& p, const char* e) {
  i64 hs = tc_dump_get(p, e);
  if (hs < 0 || hs > 4) err_raise("a hint state of %" PRId64 " in a dump", hs);
  return (int)hs;
}

// what the family starts from (each table's first): prior.inc's, or the
// learnt; the plain one for mixers or SSEs of other contexts than prior.inc's
struct Start {
  PriorTrain T;
  template <class F>
  void prime(F* f) {
    if (T.jp[0].on && T.jp[0].cur.size() != F::prior_n()) {
      PriorTab* const t[3] = {&T.jp[0], &T.jc[0], &T.ja[0]};
      for (PriorTab* p : t) p->on = false, p->cur.clear();
    }
    f->prime(T.jp[0].ref(), T.jc[0].ref());
    if (!T.cells) f->prime_cells(T.jk[0].ref());
  }
  template <class F>
  void prime_sse(F* f) {
    if (T.ja[0].on && T.ja[0].cur.size() != F::prior_an()) T.ja[0].on = false, T.ja[0].cur.clear();
    f->prime_sse(T.ja[0].ref());
  }
  template <class P, class Q, class A, class K>
  void Init(P jp, Q jc, A ja, K jk, sz cells) {
    memset((void*)this, 0, sizeof *this);
    T.g.open();
    T.jp[0].Init("jp", false, 8, 0), T.jp[0].from(jp), T.jp[0].fix = !T.jp[0].on;
    T.jc[0].Init("jc", false, 6, 0), T.jc[0].from(jc), T.jc[0].fix = !T.jc[0].on;
    T.ja[0].Init("ja", true, 8, 307), T.ja[0].from(ja), T.ja[0].fix = !T.ja[0].on;
    // (none where a context has changed its tables' size)
    T.jk[0].Init("jk", jk, jp.p ? cells : 0, getenv("FT_PLAIN") != nullptr);
    PriorTab* const t[3] = {&T.jp[0], &T.jc[0], &T.ja[0]};
    for (PriorTab* p : t)
      if (getenv("FT_PLAIN")) p->on = false, p->cur.clear();
  }
};
Start g_start;

// One family's dumps, as Model codes them: its tables mapped fresh at each
// archive (zero, as tc_table maps them), the hint's counters made at once
// (code() makes them at its first hint, zero too); the family of bytes by
// its own class (bm.inc), as tc_fam_of picks it
template <class C>
void replay(char** files, int n, tc_rc<0>& rc) {
  typedef typename tc_fam_of<0, C>::type F;
  static const int any = 0;  // (prpa only set: what bitm() asks of it)
  F* f = nullptr;              // the family (the last stream's), on zeroed pages
  typename C::T* t = nullptr;  // its tables
  typename C::V D;
  tcx X{};
  Buf<char> d;
  d.Init();
  for (int i = 0; i < n; i++) {
    slurp(files[i], d);
    const char *p = d.data(), *e = p + d.size();
    while (p < e) {
      char tag = *p++;
      if (tag == 'R') {
        if (f) f->Quit(), tc_unmap(f, sizeof(F));
        if (t) C::quit(t), tc_unmap(t, sizeof(typename C::T));
        t = (typename C::T*)tc_map(sizeof(typename C::T));
        C::init(t);
        f = (F*)tc_map(sizeof(F), "a family");
        f->Init();
        f->wire(t, &rc);
        if constexpr (C::ND != 256) {
          f->Z.fill(C::kT * (sz)C::ND * 5, cm_cnt2{});
          f->ZM.fill(C::kT * (sz)C::MND * 5, cm_cnt{});
        }
        continue;
      }
      if (!f) err_raise("a dump that does not start with a stream");
      switch (tag) {
        case 'P':  // (archive version 29 on: the trained start, prior.inc)
          if (tc_dump_get(p, e))
            g_start.prime(f);
          else  // (the plain one)
            f->prime(prior_ref(nullptr), prior_ref(nullptr));
          if (prior_train) f->learn(&prior_train->jp[0], &prior_train->jc[0]), f->learn_cells(&prior_train->jk[0]);
          break;
        case 'M': {
          int* v = reinterpret_cast<int*>(&D);
          for (size_t k = 0; k < sizeof D / sizeof(int); k++) v[k] = (int)tc_dump_get(p, e);
          C::make(D, X);
          break;
        }
        case 'S':
          f->select(X);
          break;
        case 'Z': {  // the input's size class (a family of bytes: its slots)
          i64 c = tc_dump_get(p, e);  // (and from version 119 the slots' least bits, times 256)
          if (c < 0 || (c & 255) > 64) err_raise("a size class of %" PRId64 " in a dump", c);
          if (c >> 8)
            f->size_class((int)(c & 255), false, (int)(c >> 8));
          else
            f->size_class((int)c);
          if constexpr (C::ND == 256) f->reserve(~(sz)0 >> 1, true);  // (as for a long run of bytes: its pages made at once)
          break;
        }
        case 'B': {
          int node = (int)tc_dump_get(p, e), b = (int)tc_dump_get(p, e);
          f->prp = (int)tc_dump_get(p, e);
          f->prpa = nullptr;
          f->hs = hint_state(p, e);
          f->bit(node, b);  // (its node checked: a dump of another shape fails, not writes past a table)
          break;
        }
        case 'm': {
          int nb = (int)tc_dump_get(p, e), q = (int)tc_dump_get(p, e), b = (int)tc_dump_get(p, e);
          f->hs = hint_state(p, e);
          f->prp = (int)tc_dump_get(p, e);
          f->prpa = tc_dump_get(p, e) ? &any : nullptr;
          u64 pref = (u64)tc_dump_get(p, e);
          f->bitm(tc_node_man(nb, q, pref, C::mt), b);
          break;
        }
        case 'G': {
          u32 sc = (u32)tc_dump_get(p, e);
          f->sign(sc, (int)tc_dump_get(p, e));
          break;
        }
        default:
          err_raise("a broken dump (%s)", files[i]);
      }
    }
  }
  if (f) f->Quit(), tc_unmap(f, sizeof(F));
  if (t) C::quit(t), tc_unmap(t, sizeof(typename C::T));
  d.Quit();
}

// A value family's dumps (jfam.inc), as JModel codes them: its tables
// mapped fresh at each archive, its mixers and SSEs made anew
template <class C>
void vreplay(char** files, int n, tc_rc<0>& rc) {
  typedef jv_fam<0, C> F;
  F* f = nullptr;
  typename C::T* t = nullptr;
  typename C::V D;
  jzx z{};  // (version 151: a value's predictions)
  jlgt l{};
  z.l = &l;
  Buf<char> d;
  d.Init();
  for (int i = 0; i < n; i++) {
    slurp(files[i], d);
    const char *p = d.data(), *e = p + d.size();
    while (p < e) {
      char tag = *p++;
      if (tag == 'R') {
        if (f) f->Quit(), tc_unmap(f, sizeof(F));
        if (t) C::quit(t), tc_unmap(t, sizeof(typename C::T));
        t = (typename C::T*)tc_map(sizeof(typename C::T));
        C::init(t);
        f = (F*)tc_map(sizeof(F), "a family");
        f->Init();
        f->wire(t, &rc);
        f->zx = &z;
        continue;
      }
      if (!f) err_raise("a dump that does not start with a stream");
      switch (tag) {
        case 'P':
          g_start.prime(f);
          g_start.prime_sse(f);
          if (prior_train) f->learn(&prior_train->jp[0], &prior_train->jc[0], &prior_train->ja[0]), f->learn_cells(&prior_train->jk[0]);
          break;
        case 'C': {
          tc_dump_get(p, e);  // (before version 153 the tables' bits by the image's size)
          f->lay();
          break;
        }
        case 'M': {
          int* v = reinterpret_cast<int*>(&D);
          for (size_t k = 0; k < sizeof D / sizeof(int); k++) v[k] = (int)tc_dump_get(p, e);
          f->make_select(D);
          break;
        }
        case 'F': f->forms(tc_dump_get(p, e) != 0); break;  // (version 151: a plane's forms, and a value's predictions)
        case 'X': {
          const i64 j = tc_dump_get(p, e);
          if (j < 0 || j > 7) err_raise("prediction %" PRId64 " of a value in a dump", j);
          z.mu[j] = (i32)tc_dump_get(p, e);
          z.t[j] = (u32)tc_dump_get(p, e);
          break;
        }
        case 'L':
          for (i32& k : z.lg) k = (i32)tc_dump_get(p, e);
          l.sign = (i32)tc_dump_get(p, e), f->zl = &z;
          break;
        case 'V': {
          i32 a[6];
          for (int k = 0; k < 6; k++) a[k] = (i32)tc_dump_get(p, e);
          f->value(a[0], a[1] != 0, a[2], a[3], a[4], a[5]);
          f->zl = nullptr;
          break;
        }
        default:
          err_raise("a broken dump (%s)", files[i]);
      }
    }
  }
  if (f) f->Quit(), tc_unmap(f, sizeof(F));
  if (t) C::quit(t), tc_unmap(t, sizeof(typename C::T));
  d.Quit();
}

// The replay as a coroutine, as the model codes (its coder is a coroutine's,
// rcio.inc), whose output main() throws away: what counts is the size -v
// counts (tc_bits, stage 0 throughout)
struct Replay : tc_rc<0> {
  char** argv;
  int argc;
  bool failed;
  char err[256];  // (failed) why
  void Init(int c, char** v) {
    coro_init();
    tc_rc<0>::Init();
    argc = c, argv = v;
    failed = false;
    err[0] = 0;
  }
  // the family's start learnt, where dumps are given for it, and the others
  // coded: bits0 those before
  u64 bits0;
  template <class C, class F, class P, class Q, class A, class K>
  void run(F* replay, sz cells, P jp, Q jc, A ja, K jk) {
    g_start.Init(jp, jc, ja, jk, cells);
    PriorTrain& T = g_start.T;
    char** f = argv + 2;
    int n = argc - 2, m = 0;
    while (m < n && strcmp(f[m], "--")) m++;
    if (m < n) {
      const char* e = getenv("FT_ROUNDS");
      prior_train = &T, T.learn = T.cells = true;
      replay(f, m, *this), T.jk[0].next(), T.cells = false;
      for (int r = e ? atoi(e) : 0; r > 0; r--) replay(f, m, *this), T.jp[0].next(), T.jc[0].next(true), T.ja[0].next();
      prior_train = nullptr;
      f += m + 1, n -= m + 1;
    }
    bits0 = tc_bits[0];
    replay(f, n, *this);
  }
  void do_process() {
    io_init();
    ErrTrap t;  // (an error: err.inc)
    if (!setjmp(t.jb)) {
      err_push(t);
      rc_Init();
#define FT_FAM(F) !strcmp(argv[1], #F) ? run<FtLv::F>(replay<FtLv::F>, tc_fam_of<0, FtLv::F>::type::cells_n(), prior_ref(jp_##F), prior_ref(jc_##F), prior_ref(nullptr), prior_ref(jk_##F)) :
#define FT_VFAM2(F, G) !strcmp(argv[1], #F) ? run<FtLv::F>(vreplay<FtLv::F>, jv_fam<0, FtLv::F>::cells_n(), prior_ref(jp_##F), prior_ref(jc_##F), prior_ref(ja_##G), prior_ref(jk_##F)) :
#define FT_VFAM1(F, G) FT_VFAM2(F, G)
#define FT_VFAM(F) FT_VFAM1(F, PJ_SSE_##F)
      PJ_FAMS(FT_FAM) PJ_VFAMS(FT_VFAM) err_raise("no family %s", argv[1]);
#undef FT_FAM
#undef FT_VFAM
#undef FT_VFAM1
#undef FT_VFAM2
      err_pop(t);
    } else {
      failed = true;
      snprintf(err, sizeof err, "%s", t.why);
    }
    for (;;) yield(static_cast<Coroutine*>(this), failed ? 3 : 0);
  }
};

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: famtune FAMILY DUMP...   (level -%d)\n", FtLv::id);
    return 2;
  }
  // (on pages of its own, zeroed: a coroutine's jmp_bufs are aligned)
  Replay* r = (Replay*)tc_map(sizeof(Replay), "the replay");
  static uint8_t out[1 << 16];
  r->Init(argc, argv);
  r->tc_verbose = true;
  r->addout(out, sizeof out);
  while (r->coro_call(r) == 2) r->addout(out, sizeof out);
  if (r->failed) {
    fprintf(stderr, "famtune: %s\n", r->err);
    return 1;
  }
  printf("%.3f\n", (double)(r->tc_bits[0] - r->bits0) / 65536 / 8);
  return 0;
}
