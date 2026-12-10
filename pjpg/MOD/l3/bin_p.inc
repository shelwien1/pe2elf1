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
  a = (a<<4) + (((((c1)>>7)&1)<<3) + ((((c1)>>5)&1)<<2) + ((((c1)>>3)&1)<<1) + ((c1)&1)); // 10101001

  b = 0;
  b = (b<<9) + ((((c2)>>7)&511)); // 1111111110000000

  c = 0;
  c = (c<<14) + (((((c3)>>5)&2047)<<3) + ((((c3)>>3)&1)<<2) + ((c3)&3)); // 1111111111101011

  d = 0;
  d = (d<<8) + (((c1)&255)); // 11111111

  e = 0;
  e = (e<<7) + ((((mb)>>1)&127)); // 011111110
  e = e*2 + (((ml)>2+(1-1)));

  h = 0;
  h = (h<<8) + (((b4)&255)); // 11111111

  i = 0;
  i = (i<<16) + (((c4)&65535)); // 1111111111111111

  j = 0;
  j = (j<<5) + ((((c1)>>3)&31)); // 11111000
  j = (j<<8) + (((b2)&255)); // 11111111

  k = 0;
  k = (k<<6) + (((sect)&63)); // 111111
  k = (k<<3) + ((((c1)>>5)&7)); // 11100000

  l = 0;
  l = (l<<16) + (((c6)&65535)); // 1111111111111111

  s = 0;
  s = (s<<8) + (((c1)&255)); // 11111111

  f = 0;
  f = f*4 + H3_bin_f_ml[__min(3,__max(0,(ml)-(1-1)))];

  m = 0;
  m = m*3 + (((ml)>0+(1-1))+((ml)>3+(1-1)));

  w = 0;
  w = (w<<6) + (((sect)&63)); // 111111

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
