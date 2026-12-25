// Made by IDX/idx2inc.pl of IDX/cm2.idx and cm2.inc: change those, and run ./mk.sh mod.
//
// Rows of the second model's tables: widths, probabilities, and weights of the mixer.

Table( Width, %M%W0, %M%w0_Volume );
Table( Width, %M%W1, %M%w1_Volume );
Table( Width, %M%W2, %M%w2_Volume );
Table( Width, %M%V0, %M%v0_Volume );
Table( Width, %M%V1, %M%v1_Volume );
Table( Width, %M%V2, %M%v2_Volume );
// (for each question one: is it as predicted, to which side, further, still further)
Table( Prob, %M%A1, %M%a1_Volume*4 );
Table( Prob, %M%A4Y, %M%a4y_Volume*4 );
Table( Prob, %M%A4Z, %M%a4z_Volume*4 );
Table( Prob, %M%A4N, %M%a4n_Volume*4 );
Table( Prob, %M%A5Y, %M%a5y_Volume*4 );
Table( Prob, %M%A5N, %M%a5n_Volume*4 );
Table( Prob, %M%A6, %M%a6_Volume*4 );
Table( Prob, %M%A7, %M%a7_Volume*4 );
Table( Prob, %M%D4, %M%d4_Volume*4 );
Table( Prob, %M%D5, %M%d5_Volume*4 );
Table( Prob, %M%D6, %M%d6_Volume*4 );
Table( Prob, %M%D7, %M%d7_Volume*4 );
Table( Prob, %M%Z0, %M%z0_Volume );
Table( Prob, %M%Z1, %M%z1_Volume );
Table( Prob, %M%Z2, %M%z2_Volume );
Table( Prob, %M%Z3, %M%z3_Volume );
Table( Prob, %M%S0, %M%s0_Volume );
Table( Prob, %M%S1, %M%s1_Volume );
Table( Prob, %M%S2, %M%s2_Volume );
Table( Prob, %M%S3, %M%s3_Volume );
Table( Prob, %M%F0, %M%f0_Volume );
Table( Prob, %M%F1, %M%f1_Volume );
Table( Prob, %M%F2, %M%f2_Volume );
Table( Prob, %M%F3, %M%f3_Volume );
Table( Prob, %M%F4, %M%f4_Volume );
Table( Prob, %M%F5, %M%f5_Volume );
Table( Prob, %M%F6, %M%f6_Volume );
Table( Prob, %M%F7, %M%f7_Volume );
Table( Prob, %M%M0, %M%m0_Volume );
Table( Prob, %M%M1, %M%m1_Volume );
Table( Prob, %M%M2, %M%m2_Volume );
Table( Prob, %M%M3, %M%m3_Volume );
Table( Prob, %M%M4, %M%m4_Volume );
Table( Prob, %M%M5, %M%m5_Volume );
Table( Prob, %M%M6, %M%m6_Volume );
Table( Prob, %M%M7, %M%m7_Volume );

// Where the mixer's rows of each question start: in its three sets one after another, its
// second layer, and what is made of its result
static const uint
  %M%ZA_AT = 0,
  %M%ZB_AT = %M%ZA_AT+uint(%M%za_Volume),
  %M%ZC_AT = %M%ZB_AT+uint(%M%zb_Volume),
  %M%SA_AT = %M%ZC_AT+uint(%M%zc_Volume),
  %M%SB_AT = %M%SA_AT+uint(%M%sa_Volume),
  %M%SC_AT = %M%SB_AT+uint(%M%sb_Volume),
  %M%FA_AT = %M%SC_AT+uint(%M%sc_Volume),
  %M%FB_AT = %M%FA_AT+uint(%M%fa_Volume),
  %M%FC_AT = %M%FB_AT+uint(%M%fb_Volume),
  %M%MA_AT = %M%FC_AT+uint(%M%fc_Volume),
  %M%MB_AT = %M%MA_AT+uint(%M%ma_Volume),
  %M%MC_AT = %M%MB_AT+uint(%M%mb_Volume),
  %M%SETS = %M%MC_AT+uint(%M%mc_Volume),
  %M%ZD_AT = 0,
  %M%SD_AT = %M%ZD_AT+uint(%M%zd_Volume),
  %M%FD_AT = %M%SD_AT+uint(%M%sd_Volume),
  %M%MD_AT = %M%FD_AT+uint(%M%fd_Volume),
  %M%FINS = %M%MD_AT+uint(%M%md_Volume),
  %M%ZE_AT = 0,
  %M%SE_AT = %M%ZE_AT+uint(%M%ze_Volume),
  %M%FE_AT = %M%SE_AT+uint(%M%se_Volume),
  %M%ME_AT = %M%FE_AT+uint(%M%fe_Volume),
  %M%MAPS = %M%ME_AT+uint(%M%me_Volume);

static void %M%fill( %M%T& T ) {
  #define F(N,n) clear( T.%M%##N, %M%##n##_Volume )
  #define F4(N,n) clear( T.%M%##N, %M%##n##_Volume*4 )
  F(W0,w0); F(W1,w1); F(W2,w2); F(V0,v0); F(V1,v1); F(V2,v2);
  F4(A1,a1); F4(A4Y,a4y); F4(A4Z,a4z); F4(A4N,a4n); F4(A5Y,a5y); F4(A5N,a5n); F4(A6,a6); F4(A7,a7); F4(D4,d4); F4(D5,d5);
  F4(D6,d6); F4(D7,d7);
  F(Z0,z0); F(Z1,z1); F(Z2,z2); F(Z3,z3); F(S0,s0); F(S1,s1); F(S2,s2); F(S3,s3); F(F0,f0); F(F1,f1);
  F(F2,f2); F(F3,f3); F(F4,f4); F(F5,f5); F(F6,f6); F(F7,f7); F(M0,m0); F(M1,m1); F(M2,m2); F(M3,m3);
  F(M4,m4); F(M5,m5); F(M6,m6); F(M7,m7);
  #undef F
  #undef F4
}

static INLINE void %M%widths( %M%T& T, Width** w, int ci, int k, int bd, int ba, int bg, int bo, int bp, int n, int some, int run, int nr ) {
  int w0,w1,w2;
  MakeIndex w0,w1,w2
  w[0] = T.%M%W0+w0; w[1] = T.%M%W1+w1; w[2] = T.%M%W2+w2;
}
static INLINE void %M%widths_dc( %M%T& T, Width** w, int ci, int sp, int ba, int bg ) {
  int v0,v1,v2;
  MakeIndex v0,v1,v2
  w[0] = T.%M%V0+v0; w[1] = T.%M%V1+v1; w[2] = T.%M%V2+v2;
}
static INLINE void %M%ac( %M%T& T, Prob** c, int ci, int k, int bd, int ba, int bg, int bo, int bp, int n, int some, int run, int nr, int nl, int nu ) {
  int a1,a6,a7;
  MakeIndex a1,a6,a7
  c[1] = T.%M%A1+a1*4; c[6] = T.%M%A6+a6*4; c[7] = T.%M%A7+a7*4;
}
static INLINE void %M%ac_y( %M%T& T, Prob** c, int ci, int k, int bd, int ba, int bg, int bo, int bp, int n, int some, int run, int nr, bool two, int sy, int sc, int sb ) {
  int a4y,a4z,a5y;
  if( two ) {
    MakeIndex a4z
    c[4] = T.%M%A4Z+a4z*4;
  } else {
    MakeIndex a4y
    c[4] = T.%M%A4Y+a4y*4;
  }
  MakeIndex a5y
  c[5] = T.%M%A5Y+a5y*4;
}
static INLINE void %M%ac_n( %M%T& T, Prob** c, int ci, int k, int bd, int ba, int bg, int bo, int bp, int n, int some, int run, int nr, int n1, int n8, int n9, int nl, int nu ) {
  int a4n,a5n;
  MakeIndex a4n,a5n
  c[4] = T.%M%A4N+a4n*4; c[5] = T.%M%A5N+a5n*4;
}
static INLINE void %M%dc( %M%T& T, Prob** c, int ci, int ba, int bg, int bo, int bp, int sp, int m, const uint* e, const uint* t ) {
  const int e0=e[0], e1=e[1], e2=e[2], e3=e[3], t0=t[0], t1=t[1], t2=t[2], t3=t[3]; int d4,d5,d6,d7;
  MakeIndex d4,d5,d6,d7
  c[4] = T.%M%D4+d4*4; c[5] = T.%M%D5+d5*4; c[6] = T.%M%D6+d6*4; c[7] = T.%M%D7+d7*4;
}
static INLINE void %M%zero( %M%T& T, Prob** c, uint* m, int ci, int k, int bd, int ba, int bg, int bo, int bp, int xx, int dq, int sure, int r ) {
  int z0,z1,z2,z3,za,zb,zc,zd,ze;
  MakeIndex z0,z1,z2,z3,za,zb,zc,zd,ze
  c[0] = T.%M%Z0+z0; if( k==0 ) c[1] = T.%M%Z1+z1; c[2] = T.%M%Z2+z2; c[3] = T.%M%Z3+z3;
  m[0] = %M%ZA_AT+uint(za); m[1] = %M%ZB_AT+uint(zb); m[2] = %M%ZC_AT+uint(zc); m[3] = %M%ZD_AT+uint(zd); m[4] = %M%ZE_AT+uint(ze);
}
static INLINE void %M%side( %M%T& T, Prob** c, uint* m, int ci, int k, int bd, int ba, int bg, int bo, int bp, int xx, int x3, int sure, int r, int sg ) {
  int s0,s1,s2,s3,sa,sb,sc,sd,se;
  MakeIndex s0,s1,s2,s3,sa,sb,sc,sd,se
  c[0] = T.%M%S0+s0; if( k==0 ) c[1] = T.%M%S1+s1; c[2] = T.%M%S2+s2; c[3] = T.%M%S3+s3;
  m[0] = %M%SA_AT+uint(sa); m[1] = %M%SB_AT+uint(sb); m[2] = %M%SC_AT+uint(sc); m[3] = %M%SD_AT+uint(sd); m[4] = %M%SE_AT+uint(se);
}
static INLINE void %M%far( %M%T& T, Prob** c, uint* m, int ci, int k, int bd, int ba, int bg, int bo, int bp, int xu, int sure, int r, int sg, int up, int z ) {
  int f0,f1,f2,f3,f4,f5,f6,f7,fa,fb,fc,fd,fe;
  MakeIndex f0,f1,f2,f3,f4,f5,f6,f7,fa,fb,fc,fd,fe
  c[0] = T.%M%F0+f0; c[1] = T.%M%F1+f1; c[2] = T.%M%F2+f2; c[3] = T.%M%F3+f3;
  if( z>1 ) { c[4] = T.%M%F4+f4; c[5] = T.%M%F5+f5; c[6] = T.%M%F6+f6; c[7] = T.%M%F7+f7; }
  m[0] = %M%FA_AT+uint(fa); m[1] = %M%FB_AT+uint(fb); m[2] = %M%FC_AT+uint(fc); m[3] = %M%FD_AT+uint(fd); m[4] = %M%FE_AT+uint(fe);
}
static INLINE void %M%mid( %M%T& T, Prob** c, uint* m, int ci, int k, int bd, int ba, int bg, int bo, int bp, int xu, int sg, int up, int a, int lo ) {
  int m0,m1,m2,m3,m4,m5,m6,m7,ma,mb,mc,md,me;
  MakeIndex m0,m1,m2,m3,m4,m5,m6,m7,ma,mb,mc,md,me
  c[0] = T.%M%M0+m0; c[1] = T.%M%M1+m1; c[2] = T.%M%M2+m2; c[3] = T.%M%M3+m3; c[4] = T.%M%M4+m4; c[5] = T.%M%M5+m5; c[6] = T.%M%M6+m6; c[7] = T.%M%M7+m7;
  m[0] = %M%MA_AT+uint(ma); m[1] = %M%MB_AT+uint(mb); m[2] = %M%MC_AT+uint(mc); m[3] = %M%MD_AT+uint(md); m[4] = %M%ME_AT+uint(me);
}

// The numbers, within what they can be
#define N(n,lo,hi) static const int %M%N_##n = tc_clamp( %M%##n, lo, hi );
N(lz,1,N_MAX) N(ls,1,N_MAX) N(lf,1,N_MAX) N(lm,1,N_MAX) N(cn,1,63) N(ra,0,8000) N(rb,1,1000) N(rd,1,255) N(ta,0,2000) N(tb,1,1000) N(td,1,255)
N(wg,1,1023) N(wp,1,511) N(wm,1,100) N(i0,0,65536) N(i1,0,65536) N(i2,0,65536)
N(j0,0,65536) N(j1,0,65536) N(j2,0,65536) N(j3,0,65536) N(j4,0,65536) N(j5,0,65536) N(j6,0,65536) N(j7,0,65536)
N(ha,0,16) N(hb,0,16) N(hc,0,16) N(hd,0,16) N(qa,1,31) N(qg,1,31) N(qo,1,31) N(qp,1,31) N(no,0,7) N(id,0,7)
N(la,1,15) N(lb,0,4096) N(lc,1,8) N(ld,1,15) N(le,0,4096) N(lg,1,16) N(ya,0,15) N(yb,0,15) N(yc,0,31) N(yd,1,31) N(dl,1,10) N(de,1,255)
#undef N
