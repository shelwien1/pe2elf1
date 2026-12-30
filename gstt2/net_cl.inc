// net_cl.inc - the network's trainer on an OpenCL device (-d N).
//
// The whole training loop runs on the device, for several segments at once:
// the segment (its slot) is a dimension of every launch.  Each slot has its
// own weights, Adam moments, weight average and quantizer steps in device
// buffers from the first window to the last, its own data and record, and
// its own layout of the weights (its alphabet and tree set the sizes of E
// and V).  A window is a handful of launches for all slots; what differs
// between the slots in a step (the window, the lanes, the rate, the
// schedule) goes in as one struct argument, and nothing is read back until
// the end (only the loss, and the weights, at the end of the epochs that are
// printed or may stop the training, and when the quantizer starts).  Per
// window:
//   quant    the weights onto their grids, and copies of the matrices laid
//            out for the forward and the backward products
//   stats    the code-length model of each step group (once quantizing)
//   fwdbwd   forward and backward through the window, a work-group of H
//            rows, each work-item its row for LB lanes (a weight loaded once
//            for LB lanes); the activations and errors go to global memory,
//            the gradients of all but the matrices to per-lane partial sums
//   wgrad    the partial sums added up, one work-item per weight, and the
//            matrices' gradients, a tiled product over the window's steps
//            and lanes (wgemm); all in a fixed order
//   update   the rate term and Adam, per weight; the weight average
//   step     the steps' gradients summed per group and their Adam update
// and once a slot ends, eval: its data cost at the last weights and at their
// average, forward over all its lanes at once (the host's pass, before)
// A slot's sums run in a fixed order whatever the other slots do, so a
// device gives the same model every run and for any number of slots at once;
// it is not the host's model to the last bit (other summation orders, exp).
// Either way the model is stored as integers and decodes anywhere.
// The host runs the schedule, the final evaluation and the export.
// A GPU spends such kernels waiting for loads: its weights are loaded in
// blocks of BV and the loops over them unrolled, so many are on their way at
// once (on a CPU BV = 1, and the compiler vectorizes over the work-items);
// with several lanes a work-item, unrolled by 4 (UNR), which keeps fwdbwd in
// registers (clang's PTX for sm_86, 4 lanes: 182, fully unrolled 255 and
// spills).  GSTT2_CL_UNR=N sets it (0: fully).

#if GSTT_OPENCL

static const char* kNetClSrc = R"CLSRC(
// helpers with barriers must be inlined: called, some compilers (Intel's
// CPU runtime) take a slow path for every barrier
#define ACT(t, ln) ((t)*NLP+(ln))
#define PRAG(x) _Pragma(#x)
#define ALL(i, n) _Pragma("unroll") for( int i = 0; i<(n); i++ )
#if BV==4
typedef float4 fv;
#define VL(i, p) vload4(i, p)
#define VSUM(a) ((a).x+(a).y+(a).z+(a).w)
#if UNR                                 // partly: a weight's loads for several lanes need registers
#define EACH(j, n) PRAG(unroll UNR) for( int j = 0; j<(n); j++ )
#else
#define EACH(j, n) _Pragma("unroll") for( int j = 0; j<(n); j++ )
#endif
#else
typedef float fv;
#define VL(i, p) ((p)[i])
#define VSUM(a) (a)
#define EACH(j, n) for( int j = 0; j<(n); j++ )
#endif

// a step's arguments by slot (as NetClBatch::Step): its window and first
// lane, whether it runs, the quantizer, the weight average (1: start, 2: go
// on), the bank's weight, the rate and Adam's corrections, the size penalty
typedef struct { uint w[MS], lo[MS]; int on[MS], qon[MS], ema[MS]; float alpha[MS], lr[MS], bc1[MS], bc2[MS], rate[MS]; } SP;
// LAY, LS words a slot: A, NN, n, cs, nl, and where its bytes, its record
// and its lanes' states start in D, ST and HS
#define LS 8
#define NG 7                            // step groups
// a slot's weights: E | ZX ZH ZB | RX RH RB | CX CH CB | O | V VB | G GB
typedef struct { int A, NN, ZX, ZH, ZB, RX, RH, RB, CX, CH, CB, O, V, VB, G, GB, NP; } Lay;
inline Lay lay_of(__global const uint* LAY, int s) {
  Lay L;
  L.A = (int)LAY[s*LS]; L.NN = (int)LAY[s*LS+1];
  L.ZX = (L.A+1)*E; L.ZH = L.ZX+H*E; L.ZB = L.ZH+H*H;
  L.RX = L.ZB+H; L.RH = L.RX+H*E; L.RB = L.RH+H*H;
  L.CX = L.RB+H; L.CH = L.CX+H*E; L.CB = L.CH+H*H;
  L.O = L.CB+H; L.V = L.O+E*H; L.VB = L.V+L.NN*E; L.G = L.VB+L.NN; L.GB = L.G+H; L.NP = L.GB+1;
  return L;
}

inline float sigm(float x) { return 1.0f/(1.0f+exp(-x)); }
inline int grp_of(const Lay* L, int i) {
  return (i>=L->ZX)+(i>=L->RX)+(i>=L->CX)+(i>=L->O)+(i>=L->V)+(i>=L->G);
}
inline int grp_start(const Lay* L, int g) {
  return g==0 ? 0 : g==1 ? L->ZX : g==2 ? L->RX : g==3 ? L->CX : g==4 ? L->O : g==5 ? L->V : L->G;
}
inline int grp_end(const Lay* L, int g) {
  return g==0 ? L->ZX : g==1 ? L->RX : g==2 ? L->CX : g==3 ? L->O : g==4 ? L->V : g==5 ? L->G : L->NP;
}

// latent -> quantized weights.  A matrix's copies for the products: QF by
// blocks of BV columns, then rows, for work-item r's row r of the forward
// one; QB by blocks of BV rows, then columns, for the backward one
__kernel void net_quant(__global const float* W, __global float* Q, __global float* QF, __global float* QB,
                        __global const float* LSX, __global const uint* LAY, SP sp) {
  const int i = get_global_id(0), sl = get_global_id(1);
  if( !sp.on[sl] ) return;
  const Lay L = lay_of(LAY, sl);
  if( i>=L.NP ) return;
  const size_t b = (size_t)sl*NPS;
  W += b; Q += b; QF += b; QB += b; LSX += sl*NG*3;
  const float w = W[i];
  float q = w;
  if( sp.qon[sl] ) {
    const float s = exp2(LSX[grp_of(&L, i)*3]);
    q = clamp(rint(w/s), -(float)QLIM, (float)QLIM)*s;
  }
  Q[i] = q;
  int o = -1, R = 0, C = 0;
  if( i>=L.ZX && i<L.ZX+H*E ) { o = L.ZX; R = H; C = E; }
  else if( i>=L.RX && i<L.RX+H*E ) { o = L.RX; R = H; C = E; }
  else if( i>=L.CX && i<L.CX+H*E ) { o = L.CX; R = H; C = E; }
  else if( i>=L.ZH && i<L.ZH+H*H ) { o = L.ZH; R = H; C = H; }
  else if( i>=L.RH && i<L.RH+H*H ) { o = L.RH; R = H; C = H; }
  else if( i>=L.CH && i<L.CH+H*H ) { o = L.CH; R = H; C = H; }
  else if( i>=L.O && i<L.O+E*H ) { o = L.O; R = E; C = H; }
  if( o>=0 ) { const int k = i-o, r = k/C, c = k-r*C; QF[o+(c/BV*R+r)*BV+c%BV] = q; QB[o+(r/BV*C+c)*BV+r%BV] = q; }
}

// per step group: the slope of the code length in |w|/step, near zero and
// beyond (zero flag + geometric magnitudes, as the host's ModelBits)
__kernel void net_stats(__global const float* Q, __global const float* LSX, __global float* STAT,
                        __global const uint* LAY, SP sp) {
  __local float ra[256], rz[256];
  const int g = get_group_id(0), sl = get_group_id(1), lid = get_local_id(0), ls = get_local_size(0);
  if( !sp.on[sl] || !sp.qon[sl] ) return;
  const Lay L = lay_of(LAY, sl);
  Q += (size_t)sl*NPS; LSX += sl*NG*3; STAT += sl*NG*2;
  const int a = grp_start(&L, g), b = grp_end(&L, g);
  const float is = exp2(-LSX[g*3]);
  float sa = 0, z = 0;
  for( int i = a+lid; i<b; i += ls ) { const float x = fabs(Q[i])*is; sa += x; z += x<0.5f ? 1.0f : 0.0f; }
  ra[lid] = sa; rz[lid] = z;
  barrier(CLK_LOCAL_MEM_FENCE);
  for( int s = ls/2; s>0; s >>= 1 ) {
    if( lid<s ) { ra[lid] += ra[lid+s]; rz[lid] += rz[lid+s]; }
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  if( lid==0 ) {
    const float N = (float)(b-a), nz = fmax(1.0f, N-rz[0]);
    const float th = 1.0f-1.0f/fmax(1.0001f, ra[0]/nz);
    const float pz = clamp(rz[0]/N, 1e-4f, 1.0f-1e-4f);
    const float slope = -log2(th);
    STAT[g*2] = fmax(slope, log2(pz)-log2((1.0f-pz)*0.5f*(1.0f-th)));
    STAT[g*2+1] = slope;
  }
}

// forward and backward through a slot's window w of its lanes from lo.
// Work-item r: row r of every product for the work-group's LB lanes, each
// weight loaded once for all of them (a lane's sums run in the same order
// for any LB).  Activations go to global memory for wgemm; each lane's other
// gradients are summed in its own partial buffers (work-item r owns column
// r: no two work-items add to the same word).  The loss of a lane's first
// window replaces the last epoch's
#define LANES(l) _Pragma("unroll") for( int l = 0; l<LB; l++ )
// the activations, written once a window and read by the backward pass and
// wgemm: on NVIDIA stored evict-first (st.global.cs), so that the weights,
// read at every step, stay in L2 (GSTT2_CL_STCS=1; no faster on a V100)
#if defined(ASM) && defined(STCS)
#define STS(p, v) ASM volatile("st.global.cs.f32 [%0], %1;" :: "l"(p), "f"(v) : "memory")
#else
#define STS(p, v) (*(p) = (v))
#endif
#ifdef FBPROF
// GSTT2_CL_FBPROF=1 (NVIDIA): the clock as work-item 0 sees it, by phase of
// a step (a phase ends at a barrier), added up over the work-groups
#pragma OPENCL EXTENSION cl_khr_int64_base_atomics : enable
#define FBN 14
#define FBT(k) { uint c_; ASM volatile("mov.u32 %0, %%clock;" : "=r"(c_)); if( r==0 ) pf[k] += c_-pc_; pc_ = c_; }
#else
#define FBT(k)
#endif
__kernel __attribute__((reqd_work_group_size(H, 1, 1)))
void net_fwdbwd(__global const float* Q, __global const float* QF, __global const float* QB,
            __global const uchar* D, __global const short* ST, __global const uchar* IDX, __global const short* TID,
            __global float* HS, __global int* SYM, __global float* AH, __global float* AZ, __global float* AR, __global float* AC,
            __global float* ARH, __global uchar* AMK, __global float* ADY, __global float* ADZ, __global float* ADR, __global float* ADC,
            __global float* EP, __global float* VP, __global float* VBP, __global float* BP, __global float* GBP, __global float* LOSS,
            __global const uint* LAY, SP sp
#ifdef FBPROF
            , __global ulong* PRF
#endif
            ) {
  const int r = get_local_id(0), g0 = get_group_id(1)*LB, sl = get_group_id(2);
  if( !sp.on[sl] ) return;
#ifdef FBPROF
  ulong pf[FBN] = {0};
  uint pc_;
  ASM volatile("mov.u32 %0, %%clock;" : "=r"(pc_));
#endif
  const Lay L = lay_of(LAY, sl);
  const int A = L.A, NN = L.NN;
  const uint n = LAY[sl*LS+2], cs = LAY[sl*LS+3], nl = LAY[sl*LS+4];
  const size_t wb = (size_t)sl*NPS, ab = (size_t)sl*T*NLP;
  Q += wb; QF += wb; QB += wb;
  D += LAY[sl*LS+5]; ST += (size_t)LAY[sl*LS+6]; IDX += sl*256; TID += sl*256;
  HS += (size_t)LAY[sl*LS+7]*H; LOSS += LAY[sl*LS+7];
  SYM += ab; AH += (size_t)sl*(T+1)*NLP*H; AZ += ab*H; AR += ab*H; AC += ab*H; ARH += ab*H; AMK += ab*H;
  ADY += ab*E; ADZ += ab*H; ADR += ab*H; ADC += ab*H;
  EP += (size_t)sl*NLP*257*E; VP += (size_t)sl*NLP*255*E; VBP += sl*NLP*255; BP += sl*NLP*4*H; GBP += sl*NLP;
  const uint w = sp.w[sl], lo = sp.lo[sl];
  const float alpha = sp.alpha[sl];
  __local float xs[LB][E], hs[LB][H], rhs[LB][H], ys[LB][E], dys[LB][E];
  __local float dzs[LB][H], drs[LB][H], dcs[LB][H];
  __local float erb[LB][8], sbb[LB][8], lbb[LB][8], gl[LB], dgb[LB][T];
  __local int ndb[LB][8], symb[LB][T];
  const uint t0 = w*T;
  const int TT = (int)min((uint)T, cs-t0);
  // the lanes' bytes, none for a padding lane (no overflow for any n);
  // AH: the states before each step and after the last; HS: the last
  // window's end starts this one
  uint i0[LB], len[LB];
  float h[LB], lossacc[LB], my[LB], mg[LB];
  int s[LB], sy[LB];
  LANES(l) {
    const uint lane = lo+g0+l;
    i0[l] = lane<nl ? lane*cs : 0; len[l] = lane<nl ? min(cs, n-i0[l]) : 0;
    h[l] = w==0 ? 0.0f : HS[lane*H+r];
    hs[l][r] = h[l];
    STS(AH+ACT(0, g0+l)*H+r, h[l]);
    lossacc[l] = 0; my[l] = 0; mg[l] = 0;
    s[l] = t0==0 || t0>len[l] ? A : IDX[D[i0[l]+t0-1]];
  }
  const float zb = Q[L.ZB+r], rb = Q[L.RB+r], cb = Q[L.CB+r], gw = Q[L.G+r];
  FBT(0)
  for( int t = 0; t<TT; t++ ) {
    LANES(l) {
      const bool valid = t0+t<len[l];
      sy[l] = valid ? D[i0[l]+t0+t] : -1;
      if( !valid ) s[l] = A;
      if( r<E ) xs[l][r] = Q[s[l]*E+r];
      if( r==0 ) { symb[l][t] = s[l]; SYM[ACT(t, g0+l)] = s[l]; }
      s[l] = IDX[valid ? sy[l] : 0];    // the next step's
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(1)
    const int a = ACT(t, g0)*H+r;       // lane l's: a+l*H
    fv u[LB], v[LB];
    LANES(l) { u[l] = 0; v[l] = 0; }
    EACH(j, E/BV) { const fv qz = VL(j*H+r, QF+L.ZX), qr = VL(j*H+r, QF+L.RX); LANES(l) { const fv x = VL(j, xs[l]); u[l] += qz*x; v[l] += qr*x; } }
    EACH(j, H/BV) { const fv qz = VL(j*H+r, QF+L.ZH), qr = VL(j*H+r, QF+L.RH); LANES(l) { const fv x = VL(j, hs[l]); u[l] += qz*x; v[l] += qr*x; } }
    float z[LB], rr[LB];
    int mk[LB];
    LANES(l) {
      const float az = zb+VSUM(u[l]), ar = rb+VSUM(v[l]);
      mk[l] = (az>-8.0f && az<8.0f ? 1 : 0)|(ar>-8.0f && ar<8.0f ? 2 : 0);
      z[l] = sigm(clamp(az, -8.0f, 8.0f)); rr[l] = sigm(clamp(ar, -8.0f, 8.0f));
      rhs[l][r] = rr[l]*h[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(2)
    LANES(l) u[l] = 0;
    EACH(j, E/BV) { const fv qc = VL(j*H+r, QF+L.CX); LANES(l) u[l] += qc*VL(j, xs[l]); }
    EACH(j, H/BV) { const fv qc = VL(j*H+r, QF+L.CH); LANES(l) u[l] += qc*VL(j, rhs[l]); }
    LANES(l) {
      const float ac = cb+VSUM(u[l]);
      mk[l] |= ac>-8.0f && ac<8.0f ? 4 : 0;
      const float c = 2.0f*sigm(2.0f*clamp(ac, -8.0f, 8.0f))-1.0f;
      h[l] = (1.0f-z[l])*h[l]+z[l]*c;
      const int al = a+l*H;
      STS(AH+al+NLP*H, h[l]); STS(AZ+al, z[l]); STS(AR+al, rr[l]); STS(AC+al, c); STS(ARH+al, rhs[l][r]); AMK[al] = (uchar)mk[l];
      hs[l][r] = h[l];                  // nobody reads hs after the last barrier but its owner
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(3)
    if( r<E ) {
      LANES(l) u[l] = 0;
      EACH(j, H/BV) { const fv qo = VL(j*E+r, QF+L.O); LANES(l) u[l] += qo*VL(j, hs[l]); }
      LANES(l) {
        const float y = VSUM(u[l]);
        my[l] = y>-8.0f && y<8.0f ? 1.0f : 0.0f;
        ys[l][r] = clamp(y, -8.0f, 8.0f);
      }
    }
    if( r==H-1 ) {
      LANES(l) u[l] = 0;
      EACH(j, H/BV) { const fv qg = VL(j, Q+L.G); LANES(l) u[l] += qg*VL(j, hs[l]); }
      LANES(l) {
        const float ga = Q[L.GB]+VSUM(u[l]);
        mg[l] = ga>-1.0f && ga<4.0f ? 1.0f : ga>=4.0f ? 2.0f : -2.0f;      // as the host's (train.inc)
        gl[l] = clamp(ga, -1.0f, 4.0f);
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(4)
    if( r<8 ) { LANES(l) {
      int nd = -1;
      float er = 0, sb = 0, lb = 0;
      if( sy[l]>=0 ) {
        const int bit = (sy[l]>>(7-r))&1;
        nd = TID[(sy[l]|256)>>(8-r)];
        if( nd>=0 ) {
          fv p4 = 0;
          EACH(j, E/BV) p4 += VL(j, Q+L.V+nd*E)*VL(j, ys[l]);
          sb = ST[(size_t)(i0[l]+t0+t)*8+r]*(1.0f/256)*alpha;
          const float p = sigm(clamp(sb*(1.0f+gl[l])+Q[L.VB+nd]+VSUM(p4), -12.0f, 12.0f));
          lb = -log2(bit ? p : 1.0f-p);
          er = p-bit;
        }
      }
      erb[l][r] = er; sbb[l][r] = sb; ndb[l][r] = nd; lbb[l][r] = lb;
    } }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(5)
    // the partial sums: a lane's old values loaded before any is stored (a
    // byte's nodes differ: no word twice), so its loads are on their way
    // together, not one round trip each
    if( r<E ) { LANES(l) {
      float vq[8], vp[8], dy = 0;
      const int ln = g0+l;
      ALL(b, 8) {
        const int nd = ndb[l][b];
        vq[b] = nd>=0 ? Q[L.V+nd*E+r] : 0.0f;
        vp[b] = nd>=0 ? VP[(ln*NN+nd)*E+r] : 0.0f;
      }
      ALL(b, 8) {
        const int nd = ndb[l][b];
        if( nd>=0 ) {
          dy += erb[l][b]*vq[b];
          VP[(ln*NN+nd)*E+r] = vp[b]+erb[l][b]*ys[l][r];
        }
      }
      STS(ADY+ACT(t, ln)*E+r, dy*my[l]);
    } }
    if( r==H-1 ) { LANES(l) {
      float vb[8], dg = 0;
      const int ln = g0+l;
      ALL(b, 8) vb[b] = ndb[l][b]>=0 ? VBP[ln*NN+ndb[l][b]] : 0.0f;
      ALL(b, 8) {
        dg += erb[l][b]*sbb[l][b];
        lossacc[l] += lbb[l][b];
        if( ndb[l][b]>=0 ) VBP[ln*NN+ndb[l][b]] = vb[b]+erb[l][b];
      }
      dgb[l][t] = mg[l]==1.0f || mg[l]*dg>0.0f ? dg : 0.0f;
    } }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(6)
  }
  LANES(l) {
    const uint lane = lo+g0+l;
    if( r==H-1 ) LOSS[lane] = (w==0 ? 0.0f : LOSS[lane])+lossacc[l];
    HS[lane*H+r] = h[l];
  }
  // backward; dh: this row's gradient from the later steps.  A step's
  // activations are loaded while the one after it is worked on
  float dh[LB], sz[LB], sr[LB], sc[LB], sg[LB], sgb[LB];
  float z[LB], c[LB], hp[LB], rr[LB], yd[LB];
  int mk[LB];
  int a = ACT(TT-1, g0)*H+r, ay = ACT(TT-1, g0)*E+r;      // lane l's: +l*H, +l*E
  LANES(l) {
    dh[l] = 0; sz[l] = 0; sr[l] = 0; sc[l] = 0; sg[l] = 0; sgb[l] = 0;
    z[l] = AZ[a+l*H]; c[l] = AC[a+l*H]; hp[l] = AH[a+l*H]; rr[l] = AR[a+l*H]; mk[l] = AMK[a+l*H];
    yd[l] = r<E ? ADY[ay+l*E] : 0.0f;
  }
  FBT(7)
  for( int t = TT-1; t>=0; t-- ) {
    float z1[LB], c1[LB], hp1[LB], rr1[LB];
    int mk1[LB];
    const int a1 = a;
    LANES(l) {
      if( r<E ) dys[l][r] = yd[l];
      z1[l] = z[l]; c1[l] = c[l]; hp1[l] = hp[l]; rr1[l] = rr[l]; mk1[l] = mk[l];
    }
    if( t>0 ) {
      a -= NLP*H; ay -= NLP*E;
      LANES(l) { z[l] = AZ[a+l*H]; c[l] = AC[a+l*H]; hp[l] = AH[a+l*H]; rr[l] = AR[a+l*H]; mk[l] = AMK[a+l*H]; if( r<E ) yd[l] = ADY[ay+l*E]; }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(8)
    fv u[LB], v[LB];
    LANES(l) u[l] = 0;
    EACH(j, E/BV) { const fv qo = VL(j*H+r, QB+L.O); LANES(l) u[l] += qo*VL(j, dys[l]); }
    float dhn[LB], dz[LB], dc[LB], dr[LB], drh[LB];
    LANES(l) {
      const float dg = dgb[l][t];
      dhn[l] = dh[l]+dg*gw+VSUM(u[l]);
      dz[l] = dhn[l]*(c1[l]-hp1[l])*z1[l]*(1.0f-z1[l])*(float)(mk1[l]&1);
      dc[l] = dhn[l]*z1[l]*(1.0f-c1[l]*c1[l])*(float)((mk1[l]>>2)&1);
      dcs[l][r] = dc[l];
      dzs[l][r] = dz[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(9)
    LANES(l) v[l] = 0;
    EACH(j, H/BV) { const fv qc = VL(j*H+r, QB+L.CH); LANES(l) v[l] += qc*VL(j, dcs[l]); }
    LANES(l) {
      drh[l] = VSUM(v[l]);
      dr[l] = drh[l]*hp1[l]*rr1[l]*(1.0f-rr1[l])*(float)((mk1[l]>>1)&1);
      drs[l][r] = dr[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(10)
    LANES(l) u[l] = 0;
    EACH(j, H/BV) { const fv qz = VL(j*H+r, QB+L.ZH), qr = VL(j*H+r, QB+L.RH); LANES(l) u[l] += qz*VL(j, dzs[l])+qr*VL(j, drs[l]); }
    LANES(l) dh[l] = dhn[l]*(1.0f-z1[l])+drh[l]*rr1[l]+VSUM(u[l]);
    if( r<E ) {
      LANES(l) u[l] = 0;
      EACH(j, H/BV) {
        const fv qz = VL(j*E+r, QB+L.ZX), qr = VL(j*E+r, QB+L.RX), qc = VL(j*E+r, QB+L.CX);
        LANES(l) u[l] += qz*VL(j, dzs[l])+qr*VL(j, drs[l])+qc*VL(j, dcs[l]);
      }
      float ep[LB];                     // (the lanes' sums differ: loaded together)
      LANES(l) ep[l] = EP[((g0+l)*(A+1)+symb[l][t])*E+r];
      LANES(l) EP[((g0+l)*(A+1)+symb[l][t])*E+r] = ep[l]+VSUM(u[l]);
    }
    LANES(l) {
      const int al = a1+l*H;
      STS(ADZ+al, dz[l]); STS(ADR+al, dr[l]); STS(ADC+al, dc[l]);
      const float dg = dgb[l][t];
      sz[l] += dz[l]; sr[l] += dr[l]; sc[l] += dc[l]; sg[l] += dg*h[l]; sgb[l] += dg;
      h[l] = hp1[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(11)
  }
  LANES(l) {
    __global float* b = BP+(g0+l)*4*H+r;
    b[0] = sz[l]; b[H] = sr[l]; b[2*H] = sc[l]; b[3*H] = sg[l];
    if( r==0 ) GBP[g0+l] = sgb[l];
  }
#ifdef FBPROF
  FBT(12)
  if( r==0 ) { pf[13] = (ulong)TT; for( int k = 0; k<FBN; k++ ) atom_add(PRF+k, pf[k]); }
#endif
}

#ifdef SPLIT4
// net_fwdbwd with 4 work-items a row (NVIDIA, BV 4): work-item q of row r
// runs component q of every product's float4 sums (its loads, its chain of
// fmuladds in j's order, as net_fwdbwd's component q), and the row's sum is
// VSUM's ((x+y)+z)+w of the four, over shuffles of the row's 4 lanes. A
// work-item holds a quarter of the registers, so a product's loads are all
// on their way at once. All else as net_fwdbwd: the row's other work by its
// work-item 0 (q 0), or by all four alike where all need the values.
#ifdef ASM
inline float shq(float v, int k) {
  uint o;
  ASM volatile("shfl.sync.idx.b32 %0, %1, %2, 0x1c1f, 0xffffffff;" : "=r"(o) : "r"(as_uint(v)), "r"(k));
  return as_float(o);
}
#define red4(p) (((shq(p, 0)+shq(p, 1))+shq(p, 2))+shq(p, 3))
#define RALL 0
#else
// elsewhere (a test: GSTT2_CL_SPLIT=2) through local memory, so every
// work-item reaches each reduction: rows of E and beyond alike
inline float red4l(__local float* x, int lid, float p) {
  x[lid] = p;
  barrier(CLK_LOCAL_MEM_FENCE);
  const int b = lid&~3;
  const float v = ((x[b]+x[b+1])+x[b+2])+x[b+3];
  barrier(CLK_LOCAL_MEM_FENCE);
  return v;
}
#define red4(p) red4l(lred, lid, p)
#define RALL 1
#endif
#define ALLJ(j, n) _Pragma("unroll") for( int j = 0; j<(n); j++ )
__kernel __attribute__((reqd_work_group_size(4*H, 1, 1)))
void net_fwdbwd4(__global const float* Q, __global const float* QF, __global const float* QB,
            __global const uchar* D, __global const short* ST, __global const uchar* IDX, __global const short* TID,
            __global float* HS, __global int* SYM, __global float* AH, __global float* AZ, __global float* AR, __global float* AC,
            __global float* ARH, __global uchar* AMK, __global float* ADY, __global float* ADZ, __global float* ADR, __global float* ADC,
            __global float* EP, __global float* VP, __global float* VBP, __global float* BP, __global float* GBP, __global float* LOSS,
            __global const uint* LAY, SP sp
#ifdef FBPROF
            , __global ulong* PRF
#endif
            ) {
  const int lid = get_local_id(0), r = lid>>2, q = lid&3, g0 = get_group_id(1)*LB, sl = get_group_id(2);
  if( !sp.on[sl] ) return;
#ifdef FBPROF
  ulong pf[FBN] = {0};
  uint pc_;
  ASM volatile("mov.u32 %0, %%clock;" : "=r"(pc_));
#endif
  const Lay L = lay_of(LAY, sl);
  const int A = L.A, NN = L.NN;
  const uint n = LAY[sl*LS+2], cs = LAY[sl*LS+3], nl = LAY[sl*LS+4];
  const size_t wb = (size_t)sl*NPS, ab = (size_t)sl*T*NLP;
  Q += wb; QF += wb; QB += wb;
  D += LAY[sl*LS+5]; ST += (size_t)LAY[sl*LS+6]; IDX += sl*256; TID += sl*256;
  HS += (size_t)LAY[sl*LS+7]*H; LOSS += LAY[sl*LS+7];
  SYM += ab; AH += (size_t)sl*(T+1)*NLP*H; AZ += ab*H; AR += ab*H; AC += ab*H; ARH += ab*H; AMK += ab*H;
  ADY += ab*E; ADZ += ab*H; ADR += ab*H; ADC += ab*H;
  EP += (size_t)sl*NLP*257*E; VP += (size_t)sl*NLP*255*E; VBP += sl*NLP*255; BP += sl*NLP*4*H; GBP += sl*NLP;
  const uint w = sp.w[sl], lo = sp.lo[sl];
  const float alpha = sp.alpha[sl];
  __local float xs[LB][E], hs[LB][H], rhs[LB][H], ys[LB][E], dys[LB][E];
  __local float dzs[LB][H], drs[LB][H], dcs[LB][H];
  __local float erb[LB][8], sbb[LB][8], lbb[LB][8], gl[LB], dgb[LB][T];
  __local int ndb[LB][8], symb[LB][T];
#if RALL
  __local float lred[4*H];
#endif
  const uint t0 = w*T;
  const int TT = (int)min((uint)T, cs-t0);
  const bool q0 = q==0;
  uint i0[LB], len[LB];
  float h[LB], lossacc[LB], my[LB], mg[LB];
  int s[LB], sy[LB];
  LANES(l) {
    const uint lane = lo+g0+l;
    i0[l] = lane<nl ? lane*cs : 0; len[l] = lane<nl ? min(cs, n-i0[l]) : 0;
    h[l] = w==0 ? 0.0f : HS[lane*H+r];
    if( q0 ) { hs[l][r] = h[l]; STS(AH+ACT(0, g0+l)*H+r, h[l]); }
    lossacc[l] = 0; my[l] = 0; mg[l] = 0;
    s[l] = t0==0 || t0>len[l] ? A : IDX[D[i0[l]+t0-1]];
  }
  const float zb = Q[L.ZB+r], rb = Q[L.RB+r], cb = Q[L.CB+r], gw = Q[L.G+r];
  FBT(0)
  for( int t = 0; t<TT; t++ ) {
    LANES(l) {
      const bool valid = t0+t<len[l];
      sy[l] = valid ? D[i0[l]+t0+t] : -1;
      if( !valid ) s[l] = A;
      if( lid<E ) xs[l][lid] = Q[s[l]*E+lid];
      if( lid==0 ) { symb[l][t] = s[l]; SYM[ACT(t, g0+l)] = s[l]; }
      s[l] = IDX[valid ? sy[l] : 0];    // the next step's
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(1)
    const int a = ACT(t, g0)*H+r;       // lane l's: a+l*H
    float u[LB], v[LB];
    LANES(l) { u[l] = 0; v[l] = 0; }
    ALLJ(j, E/4) { const float qz = QF[L.ZX+(j*H+r)*4+q], qr = QF[L.RX+(j*H+r)*4+q]; LANES(l) { const float x = xs[l][j*4+q]; u[l] += qz*x; v[l] += qr*x; } }
    ALLJ(j, H/4) { const float qz = QF[L.ZH+(j*H+r)*4+q], qr = QF[L.RH+(j*H+r)*4+q]; LANES(l) { const float x = hs[l][j*4+q]; u[l] += qz*x; v[l] += qr*x; } }
    float z[LB], rr[LB];
    int mk[LB];
    LANES(l) {
      const float az = zb+red4(u[l]), ar = rb+red4(v[l]);
      mk[l] = (az>-8.0f && az<8.0f ? 1 : 0)|(ar>-8.0f && ar<8.0f ? 2 : 0);
      z[l] = sigm(clamp(az, -8.0f, 8.0f)); rr[l] = sigm(clamp(ar, -8.0f, 8.0f));
      if( q0 ) rhs[l][r] = rr[l]*h[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(2)
    LANES(l) u[l] = 0;
    ALLJ(j, E/4) { const float qc = QF[L.CX+(j*H+r)*4+q]; LANES(l) u[l] += qc*xs[l][j*4+q]; }
    ALLJ(j, H/4) { const float qc = QF[L.CH+(j*H+r)*4+q]; LANES(l) u[l] += qc*rhs[l][j*4+q]; }
    LANES(l) {
      const float ac = cb+red4(u[l]);
      mk[l] |= ac>-8.0f && ac<8.0f ? 4 : 0;
      const float c = 2.0f*sigm(2.0f*clamp(ac, -8.0f, 8.0f))-1.0f;
      h[l] = (1.0f-z[l])*h[l]+z[l]*c;
      if( q0 ) {
        const int al = a+l*H;
        STS(AH+al+NLP*H, h[l]); STS(AZ+al, z[l]); STS(AR+al, rr[l]); STS(AC+al, c); STS(ARH+al, rhs[l][r]); AMK[al] = (uchar)mk[l];
        hs[l][r] = h[l];                // nobody reads hs after the last barrier but its owner
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(3)
    if( r<E || RALL ) {                 // whole warps (E a multiple of 8)
      LANES(l) u[l] = 0;
      ALLJ(j, H/4) { const float qo = QF[L.O+(j*E+r)*4+q]; LANES(l) u[l] += qo*hs[l][j*4+q]; }
      LANES(l) {
        const float y = red4(u[l]);
        my[l] = y>-8.0f && y<8.0f ? 1.0f : 0.0f;
        if( q0 && r<E ) ys[l][r] = clamp(y, -8.0f, 8.0f);
      }
    }
    if( r==H-1 && q0 ) {
      fv uu[LB];
      LANES(l) uu[l] = 0;
      EACH(j, H/BV) { const fv qg = VL(j, Q+L.G); LANES(l) uu[l] += qg*VL(j, hs[l]); }
      LANES(l) {
        const float ga = Q[L.GB]+VSUM(uu[l]);
        mg[l] = ga>-1.0f && ga<4.0f ? 1.0f : ga>=4.0f ? 2.0f : -2.0f;      // as the host's (train.inc)
        gl[l] = clamp(ga, -1.0f, 4.0f);
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(4)
    if( r<8 && q0 ) { LANES(l) {
      int nd = -1;
      float er = 0, sb = 0, lb = 0;
      if( sy[l]>=0 ) {
        const int bit = (sy[l]>>(7-r))&1;
        nd = TID[(sy[l]|256)>>(8-r)];
        if( nd>=0 ) {
          fv p4 = 0;
          EACH(j, E/BV) p4 += VL(j, Q+L.V+nd*E)*VL(j, ys[l]);
          sb = ST[(size_t)(i0[l]+t0+t)*8+r]*(1.0f/256)*alpha;
          const float p = sigm(clamp(sb*(1.0f+gl[l])+Q[L.VB+nd]+VSUM(p4), -12.0f, 12.0f));
          lb = -log2(bit ? p : 1.0f-p);
          er = p-bit;
        }
      }
      erb[l][r] = er; sbb[l][r] = sb; ndb[l][r] = nd; lbb[l][r] = lb;
    } }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(5)
    if( r<E && q0 ) { LANES(l) {
      float vq[8], vp[8], dy = 0;
      const int ln = g0+l;
      ALL(b, 8) {
        const int nd = ndb[l][b];
        vq[b] = nd>=0 ? Q[L.V+nd*E+r] : 0.0f;
        vp[b] = nd>=0 ? VP[(ln*NN+nd)*E+r] : 0.0f;
      }
      ALL(b, 8) {
        const int nd = ndb[l][b];
        if( nd>=0 ) {
          dy += erb[l][b]*vq[b];
          VP[(ln*NN+nd)*E+r] = vp[b]+erb[l][b]*ys[l][r];
        }
      }
      STS(ADY+ACT(t, ln)*E+r, dy*my[l]);
    } }
    if( r==H-1 && q0 ) { LANES(l) {
      float vb[8], dg = 0;
      const int ln = g0+l;
      ALL(b, 8) vb[b] = ndb[l][b]>=0 ? VBP[ln*NN+ndb[l][b]] : 0.0f;
      ALL(b, 8) {
        dg += erb[l][b]*sbb[l][b];
        lossacc[l] += lbb[l][b];
        if( ndb[l][b]>=0 ) VBP[ln*NN+ndb[l][b]] = vb[b]+erb[l][b];
      }
      dgb[l][t] = mg[l]==1.0f || mg[l]*dg>0.0f ? dg : 0.0f;
    } }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(6)
  }
  if( q0 ) LANES(l) {
    const uint lane = lo+g0+l;
    if( r==H-1 ) LOSS[lane] = (w==0 ? 0.0f : LOSS[lane])+lossacc[l];
    HS[lane*H+r] = h[l];
  }
  // backward, as net_fwdbwd's
  float dh[LB], sz[LB], sr[LB], sc[LB], sg[LB], sgb[LB];
  float z[LB], c[LB], hp[LB], rr[LB], yd[LB];
  int mk[LB];
  int a = ACT(TT-1, g0)*H+r, ay = ACT(TT-1, g0)*E+r;      // lane l's: +l*H, +l*E
  LANES(l) {
    dh[l] = 0; sz[l] = 0; sr[l] = 0; sc[l] = 0; sg[l] = 0; sgb[l] = 0;
    z[l] = AZ[a+l*H]; c[l] = AC[a+l*H]; hp[l] = AH[a+l*H]; rr[l] = AR[a+l*H]; mk[l] = AMK[a+l*H];
    yd[l] = r<E ? ADY[ay+l*E] : 0.0f;
  }
  FBT(7)
  for( int t = TT-1; t>=0; t-- ) {
    float z1[LB], c1[LB], hp1[LB], rr1[LB];
    int mk1[LB];
    const int a1 = a;
    LANES(l) {
      if( r<E && q0 ) dys[l][r] = yd[l];
      z1[l] = z[l]; c1[l] = c[l]; hp1[l] = hp[l]; rr1[l] = rr[l]; mk1[l] = mk[l];
    }
    if( t>0 ) {
      a -= NLP*H; ay -= NLP*E;
      LANES(l) { z[l] = AZ[a+l*H]; c[l] = AC[a+l*H]; hp[l] = AH[a+l*H]; rr[l] = AR[a+l*H]; mk[l] = AMK[a+l*H]; if( r<E ) yd[l] = ADY[ay+l*E]; }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(8)
    float u[LB], v[LB];
    LANES(l) u[l] = 0;
    ALLJ(j, E/4) { const float qo = QB[L.O+(j*H+r)*4+q]; LANES(l) u[l] += qo*dys[l][j*4+q]; }
    float dhn[LB], dz[LB], dc[LB], dr[LB], drh[LB];
    LANES(l) {
      const float dg = dgb[l][t];
      dhn[l] = dh[l]+dg*gw+red4(u[l]);
      dz[l] = dhn[l]*(c1[l]-hp1[l])*z1[l]*(1.0f-z1[l])*(float)(mk1[l]&1);
      dc[l] = dhn[l]*z1[l]*(1.0f-c1[l]*c1[l])*(float)((mk1[l]>>2)&1);
      if( q0 ) { dcs[l][r] = dc[l]; dzs[l][r] = dz[l]; }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(9)
    LANES(l) v[l] = 0;
    ALLJ(j, H/4) { const float qc = QB[L.CH+(j*H+r)*4+q]; LANES(l) v[l] += qc*dcs[l][j*4+q]; }
    LANES(l) {
      drh[l] = red4(v[l]);
      dr[l] = drh[l]*hp1[l]*rr1[l]*(1.0f-rr1[l])*(float)((mk1[l]>>1)&1);
      if( q0 ) drs[l][r] = dr[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(10)
    LANES(l) u[l] = 0;
    ALLJ(j, H/4) { const float qz = QB[L.ZH+(j*H+r)*4+q], qr = QB[L.RH+(j*H+r)*4+q]; LANES(l) u[l] += qz*dzs[l][j*4+q]+qr*drs[l][j*4+q]; }
    LANES(l) dh[l] = dhn[l]*(1.0f-z1[l])+drh[l]*rr1[l]+red4(u[l]);
    if( r<E || RALL ) {                 // whole warps
      LANES(l) u[l] = 0;
      ALLJ(j, H/4) {
        const float qz = QB[L.ZX+(j*E+r)*4+q], qr = QB[L.RX+(j*E+r)*4+q], qc = QB[L.CX+(j*E+r)*4+q];
        LANES(l) u[l] += qz*dzs[l][j*4+q]+qr*drs[l][j*4+q]+qc*dcs[l][j*4+q];
      }
      float ep[LB], us[LB];
      LANES(l) us[l] = red4(u[l]);
      if( q0 && r<E ) {
        LANES(l) ep[l] = EP[((g0+l)*(A+1)+symb[l][t])*E+r];
        LANES(l) EP[((g0+l)*(A+1)+symb[l][t])*E+r] = ep[l]+us[l];
      }
    }
    LANES(l) {
      const int al = a1+l*H;
      if( q0 ) { STS(ADZ+al, dz[l]); STS(ADR+al, dr[l]); STS(ADC+al, dc[l]); }
      const float dg = dgb[l][t];
      sz[l] += dz[l]; sr[l] += dr[l]; sc[l] += dc[l]; sg[l] += dg*h[l]; sgb[l] += dg;
      h[l] = hp1[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(11)
  }
  if( q0 ) LANES(l) {
    __global float* b = BP+(g0+l)*4*H+r;
    b[0] = sz[l]; b[H] = sr[l]; b[2*H] = sc[l]; b[3*H] = sg[l];
    if( r==0 ) GBP[g0+l] = sgb[l];
  }
#ifdef FBPROF
  FBT(12)
  if( lid==0 ) { pf[13] = (ulong)TT; for( int k = 0; k<FBN; k++ ) atom_add(PRF+k, pf[k]); }
#endif
}
#endif

// a slot's data cost at its final weights (Q, QF): fwdbwd's forward pass
// alone, over all its lanes in window w (lanes from lo); the loss of a
// lane's first window replaces what LOSS held
__kernel __attribute__((reqd_work_group_size(H, 1, 1)))
void net_eval(__global const float* Q, __global const float* QF, __global const uchar* D, __global const short* ST,
              __global const uchar* IDX, __global const short* TID, __global float* HS, __global float* LOSS,
              __global const uint* LAY, SP sp) {
  const int r = get_local_id(0), g0 = get_group_id(1)*LB, sl = get_group_id(2);
  if( !sp.on[sl] ) return;
  const Lay L = lay_of(LAY, sl);
  const int A = L.A;
  const uint n = LAY[sl*LS+2], cs = LAY[sl*LS+3], nl = LAY[sl*LS+4];
  const size_t wb = (size_t)sl*NPS;
  Q += wb; QF += wb;
  D += LAY[sl*LS+5]; ST += (size_t)LAY[sl*LS+6]; IDX += sl*256; TID += sl*256;
  HS += (size_t)LAY[sl*LS+7]*H; LOSS += LAY[sl*LS+7];
  const uint w = sp.w[sl], lo = sp.lo[sl];
  const float alpha = sp.alpha[sl];
  __local float xs[LB][E], hs[LB][H], rhs[LB][H], ys[LB][E], lbb[LB][8], gl[LB];
  const uint t0 = w*T;
  const int TT = (int)min((uint)T, cs-t0);
  uint i0[LB], len[LB];
  float h[LB], lossacc[LB];
  int s[LB], sy[LB];
  LANES(l) {
    const uint lane = lo+g0+l;
    i0[l] = lane<nl ? lane*cs : 0; len[l] = lane<nl ? min(cs, n-i0[l]) : 0;
    h[l] = w==0 ? 0.0f : HS[lane*H+r];
    hs[l][r] = h[l];
    lossacc[l] = 0;
    s[l] = t0==0 || t0>len[l] ? A : IDX[D[i0[l]+t0-1]];
  }
  const float zb = Q[L.ZB+r], rb = Q[L.RB+r], cb = Q[L.CB+r];
  for( int t = 0; t<TT; t++ ) {
    LANES(l) {
      const bool valid = t0+t<len[l];
      sy[l] = valid ? D[i0[l]+t0+t] : -1;
      if( !valid ) s[l] = A;
      if( r<E ) xs[l][r] = Q[s[l]*E+r];
      s[l] = IDX[valid ? sy[l] : 0];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    fv u[LB], v[LB];
    LANES(l) { u[l] = 0; v[l] = 0; }
    EACH(j, E/BV) { const fv qz = VL(j*H+r, QF+L.ZX), qr = VL(j*H+r, QF+L.RX); LANES(l) { const fv x = VL(j, xs[l]); u[l] += qz*x; v[l] += qr*x; } }
    EACH(j, H/BV) { const fv qz = VL(j*H+r, QF+L.ZH), qr = VL(j*H+r, QF+L.RH); LANES(l) { const fv x = VL(j, hs[l]); u[l] += qz*x; v[l] += qr*x; } }
    float z[LB];
    LANES(l) {
      z[l] = sigm(clamp(zb+VSUM(u[l]), -8.0f, 8.0f));
      rhs[l][r] = sigm(clamp(rb+VSUM(v[l]), -8.0f, 8.0f))*h[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    LANES(l) u[l] = 0;
    EACH(j, E/BV) { const fv qc = VL(j*H+r, QF+L.CX); LANES(l) u[l] += qc*VL(j, xs[l]); }
    EACH(j, H/BV) { const fv qc = VL(j*H+r, QF+L.CH); LANES(l) u[l] += qc*VL(j, rhs[l]); }
    LANES(l) {
      const float c = 2.0f*sigm(2.0f*clamp(cb+VSUM(u[l]), -8.0f, 8.0f))-1.0f;
      h[l] = (1.0f-z[l])*h[l]+z[l]*c;
      hs[l][r] = h[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    if( r<E ) {
      LANES(l) u[l] = 0;
      EACH(j, H/BV) { const fv qo = VL(j*E+r, QF+L.O); LANES(l) u[l] += qo*VL(j, hs[l]); }
      LANES(l) ys[l][r] = clamp(VSUM(u[l]), -8.0f, 8.0f);
    }
    if( r==H-1 ) {
      LANES(l) u[l] = 0;
      EACH(j, H/BV) { const fv qg = VL(j, Q+L.G); LANES(l) u[l] += qg*VL(j, hs[l]); }
      LANES(l) gl[l] = clamp(Q[L.GB]+VSUM(u[l]), -1.0f, 4.0f);
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    if( r<8 ) { LANES(l) {
      float lb = 0;
      if( sy[l]>=0 ) {
        const int bit = (sy[l]>>(7-r))&1, nd = TID[(sy[l]|256)>>(8-r)];
        if( nd>=0 ) {
          fv p4 = 0;
          EACH(j, E/BV) p4 += VL(j, Q+L.V+nd*E)*VL(j, ys[l]);
          const float sb = ST[(size_t)(i0[l]+t0+t)*8+r]*(1.0f/256)*alpha;
          const float p = sigm(clamp(sb*(1.0f+gl[l])+Q[L.VB+nd]+VSUM(p4), -12.0f, 12.0f));
          lb = -log2(bit ? p : 1.0f-p);
        }
      }
      lbb[l][r] = lb;
    } }
    barrier(CLK_LOCAL_MEM_FENCE);
    if( r==H-1 ) { LANES(l) { for( int b = 0; b<8; b++ ) lossacc[l] += lbb[l][b]; } }
  }
  LANES(l) {
    const uint lane = lo+g0+l;
    if( r==H-1 ) LOSS[lane] = (w==0 ? 0.0f : LOSS[lane])+lossacc[l];
    HS[lane*H+r] = h[l];
  }
}

// the gradients of all but the matrices (net_wgemm), one work-item a weight:
// the sum of the lanes' partial sums, cleared for the next window
__kernel void net_wgrad(__global float* EP, __global float* VP, __global float* VBP, __global float* BP, __global float* GBP,
                        __global float* G, __global const uint* LAY, SP sp) {
  const int i = get_global_id(0), sl = get_global_id(1);
  if( !sp.on[sl] ) return;
  const Lay L = lay_of(LAY, sl);
  if( i>=L.NP ) return;
  EP += (size_t)sl*NLP*257*E; VP += (size_t)sl*NLP*255*E; VBP += sl*NLP*255; BP += sl*NLP*4*H; GBP += sl*NLP;
  G += (size_t)sl*NPS;
  __global float* p;
  int st;                               // a lane's part of the sums
  if( i<(L.A+1)*E ) { p = EP+i; st = (L.A+1)*E; }
  else if( i>=L.V && i<L.V+L.NN*E ) { p = VP+i-L.V; st = L.NN*E; }
  else if( i>=L.VB && i<L.VB+L.NN ) { p = VBP+i-L.VB; st = L.NN; }
  else if( i>=L.GB ) { p = GBP; st = 1; }
  else if( i>=L.G && i<L.G+H ) { p = BP+3*H+i-L.G; st = 4*H; }
  else if( i>=L.ZB && i<L.ZB+H ) { p = BP+i-L.ZB; st = 4*H; }
  else if( i>=L.RB && i<L.RB+H ) { p = BP+H+i-L.RB; st = 4*H; }
  else if( i>=L.CB && i<L.CB+H ) { p = BP+2*H+i-L.CB; st = 4*H; }
  else return;
  float s = 0;
  for( int ln = 0; ln<NLP; ln += 8, p += 8*st ) {
    const float a = p[0], b = p[st], c = p[2*st], d = p[3*st], e = p[4*st], f = p[5*st], g = p[6*st], h = p[7*st];
    s += ((a+b)+(c+d))+((e+f)+(g+h));
    EACH(q, 8) p[q*st] = 0;
  }
  G[i] = s;
}

// the matrices' gradients: dW[r][c] = sum over the window's (step, lane)
// pairs k of DL[k][r]*IN[k][c], 64 pairs at a time through local memory
// (padding lanes hold zeros).  A work-group of 16 x 16 takes a tile of 64
// rows of h by 32 columns, 8 outputs a work-item: a slot's work-groups load
// 960 values a pair for h64 e32 (10 tiles of 96) instead of 2,560 (80
// tiles of 16 x 16, whose loads were most of its time).  An output's sum
// runs as with one output a work-item: four partial sums by k mod 4 in k's
// order, then their sum.
// Tiles: ZX RX CX (DL by IN: rows of h, the inputs' e columns), ZH RH CH
// (rows of h, h columns), then O (IN by DL: the states' h, ADY's e)
#define TS 16
#define TA 64
#define TB 32
__kernel __attribute__((reqd_work_group_size(TS, TS, 1)))
void net_wgemm(__global const float* Q, __global const int* SYM,
               __global const float* AH, __global const float* ARH, __global const float* ADY, __global const float* ADZ, __global const float* ADR, __global const float* ADC,
               __global float* G, __global const uint* LAY, SP sp) {
  __local float la[4*TS][TA], lb[4*TS][TB];
  const int tx = get_local_id(0), ty = get_local_id(1), id = ty*TS+tx, sl = get_group_id(2);
  if( !sp.on[sl] ) return;
  const Lay L = lay_of(LAY, sl);
  const int TT = (int)min((uint)T, LAY[sl*LS+3]-sp.w[sl]*T);
  const size_t wb = (size_t)sl*NPS, ab = (size_t)sl*T*NLP;
  Q += wb; G += wb; SYM += ab; AH += (size_t)sl*(T+1)*NLP*H; ARH += ab*H; ADY += ab*E; ADZ += ab*H; ADR += ab*H; ADC += ab*H;
  const int nA = (H+TA-1)/TA, nBE = (E+TB-1)/TB, nBH = (H+TB-1)/TB;
  int tile = get_group_id(0), m, nb;
  if( tile<3*nA*nBE ) { m = tile/(nA*nBE); tile -= m*nA*nBE; nb = nBE; }
  else if( tile<3*nA*nBE+3*nA*nBH ) { tile -= 3*nA*nBE; m = tile/(nA*nBH); tile -= m*nA*nBH; m += 3; nb = nBH; }
  else { tile -= 3*nA*nBE+3*nA*nBH; m = 6; nb = nBE; }
  const int a0 = (tile/nb)*TA, b0 = (tile%nb)*TB;
  // A: h wide (the errors of Z R C, or the states after each step for O);
  // B: the inputs (x, h or r*h) or, for O, ADY
  __global const float* A = m==6 ? AH+NLP*H : m%3==0 ? ADZ : m%3==1 ? ADR : ADC;
  __global const float* B = m==6 ? ADY : m==5 ? ARH : AH;
  const int bw = m<3 || m==6 ? E : H;
  const int K = TT*NLP;                 // a multiple of 16
  float4 acc[4][2];
  ALL(i, 4) ALL(j, 2) acc[i][j] = 0;
  for( int k0 = 0; k0<K; k0 += 4*TS ) {
    EACH(q, 16) {
      const int e = id+q*TS*TS, k = e/TA, x = e%TA, a = k0+k;
      la[k][x] = a<K && a0+x<H ? A[a*H+a0+x] : 0.0f;
    }
    EACH(q, 8) {
      const int e = id+q*TS*TS, k = e/TB, x = e%TB, a = k0+k;
      lb[k][x] = a<K && b0+x<bw ? (m<3 ? Q[SYM[a]*E+b0+x] : B[a*bw+b0+x]) : 0.0f;
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    EACH(q, TS) {
      float4 av[4], bv[2];
      ALL(i, 4) av[i] = (float4)(la[q*4][ty+i*TS], la[q*4+1][ty+i*TS], la[q*4+2][ty+i*TS], la[q*4+3][ty+i*TS]);
      ALL(j, 2) bv[j] = (float4)(lb[q*4][tx+j*TS], lb[q*4+1][tx+j*TS], lb[q*4+2][tx+j*TS], lb[q*4+3][tx+j*TS]);
      ALL(i, 4) ALL(j, 2) acc[i][j] += av[i]*bv[j];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  const int o = m==0 ? L.ZX : m==1 ? L.RX : m==2 ? L.CX : m==3 ? L.ZH : m==4 ? L.RH : m==5 ? L.CH : L.O;
  ALL(i, 4) ALL(j, 2) {
    const int a = a0+ty+i*TS, b = b0+tx+j*TS;
    const float4 v = acc[i][j];
    if( a<H && b<bw ) G[m==6 ? o+b*H+a : o+a*bw+b] = (v.x+v.y)+(v.z+v.w);
  }
}

// the rate term and Adam, per weight; the weight average.  GSE: each
// weight's part of its group's step gradient
__kernel void net_update(__global float* W, __global const float* Q, __global float* M, __global float* V,
                         __global float* AVG, __global const float* G, __global float* GSE,
                         __global const float* LSX, __global const float* STAT, __global const uint* LAY, SP sp,
                         float ema, float wd) {
  const int i = get_global_id(0), sl = get_global_id(1);
  if( !sp.on[sl] ) return;
  const Lay L = lay_of(LAY, sl);
  if( i>=L.NP ) return;
  const size_t b = (size_t)sl*NPS;
  W += b; Q += b; M += b; V += b; AVG += b; G += b; GSE += b; LSX += sl*NG*3; STAT += sl*NG*2;
  const float lr = sp.lr[sl], bc1 = sp.bc1[sl], bc2 = sp.bc2[sl], rate = sp.rate[sl];
  const int qon = sp.qon[sl], ema_mode = sp.ema[sl];
  const int g = grp_of(&L, i);
  float w = W[i], gr = G[i], gs = 0;
  if( qon ) {
    const float s = exp2(LSX[g*3]), is = 1.0f/s;
    gs = gr*(Q[i]-w)*0.693147f;
    if( rate>0 ) {
      const float x = w*is, sl2 = (fabs(x)<1.0f ? STAT[g*2] : STAT[g*2+1])*rate;
      gr += (x>0 ? sl2 : -sl2)*is;
      gs -= sl2*fabs(x)*0.693147f;
    }
  }
  GSE[i] = gs;
  const float m = 0.9f*M[i]+0.1f*gr, v = 0.999f*V[i]+0.001f*gr*gr;
  M[i] = m; V[i] = v;
  const float dec = g!=6 ? lr*wd : 0.0f;
  w -= dec*w+lr/bc1*m/(sqrt(v/bc2)+1e-6f);
  W[i] = w;
  if( ema_mode==1 ) AVG[i] = w;
  else if( ema_mode==2 ) AVG[i] = ema*AVG[i]+(1.0f-ema)*w;
}

// the steps: GSE summed per group, then Adam on log2 of the step
__kernel void net_step(__global const float* GSE, __global float* LSX, __global const uint* LAY, SP sp) {
  __local float red[256];
  const int g = get_group_id(0), sl = get_group_id(1), lid = get_local_id(0), ls = get_local_size(0);
  if( !sp.on[sl] || !sp.qon[sl] ) return;
  const Lay L = lay_of(LAY, sl);
  GSE += (size_t)sl*NPS; LSX += sl*NG*3;
  const float lr = sp.lr[sl], bc1 = sp.bc1[sl], bc2 = sp.bc2[sl];
  float s = 0;
  for( int i = grp_start(&L, g)+lid; i<grp_end(&L, g); i += ls ) s += GSE[i];
  red[lid] = s;
  barrier(CLK_LOCAL_MEM_FENCE);
  for( int k = ls/2; k>0; k >>= 1 ) {
    if( lid<k ) red[lid] += red[lid+k];
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  if( lid==0 ) {
    const float gs = red[0];
    const float m = 0.9f*LSX[g*3+1]+0.1f*gs, v = 0.999f*LSX[g*3+2]+0.001f*gs*gs;
    LSX[g*3+1] = m; LSX[g*3+2] = v;
    LSX[g*3] -= 0.5f*lr*m/bc1/(sqrt(v/bc2)+1e-6f);
  }
}
)CLSRC";

// The device side of a batch of trainers (slots): the buffers, the kernels,
// the loop.  Every trainer of a batch has the same h, e, window and lanes of
// a step; their alphabets, trees, sizes, epochs and schedules may differ.
struct NetClBatch {
  enum { LS = 8 };                        // LAY's words a slot (the kernels' LS)
  static const int MAXS = 32;             // slots at most: SP's size
  struct SP { uint w[MAXS], lo[MAXS]; int on[MAXS], qon[MAXS], ema[MAXS]; float alpha[MAXS], lr[MAXS], bc1[MAXS], bc2[MAXS], rate[MAXS]; };
  std::vector<NetTrainer*> Ts;
  OclDev& D;
  int S = 0, MS = 0, LB = 4, NLP = 0, NPS = 0;
  bool split = false;                            // net_fwdbwd4
  struct Slot {
    int off[NT_N] = {}, np = 0;           // its layout (as the kernels' lay_of), weights
    size_t hbase = 0;                     // its first lane in HS and LOSS
    int nla = 0;                          // its lanes (padded to steps)
    long it = 0, tot = 0;
    int E = 0, q = 0, steps = 0, ema_started = 0;
    bool done = false;
  };
  std::vector<Slot> sl;
  cl_kernel kq = 0, kst = 0, kfb = 0, kwg = 0, kgm = 0, kup = 0, kstep = 0, kev = 0;
  std::vector<cl_mem> bufs;
  cl_mem W = 0, Q = 0, QF = 0, QB = 0, M = 0, V = 0, AVG = 0, G = 0, GSE = 0, LSX = 0, STAT = 0, LAY = 0;
  cl_mem Dd = 0, ST = 0, IDX = 0, TID = 0, SYM = 0;
  cl_mem HS = 0, AH = 0, AZ = 0, AR = 0, AC = 0, ARH = 0, AMK = 0, ADY = 0, ADZ = 0, ADR = 0, ADC = 0;
  cl_mem EP = 0, VP = 0, VBP = 0, BP = 0, GBP = 0, LOSS = 0;
  cl_mem PRF = 0;                                // GSTT2_CL_FBPROF: fwdbwd's clocks by phase
  static bool FbProf() { static const bool on = getenv("GSTT2_CL_FBPROF") && atoi(getenv("GSTT2_CL_FBPROF"))>0; return on; }

  NetClBatch(const std::vector<NetTrainer*>& t, OclDev& d) : Ts(t), D(d) {}
  ~NetClBatch() {
    if( PRF && D.ok ) {
      qword pf[14] = {0};
      if( D.Read(PRF, pf, sizeof(pf)) && pf[13] ) {
        static const char* const nm[14] = {"setup", "x", "z,r", "c,h", "o,g", "p", "sums", "bwd setup", "acts", "o'", "c'", "z',r',x'", "end", ""};
        say("opencl: fwdbwd's clocks a step of a work-group (%llu steps):", (unsigned long long)pf[13]);
        for( int k = 0; k<13; k++ ) say(" %s %.0f", nm[k], double(pf[k])/double(pf[13]));
        say("\n");
      }
    }
    for( cl_kernel k : {kq, kst, kfb, kwg, kgm, kup, kstep, kev} ) if( k ) p_clReleaseKernel(k);
    for( cl_mem m : bufs ) if( m ) p_clReleaseMemObject(m);
  }
  cl_mem Buf(size_t bytes) { cl_mem m = D.Buf(CL_MEM_READ_WRITE, bytes); bufs.push_back(m); return m; }
  cl_mem Zeros(size_t bytes) {
    cl_mem m = Buf(bytes);
    std::vector<byte> z(std::min<size_t>(bytes, size_t(1)<<24), 0);
    for( size_t a = 0; a<bytes && D.ok; a += z.size() ) D.Write(m, z.data(), std::min(z.size(), bytes-a), a);
    return m;
  }

  // the flat layout, by step group; returns the weight count
  static int Layout(const NetShape& s, int* off, int* gb) {
    int p = 0;
    for( int g = 0; g<NT_GRPS; g++ ) {
      gb[g] = p;
      for( int m = 0; kStepGrp[g][m]>=0; m++ ) { off[kStepGrp[g][m]] = p; p += s.Size(kStepGrp[g][m]); }
    }
    return gb[NT_GRPS] = p;
  }
  // the most weights of a slot: 256 symbols, 255 nodes
  static int MaxWeights(int h, int e) {
    NetShape s;
    s.h = h; s.e = e; s.A = 256; s.nn = 255;
    int off[NT_N], gb[NT_GRPS+1];
    return Layout(s, off, gb);
  }
  // lanes per work-group (a work-item's row for each of them: a weight is
  // loaded once for all).  Fewer loads go through the caches with more; a
  // GPU needs enough work-groups for its compute units: 1 lane a work-group
  // for one segment, up to 4 once there are two work-groups a compute unit
  // (an RTX 3090 takes 4 from 11 segments of 64 lanes a step on).  A CPU: 4.
  // GSTT2_CL_LB=N sets it
  // net_fwdbwd4 (4 work-items a row): the fewest lanes a work-group that
  // keep the work-groups within about 3 a compute unit, all on chip at once
  static int DefaultLB(const OclDev& D, int h, int slots, int nlp, bool split = false) {
    (void)h;
    int lb = 4;
    if( split ) for( lb = 1; lb<8 && slots*nlp/lb>3*int(D.cu); lb *= 2 ) {}
    else if( D.type&CL_DEVICE_TYPE_GPU ) for( lb = 4; lb>1 && slots*nlp/lb<2*int(D.cu); lb /= 2 ) {}
    if( const char* e = getenv("GSTT2_CL_LB") ) lb = std::max(1, std::min(8, atoi(e)));
    while( nlp%lb ) lb /= 2;
    return lb;
  }
  // the slots a launch can take: SP's size within the device's argument
  // bytes, after fwdbwd's 27 others
  static int MaxSlots(const OclDev& D) {
    const size_t per = 10*sizeof(int);
    return int(std::max<size_t>(1, std::min<size_t>(MAXS, D.maxparam>27*8+64 ? (D.maxparam-27*8-64)/per : 1)));
  }
  // the program's options: the shapes
  static std::string Options(const OclDev& D, int h, int e, int T, int LB, int NLP, int MS, int NPS) {
    return "-cl-std=CL1.2 -DH="+std::to_string(h)+" -DE="+std::to_string(e)+" -DT="+std::to_string(T)+
           " -DLB="+std::to_string(LB)+" -DNLP="+std::to_string(NLP)+" -DMS="+std::to_string(MS)+" -DNPS="+std::to_string(NPS)+
           " -DQLIM="+std::to_string(int(NET_QLIM))+" -DBV="+((D.type&CL_DEVICE_TYPE_GPU) || getenv("GSTT2_CL_BV") ? "4" : "1")+
           " -DUNR="+std::to_string(getenv("GSTT2_CL_UNR") ? atoi(getenv("GSTT2_CL_UNR")) : LB>1 ? 4 : 0);
  }
  // the device bytes of a batch
  static double Bytes(const std::vector<NetTrainer*>& t) {
    if( t.empty() ) return 0;
    const NetTrainer& a = *t[0];
    const double h = a.o.h, e = a.o.e, Tw = a.o.T, L = a.nb*16, nps = MaxWeights(a.o.h, a.o.e);
    double b = 0;
    for( const NetTrainer* x : t ) b += x->n*17.0+double(x->ns)*L*(h+1)*4;
    return b+t.size()*(nps*9*4+Tw*L*(h*8+e+1)*4+L*(257*e+255*e+255+4*h+1)*4);
  }

  bool Setup() {
    S = int(Ts.size());
    const NetTrainer& T0 = *Ts[0];
    const int h = T0.o.h, e = T0.o.e;
    if( e>h ) { say("gstt2: opencl: the trainer's kernels need e <= h\n"); return false; }
    if( size_t(h)>D.maxwg ) { say("gstt2: opencl: work-groups of %d needed, the device runs %zu\n", h, D.maxwg); return false; }
    MS = MaxSlots(D);
    if( S>MS ) { say("gstt2: opencl: %d segments at once, the device takes %d\n", S, MS); return false; }
    NLP = T0.nb*16;
    NPS = MaxWeights(h, e);
    // NVIDIA's GPUs: net_fwdbwd4 (GSTT2_CL_SPLIT=0: net_fwdbwd); the
    // activations' stores evict-first only by GSTT2_CL_STCS=1
    const bool nv = (D.type&CL_DEVICE_TYPE_GPU) && OclDevStr(D.dev, CL_DEVICE_EXTENSIONS).find("cl_nv_")!=std::string::npos;
    const bool stcs = nv && getenv("GSTT2_CL_STCS") && atoi(getenv("GSTT2_CL_STCS"))>0;
    const int sx = getenv("GSTT2_CL_SPLIT") ? atoi(getenv("GSTT2_CL_SPLIT")) : 1;  // 2: also elsewhere (a test)
    split = (nv ? sx>0 : sx>1) && h%32==0 && e%32==0 && size_t(4*h)<=D.maxwg;
    cl_program pr = 0;
    for( ;; ) {
      LB = DefaultLB(D, h, S, NLP, split);
      std::string xo = (nv && (stcs || FbProf() || split) ? " -DASM=asm" : "")+std::string(stcs ? " -DSTCS" : "")+(FbProf() ? " -DFBPROF" : "")+(split ? " -DSPLIT4" : "");
      pr = D.Program(kNetClSrc, Options(D, h, e, T0.o.T, LB, NLP, MS, NPS)+xo, split, std::string("net")+(split ? "-4" : "")+(stcs ? "-cs" : "")+(FbProf() ? "-fbprof" : ""));
      if( pr || !split ) break;
      say("gstt2: opencl: the trainer's kernels with 4 work-items a row did not build: those with one\n");
      split = false;
    }
    if( T0.o.verbose ) say("opencl: %d segment(s) trained at once, %d lane(s) a work-group%s\n", S, LB, split ? ", 4 work-items a row" : "");
    if( !pr ) return false;
    kq = D.Kernel(pr, "net_quant", 0); kst = D.Kernel(pr, "net_stats", 256); kfb = D.Kernel(pr, split ? "net_fwdbwd4" : "net_fwdbwd", size_t(split ? 4*h : h));
    kwg = D.Kernel(pr, "net_wgrad", 0); kgm = D.Kernel(pr, "net_wgemm", 256); kup = D.Kernel(pr, "net_update", 0); kstep = D.Kernel(pr, "net_step", 256);
    kev = D.Kernel(pr, "net_eval", size_t(h));
    if( !D.ok ) return false;
    const size_t F = sizeof(float), nps = size_t(NPS), Sz = size_t(S);
    sl.assign(S, Slot());
    size_t nd = 0, ns = 0, nh = 0;
    std::vector<uint> lay(Sz*LS, 0);
    for( int k = 0; k<S; k++ ) {
      NetTrainer& T = *Ts[k];
      Slot& s = sl[k];
      int gb[NT_GRPS+1];
      s.np = Layout(T.sh, s.off, gb);
      // the kernels' layout (lay_of) is this one
      const int A = T.sh.A, NN = T.sh.nn;
      int ko[NT_N], p = 0;
      for( int t : {NT_E, NT_ZX, NT_ZH, NT_ZB, NT_RX, NT_RH, NT_RB, NT_CX, NT_CH, NT_CB, NT_O, NT_V, NT_VB, NT_G, NT_GB} ) {
        ko[t] = p;
        p += t==NT_E ? (A+1)*e : t==NT_ZX || t==NT_RX || t==NT_CX || t==NT_O ? h*e : t==NT_ZH || t==NT_RH || t==NT_CH ? h*h :
             t==NT_V ? NN*e : t==NT_VB ? NN : t==NT_GB ? 1 : h;
      }
      if( T.o.h!=h || T.o.e!=e || T.nb*16!=NLP || T.o.T!=T0.o.T || p!=s.np || p>NPS || memcmp(ko, s.off, sizeof(ko)) )
        die("internal: a batch of trainers of different shapes");
      s.nla = T.ns*NLP;
      s.hbase = nh;
      s.steps = T.nw*T.ns;
      s.tot = long(T.o.epochs)*s.steps;
      uint* L = &lay[size_t(k)*LS];
      L[0] = uint(A); L[1] = uint(NN); L[2] = T.n; L[3] = T.cs; L[4] = uint(T.nl);
      L[5] = uint(nd); L[6] = uint(ns); L[7] = uint(nh);
      nd += T.n; ns += size_t(T.n)*8; nh += size_t(s.nla);
    }
    if( ns>0xFFFFFFFFu ) { say("gstt2: opencl: too many bytes for one batch\n"); return false; }
    W = Zeros(Sz*nps*F);
    std::vector<float> flat;
    for( int k = 0; k<S; k++ ) {
      flat.assign(sl[k].np, 0.f);
      for( int t = 0; t<NT_N; t++ ) memcpy(&flat[sl[k].off[t]], Ts[k]->P[t].w.data(), Ts[k]->P[t].w.size()*F);
      D.Write(W, flat.data(), flat.size()*F, size_t(k)*nps*F);
    }
    Q = Zeros(Sz*nps*F); QF = Zeros(Sz*nps*F); QB = Zeros(Sz*nps*F); M = Zeros(Sz*nps*F); V = Zeros(Sz*nps*F);
    AVG = Zeros(Sz*nps*F); G = Zeros(Sz*nps*F); GSE = Zeros(Sz*nps*F);
    LSX = Zeros(Sz*NT_GRPS*3*F); STAT = Zeros(Sz*NT_GRPS*2*F);
    LAY = Buf(lay.size()*sizeof(uint)); D.Write(LAY, lay.data(), lay.size()*sizeof(uint));
    Dd = Buf(nd); ST = Buf(ns*sizeof(short)); IDX = Buf(Sz*256); TID = Buf(Sz*256*sizeof(short));
    for( int k = 0; k<S && D.ok; k++ ) {
      NetTrainer& T = *Ts[k];
      D.Write(Dd, T.d, T.n, lay[size_t(k)*LS+5]);
      T.St(true);
      D.Write(ST, T.st, size_t(T.n)*8*sizeof(short), size_t(lay[size_t(k)*LS+6])*sizeof(short));
      T.St(false);
      D.Write(IDX, T.tree.sym, 256, size_t(k)*256);
      D.Write(TID, T.tree.id, 256*sizeof(short), size_t(k)*256*sizeof(short));
    }
    const size_t L = size_t(NLP), Tw = size_t(T0.o.T), hh = size_t(h), ee = size_t(e);
    HS = Zeros(nh*hh*F); LOSS = Zeros(nh*F);
    SYM = Zeros(Sz*Tw*L*sizeof(int)); AH = Zeros(Sz*(Tw+1)*L*hh*F);
    for( cl_mem* m : {&AZ, &AR, &AC, &ARH, &ADZ, &ADR, &ADC} ) *m = Zeros(Sz*Tw*L*hh*F);
    AMK = Zeros(Sz*Tw*L*hh);
    ADY = Zeros(Sz*Tw*L*ee*F); BP = Zeros(Sz*L*4*hh*F); GBP = Zeros(Sz*L*F);
    EP = Zeros(Sz*L*257*ee*F); VP = Zeros(Sz*L*255*ee*F); VBP = Zeros(Sz*L*255*F);
    return D.ok;
  }

  // slot k's latent weights (and the average, the steps) back into its trainer
  bool Pull(int k, bool avg) {
    const size_t F = sizeof(float), at = size_t(k)*NPS*F;
    NetTrainer& T = *Ts[k];
    const Slot& s = sl[k];
    std::vector<float> flat(s.np);
    if( !D.Read(W, flat.data(), s.np*F, at) ) return false;
    for( int t = 0; t<NT_N; t++ ) memcpy(T.P[t].w.data(), &flat[s.off[t]], T.P[t].w.size()*F);
    if( avg ) {
      if( !D.Read(AVG, flat.data(), s.np*F, at) ) return false;
      for( int t = 0; t<NT_N; t++ ) T.P[t].avg.assign(flat.begin()+s.off[t], flat.begin()+s.off[t]+T.P[t].w.size());
    }
    float lsx[NT_GRPS*3];
    if( !D.Read(LSX, lsx, sizeof(lsx), size_t(k)*sizeof(lsx)) ) return false;
    for( int g = 0; g<NT_GRPS; g++ ) for( int m = 0; kStepGrp[g][m]>=0; m++ ) T.P[kStepGrp[g][m]].ls = lsx[g*3];
    return true;
  }
  bool PushSteps(int k) {
    float lsx[NT_GRPS*3] = {};
    for( int g = 0; g<NT_GRPS; g++ ) lsx[g*3] = Ts[k]->P[kStepGrp[g][0]].ls;
    return D.Write(LSX, lsx, sizeof(lsx), size_t(k)*sizeof(lsx));
  }

  // slot k's data cost in bytes at the weights in buffer src (W or AVG), on
  // its grids (the quantizer is on): Q from it, then every window over all
  // the slot's lanes; -1: the device failed
  double Eval(int k, cl_mem src) {
    NetTrainer& T = *Ts[k];
    const Slot& s = sl[k];
    SP sp;
    memset(&sp, 0, sizeof(sp));
    sp.on[k] = 1; sp.qon[k] = 1; sp.alpha[k] = T.alpha;
    const size_t h = size_t(T.o.h), Sz = size_t(S);
    {
      const std::vector<byte> spk = PackSP(sp);
      const OclDev::Arg PA(spk.data(), spk.size());
      D.Run3(kq, "quant", size_t(NPS), Sz, 1, 0, 1, 1, {src, Q, QF, QB, LSX, LAY, PA});
    }
    for( int w = 0; w<T.nw && D.ok; w++ ) {
      sp.w[k] = uint(w);
      const std::vector<byte> spk = PackSP(sp);
      const OclDev::Arg PA(spk.data(), spk.size());
      D.Run3(kev, "eval", h, size_t(s.nla/LB), Sz, h, 1, 1, {Q, QF, Dd, ST, IDX, TID, HS, LOSS, LAY, PA});
    }
    std::vector<float> loss(s.nla);
    if( !D.Read(LOSS, loss.data(), loss.size()*sizeof(float), s.hbase*sizeof(float)) ) return -1;
    double sum = 0;
    for( float x : loss ) sum += x;
    return sum/8;
  }

  // trains every slot to its end (or its early stop); false: the device failed
  bool Train(double t0) {
    const NetOpt& o0 = Ts[0]->o;
    const size_t np = size_t(NPS), h = size_t(o0.h), Sz = size_t(S);
    const size_t nA = (h+63)/64, nBE = (size_t(o0.e)+31)/32, nBH = (h+31)/32;
    const size_t ntiles = 4*nA*nBE+3*nA*nBH;                    // net_wgemm's: ZX RX CX and O, ZH RH CH
    qword units = 0;                                            // slot-steps done
    std::vector<float> loss;
    for( long bs = 0; D.ok; bs++ ) {
      SP sp;
      memset(&sp, 0, sizeof(sp));
      int on = 0, qn = 0;
      for( int k = 0; k<S; k++ ) {
        Slot& s = sl[k];
        if( s.done ) continue;
        NetTrainer& T = *Ts[k];
        const NetOpt& o = T.o;
        const double fr = double(s.it)/s.tot;
        if( !T.qon && fr>=o.qf ) {
          if( !Pull(k, false) ) return false;
          T.StartQuant();
          if( !PushSteps(k) ) return false;
        }
        T.Schedule(fr);
        sp.on[k] = 1; on++;
        sp.w[k] = uint(s.q/T.ns); sp.lo[k] = uint(s.q%T.ns*NLP);
        sp.qon[k] = T.qon ? 1 : 0; qn += sp.qon[k];
        sp.alpha[k] = T.alpha;
        sp.lr[k] = o.lr*T.LrScale(s.it, fr);
        sp.bc1[k] = 1-powf(0.9f, float(s.it+1)); sp.bc2[k] = 1-powf(0.999f, float(s.it+1));
        sp.rate[k] = T.qon ? T.lamt*0.693147f/s.steps : 0.f;
        sp.ema[k] = o.ema>0 && fr>0.8 ? (s.ema_started++ ? 2 : 1) : 0;
      }
      if( !on ) break;
      const std::vector<byte> spk = PackSP(sp);                  // MS slots of each, as the kernels' SP
      const OclDev::Arg PA(spk.data(), spk.size());
      D.Run3(kq, "quant", np, Sz, 1, 0, 1, 1, {W, Q, QF, QB, LSX, LAY, PA});
      if( qn ) D.Run3(kst, "stats", NT_GRPS*256, Sz, 1, 256, 1, 1, {Q, LSX, STAT, LAY, PA});
      if( FbProf() ) {
        if( !PRF ) PRF = Zeros(14*8);
        D.Args(kfb, "fwdbwd", 27, {PRF});
      }
      D.Run3(kfb, "fwdbwd", split ? 4*h : h, size_t(NLP/LB), Sz, split ? 4*h : h, 1, 1,
             {Q, QF, QB, Dd, ST, IDX, TID, HS, SYM, AH, AZ, AR, AC, ARH, AMK, ADY, ADZ, ADR, ADC,
              EP, VP, VBP, BP, GBP, LOSS, LAY, PA});
      D.Run3(kwg, "wgrad", np, Sz, 1, 0, 1, 1, {EP, VP, VBP, BP, GBP, G, LAY, PA});
      D.Run3(kgm, "wgemm", ntiles*16, 16, Sz, 16, 16, 1, {Q, SYM, AH, ARH, ADY, ADZ, ADR, ADC, G, LAY, PA});
      const float ema = o0.ema, wd = o0.wd;
      units += qword(on);
      D.Run3(kup, "update", np, Sz, 1, 0, 1, 1, {W, Q, M, V, AVG, G, GSE, LSX, STAT, LAY, PA, ema, wd}, bs%8==7 ? units : 0);
      if( qn ) D.Run3(kstep, "step", NT_GRPS*256, Sz, 1, 256, 1, 1, {GSE, LSX, LAY, PA});
      if( bs%8==7 ) D.Flush();
      if( bs%256==255 ) D.Finish();                             // the queue holds 256 steps at most
      // the slots' epochs: the loss, and the weights for the model's size, in
      // the epochs that need them; the last one's weights
      for( int k = 0; k<S && D.ok; k++ ) {
        Slot& s = sl[k];
        if( s.done ) continue;
        NetTrainer& T = *Ts[k];
        s.it++;
        if( ++s.q<s.steps ) continue;
        s.q = 0;
        const int E = s.E++;
        if( T.Prints(E) || T.Checks(E) ) {
          loss.resize(s.nla);
          if( !D.Read(LOSS, loss.data(), loss.size()*sizeof(float), s.hbase*sizeof(float)) ) return false;
          double sum = 0;
          for( float x : loss ) sum += x;
          if( T.qon ) { if( !Pull(k, false) ) return false; T.Quantize(); }
          if( T.EpochEnd(E, sum/8, t0) ) { T.wins = s.it; s.done = true; continue; }
        }
        if( s.E==T.o.epochs ) {
          T.wins = s.it;
          if( !Pull(k, s.ema_started>0) ) return false;
          if( !s.ema_started ) for( auto& t : T.P ) t.avg.clear();
          // the evaluation of Finish, here (the host takes a pass a weight set)
          if( T.qon && !T.gave_up ) {
            T.dev_eval[0] = Eval(k, W);
            if( s.ema_started ) T.dev_eval[1] = Eval(k, AVG);
            if( !D.ok ) return false;
          }
          s.done = true;
        }
      }
    }
    if( !D.ok ) return false;
    g_prog.DevEnd(D.slot, units);
    return true;
  }
  // SP as the kernels have it: MS slots of each array
  size_t KernelSP() const { return size_t(MS)*10*4; }
  std::vector<byte> PackSP(const SP& sp) const {
    std::vector<byte> b(KernelSP());
    byte* p = b.data();
    const size_t m = size_t(MS)*4;
    for( const void* a : {(const void*)sp.w, (const void*)sp.lo, (const void*)sp.on, (const void*)sp.qon, (const void*)sp.ema,
                          (const void*)sp.alpha, (const void*)sp.lr, (const void*)sp.bc1, (const void*)sp.bc2, (const void*)sp.rate} ) {
      memcpy(p, a, m); p += m;
    }
    return b;
  }
};

// trains a batch on the device; false: the host has to (the trainers as they
// were).  A device that fails part-way is opened again, and the batch trains
// from the start
static bool NetClTrainBatch(const std::vector<NetTrainer*>& Ts) {
  if( Ts.empty() || !ClReopen(DEV_TRAIN) ) return false;
  OclDev* d = g_ocl;
  // the device keeps its own copy: a failure part-way leaves the trainers'
  // weights as they were, and the host trains from the start
  std::vector<std::vector<std::vector<float>>> w0(Ts.size(), std::vector<std::vector<float>>(NT_N));
  for( size_t j = 0; j<Ts.size(); j++ ) for( int k = 0; k<NT_N; k++ ) w0[j][k] = Ts[j]->P[k].w;
  auto reset = [&]() {
    for( size_t j = 0; j<Ts.size(); j++ ) {
      for( int k = 0; k<NT_N; k++ ) { Ts[j]->P[k].w = w0[j][k]; Ts[j]->P[k].avg.clear(); }
      Ts[j]->qon = false; Ts[j]->gave_up = false; Ts[j]->dev_eval[0] = Ts[j]->dev_eval[1] = -1;
    }
  };
  const double t0 = wall();
  bool ok = false;
  for( bool again = false; ClReopen(DEV_TRAIN); again = true ) {
    if( again ) {
      reset();
      say("gstt2: opencl: the training starts again\n");
      g_prog.Restart();
    }
    NetClBatch C(Ts, *d);
    ok = C.Setup() && C.Train(t0);
    if( ok || d->ok ) break;
    g_fails[DEV_TRAIN]++;
  }
  if( !ok ) {
    say("gstt2: opencl: training on the host instead\n");
    reset();
  }
  for( NetTrainer* T : Ts ) T->on_device = ok;
  return ok;
}
// the segments the device trains at once: enough steps of `lanes` lanes to
// fill it (a GPU's compute units 16 work-groups of 4 lanes each), as many as
// one launch's arguments take; want: -j's.  Without a device, -j's (the host
// trains them one after another) or 0
// the device trains the networks (or tries to)
static bool NetClOn() { return g_ocl && g_ocl->ok; }
static int NetClSlots(int h, int lanes, int want) {
  (void)h;
  OclDev* D = g_ocl && g_ocl->ok ? g_ocl : 0;
  if( !D ) return want;
  const int fill = want ? want : (D->type&CL_DEVICE_TYPE_GPU) ? int(D->cu)*16*4/std::max(16, lanes) : 1;
  return std::max(1, std::min(fill, NetClBatch::MaxSlots(*D)));
}
// a batch that fits the device's memory (or no device: any)
static bool NetClFits(const std::vector<NetTrainer*>& Ts) {
  OclDev* D = g_ocl && g_ocl->ok ? g_ocl : 0;
  if( !D || Ts.size()<2 ) return true;
  double n = 0;
  for( const NetTrainer* T : Ts ) n += T->n;
  return n*16<=double(D->maxbuf) && NetClBatch::Bytes(Ts)<=0.6*double(D->gmem);
}

// gstt2 l -v: the trainer's kernels built on a device for the default
// network, and what each gets of the device
static void NetClListKernels(OclDev* D, FILE* f) {
  const int h = 64, e = 32, ms = NetClBatch::MaxSlots(*D);
  const int fill = (D->type&CL_DEVICE_TYPE_GPU) ? std::max(1, std::min(int(D->cu)*16*4/64, ms)) : 1;
  const int lb1 = NetClBatch::DefaultLB(*D, h, 1, 64), lb = NetClBatch::DefaultLB(*D, h, fill, 64);
  cl_program pr = D->Program(kNetClSrc, NetClBatch::Options(*D, h, e, 32, lb, 64, ms, NetClBatch::MaxWeights(h, e)), false, "net");
  if( !pr ) { fprintf(f, "        trainer kernels    do not build here\n"); return; }
  fprintf(f, "        trainer (h%d e%d, 64 lanes a step; segments at once: %d by default, up to %d; lanes a work-group:"
          " %d for one segment, %d for %d):\n", h, e, fill, ms, lb1, lb, fill);
  static const char* names[] = {"net_quant", "net_stats", "net_fwdbwd", "net_eval", "net_wgrad", "net_wgemm", "net_update", "net_step"};
  for( const char* nm : names ) {
    cl_int er = CL_SUCCESS;
    cl_kernel k = p_clCreateKernel(pr, nm, &er);
    if( er!=CL_SUCCESS ) { fprintf(f, "          %-11s %s\n", nm, OclErr(er)); continue; }
    size_t wg = 0, mul = 0;
    cl_ulong lm = 0, pm = 0;
    p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof(wg), &wg, 0);
    p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_PREFERRED_WORK_GROUP_SIZE_MULTIPLE, sizeof(mul), &mul, 0);
    p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_LOCAL_MEM_SIZE, sizeof(lm), &lm, 0);
    p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_PRIVATE_MEM_SIZE, sizeof(pm), &pm, 0);
    fprintf(f, "          %-11s work-groups up to %zu (multiple %zu), local %llu B, private %llu B\n", nm, wg, mul,
            (unsigned long long)lm, (unsigned long long)pm);
    p_clReleaseKernel(k);
  }
}

#else

static bool NetClTrainBatch(const std::vector<NetTrainer*>&) { return false; }
static bool NetClOn() { return false; }
static int NetClSlots(int, int, int want) { return want; }
static bool NetClFits(const std::vector<NetTrainer*>&) { return true; }
static void NetClListKernels(OclDev*, FILE*) {}

#endif
