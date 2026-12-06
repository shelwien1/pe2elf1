/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l8: a family's index builder,
    the tables its indices address and its configuration class, at level -8.  Copied through
    into MOD/l8/<family>_p.inc with the family's name and prefix in place of their markers and
    `MakeIndex` by the statements that build the indices, and the Table() lines lifted out into
    the struct in MOD/l8/<family>_h.inc.  Edit this file and the .idx, not MOD/; ../../mk.sh
    regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs, `_W`, `_W2` and `_W3`
    the three mixers (selected by indices m, w and s) and `_WF` the one that mixes them (by index
    x and node since format 234, by node and the state of code()'s hint before), `_MT` and `_WM`
    the mantissa plane and its mixer, `_G` the sign counters.  Each is M_abn_ND (or M_abn_MND)
    rows deep per context: where a decision sits among the family's nodes is context without
    being a variable.  */

void D8_abn_make( const M_abn_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g, x;
  M_abn_VARS(M_LOCAL)

  a = 0;
  a = a*15 + D8_abn_a_bd[__min(31,__max(0,(bd)-(1-1)))];
  a = (a<<2) + (((((es)>>6)&1)<<1) + (((es)>>3)&1)); // 01001000

  b = 0;
  b = b*14 + D8_abn_b_la[__min(27,__max(0,(la)-(1-1)))];
  b = b*7 + D8_abn_b_lb[__min(27,__max(0,(lb)-(1-1)))];

  c = 0;
  c = c*13 + D8_abn_c_sn[__min(27,__max(0,(sn)-(1-1)))];
  c = c*9 + D8_abn_c_la[__min(27,__max(0,(la)-(1-1)))];

  d = 0;
  d = d*8 + D8_abn_d_sn[__min(27,__max(0,(sn)-(1-1)))];
  d = d*2 + (((sd)>0+(1-1)));
  d = d*4 + D8_abn_d_sc[__min(14,__max(0,(sc)-(1-1)))];
  d = d*6 + D8_abn_d_sm[__min(16,__max(0,(sm)-(1-1)))];
  d = d*4 + D8_abn_d_bg[__min(7,__max(0,(bg)-(1-1)))];
  d = d*3 + (((ag)>0+(1-1))+((ag)>1+(1-1)));
  d = d*5 + D8_abn_d_sx[__min(5,__max(0,(sx)-(1-1)))];

  e = 0;
  e = e*14 + D8_abn_e_bd[__min(31,__max(0,(bd)-(1-1)))];
  e = e*7 + D8_abn_e_sn[__min(27,__max(0,(sn)-(1-1)))];

  h = 0;
  h = h*16 + D8_abn_h_lb[__min(27,__max(0,(lb)-(1-1)))];
  h = (h<<3) + (((((es)>>4)&1)<<2) + (((es)>>1)&3)); // 00010110
  h = h*13 + D8_abn_h_bd[__min(31,__max(0,(bd)-(1-1)))];

  i = 0;
  i = (i<<3) + (((((es)>>3)&1)<<2) + ((es)&3)); // 00001011
  i = i*7 + D8_abn_i_nb[__min(9,__max(0,(nb)-(1-1)))];
  i = i*10 + D8_abn_i_la[__min(27,__max(0,(la)-(1-1)))];

  j = 0;
  j = j*6 + D8_abn_j_de[__min(9,__max(0,(de)-(1-1)))];
  j = j*2 + (((pm)>0+(1-1)));

  k = 0;
  k = k*8 + D8_abn_k_sn[__min(27,__max(0,(sn)-(1-1)))];
  k = k*2 + (((nn)>14+(1-1)));
  k = k*7 + D8_abn_k_sc[__min(14,__max(0,(sc)-(1-1)))];
  k = k*2 + (((eq)>3+(1-1)));
  k = k*6 + D8_abn_k_sm[__min(16,__max(0,(sm)-(1-1)))];
  k = k*4 + D8_abn_k_bg[__min(7,__max(0,(bg)-(1-1)))];
  k = k*3 + (((ag)>0+(1-1))+((ag)>2+(1-1)));
  k = k*2 + (((sx)>4+(1-1)));

  l = 0;
  l = l*18 + D8_abn_l_bd[__min(31,__max(0,(bd)-(1-1)))];
  l = l*3 + (((cc)>0+(1-1))+((cc)>1+(1-1)));
  l = l*12 + D8_abn_l_la[__min(27,__max(0,(la)-(1-1)))];

  s = 0;
  s = s*8 + D8_abn_s_sn[__min(27,__max(0,(sn)-(1-1)))];
  s = s*2 + (((sd)>0+(1-1)));
  s = s*9 + D8_abn_s_sc[__min(14,__max(0,(sc)-(1-1)))];
  s = s*7 + D8_abn_s_sm[__min(16,__max(0,(sm)-(1-1)))];
  s = s*6 + D8_abn_s_bg[__min(7,__max(0,(bg)-(1-1)))];
  s = s*3 + (((ag)>0+(1-1))+((ag)>2+(1-1)));
  s = s*3 + (((sx)>1+(1-1))+((sx)>4+(1-1)));

  f = 0;
  f = (f<<2) + ((((es)>>5)&3)); // 01100000

  m = 0;
  m = m*4 + D8_abn_m_nn[__min(15,__max(0,(nn)-(1-1)))];

  w = 0;
  w = w*5 + D8_abn_w_st[__min(9,__max(0,(st)-(1-1)))];

  t = 0;

  n = 0;
  n = n*28 + D8_abn_n_la[__min(27,__max(0,(la)-(1-1)))];

  g = 0;
  g = g*32 + D8_abn_g_bd[__min(31,__max(0,(bd)-(1-1)))];

  x = 0;
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;  X.x = x;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C8_abn
#define FC_PFX D8_abn_
#define FC_FAM abn
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
