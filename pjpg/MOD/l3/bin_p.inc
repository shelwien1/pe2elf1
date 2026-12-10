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
    the sign counters.  Each is H_bin_ND (or H_bin_MND) rows deep per
    context: where a decision sits among the family's nodes is context
    without being a variable.  */

void H3_bin_make( const H_bin_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g;
  H_bin_VARS(H_LOCAL)

  a = 0;
  a = (a<<14) + ((((wd)>>2)&16383)); // 1111111111111100

  b = 0;
  b = (b<<7) + (((((c2)>>14)&3)<<5) + (((c2)>>8)&31)); // 1101111100000000

  c = 0;
  c = (c<<14) + (((((c3)>>5)&2047)<<3) + ((((c3)>>3)&1)<<2) + ((c3)&3)); // 1111111111101011

  d = 0;
  d = (d<<8) + (((c1)&255)); // 11111111

  e = 0;
  e = (e<<8) + (((mb)&255)); // 011111111
  e = e*4 + H3_bin_e_ml[__min(15,__max(0,(ml)-(1-1)))];
  e = e*4 + H3_bin_e_nd[__min(16,__max(0,(nd)-(1-1)))];

  h = 0;
  h = (h<<8) + (((b4)&255)); // 11111111
  h = (h<<8) + (((ab)&255)); // 11111111

  i = 0;
  i = (i<<12) + (((((c4)>>14)&3)<<10) + ((((c4)>>12)&1)<<9) + ((((c4)>>7)&15)<<5) + ((((c4)>>2)&15)<<1) + ((c4)&1)); // 1101011110111101
  i = (i<<2) + (((((c5)>>12)&1)<<1) + (((c5)>>5)&1)); // 0001000000100000

  j = 0;
  j = (j<<8) + (((c1)&255)); // 11111111
  j = (j<<5) + (((b2)&31)); // 00011111

  k = 0;
  k = (k<<1) + ((((sect)>>2)&1)); // 000100
  k = (k<<3) + ((((c1)>>5)&7)); // 11100000
  k = (k<<1) + ((((ab)>>7)&1)); // 10000000
  k = (k<<3) + ((((col)>>5)&7)); // 11100000
  k = (k<<3) + (((((lc)>>6)&3)<<1) + (((lc)>>3)&1)); // 11001000
  k = k*5 + H3_bin_k_nd[__min(16,__max(0,(nd)-(1-1)))];

  l = 0;
  l = (l<<11) + (((((c6)>>13)&7)<<8) + ((((c6)>>11)&1)<<7) + ((((c6)>>9)&1)<<6) + ((((c6)>>5)&7)<<3) + ((((c6)>>3)&1)<<2) + ((c6)&3)); // 1110101011101011
  l = (l<<6) + (((((c5)>>13)&3)<<4) + ((((c5)>>10)&1)<<3) + ((((c5)>>7)&3)<<1) + (((c5)>>3)&1)); // 0110010110001000

  s = 0;
  s = (s<<7) + (((((c1)>>6)&3)<<5) + ((c1)&31)); // 11011111
  s = (s<<3) + ((((b2)>>5)&7)); // 11100000
  s = s*2 + (((nd)>11+(1-1)));

  f = 0;
  f = f*2 + (((ml)>1+(1-1)));
  f = (f<<6) + (((c1)&63)); // 00111111
  f = f*4 + H3_bin_f_nd[__min(16,__max(0,(nd)-(1-1)))];

  m = 0;
  m = m*2 + (((ml)>3+(1-1)));
  m = m*3 + (((nd)>0+(1-1))+((nd)>1+(1-1)));

  w = 0;
  w = (w<<1) + ((((sect)>>1)&1)); // 000010
  w = (w<<2) + ((((c1)>>6)&3)); // 11000000
  w = w*2 + (((nd)>12+(1-1)));

  t = 0;

  n = 0;

  g = 0;
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C3_bin
#define FC_PFX H3_bin_
#define FC_FAM bin
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
