/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l3: a
    family's index builder, the tables its indices address and its
    configuration class, at level 3.  Copied through
    into MOD/l3/<family>_p.inc with the family's name and prefix in place
    of their markers and `MakeIndex` by the statements that build the
    indices, and the Table() lines lifted out into the struct in
    MOD/l3/<family>_h.inc.  Edit this file and the .idx, not MOD/;
    ../../mk.sh regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_SA`, `_S` and `_F` the SSEs,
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
  a = (a<<15) + (((((wd)>>15)&1)<<14) + ((wd)&16383)); // 1011111111111111

  b = 0;
  b = (b<<10) + ((((c2)>>6)&1023)); // 1111111111000000

  c = 0;
  c = (c<<16) + (((c3)&65535)); // 1111111111111111

  d = 0;
  d = (d<<8) + (((c1)&255)); // 11111111

  e = 0;
  e = (e<<9) + (((mb)&511)); // 111111111
  e = e*6 + H3_bin_e_ml[__min(15,__max(0,(ml)-(1-1)))];
  e = e*3 + (((nd)>0+(1-1))+((nd)>15+(1-1)));

  h = 0;
  h = (h<<8) + (((b4)&255)); // 11111111
  h = (h<<8) + (((ab)&255)); // 11111111

  i = 0;
  i = (i<<11) + (((((c4)>>14)&3)<<9) + ((((c4)>>12)&1)<<8) + ((((c4)>>8)&7)<<5) + ((((c4)>>2)&15)<<1) + ((c4)&1)); // 1101011100111101
  i = (i<<11) + (((((c5)>>10)&31)<<6) + ((((c5)>>7)&1)<<5) + ((((c5)>>2)&15)<<1) + ((c5)&1)); // 0111110010111101

  j = 0;
  j = (j<<8) + (((c1)&255)); // 11111111
  j = (j<<4) + (((b2)&15)); // 00001111

  k = 0;
  k = (k<<1) + ((((sect)>>2)&1)); // 000100
  k = (k<<3) + ((((c1)>>5)&7)); // 11100000
  k = (k<<1) + ((((col)>>6)&1)); // 01000000
  k = (k<<3) + (((((lc)>>5)&3)<<1) + (((lc)>>3)&1)); // 01101000
  k = k*3 + (((nd)>2+(1-1))+((nd)>10+(1-1)));

  l = 0;
  l = (l<<11) + (((((c6)>>13)&7)<<8) + ((((c6)>>9)&7)<<5) + ((((c6)>>5)&3)<<3) + (((c6)>>1)&7)); // 1110111001101110
  l = (l<<9) + (((((c5)>>15)&1)<<8) + ((((c5)>>10)&3)<<6) + ((((c5)>>7)&3)<<4) + ((((c5)>>3)&7)<<1) + (((c5)>>1)&1)); // 1000110110111010

  s = 0;
  s = (s<<6) + (((((c1)>>7)&1)<<5) + ((c1)&31)); // 10011111
  s = (s<<7) + (((((b2)>>6)&3)<<5) + ((b2)&31)); // 11011111
  s = s*2 + (((nd)>11+(1-1)));

  f = 0;
  f = (f<<5) + (((c1)&31)); // 00011111
  f = f*6 + H3_bin_f_nd[__min(16,__max(0,(nd)-(1-1)))];

  m = 0;
  m = m*2 + (((ml)>3+(1-1)));
  m = m*3 + (((nd)>0+(1-1))+((nd)>1+(1-1)));

  w = 0;
  w = (w<<2) + (((sect)&3)); // 000011
  w = (w<<3) + ((((c1)>>5)&7)); // 11100000
  w = w*3 + (((nd)>11+(1-1))+((nd)>15+(1-1)));

  t = 0;
  t = (t<<4) + (((c1)&15)); // 00001111
  t = (t<<2) + (((b2)&3)); // 00000011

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
