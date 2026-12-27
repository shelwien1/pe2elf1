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
static INLINE void HD_tint_ctx( int lv, int nr, int up, int sm, int cc, int un, int tj, uint* x ) {
  int u0,u1,u2,u3,u4;

  u0 = 0;
  u0 = u0*2 + (((lv)>0+(1-1)));
  u0 = u0*4 + HD_u0_nr[__min(15,__max(0,(nr)-(1-1)))];
  u0 = u0*2 + (((sm)>7+(1-1)));
  u0 = u0*2 + (((cc)>2+(1-1)));
  u0 = u0*5 + HD_u0_un[__min(12,__max(0,(un)-(1-1)))];

  u1 = 0;
  u1 = u1*3 + (((lv)>0+(1-1))+((lv)>4+(1-1)));
  u1 = u1*7 + HD_u1_un[__min(12,__max(0,(un)-(1-1)))];
  u1 = u1*3 + (((tj)>0+(1-1))+((tj)>4+(1-1)));

  u2 = 0;
  u2 = u2*3 + (((lv)>0+(1-1))+((lv)>2+(1-1)));
  u2 = u2*2 + (((nr)>2+(1-1)));
  u2 = u2*3 + (((up)>0+(1-1))+((up)>5+(1-1)));
  u2 = u2*3 + (((sm)>0+(1-1))+((sm)>3+(1-1)));
  u2 = u2*2 + (((cc)>0+(1-1)));
  u2 = u2*3 + (((un)>6+(1-1))+((un)>9+(1-1)));
  u2 = u2*6 + HD_u2_tj[__min(19,__max(0,(tj)-(1-1)))];

  u3 = 0;
  u3 = u3*4 + HD_u3_lv[__min(5,__max(0,(lv)-(1-1)))];
  u3 = u3*4 + HD_u3_cc[__min(3,__max(0,(cc)-(1-1)))];
  u3 = u3*3 + (((un)>1+(1-1))+((un)>3+(1-1)));

  u4 = 0;
  u4 = u4*2 + (((lv)>4+(1-1)));
  u4 = u4*2 + (((nr)>10+(1-1)));
  u4 = u4*6 + HD_u4_sm[__min(15,__max(0,(sm)-(1-1)))];
  u4 = u4*4 + HD_u4_cc[__min(3,__max(0,(cc)-(1-1)))];
  u4 = u4*5 + HD_u4_un[__min(12,__max(0,(un)-(1-1)))];
  u4 = u4*6 + HD_u4_tj[__min(19,__max(0,(tj)-(1-1)))];
  x[0] = uint(u0); x[1] = uint(u1); x[2] = uint(u2); x[3] = uint(u3); x[4] = uint(u4);
}
static INLINE uint HD_tint_set( int lv, int nr, int up, int sm, int tj ) {
  int ux;

  ux = 0;
  ux = ux*3 + (((tj)>0+(1-1))+((tj)>1+(1-1)));
  ux = ux*2 + (((up)>3+(1-1)));
  ux = ux*4 + HD_ux_lv[__min(5,__max(0,(lv)-(1-1)))];
  return uint(ux);
}
static INLINE uint HD_tint_sign( int cc, int sn, int su, int sp ) {
  int us;

  us = 0;
  us = us*3 + (((sn)>0+(1-1))+((sn)>1+(1-1)));
  us = us*3 + (((sp)>0+(1-1))+((sp)>1+(1-1)));
  us = us*2 + (((cc)>2+(1-1)));
  return uint(us);
}
static const uint HD_BYTE_SETS = uint(HD_bx_Volume), HD_STEP_SETS = uint(HD_sx_Volume), HD_TINT_SETS = uint(HD_ux_Volume);

// The numbers, within what they can be
#define N(n,lo,hi) static const int HD_N_##n = tc_clamp( HD_##n, lo, hi );
N(w0,0,65536) N(w1,0,65536) N(w2,0,65536) N(w3,0,65536) N(w4,0,65536) N(w5,0,65536) N(w6,0,65536) N(ra,0,8000) N(rb,1,1000) N(rd,1,1023)
N(lb,1,N_MAX) N(lm,1,N_MAX) N(cb,1,63) N(pa,1000,60000) N(pb,0,6300) N(pc,0,12700)
N(s0,0,65536) N(s1,0,65536) N(s2,0,65536) N(s3,0,65536) N(s4,0,65536) N(sa,0,8000) N(sb,1,1000) N(sd,1,1023) N(ls,1,N_MAX) N(cs,1,63)
N(t0,0,65536) N(t1,0,65536) N(t2,0,65536) N(t3,0,65536) N(t4,0,65536) N(ta,0,8000) N(tb,1,1000) N(td,1,1023) N(lt,1,N_MAX) N(ct,1,63)
N(ln,1,N_MAX) N(lo,1,N_MAX) N(lw,1,N_MAX)
#undef N
