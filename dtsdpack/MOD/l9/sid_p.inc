/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l9: a family's index builder,
    the tables its indices address and its configuration class, at level -9.  Copied through
    into MOD/l9/<family>_p.inc with the family's name and prefix in place of their markers and
    `MakeIndex` by the statements that build the indices, and the Table() lines lifted out into
    the struct in MOD/l9/<family>_h.inc.  Edit this file and the .idx, not MOD/; ../../mk.sh
    regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs, `_W`, `_W2` and `_W3`
    the three mixers (selected by indices m, w and s) and `_WF` the one that mixes them (by index
    x and node since format 234, by node and the state of code()'s hint before), `_MT` and `_WM`
    the mantissa plane and its mixer, `_G` the sign counters.  Each is M_sid_ND (or M_sid_MND)
    rows deep per context: where a decision sits among the family's nodes is context without
    being a variable.  */

void D9_sid_make( const M_sid_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g, x;
  M_sid_VARS(M_LOCAL)

  a = 0;
  a = a*2 + (((fld)>4+(1-1)));
  a = (a<<2) + (((((lv)>>2)&1)<<1) + ((lv)&1)); // 000101

  b = 0;
  b = (b<<1) + (((lv)&1)); // 000001
  b = (b<<6) + (((pq)&63)); // 111111

  c = 0;
  c = c*9 + D9_sid_c_bd[__min(31,__max(0,(bd)-(1-1)))];
  c = (c<<3) + (((lv)&7)); // 000111

  d = 0;
  d = d*2 + (((fld)>2+(1-1)));
  d = d*6 + D9_sid_d_ac[__min(8,__max(0,(ac)-(1-1)))];
  d = (d<<1) + ((((lv)>>3)&1)); // 001000

  e = 0;
  e = e*3 + (((fld)>2+(1-1))+((fld)>3+(1-1)));
  e = e*3 + (((cc)>0+(1-1))+((cc)>1+(1-1)));
  e = e*17 + D9_sid_e_bd[__min(31,__max(0,(bd)-(1-1)))];

  h = 0;
  h = h*2 + (((fld)>2+(1-1)));
  h = h*5 + D9_sid_h_ab[__min(27,__max(0,(ab)-(1-1)))];
  h = (h<<2) + (((((lv)>>3)&1)<<1) + (((lv)>>1)&1)); // 001010
  h = h*2 + (((tr)>3+(1-1)));

  i = 0;
  i = i*2 + (((fld)>2+(1-1)));
  i = i*3 + (((ec)>0+(1-1))+((ec)>3+(1-1)));
  i = (i<<1) + ((((lv)>>3)&1)); // 001000
  i = i*2 + (((tr)>3+(1-1)));

  j = 0;
  j = j*3 + (((fld)>2+(1-1))+((fld)>4+(1-1)));
  j = (j<<2) + (((((pq)>>2)&1)<<1) + ((pq)&1)); // 000101
  j = j*2 + (((st)>1+(1-1)));

  k = 0;
  k = k*2 + (((fld)>2+(1-1)));
  k = k*6 + D9_sid_k_bd[__min(31,__max(0,(bd)-(1-1)))];
  k = k*5 + D9_sid_k_ac[__min(8,__max(0,(ac)-(1-1)))];

  l = 0;
  l = l*2 + (((fld)>2+(1-1)));
  l = (l<<1) + ((((lv)>>3)&1)); // 001000
  l = l*9 + D9_sid_l_ab[__min(27,__max(0,(ab)-(1-1)))];
  l = l*5 + D9_sid_l_ac[__min(8,__max(0,(ac)-(1-1)))];

  s = 0;
  s = s*2 + (((fld)>2+(1-1)));
  s = (s<<1) + ((((lv)>>5)&1)); // 100000

  f = 0;
  f = f*3 + (((fld)>3+(1-1))+((fld)>6+(1-1)));
  f = f*8 + D9_sid_f_ac[__min(8,__max(0,(ac)-(1-1)))];

  m = 0;
  m = m*2 + (((fld)>2+(1-1)));

  w = 0;
  w = w*2 + (((st)>1+(1-1)));

  t = 0;

  n = 0;
  n = n*9 + D9_sid_n_fld[__min(8,__max(0,(fld)-(1-1)))];

  g = 0;
  g = g*9 + D9_sid_g_fld[__min(8,__max(0,(fld)-(1-1)))];

  x = 0;
  x = x*2 + (((fld)>2+(1-1)));
  x = (x<<1) + ((((pq)>>1)&1)); // 000010
  x = x*3 + (((bd)>20+(1-1))+((bd)>30+(1-1)));
  x = x*4 + D9_sid_x_ab[__min(27,__max(0,(ab)-(1-1)))];
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;  X.x = x;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C9_sid
#define FC_PFX D9_sid_
#define FC_FAM sid
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
