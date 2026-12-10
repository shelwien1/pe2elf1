/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l3: a
    family's index builder, the tables its indices address and its
    configuration class, at level 3.  Copied through
    into MOD/l3/<family>_p.inc with the family's name and prefix in place
    of their markers and `MakeIndex` by the statements that build the
    indices, and the Table() lines lifted out into the struct in
    MOD/l3/<family>_h.inc.  Edit this file and the .idx, not MOD/;
    ../../mk.sh regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs,
    `_W`, `_W2` and `_W3` the three mixers (selected by indices m, w and
    s) and `_WF` the one that mixes them (by node and the state of
    code()'s hint), `_MT` and `_WM` the mantissa plane and its mixer, `_G`
    the sign counters.  Each is H_ne_ND (or H_ne_MND) rows deep per
    context: where a decision sits among the family's nodes is context
    without being a variable.  */

void H3_ne_make( const H_ne_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g;
  H_ne_VARS(H_LOCAL)

  a = 0;
  a = a*2 + (((edge)>0+(1-1)));
  a = a*12 + H3_ne_a_nz[__min(27,__max(0,(nz)-(1-1)))];
  a = a*8 + H3_ne_a_nbc[__min(7,__max(0,(nbc)-(1-1)))];
  a = a*2 + (((hn)>0+(1-1)));
  a = a*2 + (((cls)>0+(1-1)));

  b = 0;
  b = b*2 + (((edge)>0+(1-1)));
  b = b*8 + H3_ne_b_npred[__min(7,__max(0,(npred)-(1-1)))];
  b = (b<<4) + (((spred)&15)); // 1111
  b = b*2 + (((cls)>0+(1-1)));

  c = 0;
  c = c*2 + (((edge)>0+(1-1)));
  c = c*8 + H3_ne_c_nbc[__min(7,__max(0,(nbc)-(1-1)))];
  c = c*8 + H3_ne_c_npred[__min(7,__max(0,(npred)-(1-1)))];
  c = c*2 + (((cls)>0+(1-1)));

  d = 0;
  d = d*2 + (((edge)>0+(1-1)));
  d = d*8 + H3_ne_d_nzt[__min(7,__max(0,(nzt)-(1-1)))];
  d = d*12 + H3_ne_d_nz[__min(27,__max(0,(nz)-(1-1)))];
  d = d*2 + (((cls)>0+(1-1)));

  e = 0;
  e = e*2 + (((edge)>0+(1-1)));
  e = (e<<4) + (((act)&15)); // 1111
  e = e*8 + H3_ne_e_npred[__min(7,__max(0,(npred)-(1-1)))];
  e = e*2 + (((cls)>0+(1-1)));

  h = 0;
  h = h*2 + (((edge)>0+(1-1)));
  h = h*8 + H3_ne_h_nbc[__min(7,__max(0,(nbc)-(1-1)))];
  h = h*8 + H3_ne_h_nzt[__min(7,__max(0,(nzt)-(1-1)))];
  h = h*2 + (((hn)>0+(1-1)));
  h = h*2 + (((cls)>0+(1-1)));

  i = 0;
  i = i*2 + (((edge)>0+(1-1)));
  i = i*50 + H3_ne_i_nz[__min(49,__max(0,(nz)-(1-1)))];
  i = i*2 + (((cls)>0+(1-1)));

  j = 0;
  j = j*2 + (((edge)>0+(1-1)));
  j = j*8 + H3_ne_j_npred[__min(7,__max(0,(npred)-(1-1)))];
  j = j*8 + H3_ne_j_nzt[__min(7,__max(0,(nzt)-(1-1)))];
  j = j*2 + (((cls)>0+(1-1)));

  k = 0;
  k = k*2 + (((edge)>0+(1-1)));
  k = (k<<4) + (((act)&15)); // 1111
  k = k*8 + H3_ne_k_nbc[__min(7,__max(0,(nbc)-(1-1)))];
  k = k*2 + (((cls)>0+(1-1)));

  l = 0;
  l = l*2 + (((edge)>0+(1-1)));
  l = (l<<4) + (((spred)&15)); // 1111
  l = l*12 + H3_ne_l_nz[__min(27,__max(0,(nz)-(1-1)))];
  l = l*2 + (((cls)>0+(1-1)));

  s = 0;
  s = s*2 + (((edge)>0+(1-1)));
  s = s*8 + H3_ne_s_npred[__min(7,__max(0,(npred)-(1-1)))];
  s = s*2 + (((cls)>0+(1-1)));

  f = 0;
  f = f*2 + (((edge)>0+(1-1)));
  f = f*4 + H3_ne_f_npred[__min(3,__max(0,(npred)-(1-1)))];

  m = 0;
  m = m*2 + (((edge)>0+(1-1)));
  m = m*2 + (((cls)>0+(1-1)));

  w = 0;
  w = w*2 + (((edge)>0+(1-1)));
  w = w*8 + H3_ne_w_nbc[__min(7,__max(0,(nbc)-(1-1)))];
  w = w*2 + (((cls)>0+(1-1)));

  t = 0;

  n = 0;

  g = 0;
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C3_ne
#define FC_PFX H3_ne_
#define FC_FAM ne
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
