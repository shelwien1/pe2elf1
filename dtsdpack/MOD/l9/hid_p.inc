/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l9: a family's index builder,
    the tables its indices address and its configuration class, at level -9.  Copied through
    into MOD/l9/<family>_p.inc with the family's name and prefix in place of their markers and
    `MakeIndex` by the statements that build the indices, and the Table() lines lifted out into
    the struct in MOD/l9/<family>_h.inc.  Edit this file and the .idx, not MOD/; ../../mk.sh
    regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs, `_W`, `_W2` and `_W3`
    the three mixers (selected by indices m, w and s) and `_WF` the one that mixes them (by index
    x and node since format 234, by node and the state of code()'s hint before), `_MT` and `_WM`
    the mantissa plane and its mixer, `_G` the sign counters.  Each is M_hid_ND (or M_hid_MND)
    rows deep per context: where a decision sits among the family's nodes is context without
    being a variable.  */

void D9_hid_make( const M_hid_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g, x;
  M_hid_VARS(M_LOCAL)

  a = 0;
  a = a*17 + D9_hid_a_lk[__min(16,__max(0,(lk)-(1-1)))];

  b = 0;
  b = b*11 + D9_hid_b_nr[__min(15,__max(0,(nr)-(1-1)))];
  b = b*12 + D9_hid_b_nl[__min(15,__max(0,(nl)-(1-1)))];
  b = b*3 + (((pm)>0+(1-1))+((pm)>1+(1-1)));
  b = b*17 + D9_hid_b_lj[__min(16,__max(0,(lj)-(1-1)))];

  c = 0;
  c = c*2 + (((nr)>0+(1-1)));
  c = c*3 + (((hm)>0+(1-1))+((hm)>1+(1-1)));
  c = c*17 + D9_hid_c_lk[__min(16,__max(0,(lk)-(1-1)))];

  d = 0;
  d = d*5 + D9_hid_d_nl[__min(15,__max(0,(nl)-(1-1)))];
  d = d*2 + (((hm)>0+(1-1)));

  e = 0;
  e = e*2 + (((nr)>0+(1-1)));
  e = e*17 + D9_hid_e_ab[__min(27,__max(0,(ab)-(1-1)))];

  h = 0;
  h = h*5 + D9_hid_h_nl[__min(15,__max(0,(nl)-(1-1)))];
  h = h*11 + D9_hid_h_ab[__min(27,__max(0,(ab)-(1-1)))];

  i = 0;
  i = i*4 + D9_hid_i_nr[__min(15,__max(0,(nr)-(1-1)))];
  i = i*6 + D9_hid_i_nl[__min(15,__max(0,(nl)-(1-1)))];
  i = i*3 + (((hm)>0+(1-1))+((hm)>1+(1-1)));

  j = 0;
  j = j*6 + D9_hid_j_nr[__min(15,__max(0,(nr)-(1-1)))];
  j = j*12 + D9_hid_j_ql[__min(21,__max(0,(ql)-(1-1)))];

  k = 0;
  k = k*3 + (((nl)>7+(1-1))+((nl)>8+(1-1)));
  k = k*10 + D9_hid_k_ql[__min(21,__max(0,(ql)-(1-1)))];
  k = k*3 + (((pm)>0+(1-1))+((pm)>1+(1-1)));

  l = 0;
  l = l*7 + D9_hid_l_nr[__min(15,__max(0,(nr)-(1-1)))];
  l = l*8 + D9_hid_l_nl[__min(15,__max(0,(nl)-(1-1)))];
  l = l*9 + D9_hid_l_ab[__min(27,__max(0,(ab)-(1-1)))];
  l = l*17 + D9_hid_l_lj[__min(16,__max(0,(lj)-(1-1)))];

  s = 0;
  s = s*5 + D9_hid_s_nr[__min(15,__max(0,(nr)-(1-1)))];
  s = s*3 + (((nl)>4+(1-1))+((nl)>11+(1-1)));

  f = 0;
  f = f*2 + (((nr)>13+(1-1)));
  f = f*5 + D9_hid_f_nl[__min(15,__max(0,(nl)-(1-1)))];

  m = 0;
  m = m*5 + D9_hid_m_nl[__min(15,__max(0,(nl)-(1-1)))];

  w = 0;
  w = w*3 + (((nr)>5+(1-1))+((nr)>14+(1-1)));

  t = 0;
  t = t*3 + (((pm)>0+(1-1))+((pm)>1+(1-1)));

  n = 0;
  n = n*3 + (((pm)>0+(1-1))+((pm)>1+(1-1)));

  g = 0;
  g = g*3 + (((pm)>0+(1-1))+((pm)>1+(1-1)));

  x = 0;
  x = x*4 + D9_hid_x_nl[__min(15,__max(0,(nl)-(1-1)))];
  x = x*3 + (((pm)>0+(1-1))+((pm)>1+(1-1)));
  x = x*16 + D9_hid_x_ab[__min(27,__max(0,(ab)-(1-1)))];
  x = x*8 + D9_hid_x_ql[__min(21,__max(0,(ql)-(1-1)))];
  x = x*17 + D9_hid_x_lk[__min(16,__max(0,(lk)-(1-1)))];
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;  X.x = x;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C9_hid
#define FC_PFX D9_hid_
#define FC_FAM hid
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
