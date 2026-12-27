// Made by IDX/idx2inc.pl of IDX/hd.idx and hd.inc: change those, and run ./mk.sh mod.

static INLINE uint %M%byte_set( int m0, int m1, int m2, int o, int or3 ) {
  int bx;
  MakeIndex bx
  return uint(bx);
}
static INLINE uint %M%own_set( int l, int u, int c, int r ) {
  int ow;
  MakeIndex ow
  return uint(ow);
}
static INLINE uint %M%warp_set( int d, int a, int e ) {
  int wx;
  MakeIndex wx
  return uint(wx);
}
static INLINE uint %M%step_set( int h, int j ) {
  int sx;
  MakeIndex sx
  return uint(sx);
}
static INLINE void %M%tint_ctx( int lv, int nr, int up, int sm, int cc, int un, int tj, uint* x ) {
  int u0,u1,u2,u3,u4;
  MakeIndex u0,u1,u2,u3,u4
  x[0] = uint(u0); x[1] = uint(u1); x[2] = uint(u2); x[3] = uint(u3); x[4] = uint(u4);
}
static INLINE uint %M%tint_set( int lv, int nr, int up, int sm, int tj ) {
  int ux;
  MakeIndex ux
  return uint(ux);
}
static INLINE uint %M%tint_sign( int cc, int sn, int su, int sp ) {
  int us;
  MakeIndex us
  return uint(us);
}
static const uint %M%BYTE_SETS = uint(%M%bx_Volume), %M%STEP_SETS = uint(%M%sx_Volume), %M%TINT_SETS = uint(%M%ux_Volume);
Table( Prob, %M%OWN, %M%ow_Volume );
Table( Prob, %M%WARP, %M%wx_Volume*12 );
Table( Prob, %M%TINT0, %M%u0_Volume );
Table( Prob, %M%TINT1, %M%u1_Volume );
Table( Prob, %M%TINT2, %M%u2_Volume );
Table( Prob, %M%TINT3, %M%u3_Volume );
Table( Prob, %M%TINT4, %M%u4_Volume );
Table( Prob, %M%TINTS, %M%us_Volume );

// The numbers, within what they can be
#define N(n,lo,hi) static const int %M%N_##n = tc_clamp( %M%##n, lo, hi );
N(w0,0,65536) N(w1,0,65536) N(w2,0,65536) N(w3,0,65536) N(w4,0,65536) N(w5,0,65536) N(w6,0,65536) N(ra,0,8000) N(rb,1,1000) N(rd,1,1023)
N(lb,1,N_MAX) N(lm,1,N_MAX) N(cb,1,63) N(pa,1000,60000) N(pb,0,6300) N(pc,0,12700)
N(s0,0,65536) N(s1,0,65536) N(s2,0,65536) N(s3,0,65536) N(s4,0,65536) N(sa,0,8000) N(sb,1,1000) N(sd,1,1023) N(ls,1,N_MAX) N(cs,1,63)
N(t0,0,65536) N(t1,0,65536) N(t2,0,65536) N(t3,0,65536) N(t4,0,65536) N(ta,0,8000) N(tb,1,1000) N(td,1,1023) N(lt,1,N_MAX) N(ct,1,63)
N(ln,1,N_MAX) N(lo,1,N_MAX) N(lw,1,N_MAX)
#undef N
