// Made by IDX/idx2inc.pl of IDX/cm1.idx and cm1.inc: change those, and run ./mk.sh mod.
//
// Rows of the first model's tables: widths, probabilities, and weights of the mixer.

Table( Width, %M%W0, %M%w0_Volume );
Table( Width, %M%W1, %M%w1_Volume );
Table( Width, %M%W2, %M%w2_Volume );
Table( Width, %M%W3, %M%w3_Volume );
Table( Width, %M%W4, %M%w4_Volume );
Table( Width, %M%W5, %M%w5_Volume );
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

// The mixer's rows: of the two sets, for each of the three questions
static const uint %M%MZB = uint(%M%za_Volume), %M%MSA = %M%MZB+uint(%M%zb_Volume), %M%MSB = %M%MSA+uint(%M%sa_Volume),
  %M%MFA = %M%MSB+uint(%M%sb_Volume), %M%MFB = %M%MFA+uint(%M%fa_Volume), %M%M_ALL = %M%MFB+uint(%M%fb_Volume);

static void %M%fill( %M%T& T ) {
  #define W(n) clear( T.%M%W##n, %M%w##n##_Volume )
  #define P(N,n) clear( T.%M%##N, %M%##n##_Volume )
  W(0); W(1); W(2); W(3); W(4); W(5);
  P(Z0,z0); P(Z1,z1); P(Z2,z2); P(Z3,z3); P(S0,s0); P(S1,s1); P(S2,s2); P(S3,s3); P(F0,f0); P(F1,f1); P(F2,f2); P(F3,f3);
  #undef W
  #undef P
}

static INLINE void %M%widths( %M%T& T, Width** w, int ci, int k, int bd, int nb, int in, int pr, int lu, int run ) {
  int w0,w1,w2,w3,w4,w5;
  MakeIndex w0,w1,w2,w3,w4,w5
  w[0] = T.%M%W0+w0; w[1] = T.%M%W1+w1; w[2] = T.%M%W2+w2; w[3] = T.%M%W3+w3; w[4] = T.%M%W4+w4; w[5] = T.%M%W5+w5;
}
static INLINE void %M%zero( %M%T& T, Prob** c, uint* m, int ci, int k, int bd, int nb, int in, int pr, int lu, int run, int s, int dq, int r ) {
  int z0,z1,z2,z3,za,zb;
  MakeIndex z0,z1,z2,z3,za,zb
  c[0] = T.%M%Z0+z0; c[1] = T.%M%Z1+z1; c[2] = T.%M%Z2+z2; c[3] = T.%M%Z3+z3; m[0] = uint(za); m[1] = %M%MZB+uint(zb);
}
static INLINE void %M%side( %M%T& T, Prob** c, uint* m, int ci, int k, int bd, int nb, int in, int pr, int lu, int run, int s, int r, int x3, int sg ) {
  int s0,s1,s2,s3,sa,sb;
  MakeIndex s0,s1,s2,s3,sa,sb
  c[0] = T.%M%S0+s0; c[1] = T.%M%S1+s1; c[2] = T.%M%S2+s2; c[3] = T.%M%S3+s3; m[0] = %M%MSA+uint(sa); m[1] = %M%MSB+uint(sb);
}
static INLINE void %M%far( %M%T& T, Prob** c, uint* m, int ci, int k, int bd, int nb, int in, int pr, int lu, int run, int s, int r, int z, int sg, int up ) {
  int f0,f1,f2,f3,fa,fb;
  MakeIndex f0,f1,f2,f3,fa,fb
  c[0] = T.%M%F0+f0; c[1] = T.%M%F1+f1; c[2] = T.%M%F2+f2; c[3] = T.%M%F3+f3; m[0] = %M%MFA+uint(fa); m[1] = %M%MFB+uint(fb);
}

// The numbers, within what they can be
#define N(n,lo,hi) static const int %M%N_##n = tc_clamp( %M%##n, lo, hi );
N(lz,1,N_MAX) N(ls,1,N_MAX) N(lf,1,N_MAX) N(cn,1,63) N(ra,0,8000) N(rb,1,1000) N(rd,1,255) N(wa,0,65536) N(wc,0,65536)
N(wg,1,1023) N(wp,100,2047) N(wm,1,255) N(e0,0,63) N(e1,0,63) N(e2,0,63) N(e3,0,63) N(e4,0,63) N(e5,0,63) N(e6,0,63) N(e7,0,63)
N(no,0,7) N(id,0,7) N(ei,1,65535) N(er,1,65535) N(el,1,N_MAX) N(fa,1,1023) N(fb,1,8191) N(fe,0,31) N(fn,4,20)
#undef N
// The curves: of nb, in, pr
static const signed char %M%NB[16] = { (signed char)tc_clamp( %M%u0, -64, 127 ), (signed char)tc_clamp( %M%u1, -64, 127 ), (signed char)tc_clamp( %M%u2, -64, 127 ), (signed char)tc_clamp( %M%u3, -64, 127 ), (signed char)tc_clamp( %M%u4, -64, 127 ), (signed char)tc_clamp( %M%u5, -64, 127 ), (signed char)tc_clamp( %M%u6, -64, 127 ), (signed char)tc_clamp( %M%u7, -64, 127 ), (signed char)tc_clamp( %M%u8, -64, 127 ), (signed char)tc_clamp( %M%u9, -64, 127 ), (signed char)tc_clamp( %M%ua, -64, 127 ), (signed char)tc_clamp( %M%ub, -64, 127 ), (signed char)tc_clamp( %M%uc, -64, 127 ), (signed char)tc_clamp( %M%ud, -64, 127 ), (signed char)tc_clamp( %M%ue, -64, 127 ), (signed char)tc_clamp( %M%uf, -64, 127 ) };
static const signed char %M%IN[16] = { (signed char)tc_clamp( %M%v0, -64, 127 ), (signed char)tc_clamp( %M%v1, -64, 127 ), (signed char)tc_clamp( %M%v2, -64, 127 ), (signed char)tc_clamp( %M%v3, -64, 127 ), (signed char)tc_clamp( %M%v4, -64, 127 ), (signed char)tc_clamp( %M%v5, -64, 127 ), (signed char)tc_clamp( %M%v6, -64, 127 ), (signed char)tc_clamp( %M%v7, -64, 127 ), (signed char)tc_clamp( %M%v8, -64, 127 ), (signed char)tc_clamp( %M%v9, -64, 127 ), (signed char)tc_clamp( %M%va, -64, 127 ), (signed char)tc_clamp( %M%vb, -64, 127 ), (signed char)tc_clamp( %M%vc, -64, 127 ), (signed char)tc_clamp( %M%vd, -64, 127 ), (signed char)tc_clamp( %M%ve, -64, 127 ), (signed char)tc_clamp( %M%vf, -64, 127 ) };
static const signed char %M%PR[16] = { (signed char)tc_clamp( %M%y0, -64, 127 ), (signed char)tc_clamp( %M%y1, -64, 127 ), (signed char)tc_clamp( %M%y2, -64, 127 ), (signed char)tc_clamp( %M%y3, -64, 127 ), (signed char)tc_clamp( %M%y4, -64, 127 ), (signed char)tc_clamp( %M%y5, -64, 127 ), (signed char)tc_clamp( %M%y6, -64, 127 ), (signed char)tc_clamp( %M%y7, -64, 127 ), (signed char)tc_clamp( %M%y8, -64, 127 ), (signed char)tc_clamp( %M%y9, -64, 127 ), (signed char)tc_clamp( %M%ya, -64, 127 ), (signed char)tc_clamp( %M%yb, -64, 127 ), (signed char)tc_clamp( %M%yc, -64, 127 ), (signed char)tc_clamp( %M%yd, -64, 127 ), (signed char)tc_clamp( %M%ye, -64, 127 ), (signed char)tc_clamp( %M%yf, -64, 127 ) };
