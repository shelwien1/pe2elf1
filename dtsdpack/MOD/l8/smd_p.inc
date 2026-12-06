/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l8: a family's index builder,
    the tables its indices address and its configuration class, at level -8.  Copied through
    into MOD/l8/<family>_p.inc with the family's name and prefix in place of their markers and
    `MakeIndex` by the statements that build the indices, and the Table() lines lifted out into
    the struct in MOD/l8/<family>_h.inc.  Edit this file and the .idx, not MOD/; ../../mk.sh
    regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs, `_W`, `_W2` and `_W3`
    the three mixers (selected by indices m, w and s) and `_WF` the one that mixes them (by index
    x and node since format 234, by node and the state of code()'s hint before), `_MT` and `_WM`
    the mantissa plane and its mixer, `_G` the sign counters.  Each is M_smd_ND (or M_smd_MND)
    rows deep per context: where a decision sits among the family's nodes is context without
    being a variable.  */

void D8_smd_make( const M_smd_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g, x;
  M_smd_VARS(M_LOCAL)

  a = 0;
  a = a*2 + (((pk)>0+(1-1)));
  a = a*3 + (((nr)>7+(1-1))+((nr)>8+(1-1)));
  a = a*7 + D8_smd_a_nl[__min(15,__max(0,(nl)-(1-1)))];

  b = 0;
  b = b*2 + (((pk)>0+(1-1)));
  b = b*8 + D8_smd_b_ab[__min(27,__max(0,(ab)-(1-1)))];
  b = b*10 + D8_smd_b_ql[__min(21,__max(0,(ql)-(1-1)))];

  c = 0;
  c = c*3 + (((hm)>0+(1-1))+((hm)>1+(1-1)));

  d = 0;
  d = d*2 + (((pk)>0+(1-1)));
  d = d*12 + D8_smd_d_ab[__min(27,__max(0,(ab)-(1-1)))];
  d = d*10 + D8_smd_d_m1[__min(22,__max(0,(m1)-(1-1)))];

  e = 0;
  e = e*2 + (((pk)>0+(1-1)));
  e = e*4 + D8_smd_e_ab[__min(27,__max(0,(ab)-(1-1)))];
  e = e*9 + D8_smd_e_m1[__min(22,__max(0,(m1)-(1-1)))];
  e = e*13 + D8_smd_e_m2[__min(22,__max(0,(m2)-(1-1)))];

  h = 0;
  h = h*11 + D8_smd_h_ab[__min(27,__max(0,(ab)-(1-1)))];
  h = h*2 + (((nr)>0+(1-1)));

  i = 0;
  i = i*2 + (((pk)>0+(1-1)));
  i = i*8 + D8_smd_i_ab[__min(27,__max(0,(ab)-(1-1)))];
  i = i*2 + (((pm)>0+(1-1)));

  j = 0;
  j = j*2 + (((pk)>0+(1-1)));
  j = j*11 + D8_smd_j_ab[__min(27,__max(0,(ab)-(1-1)))];
  j = j*6 + D8_smd_j_bd[__min(31,__max(0,(bd)-(1-1)))];

  k = 0;
  k = k*2 + (((pk)>0+(1-1)));
  k = k*9 + D8_smd_k_nr[__min(15,__max(0,(nr)-(1-1)))];
  k = k*2 + (((pm)>0+(1-1)));

  l = 0;
  l = l*2 + (((pk)>0+(1-1)));
  l = l*9 + D8_smd_l_nl[__min(15,__max(0,(nl)-(1-1)))];
  l = l*13 + D8_smd_l_ab[__min(27,__max(0,(ab)-(1-1)))];

  s = 0;
  s = s*2 + (((nr)>8+(1-1)));
  s = s*11 + D8_smd_s_nl[__min(15,__max(0,(nl)-(1-1)))];

  f = 0;
  f = f*6 + D8_smd_f_nl[__min(15,__max(0,(nl)-(1-1)))];
  f = f*6 + D8_smd_f_nr[__min(15,__max(0,(nr)-(1-1)))];

  m = 0;

  w = 0;
  w = w*4 + D8_smd_w_nl[__min(15,__max(0,(nl)-(1-1)))];

  t = 0;
  t = t*13 + D8_smd_t_ab[__min(27,__max(0,(ab)-(1-1)))];

  n = 0;
  n = n*28 + D8_smd_n_ab[__min(27,__max(0,(ab)-(1-1)))];

  g = 0;

  x = 0;
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;  X.x = x;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C8_smd
#define FC_PFX D8_smd_
#define FC_FAM smd
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
