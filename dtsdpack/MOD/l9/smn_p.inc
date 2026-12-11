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

  static struct { int k[9]; int c[18]; int ok; } K_;  // (the slow terms' sums: cv pk ab wn hw xp bd pm tr)
  if( UNLIKELY( !K_.ok || cv != K_.k[0] || pk != K_.k[1] || ab != K_.k[2] || wn != K_.k[3] || hw != K_.k[4] || xp != K_.k[5] || bd != K_.k[6] || pm != K_.k[7] || tr != K_.k[8] ) ) {
    int t_;
    K_.ok = 1; K_.k[0] = cv; K_.k[1] = pk; K_.k[2] = ab; K_.k[3] = wn; K_.k[4] = hw; K_.k[5] = xp; K_.k[6] = bd; K_.k[7] = pm; K_.k[8] = tr;
    t_ = D9_smn_a_cv[__min(7,__max(0,(cv)-(1-1)))];
    t_ = t_*20 + (((pk)>0+(1-1)));
    t_ = t_*12 + D9_smn_a_ab[__min(27,__max(0,(ab)-(1-1)))];
    K_.c[0] = t_;
    t_ = D9_smn_b_ab[__min(27,__max(0,(ab)-(1-1)))];
    K_.c[1] = t_*9;
    t_ = (((wn)>4+(1-1))+((wn)>6+(1-1)));
    t_ = t_*72 + D9_smn_c_ab[__min(27,__max(0,(ab)-(1-1)))];
    K_.c[2] = t_;
    t_ = (((ab)>0+(1-1))+((ab)>10+(1-1)));
    K_.c[3] = t_*8;
    t_ = (((cv)>4+(1-1)));
    t_ = t_*4 + (((pk)>0+(1-1)));
    t_ = t_*8 + D9_smn_e_ab[__min(27,__max(0,(ab)-(1-1)))];
    K_.c[4] = t_*84;
    t_ = (((cv)>1+(1-1)));
    t_ = t_*66 + D9_smn_h_ab[__min(27,__max(0,(ab)-(1-1)))];
    K_.c[5] = t_*6;
    t_ = (((pk)>0+(1-1)));
    t_ = t_*8 + D9_smn_i_ab[__min(27,__max(0,(ab)-(1-1)))];
    t_ = t_*2 + (((hw)>2+(1-1)));
    K_.c[6] = t_;
    t_ = (((xp)>0+(1-1)));
    t_ = t_*4 + D9_smn_j_cv[__min(7,__max(0,(cv)-(1-1)))];
    t_ = t_*4 + (((pk)>0+(1-1)));
    t_ = t_*18 + D9_smn_j_ab[__min(27,__max(0,(ab)-(1-1)))];
    t_ = t_*20 + D9_smn_j_bd[__min(31,__max(0,(bd)-(1-1)))];
    K_.c[7] = t_;
    t_ = (((xp)>0+(1-1)));
    t_ = t_*3 + (((cv)>1+(1-1))+((cv)>2+(1-1)));
    t_ = t_*12 + (((pm)>0+(1-1)));
    t_ = t_*2 + (((ab)>26+(1-1)));
    K_.c[8] = t_;
    t_ = D9_smn_l_cv[__min(7,__max(0,(cv)-(1-1)))];
    t_ = t_*28 + D9_smn_l_ab[__min(27,__max(0,(ab)-(1-1)))];
    K_.c[9] = t_;
    t_ = D9_smn_s_cv[__min(7,__max(0,(cv)-(1-1)))];
    t_ = t_*8 + (((pk)>0+(1-1)));
    t_ = t_*32 + D9_smn_s_ab[__min(27,__max(0,(ab)-(1-1)))];
    K_.c[10] = t_;
    t_ = (((tr)>0+(1-1)));
    t_ = t_*4 + (((xp)>0+(1-1)));
    t_ = t_*2 + (((cv)>1+(1-1)));
    t_ = t_*270 + D9_smn_f_ab[__min(27,__max(0,(ab)-(1-1)))];
    K_.c[11] = t_;
    t_ = (((ab)>4+(1-1)));
    K_.c[12] = t_;
    t_ = (((tr)>0+(1-1))+((tr)>1+(1-1)));
    t_ = t_*4 + (((xp)>0+(1-1)));
    t_ = t_*24 + (((ab)>3+(1-1)));
    K_.c[13] = t_;
    t_ = (((ab)>8+(1-1))+((ab)>10+(1-1)));
    K_.c[14] = t_;
    t_ = D9_smn_n_ab[__min(27,__max(0,(ab)-(1-1)))];
    K_.c[15] = t_;
    t_ = D9_smn_g_wn[__min(8,__max(0,(wn)-(1-1)))];
    t_ = t_*2 + (((tr)>0+(1-1)));
    t_ = t_*3888 + (((ab)>26+(1-1)));
    K_.c[16] = t_;
    t_ = (((xp)>0+(1-1)));
    t_ = t_*2 + (((cv)>6+(1-1)));
    t_ = t_*54 + D9_smn_x_ab[__min(27,__max(0,(ab)-(1-1)))];
    t_ = t_*12 + (((hw)>1+(1-1)));
    t_ = t_*2 + (((pm)>0+(1-1)));
    t_ = t_*6 + D9_smn_x_bd[__min(31,__max(0,(bd)-(1-1)))];
    K_.c[17] = t_;
  }

  a = (((vi)>3+(1-1)));
  a = a*35 + D9_smn_a_bp[__min(7,__max(0,(bp)-(1-1)))];
  a = a*2 + (((cs)>1+(1-1)));
  a = a*6 + (((nr)>2+(1-1))+((nr)>6+(1-1)));
  a = a*4 + K_.c[0];

  b = (((bp)>6+(1-1)));
  b = b*3 + (((rs)>0+(1-1))+((rs)>1+(1-1)));
  b = b*2 + (((cs)>1+(1-1)));
  b = b*108 + D9_smn_b_ql[__min(21,__max(0,(ql)-(1-1)))];
  b += K_.c[1];

  c = (((bu)>1+(1-1)));
  c = c*9 + (((bk)>0+(1-1))+((bk)>2+(1-1)));
  c = c*2 + (((cs)>0+(1-1)));
  c = c*2 + (((nr)>13+(1-1)));
  c = c*6 + K_.c[2];

  d = D9_smn_d_jp[__min(7,__max(0,(jp)-(1-1)))];
  d = d*2 + (((cs)>1+(1-1)));
  d = d*24 + D9_smn_d_m1[__min(22,__max(0,(m1)-(1-1)))];
  d += K_.c[3];

  e = (((bu)>0+(1-1)));
  e = e*4 + (((cs)>0+(1-1)));
  e = e*224 + D9_smn_e_m1[__min(22,__max(0,(m1)-(1-1)))];
  e = e*6 + D9_smn_e_m2[__min(22,__max(0,(m2)-(1-1)))];
  e += K_.c[4];

  h = (((bk)>2+(1-1))+((bk)>3+(1-1)));
  h = h*2 + (((bp)>6+(1-1)));
  h = h*66 + D9_smn_h_nr[__min(15,__max(0,(nr)-(1-1)))];
  h += K_.c[5];

  i = D9_smn_i_jp[__min(7,__max(0,(jp)-(1-1)))];
  i = i*2 + (((bp)>6+(1-1)));
  i = i*2 + (((cs)>0+(1-1)));
  i = i*32 + K_.c[6];

  j = (((bp)>3+(1-1)));
  j = j*720 + K_.c[7];

  k = D9_smn_k_jp[__min(7,__max(0,(jp)-(1-1)))];
  k = k*18 + (((cs)>0+(1-1))+((cs)>1+(1-1)));
  k = k*2 + (((nr)>13+(1-1)));
  k = k*4 + K_.c[8];

  l = (((vi)>1+(1-1)));
  l = l*10 + (((rs)>1+(1-1)));
  l = l*2 + (((cs)>1+(1-1)));
  l = l*7 + K_.c[9];

  s = (((vi)>3+(1-1)));
  s = s*8 + (((bp)>2+(1-1)));
  s = s*2 + (((cs)>1+(1-1)));
  s = s*4 + (((nr)>12+(1-1)));
  s = s*4 + D9_smn_s_nl[__min(15,__max(0,(nl)-(1-1)))];
  s = s*4 + K_.c[10];

  f = (((bu)>6+(1-1)));
  f = f*4 + (((vi)>4+(1-1)));
  f = f*12 + (((bk)>0+(1-1))+((bk)>2+(1-1)));
  f = f*5 + D9_smn_f_bp[__min(7,__max(0,(bp)-(1-1)))];
  f = f*2 + (((nl)>6+(1-1)));
  f = f*9 + K_.c[11];

  m = (((bu)>6+(1-1)));
  m = m*4 + D9_smn_m_jp[__min(7,__max(0,(jp)-(1-1)))];
  m = m*2 + (((vi)>1+(1-1)));
  m = m*6 + D9_smn_m_bp[__min(7,__max(0,(bp)-(1-1)))];
  m = m*2 + K_.c[12];

  w = (((bu)>1+(1-1)));
  w = w*6 + (((vi)>2+(1-1)));
  w = w*6 + (((bk)>0+(1-1))+((bk)>2+(1-1)));
  w = w*2 + (((bp)>6+(1-1)));
  w = w*2 + (((nl)>7+(1-1)));
  w = w*2 + K_.c[13];

  t = K_.c[14];

  n = K_.c[15];

  g = (((jp)>0+(1-1)));
  g = g*24 + (((vi)>4+(1-1))+((vi)>6+(1-1)));
  g = g*2 + (((bk)>1+(1-1)));
  g = g*3 + (((bq)>2+(1-1))+((bq)>6+(1-1)));
  g = g*3 + (((rs)>0+(1-1))+((rs)>1+(1-1)));
  g = g*3 + (((nl)>1+(1-1))+((nl)>2+(1-1)));
  g = g*3 + (((ql)>1+(1-1))+((ql)>2+(1-1)));
  g = g*4 + D9_smn_g_m1[__min(22,__max(0,(m1)-(1-1)))];
  g = g*2 + K_.c[16];

  x = (((bu)>0+(1-1))+((bu)>1+(1-1)));
  x = x*8 + (((zp)>0+(1-1)));
  x = x*162 + D9_smn_x_ql[__min(21,__max(0,(ql)-(1-1)))];
  x = x*24 + K_.c[17];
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
