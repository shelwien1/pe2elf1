/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l9: a family's index builder,
    the tables its indices address and its configuration class, at level -9.  Copied through
    into MOD/l9/<family>_p.inc with the family's name and prefix in place of their markers and
    `MakeIndex` by the statements that build the indices, and the Table() lines lifted out into
    the struct in MOD/l9/<family>_h.inc.  Edit this file and the .idx, not MOD/; ../../mk.sh
    regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs, `_W`, `_W2` and `_W3`
    the three mixers (selected by indices m, w and s) and `_WF` the one that mixes them (by index
    x and node since format 234, by node and the state of code()'s hint before), `_MT` and `_WM`
    the mantissa plane and its mixer, `_G` the sign counters.  Each is M_smn_ND (or M_smn_MND)
    rows deep per context: where a decision sits among the family's nodes is context without
    being a variable.  */

void D9_smn_make( const M_smn_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g, x;
  M_smn_VARS(M_LOCAL)

  a = 0;
  a = a*2 + (((jp)>2+(1-1)));
  a = a*2 + (((wn)>6+(1-1)));
  a = a*2 + (((vi)>3+(1-1)));
  a = a*2 + (((rs)>0+(1-1)));
  a = a*2 + (((cs)>1+(1-1)));
  a = a*2 + (((pk)>0+(1-1)));
  a = a*3 + (((nr)>2+(1-1))+((nr)>13+(1-1)));

  b = 0;
  b = b*3 + (((rs)>0+(1-1))+((rs)>1+(1-1)));
  b = b*2 + (((cs)>1+(1-1)));
  b = b*2 + (((pk)>0+(1-1)));
  b = b*13 + D9_smn_b_ab[__min(27,__max(0,(ab)-(1-1)))];
  b = b*12 + D9_smn_b_ql[__min(21,__max(0,(ql)-(1-1)))];

  c = 0;
  c = c*8 + D9_smn_c_jp[__min(7,__max(0,(jp)-(1-1)))];
  c = c*5 + D9_smn_c_wn[__min(8,__max(0,(wn)-(1-1)))];
  c = c*5 + D9_smn_c_bq[__min(7,__max(0,(bq)-(1-1)))];
  c = c*2 + (((rs)>0+(1-1)));
  c = c*2 + (((pk)>0+(1-1)));
  c = c*3 + (((nr)>10+(1-1))+((nr)>13+(1-1)));
  c = c*3 + (((hm)>0+(1-1))+((hm)>1+(1-1)));

  d = 0;
  d = d*5 + D9_smn_d_jp[__min(7,__max(0,(jp)-(1-1)))];
  d = d*10 + D9_smn_d_ab[__min(27,__max(0,(ab)-(1-1)))];
  d = d*10 + D9_smn_d_m1[__min(22,__max(0,(m1)-(1-1)))];

  e = 0;
  e = e*2 + (((xp)>0+(1-1)));
  e = e*8 + D9_smn_e_ab[__min(27,__max(0,(ab)-(1-1)))];
  e = e*18 + D9_smn_e_m1[__min(22,__max(0,(m1)-(1-1)))];
  e = e*15 + D9_smn_e_m2[__min(22,__max(0,(m2)-(1-1)))];

  h = 0;
  h = h*2 + (((jp)>2+(1-1)));
  h = h*2 + (((cv)>1+(1-1)));
  h = h*15 + D9_smn_h_ab[__min(27,__max(0,(ab)-(1-1)))];
  h = h*5 + D9_smn_h_nr[__min(15,__max(0,(nr)-(1-1)))];

  i = 0;
  i = i*5 + D9_smn_i_jp[__min(7,__max(0,(jp)-(1-1)))];
  i = i*2 + (((cv)>2+(1-1)));
  i = i*2 + (((bp)>6+(1-1)));
  i = i*2 + (((pk)>0+(1-1)));
  i = i*9 + D9_smn_i_ab[__min(27,__max(0,(ab)-(1-1)))];
  i = i*2 + (((hw)>2+(1-1)));
  i = i*2 + (((pm)>0+(1-1)));

  j = 0;
  j = j*2 + (((bp)>3+(1-1)));
  j = j*2 + (((pk)>0+(1-1)));
  j = j*18 + D9_smn_j_ab[__min(27,__max(0,(ab)-(1-1)))];
  j = j*30 + D9_smn_j_bd[__min(31,__max(0,(bd)-(1-1)))];

  k = 0;
  k = k*7 + D9_smn_k_jp[__min(7,__max(0,(jp)-(1-1)))];
  k = k*2 + (((wn)>3+(1-1)));
  k = k*2 + (((rs)>0+(1-1)));
  k = k*3 + (((cs)>0+(1-1))+((cs)>1+(1-1)));
  k = k*5 + D9_smn_k_nr[__min(15,__max(0,(nr)-(1-1)))];
  k = k*2 + (((pm)>0+(1-1)));

  l = 0;
  l = l*3 + (((bu)>0+(1-1))+((bu)>1+(1-1)));
  l = l*3 + (((wn)>0+(1-1))+((wn)>6+(1-1)));
  l = l*2 + (((vi)>1+(1-1)));
  l = l*2 + (((cs)>1+(1-1)));
  l = l*4 + D9_smn_l_nl[__min(15,__max(0,(nl)-(1-1)))];
  l = l*10 + D9_smn_l_ab[__min(27,__max(0,(ab)-(1-1)))];

  s = 0;
  s = s*2 + (((wn)>4+(1-1)));
  s = s*4 + D9_smn_s_cv[__min(7,__max(0,(cv)-(1-1)))];
  s = s*2 + (((bp)>2+(1-1)));
  s = s*2 + (((rs)>1+(1-1)));
  s = s*2 + (((cs)>1+(1-1)));
  s = s*2 + (((pk)>0+(1-1)));
  s = s*3 + (((nr)>7+(1-1))+((nr)>12+(1-1)));
  s = s*4 + D9_smn_s_nl[__min(15,__max(0,(nl)-(1-1)))];

  f = 0;
  f = f*4 + D9_smn_f_bu[__min(7,__max(0,(bu)-(1-1)))];
  f = f*3 + (((wn)>4+(1-1))+((wn)>5+(1-1)));
  f = f*3 + (((cv)>1+(1-1))+((cv)>3+(1-1)));
  f = f*5 + D9_smn_f_bk[__min(4,__max(0,(bk)-(1-1)))];
  f = f*3 + (((nr)>6+(1-1))+((nr)>13+(1-1)));

  m = 0;
  m = m*6 + D9_smn_m_jp[__min(7,__max(0,(jp)-(1-1)))];
  m = m*2 + (((bk)>3+(1-1)));
  m = m*7 + D9_smn_m_bp[__min(7,__max(0,(bp)-(1-1)))];
  m = m*2 + (((nr)>5+(1-1)));

  w = 0;
  w = w*3 + (((tr)>0+(1-1))+((tr)>1+(1-1)));
  w = w*4 + D9_smn_w_bk[__min(4,__max(0,(bk)-(1-1)))];
  w = w*2 + (((bp)>6+(1-1)));
  w = w*2 + (((bq)>1+(1-1)));
  w = w*2 + (((cs)>0+(1-1)));
  w = w*2 + (((nl)>7+(1-1)));

  t = 0;
  t = t*2 + (((bu)>0+(1-1)));
  t = t*7 + D9_smn_t_ab[__min(27,__max(0,(ab)-(1-1)))];

  n = 0;
  n = n*28 + D9_smn_n_ab[__min(27,__max(0,(ab)-(1-1)))];

  g = 0;

  x = 0;
  x = x*3 + (((bu)>0+(1-1))+((bu)>1+(1-1)));
  x = x*2 + (((xp)>0+(1-1)));
  x = x*2 + (((cv)>6+(1-1)));
  x = x*2 + (((zp)>0+(1-1)));
  x = x*27 + D9_smn_x_ab[__min(27,__max(0,(ab)-(1-1)))];
  x = x*6 + D9_smn_x_ql[__min(21,__max(0,(ql)-(1-1)))];
  x = x*2 + (((hw)>1+(1-1)));
  x = x*2 + (((pm)>0+(1-1)));
  x = x*6 + D9_smn_x_bd[__min(31,__max(0,(bd)-(1-1)))];
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;  X.x = x;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C9_smn
#define FC_PFX D9_smn_
#define FC_FAM smn
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
