// net_cpu.inc - the network's trainer on a CPU's OpenCL device: the forward
// and backward passes as such a device runs them well.
//
// net_cl.inc's fwdbwd is written for a GPU: a work-item a row of the
// matrices, a barrier after every product.  On a CPU it takes 5 times as long
// as the host's own code (Xeon 2.8 GHz with AVX-512, book1's network: 15 ms a
// lane group's window and thread, the host 2.7).  Here a work-item is a whole
// lane group, its 16 lanes a vector (float16), without barriers, as the
// host's NetTrainer::Window:
//   the weights   packed by MR rows, so a product keeps MR sums in registers
//                 and reads its weights in order; by each work-item for
//                 itself (1% of its time), into its own scratch memory
//   activations   by OP or OQ rows and then by step, as the gradients'
//                 products read them (og)
// net_cwin leaves a group's gradients in GG, net_csum adds the groups up.
// All else (quant, stats, update, step) is net_cl.inc's, and so are the
// layouts: this source is compiled after that one.

#if GSTT_OPENCL

static const char* kNetCpuSrc = R"CLSRC(
typedef float16 V;
#define UP(n, k) (((n)+(k)-1)/(k)*(k))
#define HR UP(H, MR)
#define ER UP(E, MR)
// row i at step t of n: in the left side's panels (OP rows), the right one's (OQ)
#define PA(i, t, n) ((i)/OP*OP*(n)+(t)*OP+(i)%OP)
#define PB(i, t, n) ((i)/OQ*OQ*(n)+(t)*OQ+(i)%OQ)
// the packed weights (floats): forward, then transposed for the backward pass
#define P_ZX 0
#define P_ZH (P_ZX+HR*E)
#define P_RX (P_ZH+HR*H)
#define P_RH (P_RX+HR*E)
#define P_CX (P_RH+HR*H)
#define P_CH (P_CX+HR*E)
#define P_O (P_CH+HR*H)
#define B_O (P_O+ER*H)
#define B_CH (B_O+HR*E)
#define B_ZH (B_CH+HR*H)
#define B_RH (B_ZH+HR*H)
#define B_ZX (B_RH+HR*H)
#define B_RX (B_ZX+ER*H)
#define B_CX (B_RX+ER*H)
#define PKN UP(B_CX+ER*H, 16)
// a work-item's scratch memory, in V: the weights, then the activations
#define S_X (PKN/16)
#define S_H (S_X+UP(E, OQ)*T)
#define S_RH (S_H+UP(H, OQ)*(T+1))
#define S_Z (S_RH+UP(H, OQ)*T)
#define S_R (S_Z+UP(H, OP)*T)
#define S_C (S_R+UP(H, OP)*T)
#define S_Y (S_C+UP(H, OP)*T)
#define SCN (S_Y+UP(E, OP)*T)

// a loop of as many turns as the shape says, not unrolled: all of them were,
// and net_cwin took 7 s to build
#define LOOP __attribute__((opencl_unroll_hint(1))) for
// called, not inlined: a third of the time to build, and as fast
#define ONCE __attribute__((noinline))
inline float vsum(V v) { const float8 a = v.lo+v.hi; const float4 b = a.lo+a.hi; const float2 c = b.lo+b.hi; return c.x+c.y; }
// the lanes' sums of four
inline float4 f4sum(V v) { const float8 a = v.lo+v.hi; return a.lo+a.hi; }
inline float4 vsum4(V a, V b, V c, V d) {
  const float4 p = f4sum(a), q = f4sum(b), r = f4sum(c), s = f4sum(d);
  const float4 x = (float4)(p.xy, q.xy)+(float4)(p.zw, q.zw), y = (float4)(r.xy, s.xy)+(float4)(r.zw, s.zw);
  return (float4)(x.xz, y.xz)+(float4)(x.yw, y.yw);
}
inline V vsigm(V x) { return 1.0f/(1.0f+exp(-x)); }
inline V clamp8(V x) { return clamp(x, (V)(-8.0f), (V)(8.0f)); }

ONCE void pack(__global const float* W, int R, int C, __global float* p) {
  for( int i = 0; i<R; i += MR ) for( int j = 0; j<C; j++ ) for( int k = 0; k<MR; k++ ) *p++ = i+k<R ? W[(i+k)*C+j] : 0.0f;
}
ONCE void packt(__global const float* W, int R, int C, __global float* p) {
  for( int i = 0; i<C; i += MR ) for( int j = 0; j<R; j++ ) for( int k = 0; k<MR; k++ ) *p++ = i+k<C ? W[j*C+i+k] : 0.0f;
}
// out[i] += sum over C columns of W[i][j]*in[j], R rows (packed)
ONCE void mv(__global const float* W, int R, int C, const V* in, V* out) {
  for( int i = 0; i<R; i += MR ) {
    V a0 = out[i], a1 = out[i+1], a2 = out[i+2], a3 = out[i+3], a4 = out[i+4], a5 = out[i+5];
#if MR==8
    V a6 = out[i+6], a7 = out[i+7];
#endif
    for( int j = 0; j<C; j++, W += MR ) {
      const V x = in[j];
      a0 = mad(x, (V)(W[0]), a0); a1 = mad(x, (V)(W[1]), a1); a2 = mad(x, (V)(W[2]), a2);
      a3 = mad(x, (V)(W[3]), a3); a4 = mad(x, (V)(W[4]), a4); a5 = mad(x, (V)(W[5]), a5);
#if MR==8
      a6 = mad(x, (V)(W[6]), a6); a7 = mad(x, (V)(W[7]), a7);
#endif
    }
    out[i] = a0; out[i+1] = a1; out[i+2] = a2; out[i+3] = a3; out[i+4] = a4; out[i+5] = a5;
#if MR==8
    out[i+6] = a6; out[i+7] = a7;
#endif
  }
}
inline void add4(__global float* g, float4 v, int n) {
  if( n>=4 ) { vstore4(vload4(0, g)+v, 0, g); return; }
  g[0] += v.x;
  if( n>1 ) g[1] += v.y;
  if( n>2 ) g[2] += v.z;
}
// G[i][j] += sum over TT steps and the lanes of a[i]*b[j]: R rows of a, C of
// b, in panels of na and nb steps
ONCE void og(__global float* G, int R, int C, __global const V* a, int na, __global const V* b, int nb, int TT) {
  for( int i0 = 0; i0<R; i0 += 8 ) for( int j = 0; j<C; j += OQ ) for( int i = i0; i<min(R, i0+8); i += OP ) {
    __global const V *A = a+i*na, *B = b+j*nb;
#if OP==4
    V s00 = 0, s01 = 0, s02 = 0, s03 = 0, s10 = 0, s11 = 0, s12 = 0, s13 = 0;
    V s20 = 0, s21 = 0, s22 = 0, s23 = 0, s30 = 0, s31 = 0, s32 = 0, s33 = 0;
    for( int t = 0; t<TT; t++, A += 4, B += 4 ) {
      const V b0 = B[0], b1 = B[1], b2 = B[2], b3 = B[3];
      const V a0 = A[0], a1 = A[1], a2 = A[2], a3 = A[3];
      s00 = mad(a0, b0, s00); s01 = mad(a0, b1, s01); s02 = mad(a0, b2, s02); s03 = mad(a0, b3, s03);
      s10 = mad(a1, b0, s10); s11 = mad(a1, b1, s11); s12 = mad(a1, b2, s12); s13 = mad(a1, b3, s13);
      s20 = mad(a2, b0, s20); s21 = mad(a2, b1, s21); s22 = mad(a2, b2, s22); s23 = mad(a2, b3, s23);
      s30 = mad(a3, b0, s30); s31 = mad(a3, b1, s31); s32 = mad(a3, b2, s32); s33 = mad(a3, b3, s33);
    }
    __global float* g = G+i*C+j;
    add4(g, vsum4(s00, s01, s02, s03), C-j);
    if( i+1<R ) add4(g+C, vsum4(s10, s11, s12, s13), C-j);
    if( i+2<R ) add4(g+2*C, vsum4(s20, s21, s22, s23), C-j);
    if( i+3<R ) add4(g+3*C, vsum4(s30, s31, s32, s33), C-j);
#else                                   // 16 registers of 8: 12 sums
    V s00 = 0, s01 = 0, s02 = 0, s10 = 0, s11 = 0, s12 = 0;
    for( int t = 0; t<TT; t++, A += 2, B += 3 ) {
      const V a0 = A[0], a1 = A[1];
      s00 = mad(a0, B[0], s00); s01 = mad(a0, B[1], s01); s02 = mad(a0, B[2], s02);
      s10 = mad(a1, B[0], s10); s11 = mad(a1, B[1], s11); s12 = mad(a1, B[2], s12);
    }
    __global float* g = G+i*C+j;
    add4(g, vsum4(s00, s01, s02, s02), min(3, C-j));
    if( i+1<R ) add4(g+C, vsum4(s10, s11, s12, s12), min(3, C-j));
#endif
  }
}

// lane group lo/16+gid of slot sl.  train: its window w forward and backward,
// the gradients to GG; else every window forward, for the loss.  HS: the
// group's state where its last window ended, a vector a row; LOSS: at its
// first lane's place, from the first window on, or (train 2) the window's
__kernel __attribute__((reqd_work_group_size(1, 1, 1)))
void net_cwin(__global const float* Q, __global const uchar* D, __global const short* ST, __global const uchar* IDX, __global const short* TID,
              __global V* HS, __global float* GG, __global V* SCR, __global float* LOSS, __global const uint* LAY, SP sp, int train, int NB) {
  const int gid = get_global_id(0), sl = get_global_id(1);
  if( !SPI(on) ) return;
  const Lay L = lay_of(LAY, sl);
  const uint n = LAY[sl*LS+2], cs = LAY[sl*LS+3], nl = LAY[sl*LS+4], lane0 = SPI(lo)+gid*16;
  const float alpha = SPF(alpha);
  const int me = sl*NB+gid;
  Q += (size_t)sl*NPS;
  D += LAY[sl*LS+5]; ST += (size_t)LAY[sl*LS+6]; IDX += sl*256; TID += sl*256;
  HS += (size_t)(LAY[sl*LS+7]+lane0)/16*H; LOSS += LAY[sl*LS+7]+lane0;
  __global float* G = GG+(size_t)me*NPS;
  SCR += (size_t)me*SCN;
  __global float* P = (__global float*)SCR;
  __global V *SX = SCR+S_X, *SH = SCR+S_H, *SRH = SCR+S_RH, *SZ = SCR+S_Z, *SR = SCR+S_R, *SC = SCR+S_C, *SY = SCR+S_Y;
  pack(Q+L.ZX, H, E, P+P_ZX); pack(Q+L.ZH, H, H, P+P_ZH);
  pack(Q+L.RX, H, E, P+P_RX); pack(Q+L.RH, H, H, P+P_RH);
  pack(Q+L.CX, H, E, P+P_CX); pack(Q+L.CH, H, H, P+P_CH); pack(Q+L.O, E, H, P+P_O);
  if( train ) {
    packt(Q+L.O, E, H, P+B_O); packt(Q+L.CH, H, H, P+B_CH); packt(Q+L.ZH, H, H, P+B_ZH); packt(Q+L.RH, H, H, P+B_RH);
    packt(Q+L.ZX, H, E, P+B_ZX); packt(Q+L.RX, H, E, P+B_RX); packt(Q+L.CX, H, E, P+B_CX);
    LOOP( int i = 0; i<L.NP; i++ ) G[i] = 0;
  }
  uint i0[16], len[16];
  LOOP( int l = 0; l<16; l++ ) { const uint a = lane0+l; i0[l] = a<nl ? a*cs : 0; len[l] = a<nl ? min(cs, n-i0[l]) : 0; }
  const uint wa = train ? SPI(w) : 0, wb = train ? wa+1 : (cs+T-1)/T;
  V h[HR];
  float loss = wa && train<2 ? LOSS[0] : 0.0f;
  LOOP( int i = 0; i<HR; i++ ) h[i] = wa && i<H ? HS[i] : (V)(0.0f);
  short sym[T*16];
  V dgs[T];
  int TT = 0;
  for( uint w = wa; w<wb; w++ ) {
    const uint t0 = w*T;
    TT = (int)min((uint)T, cs-t0);
    if( train ) LOOP( int i = 0; i<UP(H, OQ); i++ ) SH[PB(i, 0, T+1)] = i<H ? h[i] : (V)(0.0f);
    LOOP( int t = 0; t<TT; t++ ) {
      V x[E], az[HR], ar[HR], ac[HR], y[ER];
      int sy[16];
      LOOP( int l = 0; l<16; l++ ) {
        const uint i = t0+t;
        const bool on = i<len[l];
        sy[l] = on ? D[i0[l]+i] : -1;
        const int s = on && i ? IDX[D[i0[l]+i-1]] : L.A;
        sym[t*16+l] = (short)s;
        __global const float* q = Q+s*E;
        LOOP( int k = 0; k<E; k++ ) ((float*)x)[k*16+l] = q[k];
      }
      LOOP( int i = 0; i<HR; i++ ) { az[i] = i<H ? Q[L.ZB+i] : 0.0f; ar[i] = i<H ? Q[L.RB+i] : 0.0f; ac[i] = i<H ? Q[L.CB+i] : 0.0f; }
      mv(P+P_ZX, H, E, x, az); mv(P+P_ZH, H, H, h, az);
      mv(P+P_RX, H, E, x, ar); mv(P+P_RH, H, H, h, ar);
      V rh[HR];
      LOOP( int i = 0; i<H; i++ ) { az[i] = vsigm(clamp8(az[i])); ar[i] = vsigm(clamp8(ar[i])); rh[i] = ar[i]*h[i]; }
      mv(P+P_CX, H, E, x, ac); mv(P+P_CH, H, H, rh, ac);
      LOOP( int i = 0; i<H; i++ ) {
        ac[i] = 2.0f*vsigm(2.0f*clamp8(ac[i]))-1.0f;
        h[i] = (1.0f-az[i])*h[i]+az[i]*ac[i];
      }
      if( train ) {
        LOOP( int i = 0; i<UP(E, OQ); i++ ) SX[PB(i, t, T)] = i<E ? x[i] : (V)(0.0f);
        LOOP( int i = 0; i<UP(H, OQ); i++ ) { SH[PB(i, t+1, T+1)] = i<H ? h[i] : (V)(0.0f); SRH[PB(i, t, T)] = i<H ? rh[i] : (V)(0.0f); }
        LOOP( int i = 0; i<H; i++ ) { SZ[PA(i, t, T)] = az[i]; SR[PA(i, t, T)] = ar[i]; SC[PA(i, t, T)] = ac[i]; }
      }
      LOOP( int i = 0; i<ER; i++ ) y[i] = 0.0f;
      mv(P+P_O, E, H, h, y);
      V ga = Q[L.GB];
      LOOP( int k = 0; k<H; k++ ) ga = mad(h[k], (V)(Q[L.G+k]), ga);
      const V gc = clamp(ga, (V)(-1.0f), (V)(4.0f));
      float yl[16*E], dyl[16*E];                 // the outputs by lane, and their gradient
      LOOP( int k = 0; k<E; k++ ) { const V v = clamp8(y[k]); LOOP( int l = 0; l<16; l++ ) yl[l*E+k] = ((const float*)&v)[l]; }
      // the coded bits of the step
      V xf[8];
      float *X = (float*)xf, sb[128], bit[128];
      int nd[128], ln[128], m = 0;
      LOOP( int l = 0; l<16; l++ ) if( sy[l]>=0 ) {
        const float *Y = yl+l*E, g1 = 1.0f+((const float*)&gc)[l];
        __global const short* st = ST+(size_t)(i0[l]+t0+t)*8;
        LOOP( int b = 0; b<8; b++ ) {
          const int k = TID[(sy[l]|256)>>(8-b)];
          if( k<0 ) continue;
          __global const float* v = Q+L.V+k*E;
          float a = 0;
#if E%16==0
          V u = 0;
          LOOP( int j = 0; j<E/16; j++ ) u = mad(vload16(j, v), vload16(j, Y), u);
          a = vsum(u);
#else
          LOOP( int j = 0; j<E; j++ ) a += v[j]*Y[j];
#endif
          nd[m] = k; ln[m] = l; bit[m] = (float)((sy[l]>>(7-b))&1);
          sb[m] = st[b]*(1.0f/256)*alpha;
          X[m] = sb[m]*g1+(Q[L.VB+k]+a);
          m++;
        }
      }
      V dg = 0;
      const int m0 = m;
      for( ; m%16; m++ ) { X[m] = 0; bit[m] = 1; }
      LOOP( int k = 0; k<m; k += 16 ) {
        const V p = vsigm(clamp(xf[k/16], (V)(-12.0f), (V)(12.0f))), b = vload16(0, bit+k);
        const V lb = -log2(1.0f-fabs(b-p));      // p for a 1, 1-p for a 0
        loss += vsum(lb);
        xf[k/16] = p-b;
      }
      loss -= (float)(m-m0);                     // (the padding: 1 bit each)
      if( !train ) continue;
      LOOP( int k = 0; k<16*E; k++ ) dyl[k] = 0;
      LOOP( int k = 0; k<m0; k++ ) {
        const float er = X[k], *Y = yl+ln[k]*E;
        float* dl = dyl+ln[k]*E;
        __global const float* v = Q+L.V+nd[k]*E;
        __global float* g = G+L.V+nd[k]*E;
        G[L.VB+nd[k]] += er;
        ((float*)&dg)[ln[k]] += er*sb[k];
#if E%16==0
        LOOP( int j = 0; j<E/16; j++ ) { vstore16(mad((V)(er), vload16(j, Y), vload16(j, g)), j, g); vstore16(mad((V)(er), vload16(j, v), vload16(j, dl)), j, dl); }
#else
        LOOP( int j = 0; j<E; j++ ) { g[j] += er*Y[j]; dl[j] += er*v[j]; }
#endif
      }
      LOOP( int k = 0; k<E; k++ ) {
        V v;
        LOOP( int l = 0; l<16; l++ ) ((float*)&v)[l] = dyl[l*E+k];
        SY[PA(k, t, T)] = select((V)(0.0f), v, isgreater(y[k], (V)(-8.0f)) & isless(y[k], (V)(8.0f)));
      }
      // the gate's gradient: as the host's (train.inc)
      const int16 hi = isgreaterequal(ga, (V)(4.0f)), lo = islessequal(ga, (V)(-1.0f));
      dgs[t] = select(dg, (V)(0.0f), (hi & islessequal(dg, (V)(0.0f))) | (lo & isgreaterequal(dg, (V)(0.0f))));
    }
  }
  LOSS[0] = loss;
  LOOP( int i = 0; i<H; i++ ) HS[i] = h[i];
  if( !train ) return;
  // backward; dhn: the state's gradient from the later steps
  const V sl_ = vsigm((V)(-8.0f)), su = vsigm((V)(8.0f));
  V dhn[HR], bz[H], br[H], bc[H], bg = 0;
  LOOP( int i = 0; i<HR; i++ ) dhn[i] = 0.0f;
  LOOP( int i = 0; i<H; i++ ) { bz[i] = 0.0f; br[i] = 0.0f; bc[i] = 0.0f; }
  LOOP( int t = TT-1; t>=0; t-- ) {
    V dy[E], dz[H], dr[H], dc[H], drh[HR], dh[HR], dx[ER];
    LOOP( int k = 0; k<E; k++ ) dy[k] = SY[PA(k, t, T)];
    mv(P+B_O, H, E, dy, dhn);
    const V dg = dgs[t];
    bg += dg;
    LOOP( int k = 0; k<H; k++ ) {
      const V g = dhn[k]+dg*Q[L.G+k], z = SZ[PA(k, t, T)], c = SC[PA(k, t, T)], nz = 1.0f-z, hp = SH[PB(k, t, T+1)];
      dh[k] = g*nz;
      dz[k] = select((V)(0.0f), g*(c-hp)*z*nz, isgreater(z, sl_) & isless(z, su));
      dc[k] = g*z*(1.0f-c*c);
      bz[k] += dz[k]; bc[k] += dc[k];
      SZ[PA(k, t, T)] = dz[k]; SC[PA(k, t, T)] = dc[k];
    }
    LOOP( int k = 0; k<HR; k++ ) drh[k] = 0.0f;
    mv(P+B_CH, H, H, dc, drh);
    LOOP( int k = 0; k<H; k++ ) {
      const V r = SR[PA(k, t, T)];
      dr[k] = select((V)(0.0f), drh[k]*SRH[PB(k, t, T)]*(1.0f-r), isgreater(r, sl_) & isless(r, su));
      dh[k] += drh[k]*r;
      br[k] += dr[k];
      SR[PA(k, t, T)] = dr[k];
    }
    LOOP( int k = H; k<HR; k++ ) dh[k] = 0.0f;
    mv(P+B_ZH, H, H, dz, dh); mv(P+B_RH, H, H, dr, dh);
    LOOP( int k = 0; k<ER; k++ ) dx[k] = 0.0f;
    mv(P+B_ZX, E, H, dz, dx); mv(P+B_RX, E, H, dr, dx); mv(P+B_CX, E, H, dc, dx);
    LOOP( int l = 0; l<16; l++ ) { __global float* g = G+sym[t*16+l]*E; LOOP( int k = 0; k<E; k++ ) g[k] += ((const float*)dx)[k*16+l]; }
    LOOP( int k = 0; k<H; k++ ) dhn[k] = dh[k];
  }
  og(G+L.ZX, H, E, SZ, T, SX, T, TT); og(G+L.ZH, H, H, SZ, T, SH, T+1, TT);
  og(G+L.RX, H, E, SR, T, SX, T, TT); og(G+L.RH, H, H, SR, T, SH, T+1, TT);
  og(G+L.CX, H, E, SC, T, SX, T, TT); og(G+L.CH, H, H, SC, T, SRH, T, TT);
  og(G+L.O, E, H, SY, T, SH+OQ, T+1, TT);        // the state after the step
  LOOP( int k = 0; k<H; k++ ) {
    V a = 0;
    LOOP( int t = 0; t<TT; t++ ) a = mad(dgs[t], SH[PB(k, t+1, T+1)], a);
    G[L.G+k] = vsum(a);
    G[L.ZB+k] = vsum(bz[k]); G[L.RB+k] = vsum(br[k]); G[L.CB+k] = vsum(bc[k]);
  }
  G[L.GB] = vsum(bg);
}

// a step's gradients: its groups' added up, CW weights a work-item
#define CW 4096
__kernel __attribute__((reqd_work_group_size(1, 1, 1)))
void net_csum(__global const float* GG, __global float* G, __global const uint* LAY, SP sp, int NB) {
  const int sl = get_global_id(1), a = get_global_id(0)*CW;
  if( !SPI(on) ) return;
  const Lay L = lay_of(LAY, sl);
  GG += (size_t)sl*NB*NPS; G += (size_t)sl*NPS;
  for( int i = a; i<min(a+CW, L.NP); i++ ) {
    float s = GG[i];
    for( int k = 1; k<NB; k++ ) s += GG[(size_t)k*NPS+i];
    G[i] = s;
  }
}
)CLSRC";

#endif
