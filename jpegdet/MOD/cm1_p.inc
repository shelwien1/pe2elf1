// Made by IDX/idx2inc.pl of IDX/cm1.idx and cm1.inc: change those, and run ./mk.sh mod.
//
// Rows of the first model's tables: widths, probabilities, and weights of the mixer.


// The mixer's rows: of the two sets, for each of the three questions
static const uint C1_MZB = uint(C1_za_Volume), C1_MSA = C1_MZB+uint(C1_zb_Volume), C1_MSB = C1_MSA+uint(C1_sa_Volume),
  C1_MFA = C1_MSB+uint(C1_sb_Volume), C1_MFB = C1_MFA+uint(C1_fa_Volume), C1_M_ALL = C1_MFB+uint(C1_fb_Volume);

static void C1_fill( C1_T& T ) {
  #define W(n) clear( T.C1_W##n, C1_w##n##_Volume )
  #define P(N,n) clear( T.C1_##N, C1_##n##_Volume )
  W(0); W(1); W(2); W(3); W(4); W(5);
  P(Z0,z0); P(Z1,z1); P(Z2,z2); P(Z3,z3); P(S0,s0); P(S1,s1); P(S2,s2); P(S3,s3); P(F0,f0); P(F1,f1); P(F2,f2); P(F3,f3);
  #undef W
  #undef P
}

static INLINE void C1_widths( C1_T& T, Width** w, int ci, int k, int bd, int nb, int in, int pr, int lu, int run ) {
  int w0,w1,w2,w3,w4,w5;

  w0 = 0;
  w0 = (w0<<5) + (((((k)>>2)&15)<<1) + ((k)&1)); // 111101
  w0 = w0*4 + C1_w0_nb[__min(32,__max(0,(nb)-(1-1)))];
  w0 = w0*2 + (((run)>2+(1-1)));

  w1 = 0;
  w1 = w1*2 + (((ci)>0+(1-1)));
  w1 = w1*3 + (((bd)>5+(1-1))+((bd)>6+(1-1)));
  w1 = w1*2 + (((lu)>7+(1-1)));
  w1 = w1*3 + (((run)>0+(1-1))+((run)>14+(1-1)));

  w2 = 0;
  w2 = w2*3 + (((ci)>0+(1-1))+((ci)>1+(1-1)));
  w2 = w2*4 + C1_w2_bd[__min(12,__max(0,(bd)-(1-1)))];
  w2 = w2*5 + C1_w2_pr[__min(32,__max(0,(pr)-(1-1)))];

  w3 = 0;
  w3 = w3*2 + (((ci)>0+(1-1)));
  w3 = w3*7 + C1_w3_bd[__min(12,__max(0,(bd)-(1-1)))];
  w3 = w3*7 + C1_w3_pr[__min(32,__max(0,(pr)-(1-1)))];
  w3 = w3*3 + (((in)>12+(1-1))+((in)>19+(1-1)));

  w4 = 0;
  w4 = w4*2 + (((ci)>0+(1-1)));
  w4 = w4*4 + C1_w4_bd[__min(12,__max(0,(bd)-(1-1)))];
  w4 = w4*4 + C1_w4_nb[__min(32,__max(0,(nb)-(1-1)))];
  w4 = w4*5 + C1_w4_in[__min(32,__max(0,(in)-(1-1)))];
  w4 = w4*4 + C1_w4_pr[__min(32,__max(0,(pr)-(1-1)))];

  w5 = 0;
  w5 = w5*2 + (((ci)>0+(1-1)));
  w5 = w5*7 + C1_w5_lu[__min(32,__max(0,(lu)-(1-1)))];
  w5 = w5*3 + (((nb)>1+(1-1))+((nb)>3+(1-1)));
  w5 = w5*3 + (((run)>8+(1-1))+((run)>14+(1-1)));
  w[0] = T.C1_W0+w0; w[1] = T.C1_W1+w1; w[2] = T.C1_W2+w2; w[3] = T.C1_W3+w3; w[4] = T.C1_W4+w4; w[5] = T.C1_W5+w5;
}
static INLINE void C1_zero( C1_T& T, Prob** c, uint* m, int ci, int k, int bd, int nb, int in, int pr, int lu, int run, int s, int dq, int r ) {
  int z0,z1,z2,z3,za,zb;

  z0 = 0;
  z0 = z0*2 + (((ci)>0+(1-1)));
  z0 = (z0<<6) + (((k)&63)); // 111111
  z0 = z0*4 + C1_z0_r[__min(3,__max(0,(r)-(1-1)))];
  z0 = z0*2 + (((dq)>3+(1-1)));

  z1 = 0;
  z1 = z1*2 + (((ci)>0+(1-1)));
  z1 = z1*7 + C1_z1_dq[__min(12,__max(0,(dq)-(1-1)))];
  z1 = z1*7 + C1_z1_s[__min(30,__max(0,(s)-(1-1)))];
  z1 = z1*2 + (((in)>3+(1-1)));

  z2 = 0;
  z2 = z2*3 + (((in)>10+(1-1))+((in)>14+(1-1)));
  z2 = z2*3 + (((r)>0+(1-1))+((r)>1+(1-1)));
  z2 = z2*5 + C1_z2_dq[__min(12,__max(0,(dq)-(1-1)))];

  z3 = 0;
  z3 = z3*6 + C1_z3_pr[__min(32,__max(0,(pr)-(1-1)))];
  z3 = z3*4 + C1_z3_bd[__min(12,__max(0,(bd)-(1-1)))];
  z3 = z3*4 + C1_z3_dq[__min(12,__max(0,(dq)-(1-1)))];
  z3 = z3*3 + (((r)>0+(1-1))+((r)>2+(1-1)));

  za = 0;
  za = za*4 + C1_za_bd[__min(12,__max(0,(bd)-(1-1)))];
  za = za*2 + (((lu)>27+(1-1)));

  zb = 0;
  zb = zb*3 + (((s)>3+(1-1))+((s)>17+(1-1)));
  zb = zb*3 + (((dq)>9+(1-1))+((dq)>11+(1-1)));
  zb = zb*3 + (((r)>0+(1-1))+((r)>1+(1-1)));
  c[0] = T.C1_Z0+z0; c[1] = T.C1_Z1+z1; c[2] = T.C1_Z2+z2; c[3] = T.C1_Z3+z3; m[0] = uint(za); m[1] = C1_MZB+uint(zb);
}
static INLINE void C1_side( C1_T& T, Prob** c, uint* m, int ci, int k, int bd, int nb, int in, int pr, int lu, int run, int s, int r, int x3, int sg ) {
  int s0,s1,s2,s3,sa,sb;

  s0 = 0;
  s0 = s0*2 + (((sg)>1+(1-1)));
  s0 = s0*3 + (((ci)>0+(1-1))+((ci)>1+(1-1)));
  s0 = (s0<<6) + (((k)&63)); // 111111

  s1 = 0;
  s1 = s1*2 + (((sg)>1+(1-1)));
  s1 = s1*2 + (((r)>1+(1-1)));

  s2 = 0;
  s2 = s2*3 + (((sg)>0+(1-1))+((sg)>1+(1-1)));
  s2 = s2*2 + (((ci)>0+(1-1)));
  s2 = s2*5 + C1_s2_bd[__min(12,__max(0,(bd)-(1-1)))];
  s2 = s2*3 + (((r)>1+(1-1))+((r)>2+(1-1)));

  s3 = 0;
  s3 = s3*3 + (((sg)>0+(1-1))+((sg)>1+(1-1)));
  s3 = s3*6 + C1_s3_pr[__min(32,__max(0,(pr)-(1-1)))];
  s3 = s3*2 + (((r)>2+(1-1)));

  sa = 0;
  sa = sa*2 + (((ci)>0+(1-1)));
  sa = sa*4 + C1_sa_bd[__min(12,__max(0,(bd)-(1-1)))];
  sa = sa*3 + (((r)>1+(1-1))+((r)>2+(1-1)));

  sb = 0;
  sb = sb*3 + (((s)>15+(1-1))+((s)>23+(1-1)));
  sb = sb*2 + (((sg)>0+(1-1)));
  c[0] = T.C1_S0+s0; c[1] = T.C1_S1+s1; c[2] = T.C1_S2+s2; c[3] = T.C1_S3+s3; m[0] = C1_MSA+uint(sa); m[1] = C1_MSB+uint(sb);
}
static INLINE void C1_far( C1_T& T, Prob** c, uint* m, int ci, int k, int bd, int nb, int in, int pr, int lu, int run, int s, int r, int z, int sg, int up ) {
  int f0,f1,f2,f3,fa,fb;

  f0 = 0;
  f0 = f0*4 + C1_f0_z[__min(15,__max(0,(z)-(1-1)))];
  f0 = (f0<<6) + (((k)&63)); // 111111
  f0 = f0*2 + (((r)>0+(1-1)));

  f1 = 0;
  f1 = f1*2 + (((z)>2+(1-1)));
  f1 = f1*3 + (((nb)>8+(1-1))+((nb)>15+(1-1)));
  f1 = f1*2 + (((r)>1+(1-1)));

  f2 = 0;
  f2 = f2*3 + (((pr)>18+(1-1))+((pr)>20+(1-1)));
  f2 = f2*2 + (((s)>15+(1-1)));

  f3 = 0;
  f3 = f3*7 + C1_f3_z[__min(15,__max(0,(z)-(1-1)))];
  f3 = f3*3 + (((sg)>0+(1-1))+((sg)>1+(1-1)));
  f3 = f3*2 + (((up)>0+(1-1)));
  f3 = f3*5 + C1_f3_bd[__min(12,__max(0,(bd)-(1-1)))];
  f3 = f3*3 + (((r)>1+(1-1))+((r)>2+(1-1)));

  fa = 0;
  fa = fa*6 + C1_fa_z[__min(15,__max(0,(z)-(1-1)))];
  fa = fa*2 + (((ci)>0+(1-1)));
  fa = fa*3 + (((bd)>0+(1-1))+((bd)>8+(1-1)));
  fa = fa*2 + (((r)>2+(1-1)));

  fb = 0;
  fb = fb*6 + C1_fb_z[__min(15,__max(0,(z)-(1-1)))];
  fb = fb*3 + (((nb)>16+(1-1))+((nb)>23+(1-1)));
  c[0] = T.C1_F0+f0; c[1] = T.C1_F1+f1; c[2] = T.C1_F2+f2; c[3] = T.C1_F3+f3; m[0] = C1_MFA+uint(fa); m[1] = C1_MFB+uint(fb);
}

// The numbers, within what they can be
#define N(n,lo,hi) static const int C1_N_##n = tc_clamp( C1_##n, lo, hi );
N(lz,1,N_MAX) N(ls,1,N_MAX) N(lf,1,N_MAX) N(cn,1,63) N(ra,0,8000) N(rb,1,1000) N(rd,1,255) N(wa,0,65536) N(wc,0,65536)
N(wg,1,1023) N(wp,100,2047) N(wm,1,255) N(e0,0,63) N(e1,0,63) N(e2,0,63) N(e3,0,63) N(e4,0,63) N(e5,0,63) N(e6,0,63) N(e7,0,63)
N(no,0,7) N(id,0,7) N(ei,1,65535) N(er,1,65535) N(el,1,N_MAX) N(fa,1,1023) N(fb,1,8191) N(fe,0,31) N(fn,4,20)
#undef N
// The curves: of nb, in, pr
static const signed char C1_NB[16] = { (signed char)tc_clamp( C1_u0, -64, 127 ), (signed char)tc_clamp( C1_u1, -64, 127 ), (signed char)tc_clamp( C1_u2, -64, 127 ), (signed char)tc_clamp( C1_u3, -64, 127 ), (signed char)tc_clamp( C1_u4, -64, 127 ), (signed char)tc_clamp( C1_u5, -64, 127 ), (signed char)tc_clamp( C1_u6, -64, 127 ), (signed char)tc_clamp( C1_u7, -64, 127 ), (signed char)tc_clamp( C1_u8, -64, 127 ), (signed char)tc_clamp( C1_u9, -64, 127 ), (signed char)tc_clamp( C1_ua, -64, 127 ), (signed char)tc_clamp( C1_ub, -64, 127 ), (signed char)tc_clamp( C1_uc, -64, 127 ), (signed char)tc_clamp( C1_ud, -64, 127 ), (signed char)tc_clamp( C1_ue, -64, 127 ), (signed char)tc_clamp( C1_uf, -64, 127 ) };
static const signed char C1_IN[16] = { (signed char)tc_clamp( C1_v0, -64, 127 ), (signed char)tc_clamp( C1_v1, -64, 127 ), (signed char)tc_clamp( C1_v2, -64, 127 ), (signed char)tc_clamp( C1_v3, -64, 127 ), (signed char)tc_clamp( C1_v4, -64, 127 ), (signed char)tc_clamp( C1_v5, -64, 127 ), (signed char)tc_clamp( C1_v6, -64, 127 ), (signed char)tc_clamp( C1_v7, -64, 127 ), (signed char)tc_clamp( C1_v8, -64, 127 ), (signed char)tc_clamp( C1_v9, -64, 127 ), (signed char)tc_clamp( C1_va, -64, 127 ), (signed char)tc_clamp( C1_vb, -64, 127 ), (signed char)tc_clamp( C1_vc, -64, 127 ), (signed char)tc_clamp( C1_vd, -64, 127 ), (signed char)tc_clamp( C1_ve, -64, 127 ), (signed char)tc_clamp( C1_vf, -64, 127 ) };
static const signed char C1_PR[16] = { (signed char)tc_clamp( C1_y0, -64, 127 ), (signed char)tc_clamp( C1_y1, -64, 127 ), (signed char)tc_clamp( C1_y2, -64, 127 ), (signed char)tc_clamp( C1_y3, -64, 127 ), (signed char)tc_clamp( C1_y4, -64, 127 ), (signed char)tc_clamp( C1_y5, -64, 127 ), (signed char)tc_clamp( C1_y6, -64, 127 ), (signed char)tc_clamp( C1_y7, -64, 127 ), (signed char)tc_clamp( C1_y8, -64, 127 ), (signed char)tc_clamp( C1_y9, -64, 127 ), (signed char)tc_clamp( C1_ya, -64, 127 ), (signed char)tc_clamp( C1_yb, -64, 127 ), (signed char)tc_clamp( C1_yc, -64, 127 ), (signed char)tc_clamp( C1_yd, -64, 127 ), (signed char)tc_clamp( C1_ye, -64, 127 ), (signed char)tc_clamp( C1_yf, -64, 127 ) };
