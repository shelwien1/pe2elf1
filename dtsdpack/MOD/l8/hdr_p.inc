/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l8: a family's index builder,
    the tables its indices address and its configuration class, at level -8.  Copied through
    into MOD/l8/<family>_p.inc with the family's name and prefix in place of their markers and
    `MakeIndex` by the statements that build the indices, and the Table() lines lifted out into
    the struct in MOD/l8/<family>_h.inc.  Edit this file and the .idx, not MOD/; ../../mk.sh
    regenerates both.

    `_A`-`_E`, `_H`-`_L` are the ten counters, `_S` and `_F` the two APMs, `_W`, `_W2` and `_W3`
    the three mixers (selected by indices m, w and s) and `_WF` the one that mixes them (by index
    x and node since format 234, by node and the state of code()'s hint before), `_MT` and `_WM`
    the mantissa plane and its mixer, `_G` the sign counters.  Each is M_hdr_ND (or M_hdr_MND)
    rows deep per context: where a decision sits among the family's nodes is context without
    being a variable.  */

void D8_hdr_make( const M_hdr_v & D, tcx & X ) {
  int a, b, c, d, e, h, i, j, k, l, s, f, m, w, t, n, g, x;
  M_hdr_VARS(M_LOCAL)

  a = 0;
  a = (a<<2) + ((((fld)>>3)&3)); // 011000

  b = 0;
  b = (b<<6) + (((fld)&63)); // 111111
  b = (b<<3) + ((((lv)>>2)&7)); // 011100

  c = 0;
  c = (c<<6) + (((fld)&63)); // 111111
  c = (c<<1) + ((((lv)>>3)&1)); // 001000
  c = c*2 + (((l2)>1+(1-1)));

  d = 0;
  d = (d<<4) + (((((fld)>>5)&1)<<3) + (((fld)>>1)&7)); // 101110
  d = d*2 + (((pos)>24+(1-1)));

  e = 0;
  e = (e<<2) + (((((fld)>>5)&1)<<1) + (((fld)>>2)&1)); // 100100
  e = e*2 + (((st)>0+(1-1)));
  e = e*3 + (((nch)>0+(1-1))+((nch)>1+(1-1)));

  h = 0;
  h = (h<<3) + (((((fld)>>5)&1)<<2) + ((((fld)>>3)&1)<<1) + (((fld)>>1)&1)); // 101010
  h = h*4 + D8_hdr_h_pos[__min(31,__max(0,(pos)-(1-1)))];

  i = 0;
  i = (i<<4) + ((((fld)>>2)&15)); // 111100

  j = 0;

  k = 0;
  k = (k<<3) + (((((fld)>>5)&1)<<2) + ((((fld)>>3)&1)<<1) + (((fld)>>1)&1)); // 101010
  k = k*5 + D8_hdr_k_pos[__min(31,__max(0,(pos)-(1-1)))];

  l = 0;
  l = (l<<5) + ((((fld)>>1)&31)); // 111110
  l = l*3 + (((nch)>0+(1-1))+((nch)>1+(1-1)));

  s = 0;
  s = (s<<6) + (((fld)&63)); // 111111
  s = s*2 + (((l2)>1+(1-1)));

  f = 0;
  f = (f<<3) + (((((fld)>>5)&1)<<2) + (((fld)>>2)&3)); // 101100

  m = 0;
  m = (m<<6) + (((fld)&63)); // 111111

  w = 0;

  t = 0;
  t = (t<<3) + (((((fld)>>4)&1)<<2) + (((fld)>>1)&3)); // 010110

  n = 0;
  n = (n<<6) + (((fld)&63)); // 111111

  g = 0;
  g = (g<<6) + (((fld)&63)); // 111111

  x = 0;
  X.c[0] = a;  X.c[1] = b;  X.c[2] = c;  X.c[3] = d;  X.c[4] = e;  X.c[5] = h;  X.c[6] = i;  X.c[7] = j;  X.c[8] = k;  X.c[9] = l;  X.s = s;  X.f = f;  X.m = m;  X.w = w;  X.t = t;
  X.n = n;  X.g = g;  X.x = x;
}


// the family's configuration class (famcfg.inc): the level's shape, as
// the tables above have it
#define FC_NAME C8_hdr
#define FC_PFX D8_hdr_
#define FC_FAM hdr
#define FC_NC 10
#define FC_NMIX 3
#define FC_NAPM 2
#include "../../famcfg.inc"
