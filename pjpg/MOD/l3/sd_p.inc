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
    the sign counters.  Each is H_sd_ND (or H_sd_MND) rows deep per
    context: where a decision sits among the family's nodes is context
    without being a variable.  */

void H3_sd_make( const H_sd_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g;
  H_sd_VARS(H_LOCAL)

  a = 0;
  a = a*4 + H3_sd_a_kind[__min(3,__max(0,(kind)-(1-1)))];
  a = a*8 + H3_sd_a_aux[__min(7,__max(0,(aux)-(1-1)))];

  b = 0;
  b = b*4 + H3_sd_b_kind[__min(3,__max(0,(kind)-(1-1)))];
  b = b*4 + H3_sd_b_hist[__min(3,__max(0,(hist)-(1-1)))];

  c = 0;
  c = c*4 + H3_sd_c_kind[__min(3,__max(0,(kind)-(1-1)))];
  c = c*8 + H3_sd_c_aux[__min(7,__max(0,(aux)-(1-1)))];
  c = c*4 + H3_sd_c_hist[__min(3,__max(0,(hist)-(1-1)))];

  d = 0;
  d = d*4 + H3_sd_d_kind[__min(3,__max(0,(kind)-(1-1)))];
  d = d*5 + H3_sd_d_sk[__min(4,__max(0,(sk)-(1-1)))];

  e = 0;
  e = e*4 + H3_sd_e_kind[__min(3,__max(0,(kind)-(1-1)))];
  e = e*8 + H3_sd_e_aux[__min(7,__max(0,(aux)-(1-1)))];
  e = e*5 + H3_sd_e_sk[__min(4,__max(0,(sk)-(1-1)))];

  h = 0;
  h = h*4 + H3_sd_h_kind[__min(3,__max(0,(kind)-(1-1)))];

  i = 0;
  i = i*4 + H3_sd_i_kind[__min(3,__max(0,(kind)-(1-1)))];
  i = i*4 + H3_sd_i_hist[__min(3,__max(0,(hist)-(1-1)))];
  i = i*5 + H3_sd_i_sk[__min(4,__max(0,(sk)-(1-1)))];

  j = 0;
  j = j*4 + H3_sd_j_kind[__min(3,__max(0,(kind)-(1-1)))];
  j = j*8 + H3_sd_j_aux[__min(7,__max(0,(aux)-(1-1)))];
  j = j*4 + H3_sd_j_hist[__min(3,__max(0,(hist)-(1-1)))];
  j = j*5 + H3_sd_j_sk[__min(4,__max(0,(sk)-(1-1)))];

  k = 0;
  k = k*4 + H3_sd_k_kind[__min(3,__max(0,(kind)-(1-1)))];
  k = k*2 + (((hist)>0+(1-1)));

  l = 0;
  l = l*4 + H3_sd_l_kind[__min(3,__max(0,(kind)-(1-1)))];
  l = l*2 + (((sk)>0+(1-1)));

  s = 0;
  s = s*4 + H3_sd_s_kind[__min(3,__max(0,(kind)-(1-1)))];
  s = s*8 + H3_sd_s_aux[__min(7,__max(0,(aux)-(1-1)))];

  f = 0;
  f = f*4 + H3_sd_f_kind[__min(3,__max(0,(kind)-(1-1)))];
  f = f*4 + H3_sd_f_hist[__min(3,__max(0,(hist)-(1-1)))];

  m = 0;
  m = m*4 + H3_sd_m_kind[__min(3,__max(0,(kind)-(1-1)))];

  w = 0;
  w = w*4 + H3_sd_w_kind[__min(3,__max(0,(kind)-(1-1)))];
  w = w*5 + H3_sd_w_sk[__min(4,__max(0,(sk)-(1-1)))];

  t = 0;

  n = 0;

  g = 0;
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C3_sd
#define FC_PFX H3_sd_
#define FC_FAM sd
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
