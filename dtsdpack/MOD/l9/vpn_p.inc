/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l9: a family's index builder,
    the tables its indices address and its configuration class, at level -9.  Copied through
    into MOD/l9/<family>_p.inc with the family's name and prefix in place of their markers and
    `MakeIndex` by the statements that build the indices, and the Table() lines lifted out into
    the struct in MOD/l9/<family>_h.inc.  Edit this file and the .idx, not MOD/; ../../mk.sh
    regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs, `_W`, `_W2` and `_W3`
    the three mixers (selected by indices m, w and s) and `_WF` the one that mixes them (by index
    x and node since format 234, by node and the state of code()'s hint before), `_MT` and `_WM`
    the mantissa plane and its mixer, `_G` the sign counters.  Each is M_vpn_ND (or M_vpn_MND)
    rows deep per context: where a decision sits among the family's nodes is context without
    being a variable.  */

void D9_vpn_make( const M_vpn_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g, x;
  M_vpn_VARS(M_LOCAL)

  a = 0;
  a = a*4 + D9_vpn_a_mg[__min(12,__max(0,(mg)-(1-1)))];
  a = a*4 + D9_vpn_a_nc[__min(6,__max(0,(nc)-(1-1)))];
  a = a*10 + D9_vpn_a_ml[__min(15,__max(0,(ml)-(1-1)))];
  a = a*5 + D9_vpn_a_gr[__min(7,__max(0,(gr)-(1-1)))];

  b = 0;
  b = b*3 + (((kd)>0+(1-1))+((kd)>1+(1-1)));
  b = b*4 + D9_vpn_b_gn[__min(15,__max(0,(gn)-(1-1)))];

  c = 0;
  c = c*2 + (((kd)>2+(1-1)));
  c = c*11 + D9_vpn_c_bd[__min(31,__max(0,(bd)-(1-1)))];

  d = 0;
  d = d*2 + (((kd)>0+(1-1)));
  d = d*3 + (((lh)>0+(1-1))+((lh)>1+(1-1)));
  d = d*3 + (((gr)>0+(1-1))+((gr)>5+(1-1)));

  e = 0;
  e = e*3 + (((kd)>0+(1-1))+((kd)>2+(1-1)));
  e = e*3 + (((cc)>0+(1-1))+((cc)>1+(1-1)));
  e = e*8 + D9_vpn_e_bd[__min(31,__max(0,(bd)-(1-1)))];

  h = 0;
  h = h*4 + D9_vpn_h_kd[__min(3,__max(0,(kd)-(1-1)))];
  h = h*3 + (((gn)>0+(1-1))+((gn)>2+(1-1)));

  i = 0;
  i = i*2 + (((kd)>1+(1-1)));
  i = i*3 + (((mg)>6+(1-1))+((mg)>9+(1-1)));
  i = i*3 + (((lh)>0+(1-1))+((lh)>1+(1-1)));
  i = i*5 + D9_vpn_i_gn[__min(15,__max(0,(gn)-(1-1)))];

  j = 0;
  j = j*3 + (((kd)>0+(1-1))+((kd)>2+(1-1)));
  j = j*20 + D9_vpn_j_bd[__min(31,__max(0,(bd)-(1-1)))];

  k = 0;
  k = k*3 + (((kd)>0+(1-1))+((kd)>2+(1-1)));
  k = k*3 + (((cc)>0+(1-1))+((cc)>1+(1-1)));
  k = k*4 + D9_vpn_k_mg[__min(12,__max(0,(mg)-(1-1)))];

  l = 0;
  l = l*4 + D9_vpn_l_mq[__min(8,__max(0,(mq)-(1-1)))];
  l = l*2 + (((kd)>1+(1-1)));
  l = l*3 + (((gn)>0+(1-1))+((gn)>4+(1-1)));

  s = 0;
  s = s*4 + D9_vpn_s_kd[__min(3,__max(0,(kd)-(1-1)))];
  s = s*6 + D9_vpn_s_mg[__min(12,__max(0,(mg)-(1-1)))];

  f = 0;
  f = f*4 + D9_vpn_f_kd[__min(3,__max(0,(kd)-(1-1)))];
  f = f*7 + D9_vpn_f_nc[__min(6,__max(0,(nc)-(1-1)))];
  f = f*16 + D9_vpn_f_ml[__min(15,__max(0,(ml)-(1-1)))];

  m = 0;
  m = m*6 + D9_vpn_m_mq[__min(8,__max(0,(mq)-(1-1)))];

  w = 0;
  w = w*6 + D9_vpn_w_mg[__min(12,__max(0,(mg)-(1-1)))];
  w = w*7 + D9_vpn_w_ml[__min(15,__max(0,(ml)-(1-1)))];

  t = 0;
  t = t*4 + D9_vpn_t_kd[__min(3,__max(0,(kd)-(1-1)))];

  n = 0;
  n = n*4 + D9_vpn_n_kd[__min(3,__max(0,(kd)-(1-1)))];

  g = 0;
  g = g*4 + D9_vpn_g_kd[__min(3,__max(0,(kd)-(1-1)))];

  x = 0;
  x = x*2 + (((kd)>0+(1-1)));
  x = x*6 + D9_vpn_x_mg[__min(12,__max(0,(mg)-(1-1)))];
  x = x*7 + D9_vpn_x_ml[__min(15,__max(0,(ml)-(1-1)))];
  x = x*3 + (((gr)>4+(1-1))+((gr)>5+(1-1)));
  x = x*4 + D9_vpn_x_gn[__min(15,__max(0,(gn)-(1-1)))];
  x = x*4 + D9_vpn_x_bd[__min(31,__max(0,(bd)-(1-1)))];
  x = x*2 + (((cc)>1+(1-1)));
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;  X.x = x;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C9_vpn
#define FC_PFX D9_vpn_
#define FC_FAM vpn
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
