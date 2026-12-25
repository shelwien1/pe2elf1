// Made by IDX/idx2inc.pl of IDX/hd.idx and hd.inc: change those, and run ./mk.sh mod.

static INLINE uint HD_byte_set( int m0, int m1, int m2, int o, int or3 ) {
  int bx;

  bx = 0;
  bx = bx*3 + (((m0)>0+(1-1))+((m0)>1+(1-1)));
  bx = bx*2 + (((m1)>1+(1-1)));
  bx = bx*3 + (((o)>1+(1-1))+((o)>2+(1-1)));
  return uint(bx);
}
static INLINE uint HD_own_set( int l, int u, int c, int r ) {
  int ow;

  ow = 0;
  ow = ow*3 + (((l)>0+(1-1))+((l)>1+(1-1)));
  ow = ow*3 + (((u)>0+(1-1))+((u)>1+(1-1)));
  return uint(ow);
}
static INLINE uint HD_warp_set( int d, int a, int e ) {
  int wx;

  wx = 0;
  wx = wx*3 + (((d)>0+(1-1))+((d)>5+(1-1)));
  return uint(wx);
}
static INLINE uint HD_step_set( int h, int j ) {
  int sx;

  sx = 0;
  sx = sx*2 + (((h)>0+(1-1)));
  sx = sx*2 + (((j)>0+(1-1)));
  return uint(sx);
}
static const uint HD_BYTE_SETS = uint(HD_bx_Volume), HD_STEP_SETS = uint(HD_sx_Volume);

// The numbers, within what they can be
#define N(n,lo,hi) static const int HD_N_##n = tc_clamp( HD_##n, lo, hi );
N(w0,0,65536) N(w1,0,65536) N(w2,0,65536) N(w3,0,65536) N(w4,0,65536) N(w5,0,65536) N(w6,0,65536) N(ra,0,8000) N(rb,1,1000) N(rd,1,1023)
N(lb,1,N_MAX) N(lm,1,N_MAX) N(cb,1,63) N(pa,1000,60000) N(pb,0,6300) N(pc,0,12700)
N(s0,0,65536) N(s1,0,65536) N(s2,0,65536) N(s3,0,65536) N(s4,0,65536) N(sa,0,8000) N(sb,1,1000) N(sd,1,1023) N(ls,1,N_MAX) N(cs,1,63)
N(ln,1,N_MAX) N(lo,1,N_MAX) N(lw,1,N_MAX)
#undef N
