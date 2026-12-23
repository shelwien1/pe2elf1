// rnn_cl.inc - the recurrent mode's OpenCL kernels and their host side.
//
// Two kinds of work go to the device:
//  - training (encoder): one BPTT window of every lane per launch, forward
//    and backward (rnn_train), then the weight gradients summed over lanes
//    and steps (rnn_wgrad).  The parameter update itself (quantization, rate
//    term, Adam) stays on the host: it is the same code for both paths and
//    costs nothing next to the window.  The forward pass adds in the host's
//    order and should agree with it to the last bit except for exp2; the
//    backward sums run in another order.  A model trained on a device can
//    therefore differ from one trained on the host; both are stored as
//    integers and decode anywhere.
//  - integer inference (encoder and decoder): the network step in exact
//    integer arithmetic as in RnnInt::Step, so its frequencies are the
//    host's bit for bit on any device.  rnn_int_enc runs many steps of every
//    lane where the bytes are known (coding, exact sizes); rnn_int_step runs
//    one step of every lane, for decoding and for the lane-shared models,
//    where the next byte comes out of the range coder.
// The range coders and the shared adaptive models stay on the host.
//
// Layout: a work-group of LB x RB work-items runs LB lanes; work-item
// (l, r0) handles rows r0, r0+RB, .. of every matrix-vector product for lane
// l (dimension 0, the one compilers vectorize and GPUs coalesce), so
// the LB work-items of a row read the same weight and consecutive rows read
// consecutive addresses (forward products use the transposed matrices).
// This is the host's 16-lane vector layout: LB is 16 on CPU devices, where
// the compiler vectorizes across work-items, and 4 elsewhere, so that a
// GPU gets more work-groups.

static const char* kRnnClCommon = R"CLSRC(
#pragma OPENCL FP_CONTRACT OFF
#define EH (E+H)
#define RB (LS/LB)
// helpers with barriers must be inlined: called, they force some compilers
// (Intel's CPU runtime) onto a slow path for every barrier
#define INLINE_B inline __attribute__((always_inline))

// reductions over the rows of the work-group, per lane
#define LANE_RED(name, type, op)                                              \
INLINE_B type name(type v, __local type* red, int r0, int l) {                \
  red[r0*LB+l] = v;                                                           \
  barrier(CLK_LOCAL_MEM_FENCE);                                               \
  for( int s = RB/2; s>0; s >>= 1 ) {                                         \
    if( r0<s ) { const type a = red[r0*LB+l], b = red[(r0+s)*LB+l];           \
                 red[r0*LB+l] = op; }                                         \
    barrier(CLK_LOCAL_MEM_FENCE);                                             \
  }                                                                           \
  const type r = red[l];                                                      \
  barrier(CLK_LOCAL_MEM_FENCE);                                               \
  return r;                                                                   \
}
// a[k] += sum_j W[j*ws+i+k*RB]*v[j][l] for the rows i+k*RB, k < 4: four
// independent sums, each in the host's order (rows past R repeat R-1 and
// are not used)
INLINE_B void dot4(__global const float* W, int ws, int i, int R, int n, __local const float* v, int l,
                   float* a) {
  const int i1 = min(i+RB, R-1), i2 = min(i+2*RB, R-1), i3 = min(i+3*RB, R-1);
  for( int j = 0; j<n; j++ ) {
    const float x = v[j*LB+l];
    __global const float* w = W+j*ws;
    a[0] += w[i]*x; a[1] += w[i1]*x; a[2] += w[i2]*x; a[3] += w[i3]*x;
  }
}
#define FOR4(i, R) for( int i = r0; i<(R); i += 4*RB )
#define INIT4(a, expr) float a[4]; for( int k_ = 0; k_<4; k_++ ) { const int row = min(i+k_*RB, R_-1); a[k_] = (expr); }

LANE_RED(lane_maxf, float, fmax(a, b))
LANE_RED(lane_sumf, float, a+b)
LANE_RED(lane_maxi, int, max(a, b))
LANE_RED(lane_sumu, uint, a+b)
)CLSRC";

static const char* kRnnClTrain = R"CLSRC(
// pre-activation -> the decoder's table value, and the derivative inside the
// clip range (straight through the rounding)
inline void act(float a, __constant float* tv, __constant float* td, float* v, float* d) {
  const float P = floor(a*32.0f+0.5f);
  const int idx = (int)clamp(P, -256.0f, 255.0f)+256;
  *v = tv[idx];
  *d = (P>=-256.0f && P<=255.0f) ? td[idx] : 0.0f;
}

// scratch of one lane, t-major:
//   XT[T][E] HT[T+1][H]
//   G[10][T][H]: Z R C RH DZ DR DC DAz DAr DAc
//   Y[4][T][E]:  Y MY DY DX
//   P[2][T][A]:  P DL
#define S_HT (T*E)
#define S_ZT (S_HT+(T+1)*H)
#define S_YT (S_ZT+10*T*H)
#define S_PR (S_YT+4*T*E)
#define XT(t, j) S[(t)*E+(j)]
#define HT(t, j) S[S_HT+(t)*H+(j)]
#define GT(k, t, j) S[S_ZT+((k)*T+(t))*H+(j)]
#define YT(k, t, j) S[S_YT+((k)*T+(t))*E+(j)]
#define PR(k, t, j) S[S_PR+((k)*T+(t))*A+(j)]

// wq: Wg[3][H][EH] WzrT[EH][2H] WcT[EH][H] bg[3][H] Oq[E][H] OqT[H][E]
//     Eq[A+1][E] EqT[E][A] ob[A] h0[H]
__kernel __attribute__((reqd_work_group_size(LB, RB, 1)))
void rnn_train(__global const int* sym, int Lp, int w, int first, float sc, int A, int SCR,
               __global const float* wq, __global float* hstate, __global float* scr,
               __global float* lossv, __global float* dh0) {
  const int l = get_local_id(0), r0 = get_local_id(1), b = get_group_id(1)*LB+l;
  __global const float* Wg = wq;
  __global const float* WzrT = Wg+3*H*EH;
  __global const float* WcT = WzrT+2*H*EH;
  __global const float* bg = WcT+H*EH;
  __global const float* Oq = bg+3*H;
  __global const float* OqT = Oq+E*H;
  __global const float* Eq = OqT+E*H;
  __global const float* EqT = Eq+(A+1)*E;
  __global const float* ob = EqT+E*A;
  __global const float* h0 = ob+A;
  __global float* S = scr+(size_t)b*SCR;

  __local float u[EH*LB], hc[H*LB], zz[H*LB], rr[H*LB], cc[H*LB], yv[E*LB], lg[AMAX*LB], red[LS];
  __local float dy[E*LB], dhn[H*LB], daz[H*LB], dar[H*LB], du2[EH*LB];
  __local int insym[T*LB], tgt[T*LB];
  // the backward pass reuses the forward's buffers
  __local float* dz = zz;
  __local float* dh = rr;
  __local float* dac = cc;
  __local float* du = u;
  __local float* dl = lg;

  for( int i = r0; i<T; i += RB ) {
    const int p = w*T+i;
    const int s = p==0 ? A : sym[b*Lp+p-1];
    insym[i*LB+l] = s<0 ? A : s;
    tgt[i*LB+l] = sym[b*Lp+p];
  }
  for( int i = r0; i<H; i += RB ) hc[i*LB+l] = first ? h0[i] : hstate[b*H+i];
  barrier(CLK_LOCAL_MEM_FENCE);

  float lsum = 0.0f;
  for( int t = 0; t<T; t++ ) {
    const int s = insym[t*LB+l];
    for( int j = r0; j<E; j += RB ) { const float v = Eq[s*E+j]; u[j*LB+l] = v; XT(t, j) = v; }
    for( int j = r0; j<H; j += RB ) { const float v = hc[j*LB+l]; u[(E+j)*LB+l] = v; HT(t, j) = v; }
    barrier(CLK_LOCAL_MEM_FENCE);
    { const int R_ = 2*H;
      FOR4(i, R_) {
        INIT4(a, bg[row])
        dot4(WzrT, 2*H, i, R_, EH, u, l, a);
        for( int k = 0; k<4; k++ ) {
          const int ii = i+k*RB;
          if( ii>=R_ ) break;
          float v, d;
          act(a[k], kSigF, kSigD, &v, &d);
          if( ii<H ) { zz[ii*LB+l] = v; GT(0, t, ii) = v; GT(4, t, ii) = d; }
          else { rr[(ii-H)*LB+l] = v; GT(1, t, ii-H) = v; GT(5, t, ii-H) = d; }
        }
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    for( int j = r0; j<H; j += RB ) {
      const float rh = floor((rr[j*LB+l]*256.0f)*(hc[j*LB+l]*128.0f)*(1.0f/256.0f)+0.5f)*(1.0f/128.0f);
      u[(E+j)*LB+l] = rh;
      GT(3, t, j) = rh;
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    { const int R_ = H;
      FOR4(i, R_) {
        INIT4(a, bg[2*H+row])
        dot4(WcT, H, i, R_, EH, u, l, a);
        for( int k = 0; k<4; k++ ) {
          const int ii = i+k*RB;
          if( ii>=R_ ) break;
          float v, d;
          act(a[k], kTanF, kTanD, &v, &d);
          cc[ii*LB+l] = v; GT(2, t, ii) = v; GT(6, t, ii) = d;
        }
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    for( int i = r0; i<H; i += RB ) {
      const float zi = zz[i*LB+l]*256.0f, hi = hc[i*LB+l]*128.0f;
      const float hn = floor(((256.0f-zi)*hi+zi*(cc[i*LB+l]*128.0f)+128.0f)*(1.0f/256.0f))*(1.0f/128.0f);
      hc[i*LB+l] = hn;
      HT(t+1, i) = hn;
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    { const int R_ = E;
      FOR4(i, R_) {
        INIT4(a, 0.0f)
        dot4(OqT, E, i, R_, H, hc, l, a);
        for( int k = 0; k<4; k++ ) {
          const int ii = i+k*RB;
          if( ii>=R_ ) break;
          const float P = floor(a[k]*32.0f+0.5f);
          const float y = clamp(P, -256.0f, 255.0f)*(1.0f/32.0f);
          yv[ii*LB+l] = y; YT(0, t, ii) = y;
          YT(1, t, ii) = (P>=-256.0f && P<=255.0f) ? 1.0f : 0.0f;
        }
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    float mx = -INFINITY;
    { const int R_ = A;
      FOR4(i, R_) {
        INIT4(a, ob[row])
        dot4(EqT, A, i, R_, E, yv, l, a);
        for( int k = 0; k<4; k++ ) {
          const int ii = i+k*RB;
          if( ii>=R_ ) break;
          lg[ii*LB+l] = a[k];
          mx = fmax(mx, a[k]);
        }
      }
    }
    mx = lane_maxf(mx, red, r0, l);
    float sum = 0.0f;
    for( int k = r0; k<A; k += RB ) {
      const float p = exp2((lg[k*LB+l]-mx)*1.44269504f);
      lg[k*LB+l] = p;
      sum += p;
    }
    sum = lane_sumf(sum, red, r0, l);
    const float is = 1.0f/sum;
    for( int k = r0; k<A; k += RB ) PR(0, t, k) = lg[k*LB+l]*is;
    const int y = tgt[t*LB+l];
    if( r0==0 && y>=0 ) lsum -= log2(fmax(1e-30f, lg[y*LB+l]*is));
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  for( int i = r0; i<H; i += RB ) { hstate[b*H+i] = hc[i*LB+l]; dhn[i*LB+l] = 0.0f; }
  barrier(CLK_LOCAL_MEM_FENCE|CLK_GLOBAL_MEM_FENCE);

  // backward through the window; the state's gradient stops at its start
  for( int t = T-1; t>=0; t-- ) {
    const int y = tgt[t*LB+l];
    const float wv = y>=0 ? sc : 0.0f;
    for( int k = r0; k<A; k += RB ) {
      float d = PR(0, t, k)*wv;
      if( k==y ) d -= sc;
      dl[k*LB+l] = d;
      PR(1, t, k) = d;
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    { const int R_ = E;
      FOR4(i, R_) {
        INIT4(a, 0.0f)
        dot4(Eq, E, i, R_, A, dl, l, a);
        for( int k = 0; k<4; k++ ) {
          const int ii = i+k*RB;
          if( ii>=R_ ) break;
          const float v = a[k]*YT(1, t, ii);
          dy[ii*LB+l] = v;
          YT(2, t, ii) = v;
        }
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    { const int R_ = H;
      FOR4(i, R_) {
        INIT4(a, 0.0f)
        dot4(Oq, H, i, R_, E, dy, l, a);
        for( int k = 0; k<4; k++ ) {
          const int ii = i+k*RB;
          if( ii>=R_ ) break;
          const float dhp = a[k]+dhn[ii*LB+l], Z = GT(0, t, ii), Hh = HT(t, ii);
          dz[ii*LB+l] = dhp*(GT(2, t, ii)-Hh);
          dh[ii*LB+l] = dhp*(1.0f-Z);
          const float d = dhp*Z*GT(6, t, ii);
          dac[ii*LB+l] = d;
          GT(9, t, ii) = d;
        }
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    { const int R_ = EH;
      FOR4(i, R_) {
        INIT4(a, 0.0f)
        dot4(Wg+2*H*EH, EH, i, R_, H, dac, l, a);
        for( int k = 0; k<4; k++ ) { const int ii = i+k*RB; if( ii>=R_ ) break; du[ii*LB+l] = a[k]; }
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    for( int j = r0; j<H; j += RB ) {
      const float drh = du[(E+j)*LB+l];
      dh[j*LB+l] += drh*GT(1, t, j);
      const float ar = drh*HT(t, j)*GT(5, t, j), az = dz[j*LB+l]*GT(4, t, j);
      dar[j*LB+l] = ar; GT(8, t, j) = ar;
      daz[j*LB+l] = az; GT(7, t, j) = az;
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    { const int R_ = EH;
      FOR4(i, R_) {
        INIT4(a, 0.0f)
        dot4(Wg, EH, i, R_, H, daz, l, a);
        dot4(Wg+H*EH, EH, i, R_, H, dar, l, a);
        for( int k = 0; k<4; k++ ) { const int ii = i+k*RB; if( ii>=R_ ) break; du2[ii*LB+l] = a[k]; }
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    for( int j = r0; j<E; j += RB ) YT(3, t, j) = du[j*LB+l]+du2[j*LB+l];
    for( int j = r0; j<H; j += RB ) dhn[j*LB+l] = dh[j*LB+l]+du2[(E+j)*LB+l];
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  if( first ) for( int j = r0; j<H; j += RB ) dh0[b*H+j] = dhn[j*LB+l];
  if( r0==0 ) lossv[b] = lsum;
}

// Weight gradients, summed over lanes and steps.  desc: per tensor {rows,
// cols, gradient offset, P offset, P stride, Q offset, Q stride, kind}.
// Work-item (j, rb, d) sums rows rb*RG .. rb*RG+RG-1, column j, of tensor d:
// g[i][j] = sum P[t][i]*Q[t][j] (kind 0), the same for the embedding's rows
// < A plus its input rows (kind 1), sum P[t][i] (kind 2, biases), the
// initial state (kind 3).  Everything but j is uniform in a work-group.
#define RG 8
#define ND 8
__kernel __attribute__((reqd_work_group_size(WX, 1, 1)))
void rnn_wgrad(__global const int* sym, int Lp, int w, int first, int lanes, int A, int SCR,
               __global const int* desc, __global const float* scr,
               __global const float* dh0, __global float* grad) {
  const int j = get_global_id(0), i0 = get_global_id(1)*RG;
  __global const int* D = desc+get_global_id(2)*ND;
  const int rows = D[0], cols = D[1], offP = D[3], dP = D[4], offQ = D[5], dQ = D[6], kind = D[7];
  if( i0>=rows || j>=cols ) return;
  const int nr = min(RG, rows-i0);
  float s[RG];
  for( int r = 0; r<RG; r++ ) s[r] = 0.0f;
  if( kind<=1 ) {
    const int np = kind==1 ? clamp(A-i0, 0, nr) : nr;
    for( int b = 0; b<lanes; b++ ) {
      __global const float* S = scr+(size_t)b*SCR;
      for( int t = 0; t<T; t++ ) {
        const float x = S[offQ+t*dQ+j];
        __global const float* P = S+offP+t*dP+i0;
        for( int r = 0; r<RG; r++ ) if( r<np ) s[r] += P[r]*x;
      }
      if( kind==1 )
        for( int t = 0; t<T; t++ ) {
          const int qq = w*T+t;
          int in = qq==0 ? A : sym[b*Lp+qq-1];
          if( in<0 ) in = A;
          const int ri = in-i0;
          if( ri>=0 && ri<nr ) {
            const float v = YT(3, t, j);
            for( int r = 0; r<RG; r++ ) if( r==ri ) s[r] += v;
          }
        }
    }
  } else if( kind==2 ) {
    for( int b = 0; b<lanes; b++ ) {
      __global const float* S = scr+(size_t)b*SCR;
      for( int t = 0; t<T; t++ )
        for( int r = 0; r<RG; r++ ) if( r<nr ) s[r] += S[offP+t*dP+i0+r];
    }
  } else if( first ) {
    for( int b = 0; b<lanes; b++ )
      for( int r = 0; r<RG; r++ ) if( r<nr ) s[r] += dh0[b*H+i0+r];
  }
  for( int r = 0; r<RG; r++ ) if( r<nr ) grad[D[2]+(i0+r)*cols+j] = s[r];
}
)CLSRC";

static const char* kRnnClInt = R"CLSRC(
inline long fsh(long v, int s) { return v>=0 ? (v>>s) : ~((~v)>>s); }
inline int clampl(long v, int lo, int hi) { return v<lo ? lo : (v>hi ? hi : (int)v); }

// The integer products are summed in float: weights and embeddings are in
// [-127, 127], states in [-128, 127], y in [-256, 255], so with h <= 512 and
// e <= 256 every partial sum stays below 2^24 in magnitude and is exact in
// any order: the sums are RnnInt::Step's to the bit, and float is the fast
// path on CPUs and GPUs alike.
// Wf: Em[A+1][E] WXzrT[E][2H] WXcT[E][H] WHzrT[H][2H] WHcT[H][H] OT[H][E]
//     EmT[E][A]   (as floats)
// Wi: B[3][H] OB[A] S0[H]
// M:  Mx[3] Mh[3] Mb[3] My Ml Mob
INLINE_B void int_step(__global const float* Wf, __global const int* Wi, __global const long* M, int A,
                       int s, int r0, int l, __local float* xs, __local float* hs, __local int* z,
                       __local int* r, __local float* rh, __local int* cc, __local float* y,
                       __local int* lg) {
  __global const float* Em = Wf;
  __global const float* WXzrT = Em+(A+1)*E;
  __global const float* WXcT = WXzrT+2*E*H;
  __global const float* WHzrT = WXcT+E*H;
  __global const float* WHcT = WHzrT+2*H*H;
  __global const float* OT = WHcT+H*H;
  __global const float* EmT = OT+H*E;
  __global const int* B = Wi;
  __global const int* OB = B+3*H;
  const long rnd = 1L<<(RNN_F-1);
  for( int j = r0; j<E; j += RB ) xs[j*LB+l] = Em[s*E+j];
  barrier(CLK_LOCAL_MEM_FENCE);
  { const int R_ = 2*H;
    FOR4(i, R_) {
      INIT4(ax, 0.0f)
      INIT4(ah, 0.0f)
      dot4(WXzrT, 2*H, i, R_, E, xs, l, ax);
      dot4(WHzrT, 2*H, i, R_, H, hs, l, ah);
      for( int k = 0; k<4; k++ ) {
        const int ii = i+k*RB;
        if( ii>=R_ ) break;
        const int g = ii<H ? 0 : 1;
        const int P = clampl(fsh(M[g]*(long)ax[k]+M[3+g]*(long)ah[k]+M[6+g]*B[ii]+rnd, RNN_F), -256, 255);
        if( g==0 ) z[ii*LB+l] = kSigT[P+256];
        else r[(ii-H)*LB+l] = kSigT[P+256];
      }
    }
  }
  barrier(CLK_LOCAL_MEM_FENCE);
  for( int j = r0; j<H; j += RB )
    rh[j*LB+l] = (float)fsh((long)(r[j*LB+l]*(int)hs[j*LB+l]+128), 8);
  barrier(CLK_LOCAL_MEM_FENCE);
  { const int R_ = H;
    FOR4(i, R_) {
      INIT4(ax, 0.0f)
      INIT4(ah, 0.0f)
      dot4(WXcT, H, i, R_, E, xs, l, ax);
      dot4(WHcT, H, i, R_, H, rh, l, ah);
      for( int k = 0; k<4; k++ ) {
        const int ii = i+k*RB;
        if( ii>=R_ ) break;
        const int P = clampl(fsh(M[2]*(long)ax[k]+M[5]*(long)ah[k]+M[8]*B[2*H+ii]+rnd, RNN_F), -256, 255);
        cc[ii*LB+l] = kTanhT[P+256];
      }
    }
  }
  barrier(CLK_LOCAL_MEM_FENCE);
  for( int i = r0; i<H; i += RB ) {
    const int zi = z[i*LB+l];
    hs[i*LB+l] = (float)fsh((long)((256-zi)*(int)hs[i*LB+l]+zi*cc[i*LB+l]+128), 8);
  }
  barrier(CLK_LOCAL_MEM_FENCE);
  { const int R_ = E;
    FOR4(i, R_) {
      INIT4(a, 0.0f)
      dot4(OT, E, i, R_, H, hs, l, a);
      for( int k = 0; k<4; k++ ) {
        const int ii = i+k*RB;
        if( ii>=R_ ) break;
        y[ii*LB+l] = (float)clampl(fsh(M[9]*(long)a[k]+rnd, RNN_F), -256, 255);
      }
    }
  }
  barrier(CLK_LOCAL_MEM_FENCE);
  { const int R_ = A;
    FOR4(i, R_) {
      INIT4(a, 0.0f)
      dot4(EmT, A, i, R_, E, y, l, a);
      for( int k = 0; k<4; k++ ) {
        const int ii = i+k*RB;
        if( ii>=R_ ) break;
        lg[ii*LB+l] = clampl(fsh(M[10]*(long)a[k]+M[11]*OB[ii]+rnd, RNN_F), -(1<<24), 1<<24);
      }
    }
  }
  barrier(CLK_LOCAL_MEM_FENCE);
}

inline uint freq_of(int zm, int z) {   // the host's ExpFreq
  const int d = zm-z, e = d>>4;
  return (e>20 ? 0u : (kExpT[d&15]>>e))+1u;
}

#define INT_LOCALS                                                             \
  __local float xs[E*LB], hs[H*LB], rh[H*LB], y[E*LB];                         \
  __local int z[H*LB], r[H*LB], cc[H*LB], lg[AMAX*LB], ired[LS];

// steps t0 .. t0+nsteps-1 of every lane, bytes known: res = lo, f, tot
__kernel __attribute__((reqd_work_group_size(LB, RB, 1)))
void rnn_int_enc(__global const float* Wf, __global const int* Wi, __global const long* M, int A,
                 __global const uchar* seq, uint csize, uint n, uint t0, uint nsteps,
                 __global float* hstate, __global uint* res) {
  const int l = get_local_id(0), r0 = get_local_id(1), b = get_group_id(1)*LB+l;
  INT_LOCALS
  __local uint ured[LS], fsel[LB];
  __global const int* S0 = Wi+3*H+A;
  for( int i = r0; i<H; i += RB ) hs[i*LB+l] = t0==0 ? (float)S0[i] : hstate[b*H+i];
  barrier(CLK_LOCAL_MEM_FENCE);
  const ulong base = (ulong)b*csize;
  const uint len = base<n ? (uint)min((ulong)csize, n-base) : 0u;
  for( uint t = t0; t<t0+nsteps; t++ ) {
    const int on = t<len;
    const int prev = !on ? 0 : (t==0 ? A : seq[base+t-1]);
    const int tg = on ? seq[base+t] : 0;
    int_step(Wf, Wi, M, A, prev, r0, l, xs, hs, z, r, rh, cc, y, lg);
    int zm = -(1<<30);
    for( int k = r0; k<A; k += RB ) zm = max(zm, lg[k*LB+l]);
    zm = lane_maxi(zm, ired, r0, l);
    uint tot = 0, lo = 0;
    for( int k = r0; k<A; k += RB ) {
      const uint f = freq_of(zm, lg[k*LB+l]);
      tot += f;
      if( k<tg ) lo += f;
      if( k==tg ) fsel[l] = f;
    }
    tot = lane_sumu(tot, ured, r0, l);
    lo = lane_sumu(lo, ured, r0, l);
    if( r0==0 && on ) {
      __global uint* o = res+((size_t)b*nsteps+(t-t0))*3;
      o[0] = lo; o[1] = fsel[l]; o[2] = tot;
    }
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  for( int i = r0; i<H; i += RB ) hstate[b*H+i] = hs[i*LB+l];
}

// one step of every lane from its previous symbol: fq[lane][A]
__kernel __attribute__((reqd_work_group_size(LB, RB, 1)))
void rnn_int_step(__global const float* Wf, __global const int* Wi, __global const long* M, int A,
                  __global const int* prev, int first, __global float* hstate, __global uint* fq) {
  const int l = get_local_id(0), r0 = get_local_id(1), b = get_group_id(1)*LB+l;
  INT_LOCALS
  __global const int* S0 = Wi+3*H+A;
  for( int i = r0; i<H; i += RB ) hs[i*LB+l] = first ? (float)S0[i] : hstate[b*H+i];
  barrier(CLK_LOCAL_MEM_FENCE);
  int_step(Wf, Wi, M, A, prev[b], r0, l, xs, hs, z, r, rh, cc, y, lg);
  int zm = -(1<<30);
  for( int k = r0; k<A; k += RB ) zm = max(zm, lg[k*LB+l]);
  zm = lane_maxi(zm, ired, r0, l);
  for( int k = r0; k<A; k += RB ) fq[b*A+k] = freq_of(zm, lg[k*LB+l]);
  for( int i = r0; i<H; i += RB ) hstate[b*H+i] = hs[i*LB+l];
}
)CLSRC";

#if GSTT_OPENCL

// the tables come from the host's own arrays, so both sides use the same
static std::string RnnClTables(bool train) {
  std::string s;
  char b[64];
  auto tab = [&](const char* decl, int n, auto get) {
    s += decl;
    s += " = {";
    for( int i = 0; i<n; i++ ) { s += get(i); s += i+1<n ? (i%16==15 ? ",\n" : ",") : "};\n"; }
  };
  if( train ) {
    const RnnTabs& tb = RTabs();
    // hex floats: exact
    tab("__constant float kSigF[512]", 512, [&](int i) { snprintf(b, sizeof(b), "%af", double(tb.sv[i])); return std::string(b); });
    tab("__constant float kSigD[512]", 512, [&](int i) { snprintf(b, sizeof(b), "%af", double(tb.sd[i])); return std::string(b); });
    tab("__constant float kTanF[512]", 512, [&](int i) { snprintf(b, sizeof(b), "%af", double(tb.tv[i])); return std::string(b); });
    tab("__constant float kTanD[512]", 512, [&](int i) { snprintf(b, sizeof(b), "%af", double(tb.td[i])); return std::string(b); });
  } else {
    tab("__constant short kSigT[512]", 512, [&](int i) { snprintf(b, sizeof(b), "%d", kSigT[i]); return std::string(b); });
    tab("__constant short kTanhT[512]", 512, [&](int i) { snprintf(b, sizeof(b), "%d", kTanhT[i]); return std::string(b); });
    tab("__constant uint kExpT[16]", 16, [&](int i) { snprintf(b, sizeof(b), "%uu", kExpT[i]); return std::string(b); });
  }
  return s;
}

// Work-group geometry: LB lanes of LS work-items, both powers of two.
// Local memory per lane, in 4-byte words: what the train kernel declares.
struct RnnClGeo {
  int LB = 4, LS = 128, WX = 16;
  static size_t TrainWords(int e, int h, int T, int lb, int ls) {
    return size_t(lb)*(2*(e+h)+7*h+2*e+256+2*T)+ls;
  }
  static size_t IntWords(int e, int h, int lb, int ls) { return size_t(lb)*(5*h+2*e+256+1)+2*ls; }
  // (the float sums of the integer kernels are exact for h <= 512, e <= 256)
  bool Pick(OclDev* D, int e, int h, int T, bool train) {
    LB = (D->type&CL_DEVICE_TYPE_CPU) ? 16 : 4;
    LS = 128;
    // GSTT_CL_LB=1|2|4|8|16 overrides the lanes per group (to test the
    // geometry another device type would get)
    if( const char* v = getenv("GSTT_CL_LB") ) {
      const int x = atoi(v);
      if( x>=1 && x<=64 && !(x&(x-1)) ) LB = x;
    }
    if( const char* v = getenv("GSTT_CL_LS") ) {   // and the work-group size
      const int x = atoi(v);
      if( x>=LB && x<=1024 && !(x&(x-1)) ) LS = x;
    }
    while( LS>LB && size_t(LS)>D->maxwg ) LS >>= 1;
    if( size_t(LS)>D->maxwg ) return false;
    auto words = [&]() { return train ? TrainWords(e, h, T, LB, LS) : IntWords(e, h, LB, LS); };
    while( LB>1 && words()*4>D->lmem ) { LB >>= 1; if( LS>4*LB && LS>64 ) LS >>= 1; }
    if( words()*4>D->lmem ) {
      fprintf(stderr, "gstt: opencl: the device's local memory (%llu B) is too small for h%d e%d\n",
              (unsigned long long)D->lmem, h, e);
      return false;
    }
    return true;
  }
};

static cl_program RnnClProgram(OclDev* D, const RnnClGeo& G, int e, int h, int T, bool train) {
  char o[256];
  snprintf(o, sizeof(o), "-cl-std=CL1.2 -D E=%d -D H=%d -D T=%d -D LB=%d -D LS=%d -D WX=%d -D AMAX=256 -D RNN_F=%d",
           e, h, T, G.LB, G.LS, G.WX, RNN_F);
  return D->Program(RnnClTables(train)+kRnnClCommon+(train ? kRnnClTrain : kRnnClInt), o);
}

struct RnnClBufs {
  std::vector<cl_mem> m;
  std::vector<cl_kernel> k;
  cl_mem Add(cl_mem x) { m.push_back(x); return x; }
  cl_kernel AddK(cl_kernel x) { k.push_back(x); return x; }
  ~RnnClBufs() {
    for( auto x : m ) if( x ) p_clReleaseMemObject(x);
    for( auto x : k ) if( x ) p_clReleaseKernel(x);
  }
};

// training: the gradient of one window, all lanes
struct RnnClTrain : RnnTrainDev, RnnClBufs {
  OclDev* D = 0;
  RnnClGeo G;
  cl_kernel ktrain = 0, kgrad = 0;
  cl_mem bsym = 0, bwq = 0, bh = 0, bscr = 0, bloss = 0, bdh0 = 0, bgrad = 0, bdesc = 0;
  int lanes = 0, lanesP = 0, Lp = 0, A = 0, E = 0, H = 0, T = 0, SCR = 0, NP = 0, nd = 0, gx = 0, gy = 0;
  std::vector<float> wq, lossv;

  bool Init(OclDev* d, const RnnTrainer& tr) {
    D = d;
    lanes = tr.lanes; Lp = tr.L; A = tr.c.A; E = tr.c.e; H = tr.c.h; T = tr.o.T; NP = tr.NP;
    if( !G.Pick(D, E, H, T, true) ) return false;
    lanesP = (lanes+G.LB-1)/G.LB*G.LB;
    if( size_t(lanesP)*Lp>tr.sym.size() ) return false;   // the host pads to 16 lanes
    const int S_HT = T*E, S_ZT = S_HT+(T+1)*H, S_YT = S_ZT+10*T*H, S_PR = S_YT+4*T*E;
    SCR = S_PR+2*T*A;
    cl_program p = RnnClProgram(D, G, E, H, T, true);
    ktrain = AddK(D->Kernel(p, "rnn_train", G.LS));
    kgrad = AddK(D->Kernel(p, "rnn_wgrad", 0));
    if( !ktrain || !kgrad ) return false;
    // the gradient jobs, in the trainer's parameter order
    const int RG = 8, ND = 8;
    std::vector<int> desc;
    auto job = [&](int rows, int cols, int gout, int offP, int dP, int offQ, int dQ, int kind) {
      const int v[ND] = {rows, cols, gout, offP, dP, offQ, dQ, kind};
      desc.insert(desc.end(), v, v+ND);
      gx = std::max(gx, cols);
      gy = std::max(gy, (rows+RG-1)/RG);
    };
    job(A+1, E, tr.off[RT_E], S_PR+T*A, A, S_YT, E, 1);
    for( int g = 0; g<3; g++ ) job(H, E, tr.off[RT_ZX+g], S_ZT+(7+g)*T*H, H, 0, E, 0);
    for( int g = 0; g<3; g++ ) job(H, H, tr.off[RT_ZH+g], S_ZT+(7+g)*T*H, H, g<2 ? S_HT : S_ZT+3*T*H, H, 0);
    job(E, H, tr.off[RT_O], S_YT+2*T*E, E, S_HT+H, H, 0);
    for( int g = 0; g<3; g++ ) job(H, 1, tr.off[RT_ZB+g], S_ZT+(7+g)*T*H, H, 0, 0, 2);
    job(A, 1, tr.off[RT_OB], S_PR+T*A, A, 0, 0, 2);
    job(H, 1, tr.off[RT_S0], 0, 0, 0, 0, 3);
    nd = int(desc.size())/ND;
    const size_t nwq = size_t(6)*H*(E+H)+3*H+2*size_t(E)*H+size_t(A+1)*E+size_t(E)*A+A+H;
    wq.resize(nwq);
    lossv.resize(lanesP);
    bsym = Add(D->Buf(CL_MEM_READ_ONLY, size_t(lanesP)*Lp*4));
    bwq = Add(D->Buf(CL_MEM_READ_ONLY, nwq*4));
    bh = Add(D->Buf(CL_MEM_READ_WRITE, size_t(lanesP)*H*4));
    bscr = Add(D->Buf(CL_MEM_READ_WRITE, (size_t(lanesP)*SCR+64)*4));
    bloss = Add(D->Buf(CL_MEM_WRITE_ONLY, size_t(lanesP)*4));
    bdh0 = Add(D->Buf(CL_MEM_READ_WRITE, size_t(lanesP)*H*4));
    bgrad = Add(D->Buf(CL_MEM_WRITE_ONLY, size_t(NP)*4));
    bdesc = Add(D->Buf(CL_MEM_READ_ONLY, desc.size()*4));
    if( !D->ok ) return false;
    return D->Write(bsym, tr.sym.data(), size_t(lanesP)*Lp*4) && D->Write(bdesc, desc.data(), desc.size()*4);
  }

  bool Grad(const RnnTrainer& tr, int w, bool first, float invN, float* g, double& loss) override {
    if( !D->ok ) return false;
    float* o = wq.data();
    auto put = [&](const std::vector<float>& v) { memcpy(o, v.data(), v.size()*4); o += v.size(); };
    for( int k = 0; k<3; k++ ) put(tr.Wg[k]);
    const int EH = E+H;
    for( int j = 0; j<EH; j++ ) {   // WzrT[j][0..2H): z rows, then r rows
      memcpy(o, &tr.WgT[0][size_t(j)*H], H*4); o += H;
      memcpy(o, &tr.WgT[1][size_t(j)*H], H*4); o += H;
    }
    put(tr.WgT[2]);
    for( int k = 0; k<3; k++ ) put(tr.bg[k]);
    put(tr.Oq); put(tr.OqT); put(tr.Eq); put(tr.EqT); put(tr.ob); put(tr.h0);
    if( o!=wq.data()+wq.size() ) return false;
    const float sc = invN/0.69314718f;
    const int fi = first ? 1 : 0;
    if( !D->Write(bwq, wq.data(), wq.size()*4) ) return false;
    if( !D->Run2(ktrain, "rnn_train", G.LB, size_t(lanesP)/G.LB*(G.LS/G.LB), G.LB, G.LS/G.LB,
                {bsym, Lp, w, fi, sc, A, SCR, bwq, bh, bscr, bloss, bdh0}) ) return false;
    if( !D->RunN(kgrad, "rnn_wgrad", 3, size_t(gx), size_t(gy), G.WX, 1, size_t(nd),
                 {bsym, Lp, w, fi, lanes, A, SCR, bdesc, bscr, bdh0, bgrad}) ) return false;
    if( !D->Read(bgrad, g, size_t(NP)*4) || !D->Read(bloss, lossv.data(), size_t(lanesP)*4) ) return false;
    for( int b = 0; b<lanes; b++ ) loss += lossv[b];
    return true;
  }
};

// integer inference
struct RnnClInt : RnnClBufs {
  OclDev* D = 0;
  RnnClGeo G;
  cl_kernel kenc = 0, kstep = 0;
  cl_mem bw = 0, bwi = 0, bm = 0, bseq = 0, bhs = 0, bres = 0, bprev = 0, bfq = 0;
  int lanes = 0, lanesP = 0, A = 0;
  uint csize = 0, n = 0, chunk = 1024;
  std::vector<int> prevP;

  bool Init(OclDev* d, const RnnInt& I, uint n_, uint csize_) {
    D = d;
    n = n_; csize = csize_;
    lanes = int(NChunks(n, csize));
    A = I.c.A;
    const int e = I.c.e, h = I.c.h;
    if( !G.Pick(D, e, h, 32, false) ) return false;
    lanesP = (lanes+G.LB-1)/G.LB*G.LB;
    cl_program p = RnnClProgram(D, G, e, h, 32, false);
    kenc = AddK(D->Kernel(p, "rnn_int_enc", G.LS));
    kstep = AddK(D->Kernel(p, "rnn_int_step", G.LS));
    if( !kenc || !kstep ) return false;
    // the matrices as floats, transposed for the forward products
    std::vector<float> w(I.t[RT_E].begin(), I.t[RT_E].end());
    auto putT = [&](const std::vector<int>& m, int rows, int cols) {
      for( int j = 0; j<cols; j++ ) for( int i = 0; i<rows; i++ ) w.push_back(float(m[size_t(i)*cols+j]));
    };
    // z and r side by side: row ii < h of z, h+ii of r
    auto putT2 = [&](const std::vector<int>& m0, const std::vector<int>& m1, int rows, int cols) {
      for( int j = 0; j<cols; j++ ) {
        for( int i = 0; i<rows; i++ ) w.push_back(float(m0[size_t(i)*cols+j]));
        for( int i = 0; i<rows; i++ ) w.push_back(float(m1[size_t(i)*cols+j]));
      }
    };
    putT2(I.t[RT_ZX], I.t[RT_RX], h, e);
    putT(I.t[RT_CX], h, e);
    putT2(I.t[RT_ZH], I.t[RT_RH], h, h);
    putT(I.t[RT_CH], h, h);
    putT(I.t[RT_O], e, h);
    putT(I.t[RT_E], A, e);   // the first A rows
    std::vector<int> wi;
    for( int k = RT_ZB; k<RT_N; k++ ) wi.insert(wi.end(), I.t[k].begin(), I.t[k].end());
    const int64_t m[12] = {I.Mx[0], I.Mx[1], I.Mx[2], I.Mh[0], I.Mh[1], I.Mh[2],
                           I.Mb[0], I.Mb[1], I.Mb[2], I.My, I.Ml, I.Mob};
    bw = Add(D->Buf(CL_MEM_READ_ONLY, w.size()*4));
    bwi = Add(D->Buf(CL_MEM_READ_ONLY, wi.size()*4));
    bm = Add(D->Buf(CL_MEM_READ_ONLY, sizeof(m)));
    bhs = Add(D->Buf(CL_MEM_READ_WRITE, size_t(lanesP)*h*4));
    if( !D->ok ) return false;
    return D->Write(bw, w.data(), w.size()*4) && D->Write(bwi, wi.data(), wi.size()*4) &&
           D->Write(bm, m, sizeof(m));
  }

  // every byte's (lo, f, tot); seq: the segment as alphabet indices
  bool Codes(const byte* seq, std::vector<uint>& res) {
    if( !bseq ) {
      bseq = Add(D->Buf(CL_MEM_READ_ONLY, n));
      bres = Add(D->Buf(CL_MEM_WRITE_ONLY, size_t(lanesP)*chunk*12));
      if( !D->ok ) return false;
    }
    if( !D->Write(bseq, seq, n) ) return false;
    res.assign(size_t(n)*3, 0);
    std::vector<uint> r(size_t(lanesP)*chunk*3);
    for( uint t0 = 0; t0<csize; t0 += chunk ) {
      const uint ns = std::min(chunk, csize-t0);
      if( !D->Run2(kenc, "rnn_int_enc", G.LB, size_t(lanesP)/G.LB*(G.LS/G.LB), G.LB, G.LS/G.LB,
                  {bw, bwi, bm, A, bseq, csize, n, t0, ns, bhs, bres}) ||
          !D->Read(bres, r.data(), size_t(lanesP)*ns*12) )
        return false;
      for( int b = 0; b<lanes; b++ ) {
        const size_t i0 = size_t(b)*csize+t0;
        if( i0>=n ) break;
        const size_t k = std::min<size_t>(ns, n-i0);
        memcpy(&res[i0*3], &r[size_t(b)*ns*3], k*12);
      }
    }
    return true;
  }

  // one step of every lane; prev[lane] is its previous symbol (A at the start)
  bool Step(const int* prev, bool first, uint* fq) {
    if( !bprev ) {
      bprev = Add(D->Buf(CL_MEM_READ_ONLY, size_t(lanesP)*4));
      bfq = Add(D->Buf(CL_MEM_WRITE_ONLY, size_t(lanesP)*A*4));
      prevP.assign(lanesP, A);
      if( !D->ok ) return false;
    }
    memcpy(prevP.data(), prev, size_t(lanes)*4);
    const int fi = first ? 1 : 0;
    return D->Write(bprev, prevP.data(), size_t(lanesP)*4) &&
           D->Run2(kstep, "rnn_int_step", G.LB, size_t(lanesP)/G.LB*(G.LS/G.LB), G.LB, G.LS/G.LB, {bw, bwi, bm, A, bprev, fi, bhs, bfq}) &&
           D->Read(bfq, fq, size_t(lanes)*A*4);
  }
};

// gstt l -v: what the kernels get on a device, at the default h80 e32 T32
// and the largest alphabet
static void RnnClListKernels(OclDev* D, FILE* f) {
  const int e = 32, h = 80, T = 32;
  const double b0 = D->build_s;
  std::string out;
  char ln[512];
  for( int train = 1; train>=0; train-- ) {
    RnnClGeo G;
    if( !G.Pick(D, e, h, T, train) ) continue;
    cl_program p = RnnClProgram(D, G, e, h, T, train);
    if( !p ) return;
    const char* names[2] = {train ? "rnn_train" : "rnn_int_enc", train ? "rnn_wgrad" : "rnn_int_step"};
    for( const char* nm : names ) {
      const bool grouped = strcmp(nm, "rnn_wgrad")!=0;
      cl_kernel k = D->Kernel(p, nm, grouped ? G.LS : 0);
      if( !k ) return;
      size_t kwg = 0, pref = 0;
      cl_ulong kl = 0, kp = 0;
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof(kwg), &kwg, 0);
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_PREFERRED_WORK_GROUP_SIZE_MULTIPLE, sizeof(pref), &pref, 0);
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_LOCAL_MEM_SIZE, sizeof(kl), &kl, 0);
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_PRIVATE_MEM_SIZE, sizeof(kp), &kp, 0);
      p_clReleaseKernel(k);
      cl_uint cu = 0;
      p_clGetDeviceInfo(D->dev, CL_DEVICE_MAX_COMPUTE_UNITS, sizeof(cu), &cu, 0);
      // some runtimes (PoCL) report no local memory for static __local
      // arrays: then the declared size
      if( !kl ) kl = 4*(train ? RnnClGeo::TrainWords(e, h, T, G.LB, G.LS) : RnnClGeo::IntWords(e, h, G.LB, G.LS));
      if( grouped ) {
        // a CPU core runs one work-group at a time; elsewhere local memory
        // bounds the groups resident on a unit (a lower bound on most GPUs)
        const cl_ulong per = (D->type&CL_DEVICE_TYPE_CPU) ? 1 : std::max<cl_ulong>(1, kl ? D->lmem/kl : 1);
        snprintf(ln, sizeof(ln), "          %-12s groups of %d lanes x %d rows = %d items (multiple %zu); local %s, private %llu B;"
                 " ~%llu group(s) per unit: %llu lanes fill the device\n",
                 nm, G.LB, G.LS/G.LB, G.LS, pref, OclKiB(kl).c_str(), (unsigned long long)kp,
                 (unsigned long long)per, (unsigned long long)(per*cu*G.LB));
      } else {
        auto rb = [](int rows) { return (rows+7)/8; };   // 8 weights per work-item
        const int items = rb(257)*e+3*rb(h)*e+3*rb(h)*h+rb(e)*h+3*rb(h)+rb(256)+rb(h);
        snprintf(ln, sizeof(ln), "          %-12s groups of %d work-items (multiple %zu), 8 weights each: %d work-items per window\n",
                 nm, G.WX, pref, items);
      }
      out += ln;
    }
  }
  fprintf(f, "        gstt kernels (h%d e%d T%d, alphabet <= 256; built in %.2f s):\n%s", h, e, T, D->build_s-b0, out.c_str());
}

static RnnTrainDev* RnnMakeTrainDev(const RnnTrainer& tr) {
  OclDev* D = Ocl();
  if( !D ) return 0;
  RnnClTrain* t = new RnnClTrain;
  if( !t->Init(D, tr) ) { delete t; return 0; }
  return t;
}
static RnnClInt* RnnMakeIntDev(const RnnInt& I, uint n, uint csize) {
  OclDev* D = Ocl();
  if( !D ) return 0;
  RnnClInt* t = new RnnClInt;
  if( !t->Init(D, I, n, csize) ) { delete t; return 0; }
  return t;
}
static bool RnnDevCodes(const RnnInt& I, const byte* seq, uint n, uint csize, std::vector<uint>& res) {
  if( !Ocl() ) return false;
  std::unique_ptr<RnnClInt> d(RnnMakeIntDev(I, n, csize));
  return d && d->Codes(seq, res);
}

#else

static void RnnClListKernels(OclDev*, FILE*) {}
struct RnnClInt {
  bool Step(const int*, bool, uint*) { return false; }
  bool Codes(const byte*, std::vector<uint>&) { return false; }
};
static RnnTrainDev* RnnMakeTrainDev(const RnnTrainer&) { return 0; }
static RnnClInt* RnnMakeIntDev(const RnnInt&, uint, uint) { return 0; }
static bool RnnDevCodes(const RnnInt&, const byte*, uint, uint, std::vector<uint>&) { return false; }

#endif
