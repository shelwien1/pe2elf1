/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l9: a family's index builder,
    the tables its indices address and its configuration class, at level -9.  Copied through
    into MOD/l9/<family>_p.inc with the family's name and prefix in place of their markers and
    `MakeIndex` by the statements that build the indices, and the Table() lines lifted out into
    the struct in MOD/l9/<family>_h.inc.  Edit this file and the .idx, not MOD/; ../../mk.sh
    regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs, `_W`, `_W2` and `_W3`
    the three mixers (selected by indices m, w and s) and `_WF` the one that mixes them (by index
    x and node since format 234, by node and the state of code()'s hint before), `_MT` and `_WM`
    the mantissa plane and its mixer, `_G` the sign counters.  Each is M_smd_ND (or M_smd_MND)
    rows deep per context: where a decision sits among the family's nodes is context without
    being a variable.  */

void D9_smd_make( const M_smd_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g, x;
  M_smd_VARS(M_LOCAL)

  a = 0;
  a = a*3 + (((nr)>6+(1-1))+((nr)>7+(1-1)));
  a = a*5 + D9_smd_a_nl[__min(15,__max(0,(nl)-(1-1)))];

  b = 0;
  b = b*2 + (((pk)>0+(1-1)));
  b = b*11 + D9_smd_b_ab[__min(27,__max(0,(ab)-(1-1)))];
  b = b*12 + D9_smd_b_ql[__min(21,__max(0,(ql)-(1-1)))];

  c = 0;
  c = c*2 + (((pk)>0+(1-1)));
  c = c*3 + (((hm)>0+(1-1))+((hm)>1+(1-1)));

  d = 0;
  d = d*2 + (((pk)>0+(1-1)));
  d = d*6 + D9_smd_d_ab[__min(27,__max(0,(ab)-(1-1)))];
  d = d*8 + D9_smd_d_m1[__min(22,__max(0,(m1)-(1-1)))];

  e = 0;
  e = e*2 + (((pk)>0+(1-1)));
  e = e*5 + D9_smd_e_ab[__min(27,__max(0,(ab)-(1-1)))];
  e = e*8 + D9_smd_e_m1[__min(22,__max(0,(m1)-(1-1)))];
  e = e*11 + D9_smd_e_m2[__min(22,__max(0,(m2)-(1-1)))];

  h = 0;
  h = h*13 + D9_smd_h_ab[__min(27,__max(0,(ab)-(1-1)))];
  h = h*4 + D9_smd_h_nr[__min(15,__max(0,(nr)-(1-1)))];

  i = 0;
  i = i*12 + D9_smd_i_ab[__min(27,__max(0,(ab)-(1-1)))];
  i = i*2 + (((hw)>1+(1-1)));
  i = i*2 + (((pm)>0+(1-1)));

  j = 0;
  j = j*2 + (((pk)>0+(1-1)));
  j = j*13 + D9_smd_j_ab[__min(27,__max(0,(ab)-(1-1)))];
  j = j*20 + D9_smd_j_bd[__min(31,__max(0,(bd)-(1-1)))];

  k = 0;
  k = k*5 + D9_smd_k_nr[__min(15,__max(0,(nr)-(1-1)))];
  k = k*2 + (((pm)>0+(1-1)));

  l = 0;
  l = l*2 + (((pk)>0+(1-1)));
  l = l*8 + D9_smd_l_nl[__min(15,__max(0,(nl)-(1-1)))];
  l = l*15 + D9_smd_l_ab[__min(27,__max(0,(ab)-(1-1)))];

  s = 0;
  s = s*7 + D9_smd_s_nr[__min(15,__max(0,(nr)-(1-1)))];
  s = s*8 + D9_smd_s_nl[__min(15,__max(0,(nl)-(1-1)))];

  f = 0;
  f = f*8 + D9_smd_f_nl[__min(15,__max(0,(nl)-(1-1)))];
  f = f*4 + D9_smd_f_nr[__min(15,__max(0,(nr)-(1-1)))];

  m = 0;
  m = m*2 + (((pk)>0+(1-1)));
  m = m*3 + (((nr)>1+(1-1))+((nr)>4+(1-1)));

  w = 0;

  t = 0;
  t = t*15 + D9_smd_t_ab[__min(27,__max(0,(ab)-(1-1)))];

  n = 0;
  n = n*28 + D9_smd_n_ab[__min(27,__max(0,(ab)-(1-1)))];

  g = 0;

  x = 0;
  x = x*2 + (((pk)>0+(1-1)));
  x = x*2 + (((nr)>2+(1-1)));
  x = x*3 + (((nl)>1+(1-1))+((nl)>2+(1-1)));
  x = x*13 + D9_smd_x_ab[__min(27,__max(0,(ab)-(1-1)))];
  x = x*11 + D9_smd_x_ql[__min(21,__max(0,(ql)-(1-1)))];
  x = x*2 + (((m1)>0+(1-1)));
  x = x*2 + (((pm)>0+(1-1)));
  x = x*4 + D9_smd_x_bd[__min(31,__max(0,(bd)-(1-1)))];
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;  X.x = x;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C9_smd
#define FC_PFX D9_smd_
#define FC_FAM smd
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
