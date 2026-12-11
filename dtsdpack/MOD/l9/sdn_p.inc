/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l9: a family's index builder,
    the tables its indices address and its configuration class, at level -9.  Copied through
    into MOD/l9/<family>_p.inc with the family's name and prefix in place of their markers and
    `MakeIndex` by the statements that build the indices, and the Table() lines lifted out into
    the struct in MOD/l9/<family>_h.inc.  Edit this file and the .idx, not MOD/; ../../mk.sh
    regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs, `_W`, `_W2` and `_W3`
    the three mixers (selected by indices m, w and s) and `_WF` the one that mixes them (by index
    x and node since format 234, by node and the state of code()'s hint before), `_MT` and `_WM`
    the mantissa plane and its mixer, `_G` the sign counters.  Each is M_sdn_ND (or M_sdn_MND)
    rows deep per context: where a decision sits among the family's nodes is context without
    being a variable.  */

void D9_sdn_make( const M_sdn_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g, x;
  M_sdn_VARS(M_LOCAL)

  a = 0;
  a = a*2 + (((fld)>7+(1-1)));
  a = (a<<4) + (((((lv)>>4)&1)<<3) + ((lv)&7)); // 010111

  b = 0;
  b = b*2 + (((fld)>4+(1-1)));
  b = (b<<1) + ((((lv)>>2)&1)); // 000100

  c = 0;
  c = c*3 + (((fld)>3+(1-1))+((fld)>6+(1-1)));
  c = c*23 + D9_sdn_c_bd[__min(31,__max(0,(bd)-(1-1)))];
  c = (c<<2) + (((((lv)>>2)&1)<<1) + ((lv)&1)); // 000101

  d = 0;
  d = d*3 + (((fld)>3+(1-1))+((fld)>5+(1-1)));
  d = d*3 + (((ac)>1+(1-1))+((ac)>6+(1-1)));
  d = (d<<3) + (((((lv)>>5)&1)<<2) + ((lv)&3)); // 100011

  e = 0;
  e = e*3 + (((fld)>2+(1-1))+((fld)>5+(1-1)));
  e = e*3 + (((cc)>0+(1-1))+((cc)>1+(1-1)));
  e = e*29 + D9_sdn_e_bd[__min(31,__max(0,(bd)-(1-1)))];

  h = 0;
  h = h*10 + D9_sdn_h_ab[__min(27,__max(0,(ab)-(1-1)))];
  h = (h<<2) + (((lv)&3)); // 000011
  h = h*11 + D9_sdn_h_tr[__min(21,__max(0,(tr)-(1-1)))];
  h = h*3 + (((st)>0+(1-1))+((st)>7+(1-1)));
  h = h*4 + D9_sdn_h_sa[__min(9,__max(0,(sa)-(1-1)))];

  i = 0;
  i = i*2 + (((fld)>5+(1-1)));
  i = i*5 + D9_sdn_i_ec[__min(9,__max(0,(ec)-(1-1)))];
  i = (i<<3) + (((((lv)>>4)&1)<<2) + ((lv)&3)); // 010011
  i = i*6 + D9_sdn_i_st[__min(12,__max(0,(st)-(1-1)))];
  i = i*5 + D9_sdn_i_sa[__min(9,__max(0,(sa)-(1-1)))];

  j = 0;
  j = (j<<2) + (((pq)&3)); // 000011
  j = j*5 + D9_sdn_j_st[__min(12,__max(0,(st)-(1-1)))];

  k = 0;
  k = k*2 + (((fld)>2+(1-1)));
  k = k*15 + D9_sdn_k_bd[__min(31,__max(0,(bd)-(1-1)))];
  k = k*5 + D9_sdn_k_ac[__min(8,__max(0,(ac)-(1-1)))];

  l = 0;
  l = l*2 + (((fld)>5+(1-1)));
  l = (l<<3) + (((lv)&7)); // 000111
  l = l*15 + D9_sdn_l_ab[__min(27,__max(0,(ab)-(1-1)))];
  l = l*5 + D9_sdn_l_ac[__min(8,__max(0,(ac)-(1-1)))];

  s = 0;
  s = s*4 + D9_sdn_s_fld[__min(8,__max(0,(fld)-(1-1)))];
  s = (s<<3) + (((lv)&7)); // 000111

  f = 0;
  f = f*4 + D9_sdn_f_fld[__min(8,__max(0,(fld)-(1-1)))];
  f = f*6 + D9_sdn_f_ac[__min(8,__max(0,(ac)-(1-1)))];

  m = 0;
  m = m*2 + (((fld)>5+(1-1)));

  w = 0;
  w = w*9 + D9_sdn_w_st[__min(12,__max(0,(st)-(1-1)))];

  t = 0;
  t = t*2 + (((fld)>4+(1-1)));

  n = 0;
  n = n*9 + D9_sdn_n_fld[__min(8,__max(0,(fld)-(1-1)))];

  g = 0;
  g = g*7 + D9_sdn_g_fld[__min(8,__max(0,(fld)-(1-1)))];

  x = 0;
  x = x*2 + (((fld)>5+(1-1)));
  x = (x<<3) + (((((lv)>>5)&1)<<2) + ((lv)&3)); // 100011
  x = (x<<1) + ((((pq)>>2)&1)); // 000100
  x = x*6 + D9_sdn_x_bd[__min(31,__max(0,(bd)-(1-1)))];
  x = x*2 + (((ac)>7+(1-1)));
  x = x*8 + D9_sdn_x_ab[__min(27,__max(0,(ab)-(1-1)))];
  x = x*5 + D9_sdn_x_st[__min(12,__max(0,(st)-(1-1)))];
  x = x*4 + D9_sdn_x_ec[__min(9,__max(0,(ec)-(1-1)))];
  x = x*4 + D9_sdn_x_sa[__min(9,__max(0,(sa)-(1-1)))];
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;  X.x = x;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C9_sdn
#define FC_PFX D9_sdn_
#define FC_FAM sdn
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
