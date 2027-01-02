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
//            the gradients of all but the matrices to per-lane partial sums;
//            on NVIDIA's tensor cores net_fbmma (bf16 mma, the same work)
//   wgrad    the partial sums added up, one work-item per weight, and the
//            matrices' gradients, a tiled product over the window's steps
//            and lanes (wgemm; with fbmma on the tensor cores too); all in
//            a fixed order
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
// slot sl's entry of an array of sp.  An argument structure that is indexed by
// a variable is copied to private memory, and AMD's compiler (AMD-APP 1214.3)
// leaves it out of the size it declares: the waves' copies overlap.
// With constant indices alone, and no private array beside it, there is no copy
// (nor with Intel's on a CPU, where one for each work-item made the update
// four times slower)
#ifdef __NV_CL_C_VERSION
#define SPI(f) sp.f[sl]
#define SPF(f) sp.f[sl]
#else
inline uint sp_i(const uint* a, int sl) { uint r = 0; ALL(j, MS) r = select(r, a[j], (uint)(j==sl)); return r; }
inline float sp_f(const float* a, int sl) { float r = 0; ALL(j, MS) r = select(r, a[j], (int)(j==sl)); return r; }
#define SPI(f) sp_i((const uint*)sp.f, sl)
#define SPF(f) sp_f(sp.f, sl)
#endif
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

#ifdef MMA
// net_fbmma's weights (QM): the matrices in tiles of 16 rows x 16 inputs,
// each as a warp's A fragments of mma.m16n8k16 (32 threads x 8 bf16, the
// 8 of a thread together), forward and transposed; TE, TH: tiles of E, H
#define TE (E/16)
#define TH (H/16)
#define F_ZX 0
#define F_ZH (F_ZX+TH*TE)
#define F_RX (F_ZH+TH*TH)
#define F_RH (F_RX+TH*TE)
#define F_CX (F_RH+TH*TH)
#define F_CH (F_CX+TH*TE)
#define F_O (F_CH+TH*TH)
#define B_O (F_O+TE*TH)
#define B_CH (B_O+TH*TE)
#define B_ZH (B_CH+TH*TH)
#define B_RH (B_ZH+TH*TH)
#define B_ZX (B_RH+TH*TH)
#define B_RX (B_ZX+TE*TH)
#define B_CX (B_RX+TE*TH)
#define QMT (B_CX+TE*TH)                // a slot's tiles
// float -> bf16, to nearest even
inline ushort bf16(float f) { const uint u = as_uint(f); return (ushort)((u+0x7fffu+((u>>16)&1u))>>16); }
// the place of row rr, input k of a tile in its fragments.  The rows go to
// the fragments' rows 0 2 4 .. 14 1 3 .. 15, so that thread (g, q)'s sums are
// of rows 2g and 2g+1: the next product's input, one word of two bf16
inline int frag_at(int rr, int k) { return ((rr>>1)*4+((k&7)>>1))*8+(k>>3)*4+(rr&1)*2+(k&1); }
#endif

// latent -> quantized weights.  A matrix's copies for the products: QF by
// blocks of BV columns, then rows, for work-item r's row r of the forward
// one; QB by blocks of BV rows, then columns, for the backward one; with
// MMA also QM, the integers on the grid (the weights before it)
__kernel void net_quant(__global const float* W, __global float* Q, __global float* QF, __global float* QB,
                        __global const float* LSX, __global const uint* LAY, SP sp
#ifdef MMA
                        , __global ushort* QM
#endif
                        ) {
  const int i = get_global_id(0), sl = get_global_id(1);
  if( !SPI(on) ) return;
  const Lay L = lay_of(LAY, sl);
  if( i>=L.NP ) return;
  const size_t b = (size_t)sl*NPS;
  W += b; Q += b; QF += b; QB += b; LSX += sl*NG*3;
  const float w = W[i];
  float q = w, k = w;
  if( SPI(qon) ) {
    const float s = exp2(LSX[grp_of(&L, i)*3]);
    k = clamp(rint(w/s), -(float)QLIM, (float)QLIM);
    q = k*s;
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
  if( o<0 ) return;
  const int r = (i-o)/C, c = i-o-r*C;
  QF[o+(c/BV*R+r)*BV+c%BV] = q; QB[o+(r/BV*C+c)*BV+r%BV] = q;
#ifdef MMA
  const int f = o==L.ZX ? F_ZX : o==L.ZH ? F_ZH : o==L.RX ? F_RX : o==L.RH ? F_RH : o==L.CX ? F_CX : o==L.CH ? F_CH : F_O;
  const int t = o==L.ZX ? B_ZX : o==L.ZH ? B_ZH : o==L.RX ? B_RX : o==L.RH ? B_RH : o==L.CX ? B_CX : o==L.CH ? B_CH : B_O;
  const ushort v = bf16(k);
  QM += (size_t)sl*QMT*256;
  QM[(f+r/16*(C/16)+c/16)*256+frag_at(r%16, c%16)] = v;
  QM[(t+c/16*(R/16)+r/16)*256+frag_at(c%16, r%16)] = v;
#endif
}

// per step group: the slope of the code length in |w|/step, near zero and
// beyond (zero flag + geometric magnitudes, as the host's ModelBits)
__kernel void net_stats(__global const float* Q, __global const float* LSX, __global float* STAT,
                        __global const uint* LAY, SP sp) {
  __local float ra[256], rz[256];
  const int g = get_group_id(0), sl = get_group_id(1), lid = get_local_id(0), ls = get_local_size(0);
  if( !SPI(on) || !SPI(qon) ) return;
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

#ifndef MR                              // (a CPU has net_cpu.inc's instead)
// forward and backward through a slot's window w of its lanes from lo.
// Work-item r: row r of every product for the work-group's LB lanes, each
// weight loaded once for all of them (a lane's sums run in the same order
// for any LB).  Activations go to global memory for wgemm; each lane's other
// gradients are summed in its own partial buffers (work-item r owns column
// r: no two work-items add to the same word).  The loss of a lane's first
// window replaces the last epoch's
#define LANES(l) _Pragma("unroll") for( int l = 0; l<LB; l++ )
// fwdbwd: LP groups of lanes a work-group (GSTT2_CL_LP), work-item lid =
// r*LP+q the row r of lanes q, q+LP, q+2*LP ... (LN(l) of its l-th): its
// arithmetic for each that of LP 1, a warp's load of a weight for LP groups.
// The lanes' rows in local memory padded apart (banks) for LP>1
#ifndef LP
#define LP 1
#endif
#define LBT (LB/LP)
#define LN(l) (q+LP*(l))
#define PADL (LP>1 ? 4 : 0)
#define LANET(l) _Pragma("unroll") for( int l = 0; l<LBT; l++ )
// MSK: a lane's words of bits of the rows of EP (257) and VP (from MV)
#define MW 17
#define MV 9
// the activations, written once a window and read by the backward pass and
// wgemm: on NVIDIA stored evict-first (st.global.cs), so that the weights,
// read at every step, stay in L2 (GSTT2_CL_STCS=1; no faster on a V100)
#if defined(ASM) && defined(STCS)
#define STS(p, v) ASM volatile("st.global.cs.f32 [%0], %1;" :: "l"(p), "f"(v) : "memory")
#define STS2(p, a, b) ASM volatile("st.global.cs.v2.u32 [%0], {%1, %2};" :: "l"(p), "r"(a), "r"(b) : "memory")
#else
#define STS(p, v) (*(p) = (v))
#define STS2(p, a, b) (*(__global uint2*)(p) = (uint2)((a), (b)))
#endif
#ifdef FBPROF
// GSTT2_CL_FBPROF=1 (NVIDIA): the clock as work-item 0 sees it, by phase of
// a step (a phase ends at a barrier), added up over the work-groups
#pragma OPENCL EXTENSION cl_khr_int64_base_atomics : enable
#define FBN 14
#define FBT(k) { uint c_; ASM volatile("mov.u32 %0, %%clock;" : "=r"(c_)); if( lid==0 ) pf[k] += c_-pc_; pc_ = c_; }
#else
#define FBT(k)
#endif
__kernel __attribute__((reqd_work_group_size(H*LP, 1, 1)))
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
  const int lid = get_local_id(0), r = lid/LP, q = lid%LP, g0 = get_group_id(1)*LB, sl = get_group_id(2);
  if( !SPI(on) ) return;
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
  const uint w = SPI(w), lo = SPI(lo);
  const float alpha = SPF(alpha);
  __local float xs[LB][E+PADL], hs[LB][H+PADL], rhs[LB][H+PADL], ys[LB][E+PADL], dys[LB][E+PADL];
  __local float dzs[LB][H+PADL], drs[LB][H+PADL], dcs[LB][H+PADL];
  __local float erb[LB][8], sbb[LB][8], lbb[LB][8], gl[LB], dgb[LB][T];
  __local int ndb[LB][8], symb[LB][T];
  const uint t0 = w*T;
  const int TT = (int)min((uint)T, cs-t0);
  // the lanes' bytes, none for a padding lane (no overflow for any n);
  // AH: the states before each step and after the last; HS: the last
  // window's end starts this one
  uint i0[LBT], len[LBT];
  float h[LBT], lossacc[LBT], my[LBT], mg[LBT];
  int s[LBT], sy[LBT];
  LANET(l) {
    const uint lane = lo+g0+LN(l);
    i0[l] = lane<nl ? lane*cs : 0; len[l] = lane<nl ? min(cs, n-i0[l]) : 0;
    h[l] = w==0 ? 0.0f : HS[lane*H+r];
    hs[LN(l)][r] = h[l];
    STS(AH+ACT(0, g0+LN(l))*H+r, h[l]);
    lossacc[l] = 0; my[l] = 0; mg[l] = 0;
    s[l] = t0==0 || t0>len[l] ? A : IDX[D[i0[l]+t0-1]];
  }
  const float zb = Q[L.ZB+r], rb = Q[L.RB+r], cb = Q[L.CB+r], gw = Q[L.G+r];
  FBT(0)
  for( int t = 0; t<TT; t++ ) {
    LANET(l) {
      const bool valid = t0+t<len[l];
      sy[l] = valid ? D[i0[l]+t0+t] : -1;
      if( !valid ) s[l] = A;
      if( r<E ) xs[LN(l)][r] = Q[s[l]*E+r];
      if( r==0 ) { symb[LN(l)][t] = s[l]; SYM[ACT(t, g0+LN(l))] = s[l]; }
      s[l] = IDX[valid ? sy[l] : 0];    // the next step's
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(1)
    const int a = ACT(t, g0)*H+r;       // lane l's: a+LN(l)*H
    fv u[LBT], v[LBT];
    LANET(l) { u[l] = 0; v[l] = 0; }
    EACH(j, E/BV) { const fv qz = VL(j*H+r, QF+L.ZX), qr = VL(j*H+r, QF+L.RX); LANET(l) { const fv x = VL(j, xs[LN(l)]); u[l] += qz*x; v[l] += qr*x; } }
    EACH(j, H/BV) { const fv qz = VL(j*H+r, QF+L.ZH), qr = VL(j*H+r, QF+L.RH); LANET(l) { const fv x = VL(j, hs[LN(l)]); u[l] += qz*x; v[l] += qr*x; } }
    float z[LBT], rr[LBT];
    int mk[LBT];
    LANET(l) {
      const float az = zb+VSUM(u[l]), ar = rb+VSUM(v[l]);
      mk[l] = (az>-8.0f && az<8.0f ? 1 : 0)|(ar>-8.0f && ar<8.0f ? 2 : 0);
      z[l] = sigm(clamp(az, -8.0f, 8.0f)); rr[l] = sigm(clamp(ar, -8.0f, 8.0f));
      rhs[LN(l)][r] = rr[l]*h[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(2)
    LANET(l) u[l] = 0;
    EACH(j, E/BV) { const fv qc = VL(j*H+r, QF+L.CX); LANET(l) u[l] += qc*VL(j, xs[LN(l)]); }
    EACH(j, H/BV) { const fv qc = VL(j*H+r, QF+L.CH); LANET(l) u[l] += qc*VL(j, rhs[LN(l)]); }
    LANET(l) {
      const float ac = cb+VSUM(u[l]);
      mk[l] |= ac>-8.0f && ac<8.0f ? 4 : 0;
      const float c = 2.0f*sigm(2.0f*clamp(ac, -8.0f, 8.0f))-1.0f;
      h[l] = (1.0f-z[l])*h[l]+z[l]*c;
      const int al = a+LN(l)*H;
      STS(AH+al+NLP*H, h[l]); STS(AZ+al, z[l]); STS(AR+al, rr[l]); STS(AC+al, c); STS(ARH+al, rhs[LN(l)][r]); AMK[al] = (uchar)mk[l];
      hs[LN(l)][r] = h[l];                  // nobody reads hs after the last barrier but its owner
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(3)
    if( r<E ) {
      LANET(l) u[l] = 0;
      EACH(j, H/BV) { const fv qo = VL(j*E+r, QF+L.O); LANET(l) u[l] += qo*VL(j, hs[LN(l)]); }
      LANET(l) {
        const float y = VSUM(u[l]);
        my[l] = y>-8.0f && y<8.0f ? 1.0f : 0.0f;
        ys[LN(l)][r] = clamp(y, -8.0f, 8.0f);
      }
    }
    if( r==H-1 ) {
      LANET(l) u[l] = 0;
      EACH(j, H/BV) { const fv qg = VL(j, Q+L.G); LANET(l) u[l] += qg*VL(j, hs[LN(l)]); }
      LANET(l) {
        const float ga = Q[L.GB]+VSUM(u[l]);
        mg[l] = ga>-1.0f && ga<4.0f ? 1.0f : ga>=4.0f ? 2.0f : -2.0f;      // as the host's (train.inc)
        gl[LN(l)] = clamp(ga, -1.0f, 4.0f);
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(4)
    if( r<8 ) { LANET(l) {
      int nd = -1;
      float er = 0, sb = 0, lb = 0;
      if( sy[l]>=0 ) {
        const int bit = (sy[l]>>(7-r))&1;
        nd = TID[(sy[l]|256)>>(8-r)];
        if( nd>=0 ) {
          fv p4 = 0;
          EACH(j, E/BV) p4 += VL(j, Q+L.V+nd*E)*VL(j, ys[LN(l)]);
          sb = ST[(size_t)(i0[l]+t0+t)*8+r]*(1.0f/256)*alpha;
          const float p = sigm(clamp(sb*(1.0f+gl[LN(l)])+Q[L.VB+nd]+VSUM(p4), -12.0f, 12.0f));
          lb = -log2(bit ? p : 1.0f-p);
          er = p-bit;
        }
      }
      erb[LN(l)][r] = er; sbb[LN(l)][r] = sb; ndb[LN(l)][r] = nd; lbb[LN(l)][r] = lb;
    } }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(5)
    // the partial sums: a lane's old values loaded before any is stored (a
    // byte's nodes differ: no word twice), so its loads are on their way
    // together, not one round trip each
    if( r<E ) { LANET(l) {
      float vq[8], vp[8], dy = 0;
      const int ln = g0+LN(l);
      ALL(b, 8) {
        const int nd = ndb[LN(l)][b];
        vq[b] = nd>=0 ? Q[L.V+nd*E+r] : 0.0f;
        vp[b] = nd>=0 ? VP[(nd*NLP+ln)*E+r] : 0.0f;
      }
      ALL(b, 8) {
        const int nd = ndb[LN(l)][b];
        if( nd>=0 ) {
          dy += erb[LN(l)][b]*vq[b];
          VP[(nd*NLP+ln)*E+r] = vp[b]+erb[LN(l)][b]*ys[LN(l)][r];
        }
      }
      STS(ADY+ACT(t, ln)*E+r, dy*my[l]);
    } }
    if( r==H-1 ) { LANET(l) {
      float vb[8], dg = 0;
      const int ln = g0+LN(l);
      ALL(b, 8) vb[b] = ndb[LN(l)][b]>=0 ? VBP[ln*NN+ndb[LN(l)][b]] : 0.0f;
      ALL(b, 8) {
        dg += erb[LN(l)][b]*sbb[LN(l)][b];
        lossacc[l] += lbb[LN(l)][b];
        if( ndb[LN(l)][b]>=0 ) VBP[ln*NN+ndb[LN(l)][b]] = vb[b]+erb[LN(l)][b];
      }
      dgb[LN(l)][t] = mg[l]==1.0f || mg[l]*dg>0.0f ? dg : 0.0f;
    } }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(6)
  }
  LANET(l) {
    const uint lane = lo+g0+LN(l);
    if( r==H-1 ) LOSS[lane] = (w==0 ? 0.0f : LOSS[lane])+lossacc[l];
    HS[lane*H+r] = h[l];
  }
  // backward; dh: this row's gradient from the later steps.  A step's
  // activations are loaded while the one after it is worked on
  float dh[LBT], sz[LBT], sr[LBT], sc[LBT], sg[LBT], sgb[LBT];
  float z[LBT], c[LBT], hp[LBT], rr[LBT], yd[LBT];
  int mk[LBT];
  int a = ACT(TT-1, g0)*H+r, ay = ACT(TT-1, g0)*E+r;      // lane l's: +LN(l)*H, +LN(l)*E
  LANET(l) {
    dh[l] = 0; sz[l] = 0; sr[l] = 0; sc[l] = 0; sg[l] = 0; sgb[l] = 0;
    z[l] = AZ[a+LN(l)*H]; c[l] = AC[a+LN(l)*H]; hp[l] = AH[a+LN(l)*H]; rr[l] = AR[a+LN(l)*H]; mk[l] = AMK[a+LN(l)*H];
    yd[l] = r<E ? ADY[ay+LN(l)*E] : 0.0f;
  }
  FBT(7)
  for( int t = TT-1; t>=0; t-- ) {
    float z1[LBT], c1[LBT], hp1[LBT], rr1[LBT];
    int mk1[LBT];
    const int a1 = a;
    LANET(l) {
      if( r<E ) dys[LN(l)][r] = yd[l];
      z1[l] = z[l]; c1[l] = c[l]; hp1[l] = hp[l]; rr1[l] = rr[l]; mk1[l] = mk[l];
    }
    if( t>0 ) {
      a -= NLP*H; ay -= NLP*E;
      LANET(l) { z[l] = AZ[a+LN(l)*H]; c[l] = AC[a+LN(l)*H]; hp[l] = AH[a+LN(l)*H]; rr[l] = AR[a+LN(l)*H]; mk[l] = AMK[a+LN(l)*H]; if( r<E ) yd[l] = ADY[ay+LN(l)*E]; }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(8)
    fv u[LBT], v[LBT];
    LANET(l) u[l] = 0;
    EACH(j, E/BV) { const fv qo = VL(j*H+r, QB+L.O); LANET(l) u[l] += qo*VL(j, dys[LN(l)]); }
    float dhn[LBT], dz[LBT], dc[LBT], dr[LBT], drh[LBT];
    LANET(l) {
      const float dg = dgb[LN(l)][t];
      dhn[l] = dh[l]+dg*gw+VSUM(u[l]);
      dz[l] = dhn[l]*(c1[l]-hp1[l])*z1[l]*(1.0f-z1[l])*(float)(mk1[l]&1);
      dc[l] = dhn[l]*z1[l]*(1.0f-c1[l]*c1[l])*(float)((mk1[l]>>2)&1);
      dcs[LN(l)][r] = dc[l];
      dzs[LN(l)][r] = dz[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(9)
    LANET(l) v[l] = 0;
    EACH(j, H/BV) { const fv qc = VL(j*H+r, QB+L.CH); LANET(l) v[l] += qc*VL(j, dcs[LN(l)]); }
    LANET(l) {
      drh[l] = VSUM(v[l]);
      dr[l] = drh[l]*hp1[l]*rr1[l]*(1.0f-rr1[l])*(float)((mk1[l]>>1)&1);
      drs[LN(l)][r] = dr[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(10)
    LANET(l) u[l] = 0;
    EACH(j, H/BV) { const fv qz = VL(j*H+r, QB+L.ZH), qr = VL(j*H+r, QB+L.RH); LANET(l) u[l] += qz*VL(j, dzs[LN(l)])+qr*VL(j, drs[LN(l)]); }
    LANET(l) dh[l] = dhn[l]*(1.0f-z1[l])+drh[l]*rr1[l]+VSUM(u[l]);
    if( r<E ) {
      LANET(l) u[l] = 0;
      EACH(j, H/BV) {
        const fv qz = VL(j*E+r, QB+L.ZX), qr = VL(j*E+r, QB+L.RX), qc = VL(j*E+r, QB+L.CX);
        LANET(l) u[l] += qz*VL(j, dzs[LN(l)])+qr*VL(j, drs[LN(l)])+qc*VL(j, dcs[LN(l)]);
      }
      float ep[LBT];                     // (the lanes' sums differ: loaded together)
      LANET(l) ep[l] = EP[(symb[LN(l)][t]*NLP+g0+LN(l))*E+r];
      LANET(l) EP[(symb[LN(l)][t]*NLP+g0+LN(l))*E+r] = ep[l]+VSUM(u[l]);
    }
    LANET(l) {
      const int al = a1+LN(l)*H;
      STS(ADZ+al, dz[l]); STS(ADR+al, dr[l]); STS(ADC+al, dc[l]);
      const float dg = dgb[LN(l)][t];
      sz[l] += dz[l]; sr[l] += dr[l]; sc[l] += dc[l]; sg[l] += dg*h[l]; sgb[l] += dg;
      h[l] = hp1[l];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(11)
  }
  LANET(l) {
    __global float* b = BP+(g0+LN(l))*4*H+r;
    b[0] = sz[l]; b[H] = sr[l]; b[2*H] = sc[l]; b[3*H] = sg[l];
    if( r==0 ) GBP[g0+LN(l)] = sgb[l];
  }
#ifdef FBPROF
  FBT(12)
  if( lid==0 ) { pf[13] = (ulong)TT; for( int k = 0; k<FBN; k++ ) atom_add(PRF+k, pf[k]); }
#endif
}

#ifdef MMA
// fwdbwd on the tensor cores (GSTT2_CL_MMA; NVIDIA's cc >= 8.0): the same
// window, its products as warps' mma.sync.m16n8k16 of 16 rows x 8 lanes x
// 16 inputs in bf16, summed in float.  A work-group: LB = 8 lanes, H/16
// warps; warp wp has rows 16wp.. of the products of H rows, and of those of
// E rows (O forward, the X matrices backward) a part of the inputs for a
// tile of rows: KS warps a tile, their sums added up by who uses them.
// Thread (g, q) of a warp has the sums of rows R0 = 16wp+2g and R0+1 for
// lanes 2q and 2q+1, c[i] of row R0+(i>>1), lane 2q+(i&1) (see frag_at);
// the elementwise work is its own for these four.  The weights: QM from
// net_quant, a phase's loaded as it starts (MMAREG); once quantizing the integers on
// the grid (bf16 holds those up to 256 exactly), the step applied to the
// sums forward and to the errors backward (they are the inputs of matrices
// of one group).  The inputs in local memory, a lane's bf16 in pairs, a
// word each (rows apart by 4 banks mod 8: a warp's loads of a fragment hit
// 32 banks).  Activations, errors and partial sums as fwdbwd's; 2 barriers a
// step forward (fwdbwd: 6) and 2 backward (4): only the recurrence waits on
// them.  Forward, O and the nodes a step behind it, the partial sums two
// (O reads the h that z,r read); backward, O' a step ahead (its errors are
// the forward's dy), its elementwise work after dh (the same work-item's).
// What waits on no product is out of the steps: the window's symbols and
// the nodes of their bits in local memory at the start, the partial sums a
// step adds to (VP, VBP, EP) loaded a phase or a step before (their last
// writer is the same work-item)
#define KS (TH/TE)                      // warps a tile of E rows (by inputs)
#define SWE (E/2+4)                     // a lane's words in local memory of an input of E, of H
#define SWH (H/2+4)
#define NXP ((LB*E/2+2*H-1)/(2*H))      // a work-item's words of E inputs (lane, word): 1 or 2
#define TW ((T+31)/32)                  // words of a bit for each step
#if LB!=8 || LP!=2 || H%16 || E%16 || TH%TE
#error "net_fbmma: 8 lanes in 2 groups, H and E multiples of 16, H/E whole"
#endif
inline uint bf2(float lo, float hi) { return (uint)bf16(lo)|((uint)bf16(hi)<<16); }
#if MMA==1
// c += a.b: A 4 words (this thread's), B 2 words, the sums 4 floats
#define MMAB(c, a, b0, b1) ASM volatile("mma.sync.aligned.m16n8k16.row.col.f32.bf16.bf16.f32 {%0, %1, %2, %3}, {%4, %5, %6, %7}, {%8, %9}, {%10, %11, %12, %13};" \
  : "=f"((c)[0]), "=f"((c)[1]), "=f"((c)[2]), "=f"((c)[3]) : "r"((a).x), "r"((a).y), "r"((a).z), "r"((a).w), "r"(b0), "r"(b1), \
    "f"((c)[0]), "f"((c)[1]), "f"((c)[2]), "f"((c)[3]))
#define MMA_LOC
#else
// GSTT2_CL_MMA=2: the same through local memory, for any device (a test):
// the warp's fragments as matrices, then its sums, each in the order of
// the inputs (bf16's products are exact in float).  Every work-item of the
// work-group takes the same products, in the same order
#define MMA_LOC __local float ema_[TH][16][17], emb_[TH][16][9];
#define BFV(w, hi) as_float((hi) ? (w)&0xffff0000u : (w)<<16)
#define MMAB(c, a, b0, b1) { \
  barrier(CLK_LOCAL_MEM_FENCE); \
  const uint aw_[4] = {(a).x, (a).y, (a).z, (a).w}; \
  for( int i_ = 0; i_<8; i_++ ) ema_[wp][g+((i_&2) ? 8 : 0)][qq*2+(i_&1)+(i_>=4 ? 8 : 0)] = BFV(aw_[i_>>1], i_&1); \
  emb_[wp][qq*2][g] = BFV(b0, 0); emb_[wp][qq*2+1][g] = BFV(b0, 1); emb_[wp][qq*2+8][g] = BFV(b1, 0); emb_[wp][qq*2+9][g] = BFV(b1, 1); \
  barrier(CLK_LOCAL_MEM_FENCE); \
  for( int i_ = 0; i_<4; i_++ ) { float s_ = 0; for( int k_ = 0; k_<16; k_++ ) s_ += ema_[wp][g+(i_>>1)*8][k_]*emb_[wp][k_][qq*2+(i_&1)]; (c)[i_] += s_; } \
}
#endif
// B: k-tile k of input X (a lane's words), for this thread
#define B0(X, k) (X)[g][(k)*8+qq]
#define B1(X, k) (X)[g][(k)*8+qq+4]
#define MMX(c, a, X, k) { const uint b0_ = B0(X, k), b1_ = B1(X, k); MMAB(c, a, b0_, b1_); }
#define ZERO4(c) float c[4] = {0.0f, 0.0f, 0.0f, 0.0f}
// tile t's fragment of this thread.  MMAREG 0: each phase's weights loaded
// as it starts (a step's: 80 KB a work-group from the caches, fwdbwd's 160);
// 1: the window's in registers, loaded once (GSTT2_CL_MMAREG=1).  clang's
// PTX for sm_86: 0 needs 168 registers (3 work-groups a compute unit), 1
// spills at 168 (uncapped: 222 and 240)
#define FRAG(t) QM[(t)*32]
#ifndef MMAREG
#define MMAREG 0
#endif
#define LD_ZR ALL(k, TE) { fzx[k] = FRAG(F_ZX+wp*TE+k); frx[k] = FRAG(F_RX+wp*TE+k); } ALL(k, TH) { fzh[k] = FRAG(F_ZH+wp*TH+k); frh[k] = FRAG(F_RH+wp*TH+k); }
#define LD_C ALL(k, TE) fcx[k] = FRAG(F_CX+wp*TE+k); ALL(k, TH) fch[k] = FRAG(F_CH+wp*TH+k);
#define LD_O ALL(k, TE) fo[k] = FRAG(F_O+te*TH+ks*TE+k);
#define LD_B1 ALL(k, TE) bo[k] = FRAG(B_O+wp*TE+k);
#define LD_B2 ALL(k, TH) bch[k] = FRAG(B_CH+wp*TH+k);
#define LD_B3 ALL(k, TH) { bzh[k] = FRAG(B_ZH+wp*TH+k); brh[k] = FRAG(B_RH+wp*TH+k); } \
  ALL(k, 3*TE) {                         /* ZX' RX' CX' together: inputs dz dr dc, a part of them */ \
    const int kt = ks*3*TE+k, s_ = kt/TH, kl = kt%TH; \
    bx[k] = FRAG((s_==0 ? B_ZX : s_==1 ? B_RX : B_CX)+te*TH+kl); \
  }
#if MMAREG
#define LDR(x) x
#define LDP(x)
#else
#define LDR(x)
#define LDP(x) x
#endif

__kernel __attribute__((reqd_work_group_size(2*H, 1, 1)))
void net_fbmma(__global const float* Q, __global const uint4* QM, __global const float* LSX,
            __global const uchar* D, __global const short* ST, __global const uchar* IDX, __global const short* TID,
            __global float* HS, __global int* SYM, __global float* AH, __global float* AZ, __global float* AR, __global float* AC,
            __global float* ARH, __global uchar* AMK, __global float* ADY, __global float* ADZ, __global float* ADR, __global float* ADC,
            __global float* EP, __global float* VP, __global float* VBP, __global float* BP, __global float* GBP, __global float* LOSS,
            __global const uint* LAY, SP sp, __global uint* MSK
#ifdef FBPROF
            , __global ulong* PRF
#endif
            ) {
  const int lid = get_local_id(0), wp = lid>>5, g = (lid&31)>>2, qq = lid&3, g0 = get_group_id(1)*LB, sl = get_group_id(2);
  if( !SPI(on) ) return;
#ifdef FBPROF
  uint pf[FBN] = {0};                   // (a window's clocks: 32-bit, fewer registers)
  uint pc_;
  ASM volatile("mov.u32 %0, %%clock;" : "=r"(pc_));
#endif
  const Lay L = lay_of(LAY, sl);
  const int A = L.A, NN = L.NN;
  const uint n = LAY[sl*LS+2], cs = LAY[sl*LS+3], nl = LAY[sl*LS+4];
  const size_t wb = (size_t)sl*NPS, ab = (size_t)sl*T*NLP;
  Q += wb; QM += (size_t)sl*QMT*32+(lid&31); LSX += sl*NG*3;
  D += LAY[sl*LS+5]; ST += (size_t)LAY[sl*LS+6]; IDX += sl*256; TID += sl*256;
  HS += (size_t)LAY[sl*LS+7]*H; LOSS += LAY[sl*LS+7];
  SYM += ab;
  const uint voP = (uint)sl*NLP*255*E, voB = (uint)sl*NLP*255;
  // the forward's activations by 32-bit indices, the slot's offsets in them
  // (the buffers need no registers through it)
  const uint aoA = (uint)sl*(T+1)*NLP*H, aoH = (uint)ab*H, aoE = (uint)ab*E;
  const uint w = SPI(w), lo = SPI(lo);
  const float alpha = SPF(alpha);
  // the groups' steps (z, r, c, O), 1 before quantizing
  const bool qn = SPI(qon)!=0;
  const float kz = qn ? exp2(LSX[3]) : 1.0f, kr = qn ? exp2(LSX[6]) : 1.0f, kc = qn ? exp2(LSX[9]) : 1.0f, ko = qn ? exp2(LSX[12]) : 1.0f;
  // local memory: the forward's and the backward's arrays in one union (a
  // barrier between them), 3 work-groups a compute unit (cc 8.6: 100 KB)
  __local union {
    struct {
      float vrow[LB][8][E+4];           // the nodes' rows of V (+4: a warp's float4 of 8 rows on 32 banks)
      uint xsw[2][LB][SWE], hsw[LB][SWH], rhsw[LB][SWH];
      float hf[LB][H], yp[2][KS][LB][E], gp[LB][4], erb[LB][8], sbb[LB][8], lbb[LB][8], gq[H];
      uint nft[LB][8][TW], mvw[LB][8];
      uchar syb[LB][T], ndb[LB][T][8];
    } f;
    struct {
      uint dysw[2][LB][SWE], dgw[2][3][LB][SWH];   // dgw: dz dr dc
      float ep[KS][LB][E];
    } b;
  } U __attribute__((aligned(16)));
#define vrow U.f.vrow
#define xsw U.f.xsw
#define hsw U.f.hsw
#define rhsw U.f.rhsw
#define hf U.f.hf
#define yp U.f.yp
#define gp U.f.gp
#define erb U.f.erb
#define sbb U.f.sbb
#define lbb U.f.lbb
#define gq U.f.gq
#define nft U.f.nft
#define mvw U.f.mvw
#define syb U.f.syb
#define ndb U.f.ndb
#define dysw U.b.dysw
#define dgw U.b.dgw
#define ep U.b.ep
  __local float dgb[LB][T];
  __local ushort symb[LB][T];
  __local uint eft[LB][TW];
  MMA_LOC
  const uint t0 = w*T;
  const int TT = (int)min((uint)T, cs-t0);
  const int te = wp%TE, ks = wp/TE, R0 = wp*16+2*g, RE = te*16+2*g;
  // its words of E inputs: lane xl (none if LB), word xw (rows 2xw, 2xw+1)
  int xl[NXP], xw[NXP];
  ALL(m, NXP) { const int x = lid+m*2*H; xl[m] = min(x/(E/2), LB); xw[m] = x%(E/2); }
  // the window's symbols: step t's input (symb, SYM; A: none), its byte (syb,
  // -1 past the lane's bytes) and the nodes of its bits (ndb; 0xff: none, as
  // NN <= 255); G
  for( int q = lid; q<LB*T; q += 2*H ) {
    const int l = q/T, t = q-l*T;
    const uint lane = lo+g0+(uint)l, li = lane<nl ? lane*cs : 0, ll = lane<nl ? min(cs, n-li) : 0, u = t0+(uint)t;
    const int s_ = u<ll && u>0 ? IDX[D[li+u-1]] : A, sy = u<ll ? D[li+u] : -1;
    symb[l][t] = (ushort)s_; syb[l][t] = (uchar)sy;          // (sy read where it has nodes)
    if( t<TT || t==0 ) SYM[ACT(t, g0+l)] = s_;
    ALL(b, 8) { const int d = sy>=0 ? TID[(sy|256)>>(8-b)] : -1; ndb[l][t][b] = d>=0 ? (uchar)d : (uchar)0xff; }
  }
  for( int q = lid; q<H; q += 2*H ) gq[q] = Q[L.G+q];
  for( int q = lid; q<LB*8; q += 2*H ) mvw[q>>3][q&7] = 0;
  barrier(CLK_LOCAL_MEM_FENCE);
  // the rows of the partial sums that a lane's window touches first: VP's
  // and VBP's (a node: lane l's bit b, 8 work-items a lane; the nodes of a
  // bit's place are its own) in the steps' order, EP's (a symbol) in the
  // backward pass's: bits of nft, eft.  There the old value is not loaded
  // but +0 taken, what wgrad left before: it no longer clears them.  And
  // MSK, the rows touched, for wgrad (net_mask's)
  if( lid<8*LB ) {
    const int l = lid>>3, b = lid&7;
    uint bs[8], ft[TW];
    ALL(k, 8) bs[k] = 0;
    ALL(j, TW) ft[j] = 0;
    for( int t = 0; t<TT; t++ ) {
      const int nd = ndb[l][t][b];
      if( nd!=0xff ) {
        const uint m_ = 1u<<(nd&31);
        ALL(k, 8) if( k==(nd>>5) ) { if( !(bs[k]&m_) ) ALL(j, TW) if( j==(t>>5) ) ft[j] |= 1u<<(t&31); bs[k] |= m_; }
      }
    }
    ALL(j, TW) nft[l][b][j] = ft[j];
    ALL(k, 8) if( bs[k] ) atomic_or(&mvw[l][k], bs[k]);
  }
  {
    const int l = 2*H>=9*LB ? lid-8*LB : lid;
    if( l>=0 && l<LB ) {
      uint bs[MV], ft[TW];
      ALL(k, MV) bs[k] = 0;
      ALL(j, TW) ft[j] = 0;
      for( int t = TT-1; t>=0; t-- ) {
        const int s_ = symb[l][t];
        const uint m_ = 1u<<(s_&31);
        ALL(k, MV) if( k==(s_>>5) ) { if( !(bs[k]&m_) ) ALL(j, TW) if( j==(t>>5) ) ft[j] |= 1u<<(t&31); bs[k] |= m_; }
      }
      ALL(j, TW) eft[l][j] = ft[j];
      ALL(k, MV) MSK[((size_t)sl*MW+k)*NLP+g0+l] = bs[k];
    }
  }
  barrier(CLK_LOCAL_MEM_FENCE);
  for( int q = lid; q<LB*8; q += 2*H ) MSK[((size_t)sl*MW+MV+(q&7))*NLP+g0+(q>>3)] = mvw[q>>3][q&7];
  // step t's input x
#define PREP(t) ALL(m, NXP) if( xl[m]<LB ) { const int s_ = symb[xl[m]][t]; xsw[(t)&1][xl[m]][xw[m]] = bf2(Q[s_*E+2*xw[m]], Q[s_*E+2*xw[m]+1]); }
  // the nodes: work-item lid < 8*LB node nb of lane nv (nb 0: the lane's sums)
  const int nb = lid&7, nv = lid>>3;
  const bool nr = lid<8*LB;
  uint ni = 0;
  if( nr ) { const uint lane = lo+g0+nv; ni = lane<nl ? lane*cs : 0; }
  const float gbv = Q[L.GB];
  float h[4];
  ALL(i, 4) {
    const int row = R0+(i>>1), ln = 2*qq+(i&1);
    h[i] = w==0 ? 0.0f : HS[(lo+g0+ln)*H+row];
    hf[ln][row] = h[i];
    STS(AH+(aoA+ACT(0, g0+ln)*H+row), h[i]);
  }
  ALL(p, 2) hsw[2*qq+p][R0/2] = bf2(h[p], h[2+p]);
  PREP(0)
  const float zb[2] = {Q[L.ZB+R0], Q[L.ZB+R0+1]}, rb[2] = {Q[L.RB+R0], Q[L.RB+R0+1]}, cb[2] = {Q[L.CB+R0], Q[L.CB+R0+1]};
  uint4 fzx[TE], frx[TE], fcx[TE], fzh[TH], frh[TH], fch[TH], fo[TE];
  LDR(LD_ZR LD_C LD_O)
  float lossacc = 0, mg = 0;
  float vp[NXP][8][2];                  // the old partial sums of the step whose sums come next
  barrier(CLK_LOCAL_MEM_FENCE);
  FBT(0)
  // the steps pipelined: the recurrence's step t (z,r then c,h) beside O and
  // the nodes of step t-1 and the partial sums of step t-2, 2 barriers a step.
  // O of step t-1 and z,r of step t read the same h (of step t-1), so they
  // are one phase; its nodes go with c,h of step t, their sums with z,r of
  // step t+1 (yp by the step's parity).  Only the recurrence waits on the
  // barriers: the nodes and the sums wait on nothing of their phase, and
  // their latency is under its weights' loads.  Each value's operations as
  // before, in the same order
  for( int t = 0; t<TT+2; t++ ) {
    const int tb = t&1;
    const bool rc = t<TT, oo = t>=1 && t<=TT, su = t>=2;
    float z[4], rr[4], rh[4];
    int mk[4];
    // phase A: z,r of step t; the sums of step t-2; O and the gate of step t-1
    if( rc ) { LDP(LD_ZR) }
    if( rc ) {
      ZERO4(cz); ZERO4(cr);
      ALL(k, TE) { const uint b0 = B0(xsw[tb], k), b1 = B1(xsw[tb], k); MMAB(cz, fzx[k], b0, b1); MMAB(cr, frx[k], b0, b1); }
      ALL(k, TH) { const uint b0 = B0(hsw, k), b1 = B1(hsw, k); MMAB(cz, fzh[k], b0, b1); MMAB(cr, frh[k], b0, b1); }
      ALL(i, 4) {
        const float az = zb[i>>1]+kz*cz[i], ar = rb[i>>1]+kr*cr[i];
        mk[i] = (az>-8.0f && az<8.0f ? 1 : 0)|(ar>-8.0f && ar<8.0f ? 2 : 0);
        z[i] = sigm(clamp(az, -8.0f, 8.0f)); rr[i] = sigm(clamp(ar, -8.0f, 8.0f));
        rh[i] = rr[i]*h[i];
      }
      ALL(p, 2) rhsw[2*qq+p][R0/2] = bf2(rh[p], rh[2+p]);
    }
    if( oo ) { LDP(LD_O) }
    if( su ) {
      const int s = t-2;
      ALL(m, NXP) if( xl[m]<LB ) {
        const int ln = g0+xl[m], r0 = 2*xw[m];
        float y[2], dy[2] = {0.0f, 0.0f}, vq[8][2];
        ALL(j, 2) { float s_ = 0; ALL(k, KS) s_ += yp[s&1][k][xl[m]][r0+j]; y[j] = ko*s_; }
        ALL(b, 8) { const int nd = ndb[xl[m]][s][b]; ALL(j, 2) vq[b][j] = nd!=0xff ? vrow[xl[m]][b][r0+j] : 0.0f; }
        ALL(b, 8) {
          const int nd = ndb[xl[m]][s][b];
          if( nd!=0xff ) {
            const float e_ = erb[xl[m]][b];
            ALL(j, 2) { dy[j] += e_*vq[b][j]; VP[voP+(nd*NLP+ln)*E+r0+j] = vp[m][b][j]+e_*clamp(y[j], -8.0f, 8.0f); }
          }
        }
        ALL(j, 2) STS(ADY+(aoE+ACT(s, ln)*E+r0+j), dy[j]*(y[j]>-8.0f && y[j]<8.0f ? 1.0f : 0.0f));
      }
      if( nr && nb==0 ) {
        float dg = 0;
        ALL(b, 8) { dg += erb[nv][b]*sbb[nv][b]; lossacc += lbb[nv][b]; }
        dgb[nv][s] = mg==1.0f || mg*dg>0.0f ? dg : 0.0f;
      }
    }
    if( oo ) {
      // O (a part of its inputs) and the gate (in float, by quarters), of h of step t-1
      ZERO4(co);
      ALL(k, TE) MMX(co, fo[k], hsw, ks*TE+k)
      ALL(i, 4) yp[(t-1)&1][ks][2*qq+(i&1)][RE+(i>>1)] = co[i];
      if( wp==TH-1 ) {
        const int ln = (lid&31)>>2, pt = lid&3;
        float s_ = 0;
        ALL(k, H/4) s_ += gq[pt*(H/4)+k]*hf[ln][pt*(H/4)+k];
        gp[ln][pt] = s_;
      }
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(2)
    // phase B: the nodes of step t-1; c,h of step t; the next x
    if( rc ) { LDP(LD_C) }
    if( oo ) {
      const int s = t-1;
      if( nr ) {
        float er = 0, sb = 0, lb = 0;
        const uint at = ni+t0+s;
        const int sy = syb[nv][s], nd = ndb[nv][s][nb];
        const float ga = gbv+gp[nv][0]+gp[nv][1]+gp[nv][2]+gp[nv][3];
        if( nb==0 ) mg = ga>-1.0f && ga<4.0f ? 1.0f : ga>=4.0f ? 2.0f : -2.0f;      // as the host's (train.inc)
        if( nd!=0xff ) {
          // the node's partial sum of VB, its own (no other work-item has
          // the node: a bit's place has its own nodes)
          const float vb = (nft[nv][nb][s>>5]>>(s&31))&1 ? 0.0f : VBP[voB+(g0+nv)*NN+nd];
          const int bit = (sy>>(7-nb))&1;
          // V's row 4 at a time (16-byte aligned: H, E and the slots' weights
          // multiples of 16, 16, 4), the sums in fwdbwd's order; the row to
          // vrow, for the sums
          __global const float4* v4 = (__global const float4*)(Q+L.V+nd*E);
          float p4 = 0;
          PRAG(unroll 2) for( int k4 = 0; k4<E/4; k4++ ) {
            const float4 v = v4[k4];
            *(__local float4*)&vrow[nv][nb][4*k4] = v;
            float y[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            ALL(s_, KS) ALL(j, 4) y[j] += yp[s&1][s_][nv][4*k4+j];
            p4 += v.x*clamp(ko*y[0], -8.0f, 8.0f); p4 += v.y*clamp(ko*y[1], -8.0f, 8.0f);
            p4 += v.z*clamp(ko*y[2], -8.0f, 8.0f); p4 += v.w*clamp(ko*y[3], -8.0f, 8.0f);
          }
          sb = ST[(size_t)at*8+nb]*(1.0f/256)*alpha;
          const float p = sigm(clamp(sb*(1.0f+clamp(ga, -1.0f, 4.0f))+Q[L.VB+nd]+p4, -12.0f, 12.0f));
          lb = -log2(bit ? p : 1.0f-p);
          er = p-bit;
          VBP[voB+(g0+nv)*NN+nd] = vb+er;
        }
        erb[nv][nb] = er; sbb[nv][nb] = sb; lbb[nv][nb] = lb;
      }
    }
    if( oo ) {
      // the old partial sums that the next phase's sums add to, by the words'
      // owners (loaded here: fewer registers while z,r's weights are)
      const int s = t-1;
      ALL(m, NXP) if( xl[m]<LB ) ALL(b, 8) {
        const int nd = ndb[xl[m]][s][b];
        const bool ld = nd!=0xff && !((nft[xl[m]][b][s>>5]>>(s&31))&1);
        ALL(j, 2) vp[m][b][j] = ld ? VP[voP+(nd*NLP+g0+xl[m])*E+2*xw[m]+j] : 0.0f;
      }
    }
    if( rc ) {
      ZERO4(cx); ZERO4(ch);
      ALL(k, TE) MMX(cx, fcx[k], xsw[tb], k)
      ALL(k, TH) MMX(ch, fch[k], rhsw, k)
      ALL(i, 4) {
        const int row = R0+(i>>1), ln = 2*qq+(i&1);
        const float ac = cb[i>>1]+kc*(cx[i]+ch[i]);
        mk[i] |= ac>-8.0f && ac<8.0f ? 4 : 0;
        const float c = 2.0f*sigm(2.0f*clamp(ac, -8.0f, 8.0f))-1.0f;
        h[i] = (1.0f-z[i])*h[i]+z[i]*c;
        const uint al = aoH+ACT(t, g0+ln)*H+row;
        STS(AH+(aoA-aoH+al+NLP*H), h[i]); STS(AZ+al, z[i]); STS(AR+al, rr[i]); STS(AC+al, c); AMK[al] = (uchar)mk[i];
        hf[ln][row] = h[i];
      }
      // r*h, which wgemm alone reads: bf16, a word of lanes 2qq and 2qq+1
      // (its k and k+1) for each row
      STS2((__global uint*)ARH+(aoH+(ACT(t, g0)/2+qq)*H+R0), bf2(rh[0], rh[1]), bf2(rh[2], rh[3]));
      ALL(p, 2) hsw[2*qq+p][R0/2] = bf2(h[p], h[2+p]);
      if( t+1<TT ) PREP(t+1)
    }
    barrier(CLK_LOCAL_MEM_FENCE);            // (after the last: the union's backward arrays next)
    FBT(3)
  }
  if( nr && nb==0 ) { const uint lane = lo+g0+nv; LOSS[lane] = (w==0 ? 0.0f : LOSS[lane])+lossacc; }
  ADZ += ab*H; ADR += ab*H; ADC += ab*H; EP += (size_t)sl*NLP*257*E; BP += sl*NLP*4*H; GBP += sl*NLP;
  AH += aoA; AZ += aoH; AR += aoH; AC += aoH; ARH += aoH; AMK += aoH; ADY += aoE;
  ALL(i, 4) HS[(lo+g0+2*qq+(i&1))*H+R0+(i>>1)] = h[i];
  // backward; dh: the gradient from the later steps.  2 barriers a step: C'
  // of step t with O' of step t-1 (its errors wait on no step of the
  // recurrence: dy is the forward's), then Z', R' and X' of step t with the
  // elementwise work of O' of step t-1 (its dh is this work-item's own); dz
  // dr dc by the step's parity.  Each value's operations as before, in the
  // same order.  A step's activations are loaded a step before they are
  // needed (z1 ..: step t's; z ..: step t-1's), dy two phases before
  float dh[4], bz[4], br[4], bc[4], bg[4], bgb[2] = {0.0f, 0.0f};
  float z[4], c[4], hp[4], rr[4], yd[NXP][2], z1[4], c1[4], hp1[4], rr1[4], dhn[4], dz[4], dc[4], co[4];
  int mk[4], mk1[4];
  int a = ACT(TT-1, g0)*H, a1 = a;       // + the lane's *H + the row: step t-1's, step t's
  ALL(i, 4) {
    const int al = a+(2*qq+(i&1))*H+R0+(i>>1);
    dh[i] = 0; bz[i] = 0; br[i] = 0; bc[i] = 0; bg[i] = 0;
    z[i] = AZ[al]; c[i] = AC[al]; hp[i] = AH[al]; rr[i] = AR[al]; mk[i] = AMK[al];
  }
  ALL(m, NXP) if( xl[m]<LB ) {
    const int ay = ACT(TT-1, g0+xl[m])*E+2*xw[m];
    dysw[(TT-1)&1][xl[m]][xw[m]] = bf2(ADY[ay]*ko, ADY[ay+1]*ko);
    if( TT>1 ) { yd[m][0] = ADY[ay-NLP*E]; yd[m][1] = ADY[ay-NLP*E+1]; }
  }
  const float gw[2] = {Q[L.G+R0], Q[L.G+R0+1]};
  uint4 bo[TE], bch[TH], bzh[TH], brh[TH], bx[3*TE];
  LDR(LD_B1 LD_B2 LD_B3)
  barrier(CLK_LOCAL_MEM_FENCE);
  // O' of step s: its activations become step t's and the next are loaded;
  // its errors from co and dh
#define OPR(s) { \
    a1 = a; \
    ALL(i, 4) { z1[i] = z[i]; c1[i] = c[i]; hp1[i] = hp[i]; rr1[i] = rr[i]; mk1[i] = mk[i]; } \
    if( (s)>0 ) { \
      a -= NLP*H; \
      ALL(i, 4) { const int al = a+(2*qq+(i&1))*H+R0+(i>>1); z[i] = AZ[al]; c[i] = AC[al]; hp[i] = AH[al]; rr[i] = AR[al]; mk[i] = AMK[al]; } \
    } \
    ALL(i, 4) { \
      const float dg = dgb[2*qq+(i&1)][s]; \
      dhn[i] = dh[i]+dg*gw[i>>1]+co[i]; \
      dz[i] = dhn[i]*(c1[i]-hp1[i])*z1[i]*(1.0f-z1[i])*(float)(mk1[i]&1); \
      dc[i] = dhn[i]*z1[i]*(1.0f-c1[i]*c1[i])*(float)((mk1[i]>>2)&1); \
    } \
    ALL(p, 2) { dgw[(s)&1][0][2*qq+p][R0/2] = bf2(dz[p]*kz, dz[2+p]*kz); dgw[(s)&1][2][2*qq+p][R0/2] = bf2(dc[p]*kc, dc[2+p]*kc); } \
  }
  if( TT>0 ) {
    LDP(LD_B1)
    ZERO4(co_);
    ALL(k, TE) MMX(co_, bo[k], dysw[(TT-1)&1], k)
    ALL(i, 4) co[i] = co_[i];
    OPR(TT-1)
    if( TT>1 ) ALL(m, NXP) if( xl[m]<LB ) dysw[TT&1][xl[m]][xw[m]] = bf2(yd[m][0]*ko, yd[m][1]*ko);
  }
  barrier(CLK_LOCAL_MEM_FENCE);
  FBT(7)
  // E's gradient: the X matrices' parts of step tt added up, into EP; its
  // old values loaded a step before (EPLD after the last EPST: the same
  // symbol's), +0 at the symbol's first
#define EPAT(tt) (EP+(symb[xl[m]][tt]*NLP+g0+xl[m])*E+2*xw[m])
#define EPLD(tt) ALL(m, NXP) if( xl[m]<LB ) { \
    if( (eft[xl[m]][(tt)>>5]>>((tt)&31))&1 ) { eo[m][0] = 0.0f; eo[m][1] = 0.0f; } \
    else { __global const float* e_ = EPAT(tt); eo[m][0] = e_[0]; eo[m][1] = e_[1]; } \
  }
#define EPST(tt) ALL(m, NXP) if( xl[m]<LB ) { \
    __global float* e_ = EPAT(tt); \
    float s0_ = 0, s1_ = 0; \
    ALL(k_, KS) { s0_ += ep[k_][xl[m]][2*xw[m]]; s1_ += ep[k_][xl[m]][2*xw[m]+1]; } \
    e_[0] = eo[m][0]+s0_; e_[1] = eo[m][1]+s1_; \
  }
  float eo[NXP][2];
  if( TT<1 ) EPLD(0)
  for( int t = TT-1; t>=0; t-- ) {
    const int tb = t&1;
    float drh[4], dr[4];
    // phase P: C' of step t; O' of step t-1 (the products); E's partial sums
    // of step t+1 out and of step t in; dy of step t-2 loaded
    if( t>0 ) { LDP(LD_B1) }
    LDP(LD_B2)
    if( t<TT-1 ) EPST(t+1)
    EPLD(t)
    if( t>1 ) ALL(m, NXP) if( xl[m]<LB ) { const int ay = ACT(t-2, g0+xl[m])*E+2*xw[m]; yd[m][0] = ADY[ay]; yd[m][1] = ADY[ay+1]; }
    {
      ZERO4(d0); ZERO4(d1);
      ALL(k, TH) { if( k&1 ) MMX(d1, bch[k], dgw[tb][2], k) else MMX(d0, bch[k], dgw[tb][2], k) }
      ALL(i, 4) {
        drh[i] = d0[i]+d1[i];
        dr[i] = drh[i]*hp1[i]*rr1[i]*(1.0f-rr1[i])*(float)((mk1[i]>>1)&1);
      }
      ALL(p, 2) dgw[tb][1][2*qq+p][R0/2] = bf2(dr[p]*kr, dr[2+p]*kr);
    }
    if( t>0 ) {
      ZERO4(co_);
      ALL(k, TE) MMX(co_, bo[k], dysw[(t-1)&1], k)
      ALL(i, 4) co[i] = co_[i];
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(10)
    // phase Q: Z', R' and X' of step t, dh; the elementwise work of O' of
    // step t-1; dy of step t-2 in place
    {
      LDP(LD_B3)
      ZERO4(uz); ZERO4(ur); ZERO4(x0); ZERO4(x1);
      ALL(k, TH) { MMX(uz, bzh[k], dgw[tb][0], k) MMX(ur, brh[k], dgw[tb][1], k) }
      ALL(k, 3*TE) {
        const int kt = ks*3*TE+k, s_ = kt/TH, kl = kt%TH;
        if( k&1 ) MMX(x1, bx[k], dgw[tb][s_], kl) else MMX(x0, bx[k], dgw[tb][s_], kl)
      }
      ALL(i, 4) ep[ks][2*qq+(i&1)][RE+(i>>1)] = x0[i]+x1[i];
      if( t>1 ) ALL(m, NXP) if( xl[m]<LB ) dysw[tb][xl[m]][xw[m]] = bf2(yd[m][0]*ko, yd[m][1]*ko);
      ALL(i, 4) {
        const int ln = 2*qq+(i&1);
        dh[i] = dhn[i]*(1.0f-z1[i])+drh[i]*rr1[i]+(uz[i]+ur[i]);
        const float dg = dgb[ln][t];
        bz[i] += dz[i]; br[i] += dr[i]; bc[i] += dc[i]; bg[i] += dg*h[i];
        h[i] = hp1[i];
      }
      if( R0==0 ) ALL(p, 2) bgb[p] += dgb[2*qq+p][t];
      // the errors, for wgemm alone: as r*h
      const int ap = a1/2+qq*H+R0;
      STS2((__global uint*)ADZ+ap, bf2(dz[0], dz[1]), bf2(dz[2], dz[3]));
      STS2((__global uint*)ADR+ap, bf2(dr[0], dr[1]), bf2(dr[2], dr[3]));
      STS2((__global uint*)ADC+ap, bf2(dc[0], dc[1]), bf2(dc[2], dc[3]));
    }
    if( t>0 ) OPR(t-1)
    barrier(CLK_LOCAL_MEM_FENCE);
    FBT(11)
  }
  EPST(0)
  ALL(i, 4) {
    __global float* b = BP+(g0+2*qq+(i&1))*4*H+R0+(i>>1);
    b[0] = bz[i]; b[H] = br[i]; b[2*H] = bc[i]; b[3*H] = bg[i];
  }
  if( R0==0 ) ALL(p, 2) GBP[g0+2*qq+p] = bgb[p];
#ifdef FBPROF
  FBT(12)
  if( lid==0 ) { pf[13] = (ulong)TT; for( int k = 0; k<FBN; k++ ) atom_add(PRF+k, pf[k]); }
#endif
}
#undef vrow
#undef xsw
#undef hsw
#undef rhsw
#undef hf
#undef yp
#undef gp
#undef erb
#undef sbb
#undef lbb
#undef gq
#undef nft
#undef mvw
#undef syb
#undef ndb
#undef dysw
#undef dgw
#undef ep
#endif

// a slot's data cost at its final weights (Q, QF): fwdbwd's forward pass
// alone, over all its lanes in window w (lanes from lo); the loss of a
// lane's first window replaces what LOSS held
__kernel __attribute__((reqd_work_group_size(H, 1, 1)))
void net_eval(__global const float* Q, __global const float* QF, __global const uchar* D, __global const short* ST,
              __global const uchar* IDX, __global const short* TID, __global float* HS, __global float* LOSS,
              __global const uint* LAY, SP sp) {
  const int r = get_local_id(0), g0 = get_group_id(1)*LB, sl = get_group_id(2);
  if( !SPI(on) ) return;
  const Lay L = lay_of(LAY, sl);
  const int A = L.A;
  const uint n = LAY[sl*LS+2], cs = LAY[sl*LS+3], nl = LAY[sl*LS+4];
  const size_t wb = (size_t)sl*NPS;
  Q += wb; QF += wb;
  D += LAY[sl*LS+5]; ST += (size_t)LAY[sl*LS+6]; IDX += sl*256; TID += sl*256;
  HS += (size_t)LAY[sl*LS+7]*H; LOSS += LAY[sl*LS+7];
  const uint w = SPI(w), lo = SPI(lo);
  const float alpha = SPF(alpha);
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

// the rows of EP (the steps' symbols, SYM) and VP (the nodes of the valid
// steps' bytes) that a window's lanes added to, for wgrad: MSK[slot][word]
// [lane], a work-item a lane.  (In fwdbwd, its atomics and stores cost that
// kernel 30% on a V100.)
__kernel void net_mask(__global const uchar* D, __global const short* TID, __global const int* SYM, __global uint* MSK,
                       __global const uint* LAY, SP sp) {
  const int ln = get_global_id(0), sl = get_global_id(1);
  if( ln>=NLP || !SPI(on) ) return;
  const uint n = LAY[sl*LS+2], cs = LAY[sl*LS+3], nl = LAY[sl*LS+4], t0 = SPI(w)*T, lane = SPI(lo)+ln;
  const int TT = (int)min((uint)T, cs-t0);
  D += LAY[sl*LS+5]; TID += sl*256; SYM += (size_t)sl*T*NLP;
  const uint i0 = lane<nl ? lane*cs : 0, len = lane<nl ? min(cs, n-i0) : 0;
#ifdef __NV_CL_C_VERSION
  uint m[MW];
#define M_(k) m[k]
#else                                   // (no private array: with one, AMD's compiler copies sp too, see SPI)
#define M_(k) MSK[((size_t)sl*MW+(k))*NLP+ln]
#endif
  ALL(k, MW) M_(k) = 0;
  for( int t = 0; t<TT; t++ ) {
    const int s = SYM[ACT(t, ln)];
    M_(s>>5) |= 1u<<(s&31);
    if( t0+t<len ) {
      const int sy = D[i0+t0+t];
      ALL(b, 8) { const int nd = TID[(sy|256)>>(8-b)]; if( nd>=0 ) M_(MV+(nd>>5)) |= 1u<<(nd&31); }
    }
  }
#ifdef __NV_CL_C_VERSION
  ALL(k, MW) MSK[((size_t)sl*MW+k)*NLP+ln] = m[k];
#endif
}

// the gradients of all but the matrices (net_wgemm), one work-item a weight
// (the work-items: E's, the biases', then V VB G GB): the sum of the lanes'
// partial sums.  EP and VP by row, a row's lanes together (a row's sums
// 8 KB in a row for h64 e32, not 64 of 128 bytes 32 KB apart).  Of EP and VP
// only the rows that MSK names are read: the others hold +0.  fwdbwd's:
// each read cleared for the next window (so they hold +0: cleared, and not
// added to since).  fbmma's: it takes +0 for a row at the window's first
// touch (and writes MSK, fwdbwd's net_mask), so nothing is cleared, and VBP
// is read by MSK too
__kernel void net_wgrad(__global float* EP, __global float* VP, __global float* VBP, __global float* BP, __global float* GBP,
                        __global float* G, __global const uint* LAY, SP sp, __global const uint* MSK) {
  int i = get_global_id(0);
  const int sl = get_global_id(1);
  if( !SPI(on) ) return;
  const Lay L = lay_of(LAY, sl);
  if( i>=L.ZX ) { i -= L.ZX; i = i<3*H ? (i<H ? L.ZB : i<2*H ? L.RB : L.CB)+i%H : L.V+i-3*H; }
  if( i>=L.NP ) return;
  EP += (size_t)sl*NLP*257*E; VP += (size_t)sl*NLP*255*E; VBP += sl*NLP*255; BP += sl*NLP*4*H; GBP += sl*NLP;
  G += (size_t)sl*NPS;
  __global float* p;
  int st, row = -1;                     // a lane's part of the sums; MSK's bit
  if( i<(L.A+1)*E ) { p = EP+(i/E)*NLP*E+i%E; st = E; row = i/E; }
  else if( i>=L.V && i<L.V+L.NN*E ) { const int v = i-L.V; p = VP+(v/E)*NLP*E+v%E; st = E; row = MV*32+v/E; }
#ifdef MMA
  else if( i>=L.VB && i<L.VB+L.NN ) { p = VBP+i-L.VB; st = L.NN; row = MV*32+i-L.VB; }
#else
  else if( i>=L.VB && i<L.VB+L.NN ) { p = VBP+i-L.VB; st = L.NN; }
#endif
  else if( i>=L.GB ) { p = GBP; st = 1; }
  else if( i>=L.G && i<L.G+H ) { p = BP+3*H+i-L.G; st = 4*H; }
  else if( i>=L.ZB && i<L.ZB+H ) { p = BP+i-L.ZB; st = 4*H; }
  else if( i>=L.RB && i<L.RB+H ) { p = BP+H+i-L.RB; st = 4*H; }
  else if( i>=L.CB && i<L.CB+H ) { p = BP+2*H+i-L.CB; st = 4*H; }
  else return;
  float s = 0;
  if( row<0 ) for( int ln = 0; ln<NLP; ln += 8, p += 8*st ) {
    const float a = p[0], b = p[st], c = p[2*st], d = p[3*st], e = p[4*st], f = p[5*st], g = p[6*st], h = p[7*st];
    s += ((a+b)+(c+d))+((e+f)+(g+h));
#ifndef MMA
    EACH(q, 8) p[q*st] = 0;
#endif
  }
  else {
    __global const uint* mw = MSK+((size_t)sl*MW+(row>>5))*NLP;
    const int bt = row&31;
    for( int ln = 0; ln<NLP; ln += 8, p += 8*st ) {
      int on[8];
      float x[8];
      ALL(q, 8) { on[q] = (mw[ln+q]>>bt)&1; x[q] = on[q] ? p[q*st] : 0.0f; }
      s += ((x[0]+x[1])+(x[2]+x[3]))+((x[4]+x[5])+(x[6]+x[7]));
#ifndef MMA
      ALL(q, 8) if( on[q] ) p[q*st] = 0;
#endif
    }
  }
  G[i] = s;
}

#ifdef MMA
// the matrices' gradients on the tensor cores: dW[r][c] = sum over the
// window's (step, lane) pairs k of A[k][r]*B[k][c] as mma.m16n8k16 in bf16,
// summed in float (fbmma's products took the same bf16).  A slot's jobs:
// Z R C, the gate's errors by [x | its input from h] (h before the step; C:
// r*h), its X and H matrices at once; O, h after the step by ADY.  A
// work-group, 8 warps, has a tile of 64 rows (warp w: 16, by w&3) by up to
// 96 columns (w>>2: half of them), so each operand comes once from global
// memory (the float kernel's tiles of 64 x 32 read a slot's 2.8 times over).
// 32 k a stage in local memory, a word the bf16 of k and k+1 of a row (row
// k-pairs 8 banks apart: a fragment's loads hit 32 banks); the next stage is
// loaded into registers while the tensor cores take this one.  fbmma writes
// the errors and r*h so (wgemm alone reads them); h, x and ADY are floats
#define WR 64                           // a tile's rows, columns (at most), k a stage
#define WC 96
#define WK 32
#define WSA (WR+8)                      // a k-pair's words in local memory
#define WSB (WC+8)
#define NRT ((H+WR-1)/WR)               // tiles of rows; of columns of [x | h], of O's
#define NXH ((E+H+WC-1)/WC)
#define NEO ((E+WC-1)/WC)
#define NBB (WC/16)                     // a warp's blocks of 8 columns, at most
#define WNB ((WK/2)*(WC/4))             // B's words of 4 columns a stage (A's: 256)
inline uint4 bfp4(float4 a, float4 b) { return (uint4)(bf2(a.x, b.x), bf2(a.y, b.y), bf2(a.z, b.z), bf2(a.w, b.w)); }
__kernel __attribute__((reqd_work_group_size(256, 1, 1)))
void net_wgemm(__global const float* Q, __global const int* SYM,
               __global const float* AH, __global const float* ARH, __global const float* ADY, __global const float* ADZ, __global const float* ADR, __global const float* ADC,
               __global float* G, __global const uint* LAY, SP sp) {
  __local uint4 la4[2][WK/2][WSA/4], lb4[2][WK/2][WSB/4];
  __local uint* la = (__local uint*)la4;
  __local uint* lb = (__local uint*)lb4;
  const int tid = get_local_id(0), wp = tid>>5, g = (tid&31)>>2, qq = tid&3, sl = get_group_id(2);
  if( !SPI(on) ) return;
  const Lay L = lay_of(LAY, sl);
  const int TT = (int)min((uint)T, LAY[sl*LS+3]-SPI(w)*T);
  const size_t wb = (size_t)sl*NPS, ab = (size_t)sl*T*NLP;
  Q += wb; G += wb; SYM += ab; AH += (size_t)sl*(T+1)*NLP*H; ADY += ab*E;
  int j = get_group_id(0), m, rt, ct;
  if( j<3*NRT*NXH ) { m = j/(NRT*NXH); j -= m*NRT*NXH; rt = j/NXH; ct = j%NXH; }
  else { j -= 3*NRT*NXH; m = 3; rt = j/NEO; ct = j%NEO; }
  const int a0 = rt*WR, c0 = ct*WC, nr = min(WR, H-a0), nc = min(WC, (m<3 ? E+H : E)-c0);
  // A: the gate's errors (k-pairs) or h after the step; B: x, h before it,
  // r*h (k-pairs) or ADY
  __global const uint* Ap = (__global const uint*)(m==0 ? ADZ : m==1 ? ADR : ADC)+ab*H;
  __global const uint* Bp = (__global const uint*)ARH+ab*H;
  __global const float* Ah = AH+NLP*H;
  const int K = TT*NLP;                 // a multiple of 16
  // this work-item's part of a stage: A's k-pair ka, rows ra..ra+3; B's
  // (items tid, tid+256) k-pair kb, columns cb..cb+3.  pa, pb: floats of k
  // and k+1 (or, pk, the words as loaded)
  const int ka = tid>>4, ra = (tid&15)*4;
  float4 pa0, pa1, pb0[2], pb1[2];
  int pk[2];
#define WLOAD(k0) { \
    const int k_ = (k0)+2*ka; \
    const bool v_ = a0+ra<H && k_<K; \
    if( m<3 ) pa0 = v_ ? as_float4(*(__global const uint4*)(Ap+(size_t)(k_/2)*H+a0+ra)) : (float4)0.0f; \
    else { pa0 = v_ ? *(__global const float4*)(Ah+(size_t)k_*H+a0+ra) : (float4)0.0f; pa1 = v_ ? *(__global const float4*)(Ah+(size_t)(k_+1)*H+a0+ra) : (float4)0.0f; } \
    ALL(i_, 2) { \
      const int it_ = tid+256*i_, kb_ = it_/(WC/4), cb_ = (it_%(WC/4))*4, c_ = c0+cb_, k2_ = (k0)+2*kb_; \
      const bool w_ = it_<WNB && cb_<nc && k2_<K; \
      pk[i_] = m==2 && c_>=E; \
      if( !w_ ) { pb0[i_] = (float4)0.0f; pb1[i_] = (float4)0.0f; } \
      else if( m==3 ) { pb0[i_] = *(__global const float4*)(ADY+(size_t)k2_*E+c_); pb1[i_] = *(__global const float4*)(ADY+(size_t)(k2_+1)*E+c_); } \
      else if( c_<E ) { const int s0_ = SYM[k2_], s1_ = SYM[k2_+1]; pb0[i_] = *(__global const float4*)(Q+s0_*E+c_); pb1[i_] = *(__global const float4*)(Q+s1_*E+c_); } \
      else if( m==2 ) pb0[i_] = as_float4(*(__global const uint4*)(Bp+(size_t)(k2_/2)*H+c_-E)); \
      else { pb0[i_] = *(__global const float4*)(AH+(size_t)k2_*H+c_-E); pb1[i_] = *(__global const float4*)(AH+(size_t)(k2_+1)*H+c_-E); } \
    } \
  }
#define WSTORE(bf) { \
    la4[bf][ka][ra/4] = m<3 ? as_uint4(pa0) : bfp4(pa0, pa1); \
    ALL(i_, 2) { \
      const int it_ = tid+256*i_; \
      if( it_<WNB ) lb4[bf][it_/(WC/4)][it_%(WC/4)] = pk[i_] ? as_uint4(pb0[i_]) : bfp4(pb0[i_], pb1[i_]); \
    } \
  }
#define LA(bf, kp, r) la[((bf)*(WK/2)+(kp))*WSA+(r)]
#define LB(bf, kp, c) lb[((bf)*(WK/2)+(kp))*WSB+(c)]
  // its rows a0+rb.., its blocks of 8 columns nb0..nb1-1
  const int rb = (wp&3)*16, nbt = nc/8, nh = (nbt+1)/2, nb0 = (wp>>2)*nh, nb1 = min(nbt, nb0+nh);
  const bool act = rb<nr;
  float acc[NBB][4];
  ALL(i, NBB) ALL(k, 4) acc[i][k] = 0.0f;
  WLOAD(0)
  WSTORE(0)
  barrier(CLK_LOCAL_MEM_FENCE);
  const int ns = (K+WK-1)/WK;
  for( int s = 0; s<ns; s++ ) {
    const int bf = s&1;
    if( s+1<ns ) WLOAD((s+1)*WK)
    if( act ) ALL(kk, WK/16) {
#if MMA==1
      const int kp = kk*8+qq;
      const uint4 a = (uint4)(LA(bf, kp, rb+g), LA(bf, kp, rb+g+8), LA(bf, kp+4, rb+g), LA(bf, kp+4, rb+g+8));
      ALL(jj, NBB) if( nb0+jj<nb1 ) { const int c_ = (nb0+jj)*8+g; MMAB(acc[jj], a, LB(bf, kp, c_), LB(bf, kp+4, c_)); }
#else
      // (the stand-in: each sum in the inputs' order, as fbmma's)
      ALL(jj, NBB) if( nb0+jj<nb1 ) ALL(i, 4) {
        const int r_ = rb+g+(i>>1)*8, c_ = (nb0+jj)*8+2*qq+(i&1);
        float s_ = 0;
        for( int k_ = 0; k_<16; k_++ ) s_ += BFV(LA(bf, kk*8+k_/2, r_), k_&1)*BFV(LB(bf, kk*8+k_/2, c_), k_&1);
        acc[jj][i] += s_;
      }
#endif
    }
    if( s+1<ns ) WSTORE(bf^1)
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  const int ox = m==0 ? L.ZX : m==1 ? L.RX : L.CX, oh = m==0 ? L.ZH : m==1 ? L.RH : L.CH;
  if( act ) ALL(jj, NBB) if( nb0+jj<nb1 ) ALL(i, 4) {
    const int r = a0+rb+g+(i>>1)*8, c = c0+(nb0+jj)*8+2*qq+(i&1);
    G[m==3 ? L.O+c*H+r : c<E ? ox+r*E+c : oh+r*H+c-E] = acc[jj][i];
  }
}
#else
// the matrices' gradients: dW[r][c] = sum over the window's (step, lane)
// pairs k of DL[k][r]*IN[k][c], 32 pairs at a time through local memory
// (padding lanes hold zeros).  A work-group of 16 x 16 takes a tile of 64
// rows of h by 32 columns, 8 outputs a work-item: a slot's work-groups load
// 960 values a pair for h64 e32 (10 tiles of 96) instead of 2,560 (80
// tiles of 16 x 16, whose loads were most of its time).  An output's sum
// runs as with one output a work-item: four partial sums by k mod 4 in k's
// order, then their sum.  Local memory by row, k within a row (4 k a float4
// load, a row 4 floats longer than TK for the banks): 13.8 KB a work-group,
// 4 to a V100's compute unit (by 64 k and k within a column: 24.6 KB, 3, 4
// scalar loads a float4)
// Tiles: ZX RX CX (DL by IN: rows of h, the inputs' e columns), ZH RH CH
// (rows of h, h columns), then O (IN by DL: the states' h, ADY's e)
#define TS 16
#define TA 64
#define TB 32
#define TK 32
#define TP (TK+4)
__kernel __attribute__((reqd_work_group_size(TS, TS, 1)))
void net_wgemm(__global const float* Q, __global const int* SYM,
               __global const float* AH, __global const float* ARH, __global const float* ADY, __global const float* ADZ, __global const float* ADR, __global const float* ADC,
               __global float* G, __global const uint* LAY, SP sp) {
  __local float4 la[TA][TP/4], lb[TB][TP/4];      // (float4: 16-byte loads)
  const int tx = get_local_id(0), ty = get_local_id(1), id = ty*TS+tx, sl = get_group_id(2);
  if( !SPI(on) ) return;
  const Lay L = lay_of(LAY, sl);
  const int TT = (int)min((uint)T, LAY[sl*LS+3]-SPI(w)*T);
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
  for( int k0 = 0; k0<K; k0 += TK ) {
    ALL(q, TA*TK/4/(TS*TS)) {           // a warp: a row of 32 values for each of 4 k
      const int e = id+q*TS*TS, x = e%TA, a = k0+(e/TA)*4;
      float4 v;
      v.x = a<K && a0+x<H ? A[a*H+a0+x] : 0.0f;
      v.y = a+1<K && a0+x<H ? A[(a+1)*H+a0+x] : 0.0f;
      v.z = a+2<K && a0+x<H ? A[(a+2)*H+a0+x] : 0.0f;
      v.w = a+3<K && a0+x<H ? A[(a+3)*H+a0+x] : 0.0f;
      la[x][(a-k0)/4] = v;
    }
    ALL(q, TB*TK/4/(TS*TS)) {
      const int e = id+q*TS*TS, x = e%TB, a = k0+(e/TB)*4;
      float4 v;
      v.x = a<K && b0+x<bw ? (m<3 ? Q[SYM[a]*E+b0+x] : B[a*bw+b0+x]) : 0.0f;
      v.y = a+1<K && b0+x<bw ? (m<3 ? Q[SYM[a+1]*E+b0+x] : B[(a+1)*bw+b0+x]) : 0.0f;
      v.z = a+2<K && b0+x<bw ? (m<3 ? Q[SYM[a+2]*E+b0+x] : B[(a+2)*bw+b0+x]) : 0.0f;
      v.w = a+3<K && b0+x<bw ? (m<3 ? Q[SYM[a+3]*E+b0+x] : B[(a+3)*bw+b0+x]) : 0.0f;
      lb[x][(a-k0)/4] = v;
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    EACH(q, TK/4) {
      float4 av[4], bv[2];
      ALL(i, 4) av[i] = la[ty+i*TS][q];
      ALL(j, 2) bv[j] = lb[tx+j*TS][q];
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
#endif

#endif

// the rate term and Adam, per weight; the weight average.  GSE: each
// weight's part of its group's step gradient
__kernel void net_update(__global float* W, __global const float* Q, __global float* M, __global float* V,
                         __global float* AVG, __global const float* G, __global float* GSE,
                         __global const float* LSX, __global const float* STAT, __global const uint* LAY, SP sp,
                         float ema, float wd) {
  const int i = get_global_id(0), sl = get_global_id(1);
  if( !SPI(on) ) return;
  const Lay L = lay_of(LAY, sl);
  if( i>=L.NP ) return;
  const size_t b = (size_t)sl*NPS;
  W += b; Q += b; M += b; V += b; AVG += b; G += b; GSE += b; LSX += sl*NG*3; STAT += sl*NG*2;
  const float lr = SPF(lr), bc1 = SPF(bc1), bc2 = SPF(bc2), rate = SPF(rate);
  const int qon = SPI(qon), ema_mode = SPI(ema);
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
  if( !SPI(on) || !SPI(qon) ) return;
  const Lay L = lay_of(LAY, sl);
  GSE += (size_t)sl*NPS; LSX += sl*NG*3;
  const float lr = SPF(lr), bc1 = SPF(bc1), bc2 = SPF(bc2);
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
  int LP = 1;                                    // fwdbwd's groups of lanes a work-group
  int mma = 0;                                   // net_fbmma: 1 tensor cores, 2 the stand-in (GSTT2_CL_MMA)
  struct Slot {
    int off[NT_N] = {}, np = 0;           // its layout (as the kernels' lay_of), weights
    size_t hbase = 0;                     // its first lane in HS and LOSS
    int nla = 0;                          // its lanes (padded to steps)
    long it = 0, tot = 0;
    int E = 0, q = 0, steps = 0, ema_started = 0;
    bool done = false;
  };
  std::vector<Slot> sl;
  cl_kernel kq = 0, kst = 0, kfb = 0, kwg = 0, kgm = 0, kup = 0, kstep = 0, kev = 0, kmk = 0;
  bool cpu;                                      // net_cpu.inc's kernels: kcw, kcs, and their buffers
  cl_kernel kcw = 0, kcs = 0;
  cl_mem GG = 0, SCR = 0;
  // for the host's aide: Q, HS, GG and LOSS in memory shared with the host
  bool share = false;
  float *hQ = 0, *hGG = 0, *hLOSS = 0;
  v16f* hHS = 0;
  std::vector<cl_mem> bufs;
  cl_mem W = 0, Q = 0, QF = 0, QB = 0, QM = 0, M = 0, V = 0, AVG = 0, G = 0, GSE = 0, LSX = 0, STAT = 0, LAY = 0;
  cl_mem Dd = 0, ST = 0, IDX = 0, TID = 0, SYM = 0;
  cl_mem HS = 0, AH = 0, AZ = 0, AR = 0, AC = 0, ARH = 0, AMK = 0, ADY = 0, ADZ = 0, ADR = 0, ADC = 0;
  cl_mem EP = 0, VP = 0, VBP = 0, BP = 0, GBP = 0, LOSS = 0, MSK = 0;
  cl_mem PRF = 0;                                // GSTT2_CL_FBPROF: fwdbwd's clocks by phase
  static bool FbProf() { static const bool on = getenv("GSTT2_CL_FBPROF") && atoi(getenv("GSTT2_CL_FBPROF"))>0; return on; }

  NetClBatch(const std::vector<NetTrainer*>& t, OclDev& d) : Ts(t), D(d), cpu(Cpu(d)) {}
  // a CPU's device (GSTT2_CL_CPUK=0: with the GPUs' kernels, as a test)
  static bool Cpu(const OclDev& D) { const char* e = getenv("GSTT2_CL_CPUK"); return (D.type&CL_DEVICE_TYPE_CPU) && !(e && !atoi(e)); }
  // net_cpu.inc's blocks for the device's registers: rows of a product at
  // once, rows and columns of a gradient tile
  static void Blocks(const OclDev& D, int& mr, int& op, int& oq) { if( D.vf>=16 ) { mr = 8; op = oq = 4; } else { mr = 6; op = 2; oq = 3; } }
  // its SCN: the vectors of a work-item's scratch memory
  static size_t Scratch(const OclDev& D, size_t h, size_t e, size_t T) {
    int mr, op, oq;
    Blocks(D, mr, op, oq);
    auto up = [](size_t n, size_t k) { return (n+k-1)/k*k; };
    const size_t hr = up(h, mr), er = up(e, mr);
    return up(4*hr*e+6*hr*h+4*er*h, 16)/16+(up(e, oq)+2*up(h, oq)+3*up(h, op)+up(e, op))*T+up(h, oq);
  }
  ~NetClBatch() {
    if( PRF && D.ok ) {
      qword pf[14] = {0};
      if( D.Read(PRF, pf, sizeof(pf)) && pf[13] ) {
        static const char* const nm[14] = {"setup", "x", "z,r", "c,h", "o,g", "p", "sums", "bwd setup", "acts", "o'", "c'", "z',r',x'", "end", ""};
        // (net_fbmma: no phase x nor acts; forward, two: z,r with O, the gate
        // and the sums a step behind; c,h with the nodes and the next x;
        // backward, two: c' with the products of O' a step ahead; z',r',x'
        // with its elementwise work)
        say("opencl: %s's clocks a step of a work-group (%llu steps):", mma ? "fbmma" : "fwdbwd", (unsigned long long)pf[13]);
        for( int k = 0; k<13; k++ )
          if( !mma ) say(" %s %.0f", nm[k], double(pf[k])/double(pf[13]));
          else if( k!=1 && (k<4 || k>6) && k!=8 && k!=9 )
            say(" %s %.0f", k==2 ? "z,r,o,sums" : k==3 ? "c,h,p" : k==10 ? "c',o'" : k==11 ? "z',r',x',o'" : nm[k], double(pf[k])/double(pf[13]));
        say("\n");
      }
    }
    for( cl_kernel k : {kq, kst, kfb, kwg, kgm, kup, kstep, kev, kmk, kcw, kcs} ) if( k ) p_clReleaseKernel(k);
    for( cl_mem m : bufs ) if( m ) p_clReleaseMemObject(m);
    for( void* p : {(void*)hQ, (void*)hGG, (void*)hLOSS, (void*)hHS} ) D.Unshare(p);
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
  // lanes per work-group (a weight is loaded once for all), in LP groups (a
  // work-item's row for each lane of its group).  Fewer loads go through the
  // caches with more lanes; a GPU needs enough work-groups for its compute
  // units: 1 lane a work-group for one segment, up to 8 once there are two
  // work-groups a compute unit, in 2 groups (a V100: enwik8's 29 segments at
  // once, 8 in 2: fwdbwd 1624 us a launch; 4 in 1: 2409; 4 in 2: 1639; 8 in
  // 4: 1857; 16 in 4: 2276).  Not on a CPU (net_cpu.inc).  GSTT2_CL_LB=N (1 to 16) and
  // GSTT2_CL_LP=N set them; NVIDIA's driver runs this kernel's work-groups up
  // to 256 (h64: 4 groups)
  static int DefaultLB(const OclDev& D, int h, int slots, int nlp) {
    (void)h;
    int lb = 4;
    if( D.type&CL_DEVICE_TYPE_GPU ) for( lb = 8; lb>1 && slots*nlp/lb<2*int(D.cu); lb /= 2 ) {}
    if( const char* e = getenv("GSTT2_CL_LB") ) lb = std::max(1, std::min(16, atoi(e)));
    while( nlp%lb ) lb /= 2;
    return lb;
  }
  static int DefaultLP(const OclDev& D, int h, int lb) {
    int lp = D.type&CL_DEVICE_TYPE_GPU ? 2 : 1;
    if( const char* e = getenv("GSTT2_CL_LP") ) lp = std::max(1, atoi(e));
    while( lp>1 && (lb%lp || size_t(h*lp)>std::min<size_t>(D.maxwg, 256)) ) lp /= 2;
    return lp;
  }
  // the slots a launch can take: SP's size within the device's argument
  // bytes, after fwdbwd's 28 others at most
  static int MaxSlots(const OclDev& D) {
    const size_t per = 10*sizeof(int);
    return int(std::max<size_t>(1, std::min<size_t>(MAXS, D.maxparam>29*8+64 ? (D.maxparam-29*8-64)/per : 1)));
  }
  // the program's options: the shapes.  Unrolled by 8 with groups of lanes
  // (a V100, enwik8 at 8 lanes in 2: fwdbwd 1529 us a launch, by 4 1601, by
  // 2 2317, fully 4533; fwdbwd 168 registers, 3 work-groups a compute unit),
  // else by 4 with LB>1
  static std::string Options(const OclDev& D, int h, int e, int T, int LB, int NLP, int MS, int NPS, int LP = 1) {
    return "-cl-std=CL1.2 -DH="+std::to_string(h)+" -DE="+std::to_string(e)+" -DT="+std::to_string(T)+
           " -DLB="+std::to_string(LB)+" -DLP="+std::to_string(LP)+" -DNLP="+std::to_string(NLP)+" -DMS="+std::to_string(MS)+" -DNPS="+std::to_string(NPS)+
           // a CPU's runtime computes denormals in full by default, up to 170 times as
           // slow as other numbers; gradients through closed gates are some
           ((D.type&CL_DEVICE_TYPE_CPU) ? " -cl-denorms-are-zero" : "")+
           " -DQLIM="+std::to_string(int(NET_QLIM))+" -DBV="+((D.type&CL_DEVICE_TYPE_GPU) || getenv("GSTT2_CL_BV") ? "4" : "1")+
           " -DUNR="+std::to_string(getenv("GSTT2_CL_UNR") ? atoi(getenv("GSTT2_CL_UNR")) : LP>1 ? 8 : LB>1 ? 4 : 0);
  }
  // fwdbwd on the tensor cores (net_fbmma, bf16 mma): by default on NVIDIA's
  // cc >= 8.0 with 8 lanes a work-group in 2 groups (as many segments at once
  // as fill the GPU, see DefaultLB); GSTT2_CL_MMA=0: never, 2: the stand-in
  // through local memory on any device (a test; a CPU's with GSTT2_CL_CPUK=0
  // GSTT2_CL_LB=8 GSTT2_CL_LP=2)
  static int Mma(const OclDev& D, bool nv, int h, int e, int lb, int lp) {
    int m = nv && D.cc>=80 ? 1 : 0;
    if( const char* s = getenv("GSTT2_CL_MMA") ) m = atoi(s)==2 ? 2 : atoi(s)==0 ? 0 : m;
    return lb==8 && lp==2 && h%16==0 && e%16==0 && (h/16)%(e/16)==0 && size_t(2*h)<=D.maxwg ? m : 0;
  }
  // the tiles of net_fbmma's weights a slot (QMT): forward and transposed
  static size_t MmaTiles(int h, int e) { return size_t(2*(4*(h/16)*(e/16)+3*(h/16)*(h/16))); }
  // a CPU's, for steps of any size
  static cl_program CpuProgram(OclDev& D, int h, int e, int T) {
    int mr, op, oq;
    Blocks(D, mr, op, oq);
    return D.Program(std::string(kNetClSrc)+kNetCpuSrc, Options(D, h, e, T, 1, 16, MaxSlots(D), MaxWeights(h, e))+
                     " -DMR="+std::to_string(mr)+" -DOP="+std::to_string(op)+" -DOQ="+std::to_string(oq), true, "net-cpu");
  }
  // the segments trained at once by default: a CPU's compute unit takes a lane
  // group, a GPU's some work-groups
  static int Fill(const OclDev& D, int lanes) {
    const int l = std::max(16, lanes);
    return std::max(1, Cpu(D) ? int(D.cu)*16/l : (D.type&CL_DEVICE_TYPE_GPU) ? int(D.cu)*16*4/l : 1);
  }
  // the device bytes of a batch (a CPU's: less)
  static double Bytes(const std::vector<NetTrainer*>& t) {
    if( t.empty() ) return 0;
    const NetTrainer& a = *t[0];
    const double h = a.o.h, e = a.o.e, Tw = a.o.T, L = a.nb*16, nps = MaxWeights(a.o.h, a.o.e);
    double b = 0;
    for( const NetTrainer* x : t ) b += x->n*17.0+double(x->ns)*L*(h+1)*4;
    return b+t.size()*(nps*9*4+double(MmaTiles(a.o.h, a.o.e))*512+Tw*L*(h*8+e+1)*4+L*(257*e+255*e+255+4*h+1)*4);
  }

  TrainWatch* watch = 0;                         // set: others train the same
  // the program for S slots of nb lane groups a step, or 0
  cl_program Build(const NetOpt& o, int nb) {
    const int h = o.h, e = o.e;
    NLP = nb*16;
    NPS = MaxWeights(h, e);
    MS = MaxSlots(D);
    if( e>h ) { say("gstt2: opencl: the trainer's kernels need e <= h\n"); return 0; }
    if( size_t(h)>D.maxwg ) { say("gstt2: opencl: work-groups of %d needed, the device runs %zu\n", h, D.maxwg); return 0; }
    if( S>MS ) { say("gstt2: opencl: %d segments at once, the device takes %d\n", S, MS); return 0; }
    // NVIDIA's GPUs: the activations' stores evict-first by GSTT2_CL_STCS=1
    const bool nv = (D.type&CL_DEVICE_TYPE_GPU) && OclDevStr(D.dev, CL_DEVICE_EXTENSIONS).find("cl_nv_")!=std::string::npos;
    const bool stcs = nv && getenv("GSTT2_CL_STCS") && atoi(getenv("GSTT2_CL_STCS"))>0;
    LB = DefaultLB(D, h, S, NLP);
    LP = DefaultLP(D, h, LB);
    const std::string xo = std::string(stcs ? " -DSTCS" : "")+(FbProf() ? " -DFBPROF" : "")+(D.nvopt ? " -cl-nv-verbose" : "");
    cl_program pr = 0;
    if( cpu ) {
      pr = CpuProgram(D, h, e, o.T);
      if( pr && o.verbose && !Ts.empty() ) say("opencl: %d segment(s) trained at once, %d lane groups of 16 a step\n", S, nb);
      if( pr || share || !D.ok ) return pr;
      // (an old compiler: the GPUs' kernels do it too, if slowly)
      cpu = false;
      if( o.verbose && !Ts.empty() ) say("opencl: the kernels for a CPU do not build on this device, those for GPUs are used\n");
    }
    mma = Mma(D, nv, h, e, LB, LP);
    for( ;; ) {
      // (inline PTX: the keyword the driver takes, asm or __asm__; with mma
      // a program that does not build is left for fwdbwd's)
      const std::string tag = std::string("net")+(mma==1 ? "-mma" : mma==2 ? "-mmae" : "")+(stcs ? "-cs" : "")+(FbProf() ? "-fbprof" : "");
      const std::string op = Options(D, h, e, o.T, LB, NLP, MS, NPS, LP)+xo+(mma ? " -DMMA="+std::to_string(mma) : "")+
                             (mma && getenv("GSTT2_CL_MMAREG") ? " -DMMAREG="+std::to_string(atoi(getenv("GSTT2_CL_MMAREG"))) : "");
      pr = 0;
      if( nv && (stcs || FbProf() || mma==1) ) {
        for( const char* k : {"asm", "__asm__"} ) if( !pr && D.ok ) pr = D.Program(kNetClSrc, op+" -DASM="+k, mma!=0, tag);
      } else pr = D.Program(kNetClSrc, op, mma!=0, tag);
      if( !pr && mma && D.ok ) {
        if( o.verbose && !Ts.empty() ) say("opencl: the trainer's kernels for the tensor cores do not build here, fwdbwd is used\n");
        mma = 0;
        continue;
      }
      if( !pr || LP==1 ) break;
      // fewer groups if the driver runs fewer work-items of fwdbwd (registers);
      // net_fbmma's or none
      cl_int er = CL_SUCCESS;
      size_t wg = 0;
      if( cl_kernel k = p_clCreateKernel(pr, mma ? "net_fbmma" : "net_fwdbwd", &er) ) { p_clGetKernelWorkGroupInfo(k, D.dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof(wg), &wg, 0); p_clReleaseKernel(k); }
      if( er==CL_SUCCESS && wg>=size_t(h*LP) ) break;
      if( mma ) { mma = 0; continue; }
      LP /= 2;
    }
    // NVIDIA: fwdbwd's registers from the compiler's log; GSTT2_CL_FBREGS=N
    // caps them (.maxnreg in the PTX; 0: no cap).  net_fbmma's: 168 by
    // default, 3 work-groups a compute unit (enough for 29 segments on a 3090).
    // The tensor cores' wgemm: 128, 2 work-groups of 256 (29 segments' 116)
    const char* fb = mma ? "net_fbmma" : "net_fwdbwd";
    const char* fe = getenv("GSTT2_CL_FBREGS");
    const std::string lg = pr && D.nvopt ? D.Log(pr) : std::string();
    int rg = OclDev::Regs(lg, fb), rw = mma==1 ? OclDev::Regs(lg, "net_wgemm") : 0, cap = 0, capw = 0;
    std::vector<std::pair<std::string, int>> caps;
    if( pr && D.nvopt && (cap = fe ? atoi(fe) : mma==1 ? 168 : 0)>0 && (fe || !rg || rg>cap) ) caps.push_back({fb, cap});
    else cap = 0;
    if( pr && D.nvopt && mma==1 && (!rw || rw>128) ) caps.push_back({"net_wgemm", capw = 128});
    if( !caps.empty() ) {
      const char* why = "";
      if( cl_program x = D.Capped(pr, caps, "-cl-nv-verbose", why, "net") ) { pr = x; rg = OclDev::Regs(D.Log(x), fb); rw = mma==1 ? OclDev::Regs(D.Log(x), "net_wgemm") : 0; }
      else { if( fe ) say("gstt2: opencl: GSTT2_CL_FBREGS: %s\n", why); cap = 0; capw = 0; }
    }
    if( o.verbose && !Ts.empty() ) {
      say("opencl: %d segment(s) trained at once, %d lane(s) a work-group in %d group(s)", S, LB, LP);
      if( mma ) say(", fwdbwd and wgemm on %s", mma==1 ? "the tensor cores (bf16 mma)" : "the mma stand-in");
      if( rg ) say(", %s %d registers%s", mma ? "fbmma" : "fwdbwd", rg, cap ? " (capped)" : "");
      if( rw ) say(", wgemm %d%s", rw, capw ? " (capped)" : "");
      say("\n");
    }
    return pr;
  }
  bool Setup() {
    S = int(Ts.size());
    const NetTrainer& T0 = *Ts[0];
    const int h = T0.o.h, e = T0.o.e;
    cl_program pr = Build(T0.o, T0.nb);
    if( !pr ) return false;
    kq = D.Kernel(pr, "net_quant", 0); kst = D.Kernel(pr, "net_stats", 256); kup = D.Kernel(pr, "net_update", 0); kstep = D.Kernel(pr, "net_step", 256);
    if( cpu ) { kcw = D.Kernel(pr, "net_cwin", 1); kcs = D.Kernel(pr, "net_csum", 1); }
    else {
      kfb = D.Kernel(pr, mma ? "net_fbmma" : "net_fwdbwd", size_t(h*LP));
      kwg = D.Kernel(pr, "net_wgrad", 0); kmk = D.Kernel(pr, "net_mask", 0); kgm = D.Kernel(pr, "net_wgemm", 256);
      kev = D.Kernel(pr, "net_eval", size_t(h));
    }
    if( !D.ok || (watch && !watch->Enter()) ) return false;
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
    if( mma ) { QM = Zeros(Sz*MmaTiles(h, e)*512); D.Args(kq, "quant", 7, {QM}); }     // (quant keeps it)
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
    if( share ) {
      hQ = (float*)D.Shared(Sz*nps*F); hGG = (float*)D.Shared(Sz*(L/16)*nps*F); hHS = (v16f*)D.Shared(nh*hh*F); hLOSS = (float*)D.Shared(nh*F);
      share = hQ && hGG && hHS && hLOSS;
    }
    if( !share ) { HS = Zeros(nh*hh*F); LOSS = Zeros(nh*F); }
    if( cpu ) {
      if( !share ) GG = Zeros(Sz*(L/16)*nps*F);
      SCR = Buf(Sz*(L/16)*Scratch(D, hh, ee, Tw)*64);
      return D.ok;
    }
    SYM = Zeros(Sz*Tw*L*sizeof(int)); AH = Zeros(Sz*(Tw+1)*L*hh*F);
    for( cl_mem* m : {&AZ, &AR, &AC, &ARH, &ADZ, &ADR, &ADC} ) *m = Zeros(Sz*Tw*L*hh*F);
    AMK = Zeros(Sz*Tw*L*hh);
    ADY = Zeros(Sz*Tw*L*ee*F); BP = Zeros(Sz*L*4*hh*F); GBP = Zeros(Sz*L*F);
    EP = Zeros(Sz*L*257*ee*F); VP = Zeros(Sz*L*255*ee*F); VBP = Zeros(Sz*L*255*F); MSK = Zeros(Sz*17*L*sizeof(cl_uint));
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

  // net_cwin for the slots' next groups (all of a step, or so many)
  int Windows(const SP& sp, int train, const char* name, int groups = 0) {
    const std::vector<byte> spk = PackSP(sp);
    auto a = [&](const cl_mem& m, const void* h) { return share ? OclDev::Arg::Shared(h) : OclDev::Arg(m); };
    return D.Run3(kcw, name, size_t(groups ? groups : NLP/16), size_t(S), 1, 1, 1, 1, {a(Q, hQ), Dd, ST, IDX, TID, a(HS, hHS), a(GG, hGG), SCR, a(LOSS, hLOSS), LAY, OclDev::Arg(spk.data(), spk.size()), train, NLP/16});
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
    for( int g = 0; cpu && g<s.nla/NLP && D.ok; g++ ) {        // (all windows at once)
      sp.lo[k] = uint(g*NLP);
      Windows(sp, 0, "eval");
    }
    for( int w = 0; !cpu && w<T.nw && D.ok; w++ ) {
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
    const size_t nA = (h+63)/64, nBE = (size_t(o0.e)+31)/32, nBH = (h+31)/32, ee = size_t(o0.e);
    const size_t ntiles = 4*nA*nBE+3*nA*nBH;                    // net_wgemm's: ZX RX CX and O, ZH RH CH
    const size_t njobs = 3*((h+63)/64)*((ee+h+95)/96)+((h+63)/64)*((ee+95)/96);   // the tensor cores': Z R C, O
    const size_t nwg = 257*ee+4*h+255*ee+256;                  // net_wgrad's: all but the matrices, at most
    qword units = 0;                                            // slot-steps done
    std::vector<float> loss;
    Pace pace;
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
        D.Args(kfb, "fwdbwd", mma ? 28 : 27, {PRF});
      }
      if( cpu ) {
        Windows(sp, 1, "windows");
        D.Run3(kcs, "csum", (np+4095)/4096, Sz, 1, 1, 1, 1, {GG, G, LAY, PA, NLP/16});
      } else {
        // (net_fbmma writes MSK itself)
        if( mma ) D.Run3(kfb, "fwdbwd", size_t(h*LP), size_t(NLP/LB), Sz, size_t(h*LP), 1, 1,
                         {Q, QM, LSX, Dd, ST, IDX, TID, HS, SYM, AH, AZ, AR, AC, ARH, AMK, ADY, ADZ, ADR, ADC,
                          EP, VP, VBP, BP, GBP, LOSS, LAY, PA, MSK});
        else {
          D.Run3(kfb, "fwdbwd", size_t(h*LP), size_t(NLP/LB), Sz, size_t(h*LP), 1, 1,
                 {Q, QF, QB, Dd, ST, IDX, TID, HS, SYM, AH, AZ, AR, AC, ARH, AMK, ADY, ADZ, ADR, ADC,
                  EP, VP, VBP, BP, GBP, LOSS, LAY, PA});
          D.Run3(kmk, "mask", size_t(NLP), Sz, 1, 0, 1, 1, {Dd, TID, SYM, MSK, LAY, PA});
        }
        D.Run3(kwg, "wgrad", nwg, Sz, 1, 0, 1, 1, {EP, VP, VBP, BP, GBP, G, LAY, PA, MSK});
        if( mma ) D.Run3(kgm, "wgemm", njobs*256, 1, Sz, 256, 1, 1, {Q, SYM, AH, ARH, ADY, ADZ, ADR, ADC, G, LAY, PA});
        else D.Run3(kgm, "wgemm", ntiles*16, 16, Sz, 16, 16, 1, {Q, SYM, AH, ARH, ADY, ADZ, ADR, ADC, G, LAY, PA});
      }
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
          if( T.EpochEnd(E, sum/8, t0) ) { T.wins = s.it; s.done = true; if( watch ) watch->Won(k); continue; }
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
          if( watch ) watch->Won(k);
        }
      }
      if( watch && pace.Due(uint(bs)) ) {
        D.Finish();
        pace.Did(uint(bs));
        if( !D.ok ) return false;
        watch->Tick(bs+1, long(units));
        for( int k = 0; k<S; k++ ) if( !sl[k].done && !watch->At(k, sl[k].it) ) sl[k].done = true;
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
static bool NetClTrainBatch(const std::vector<NetTrainer*>& Ts, TrainWatch* watch = 0) {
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
      if( !watch ) g_prog.Restart();             // (else others are at it)
    }
    NetClBatch C(Ts, *d);
    C.watch = watch;
    ok = C.Setup() && C.Train(t0);
    if( watch ) watch->Exit();
    if( ok || d->ok ) break;
    g_fails[DEV_TRAIN]++;
  }
  if( !ok && !watch ) say("gstt2: opencl: training on the host instead\n");
  if( !ok ) reset();
  for( NetTrainer* T : Ts ) T->on_device = ok;
  return ok;
}
// A CPU's device as the host's aide with one network (TrainAide).  The host
// gives it the weights and the groups' states with each step (112 KB and 4 KB
// a group for h64 e32), and gets back the states and each group's gradients.
// Go and Wait are the host's; the device's thread is in Serve
struct NetClAide : TrainAide {
  std::unique_ptr<NetClBatch> C;                 // the device's thread's
  std::atomic<TrainAide*>* slot = 0;             // where the host finds it
  // the weights, the gradients of the groups asked for, the losses by lane,
  // the states: the device's own memory, or (no SVM) these vectors
  float *q = 0, *gr = 0, *ls = 0;
  v16f* st = 0;
  std::vector<float> vq, vg, vl;
  std::vector<v16f> vs;
  int off[NT_N] = {}, w = 0, g0 = 0, n = 0;      // a tensor's place in q and in a group's gradients; what is asked for
  size_t nps = 0, h = 0;                         // from one group's gradients to the next one's
  float alpha = 0;
  bool ok = true;
  std::atomic<uint> asked{0}, done{0};
  std::atomic<bool> quit{false};
  std::mutex mx;
  std::condition_variable cv;

  // the other side answers within a step, mostly at once
  template <class F> void Until(F f) {
    if( SpinFor(f, true) ) return;
    std::unique_lock<std::mutex> l(mx);
    cv.wait(l, f);
  }
  template <class F> void Tell(F f) { { std::lock_guard<std::mutex> l(mx); f(); } cv.notify_all(); }
  // T: a trainer of the segment that nobody else uses; x: tells when the
  // segment's data is on the device
  bool Setup(NetTrainer* T, TrainWatch* x, std::atomic<TrainAide*>* at) {
    C.reset(new NetClBatch({T}, *g_ocl));
    C->watch = x; C->share = true;
    const bool r = C->Setup();
    x->Exit();
    if( !r ) return false;
    slot = at; nps = size_t(C->NPS); h = size_t(T->o.h);
    memcpy(off, C->sl[0].off, sizeof(off));
    if( C->share ) { q = C->hQ; gr = C->hGG; ls = C->hLOSS; st = C->hHS; return true; }
    vq.resize(C->sl[0].np); vg.resize(nps*T->nb); vl.resize(size_t(T->ng)*16); vs.resize(h*T->ng);
    q = vq.data(); gr = vg.data(); ls = vl.data(); st = vs.data();
    return true;
  }
  void Go(NetTrainer& T, int w_, int g, int k) override {
    w = w_; g0 = g; n = k; alpha = T.alpha;
    for( int t = 0; t<NT_N; t++ ) memcpy(&q[off[t]], T.P[t].q.data(), T.P[t].q.size()*sizeof(float));
    for( int i = 0; w>=0 && i<n; i++ ) std::copy(T.G[g0+i].h.begin(), T.G[g0+i].h.end(), st+(g0+i)*h);
    Tell([&] { asked++; });
  }
  bool Wait(NetTrainer& T) override {
    Until([&] { return done==asked; });
    if( !ok ) return false;
    for( int i = 0; i<n; i++ ) T.G[g0+i].loss += ls[(g0+i)*16];
    if( w<0 ) return true;
    T.hr.xg.resize(n); T.hr.xoff = off;
    for( int i = 0; i<n; i++ ) {
      std::copy(st+(g0+i)*h, st+(g0+i+1)*h, T.G[g0+i].h.begin());
      T.hr.xg[i] = &gr[nps*i];
    }
    return true;
  }
  void Quit() override { Tell([&] { quit = true; }); }
  bool Step() {
    OclDev& D = C->D;
    NetClBatch::SP sp;
    memset(&sp, 0, sizeof(sp));
    sp.on[0] = 1; sp.w[0] = uint(std::max(0, w)); sp.lo[0] = uint(g0*16); sp.alpha[0] = alpha;
    const size_t F = sizeof(float), hb = h*sizeof(v16f), k = size_t(n);
    const bool sh = C->share;
    const size_t np = size_t(C->sl[0].np), at = size_t(g0);
    if( !sh ) D.Write(C->Q, q, np*F, 0, false);
    if( w<0 ) for( int i = 0, m = C->NLP/16; i<n; i += m ) { sp.lo[0] = uint((g0+i)*16); C->Windows(sp, 0, "eval", std::min(m, n-i)); }
    else {
      if( !sh ) D.Write(C->HS, st+at*h, k*hb, at*hb, false);
      C->Windows(sp, 2, "windows", n);
      if( !sh ) D.Read(C->GG, gr, ((k-1)*nps+np)*F, 0, false);
      if( !sh ) D.Read(C->HS, st+at*h, k*hb, at*hb, false);
    }
    if( sh ) D.Finish();
    else D.Read(C->LOSS, ls+at*16, k*16*F, at*16*F);
    if( !D.ok ) D.Drain();
    return D.ok;
  }
  // to the network's end; false: the device failed
  bool Serve() {
    for( uint k = 0; ; ) {
      Until([&] { return asked!=k || quit; });
      if( asked==k ) return true;
      k = asked;
      const bool r = Step();
      if( !r ) slot->store(0);                   // (before the host looks for it again)
      Tell([&] { ok = r; done = k; });
      if( !r ) return false;
    }
  }
};
// the device trains the networks (or tries to)
static bool NetClOn() { return g_ocl && g_ocl->ok; }
// the device is one that helps the host with a network's steps
static bool NetClAides() { return NetClOn() && NetClBatch::Cpu(*g_ocl); }
// the segments the device trains at once: enough steps of `lanes` lanes to
// fill it (NetClBatch::Fill), as many as one launch's arguments take; want:
// -j's.  Without a device, -j's (the host trains them one after another) or 0
static int NetClSlots(int h, int lanes, int want) {
  (void)h;
  OclDev* D = g_ocl && g_ocl->ok ? g_ocl : 0;
  if( !D ) return want;
  return std::max(1, std::min(want ? want : NetClBatch::Fill(*D, lanes), NetClBatch::MaxSlots(*D)));
}
// the trainer's program for the networks to come, of about ns segments
// (want: -j's), built ahead
static void NetClWarm(const NetOpt& o, int want, int ns) {
  if( !NetClOn() ) return;
  const int nb = std::max(1, o.batch ? (o.batch+15)/16 : 4);
  NetClBatch C({}, *g_ocl);
  C.S = std::max(1, std::min(ns, NetClSlots(o.h, nb*16, want)));
  C.Build(o, nb);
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
  const int fill = std::min(NetClBatch::Fill(*D, 64), ms);
  const bool cpu = NetClBatch::Cpu(*D);
  const int lb1 = NetClBatch::DefaultLB(*D, h, 1, 64), lb = NetClBatch::DefaultLB(*D, h, fill, 64), lp = NetClBatch::DefaultLP(*D, h, lb);
  cl_program pr = cpu ? NetClBatch::CpuProgram(*D, h, e, 32) : D->Program(kNetClSrc, NetClBatch::Options(*D, h, e, 32, lb, 64, ms, NetClBatch::MaxWeights(h, e), lp), false, "net");
  if( !pr ) { fprintf(f, "        trainer kernels    do not build here\n"); return; }
  fprintf(f, "        trainer (h%d e%d, 64 lanes a step; segments at once: %d by default, up to %d; lanes a work-", h, e, fill, ms);
  if( cpu ) fprintf(f, "item: 16):\n");
  else fprintf(f, "group: %d for one segment, %d in %d group(s) for %d):\n", lb1, lb, lp, fill);
  static const std::vector<const char*> gn = {"net_quant", "net_stats", "net_fwdbwd", "net_eval", "net_wgrad", "net_wgemm", "net_update", "net_step"},
                                        cn = {"net_quant", "net_stats", "net_cwin", "net_csum", "net_update", "net_step"};
  // fwdbwd on the tensor cores, where the trainer takes it
  const bool nv = (D->type&CL_DEVICE_TYPE_GPU) && OclDevStr(D->dev, CL_DEVICE_EXTENSIONS).find("cl_nv_")!=std::string::npos;
  const int mm = cpu ? 0 : NetClBatch::Mma(*D, nv, h, e, lb, lp);
  cl_program pm = 0;
  if( mm ) {
    const std::string op = NetClBatch::Options(*D, h, e, 32, lb, 64, ms, NetClBatch::MaxWeights(h, e), lp)+" -DMMA="+std::to_string(mm);
    for( const char* k : {"asm", "__asm__"} ) if( !pm && D->ok ) pm = D->Program(kNetClSrc, op+(mm==1 ? std::string(" -DASM=")+k : ""), true, mm==1 ? "net-mma" : "net-mmae");
  }
  for( const char* nm : cpu ? cn : gn ) {
    cl_int er = CL_SUCCESS;
    cl_kernel k = p_clCreateKernel(pr, nm, &er);
    if( er!=CL_SUCCESS ) { fprintf(f, "          %-11s %s\n", nm, OclErr(er)); continue; }
    size_t wg = 0, mul = 0;
    cl_ulong lm = 0, pv = 0;
    p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof(wg), &wg, 0);
    p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_PREFERRED_WORK_GROUP_SIZE_MULTIPLE, sizeof(mul), &mul, 0);
    p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_LOCAL_MEM_SIZE, sizeof(lm), &lm, 0);
    p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_PRIVATE_MEM_SIZE, sizeof(pv), &pv, 0);
    fprintf(f, "          %-11s work-groups up to %zu (multiple %zu), local %llu B, private %llu B\n", nm, wg, mul,
            (unsigned long long)lm, (unsigned long long)pv);
    p_clReleaseKernel(k);
  }
  if( mm && !pm ) fprintf(f, "          net_fbmma   (%s) does not build here\n", mm==1 ? "bf16 mma" : "the stand-in");
  if( pm ) {
    cl_int er = CL_SUCCESS;
    if( cl_kernel k = p_clCreateKernel(pm, "net_fbmma", &er) ) {
      size_t wg = 0;
      cl_ulong lm = 0, pv = 0;
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof(wg), &wg, 0);
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_LOCAL_MEM_SIZE, sizeof(lm), &lm, 0);
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_PRIVATE_MEM_SIZE, sizeof(pv), &pv, 0);
      fprintf(f, "          net_fbmma   (%s) work-groups up to %zu, local %llu B, private %llu B\n", mm==1 ? "bf16 mma" : "the stand-in", wg,
              (unsigned long long)lm, (unsigned long long)pv);
      p_clReleaseKernel(k);
    }
  }
}

#else

static bool NetClTrainBatch(const std::vector<NetTrainer*>&, TrainWatch* = 0) { return false; }
static void NetClWarm(const NetOpt&, int, int) {}
static bool NetClOn() { return false; }
static int NetClSlots(int, int, int want) { return want; }
static bool NetClFits(const std::vector<NetTrainer*>&) { return true; }
static void NetClListKernels(OclDev*, FILE*) {}
static bool NetClAides() { return false; }
struct NetClAide : TrainAide {
  std::unique_ptr<int> C;
  bool Setup(NetTrainer*, TrainWatch*, std::atomic<TrainAide*>*) { return false; }
  bool Serve() { return false; }
  void Go(NetTrainer&, int, int, int) override {}
  bool Wait(NetTrainer&) override { return false; }
  void Quit() override {}
};

#endif
