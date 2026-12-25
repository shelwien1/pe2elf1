// net_cl.inc - the network's trainer on an OpenCL device (-d N).
//
// The whole training loop runs on the device.  The latent weights, their
// Adam moments, the weight average and the quantizer steps live in device
// buffers from the first window to the last; a window is a handful of
// launches with scalar arguments and nothing is read back until the end
// (only the loss, and the weights, at the end of the epochs that are
// printed or may stop the training).  Per window:
//   quant    the weights onto their grids, and copies of the matrices laid
//            out for the forward and the backward products
//   stats    the code-length model of each step group (once quantizing)
//   fwdbwd   forward and backward through the window, a work-group of LB
//            lanes x H rows; the activations and errors go to global
//            memory, the gradients of all but the matrices to per-lane
//            partial sums
//   wgrad    the partial sums added up, one work-item per weight, and the
//            matrices' gradients, a tiled product over the window's steps
//            and lanes (wgemm); all in a fixed order
//   update   the rate term and Adam, per weight; the weight average
//   step     the steps' gradients summed per group and their Adam update
// Sums run in a fixed order, so a device gives the same model every run;
// it is not the host's model to the last bit (other summation orders,
// exp).  Either way the model is stored as integers and decodes anywhere.
// The host runs the schedule, the final evaluation and the export.
// A GPU spends such kernels waiting for loads: its weights are loaded in
// blocks of BV and the loops over them unrolled, so many are on their way at
// once (on a CPU BV = 1, and the compiler vectorizes over the work-items).

#if GSTT_OPENCL

static const char* kNetClSrc = R"CLSRC(
// helpers with barriers must be inlined: called, some compilers (Intel's
// CPU runtime) take a slow path for every barrier
#define ACT(t, ln) ((t)*NLP+(ln))
#if BV==4
typedef float4 fv;
#define VL(i, p) vload4(i, p)
#define VSUM(a) ((a).x+(a).y+(a).z+(a).w)
#define EACH(j, n) _Pragma("unroll") for( int j = 0; j<(n); j++ )
#else
typedef float fv;
#define VL(i, p) ((p)[i])
#define VSUM(a) (a)
#define EACH(j, n) for( int j = 0; j<(n); j++ )
#endif

inline float sigm(float x) { return 1.0f/(1.0f+exp(-x)); }
inline int grp_of(int i) {
  return (i>=GB1)+(i>=GB2)+(i>=GB3)+(i>=GB4)+(i>=GB5)+(i>=GB6);
}
inline int grp_start(int g) {
  return g==0 ? 0 : g==1 ? GB1 : g==2 ? GB2 : g==3 ? GB3 : g==4 ? GB4 : g==5 ? GB5 : GB6;
}
inline int grp_end(int g) {
  return g==0 ? GB1 : g==1 ? GB2 : g==2 ? GB3 : g==3 ? GB4 : g==4 ? GB5 : g==5 ? GB6 : NP;
}

// latent -> quantized weights.  A matrix's copies for the products: QF by
// blocks of BV columns, then rows, for work-item r's row r of the forward
// one; QB by blocks of BV rows, then columns, for the backward one
__kernel void net_quant(__global const float* W, __global float* Q, __global float* QF, __global float* QB,
                    __global const float* LSX, int qon) {
  const int i = get_global_id(0);
  if( i>=NP ) return;
  const float w = W[i];
  float q = w;
  if( qon ) {
    const float s = exp2(LSX[grp_of(i)*3]);
    q = clamp(rint(w/s), -(float)QLIM, (float)QLIM)*s;
  }
  Q[i] = q;
  int o = -1, R = 0, C = 0;
  if( i>=O_ZX && i<O_ZX+H*E ) { o = O_ZX; R = H; C = E; }
  else if( i>=O_RX && i<O_RX+H*E ) { o = O_RX; R = H; C = E; }
  else if( i>=O_CX && i<O_CX+H*E ) { o = O_CX; R = H; C = E; }
  else if( i>=O_ZH && i<O_ZH+H*H ) { o = O_ZH; R = H; C = H; }
  else if( i>=O_RH && i<O_RH+H*H ) { o = O_RH; R = H; C = H; }
  else if( i>=O_CH && i<O_CH+H*H ) { o = O_CH; R = H; C = H; }
  else if( i>=O_O && i<O_O+E*H ) { o = O_O; R = E; C = H; }
  if( o>=0 ) { const int k = i-o, r = k/C, c = k-r*C; QF[o+(c/BV*R+r)*BV+c%BV] = q; QB[o+(r/BV*C+c)*BV+r%BV] = q; }
}

// per step group: the slope of the code length in |w|/step, near zero and
// beyond (zero flag + geometric magnitudes, as the host's ModelBits)
__kernel void net_stats(__global const float* Q, __global const float* LSX, __global float* STAT) {
  __local float ra[256], rz[256];
  const int g = get_group_id(0), lid = get_local_id(0), ls = get_local_size(0);
  const int a = grp_start(g), b = grp_end(g);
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

// forward and backward through window w of the lanes from lo.  Work-item
// (r, l): row r of every product for lane l of the group.  Activations go to
// global memory for wgemm; each lane's other gradients are summed in its own
// partial buffers (work-item r owns column r: no two work-items add to the
// same word).
__kernel __attribute__((reqd_work_group_size(H, LB, 1)))
void net_fwdbwd(__global const float* Q, __global const float* QF, __global const float* QB,
            __global const uchar* D, __global const short* ST, __global const uchar* IDX, __global const short* TID,
            __global float* HS, __global int* SYM, __global float* AH, __global float* AZ, __global float* AR, __global float* AC,
            __global float* ARH, __global uchar* AMK, __global float* ADY, __global float* ADZ, __global float* ADR, __global float* ADC,
            __global float* EP, __global float* VP, __global float* VBP, __global float* BP, __global float* GBP, __global float* LOSS,
            uint w, uint lo, uint n, uint cs, uint nl, float alpha) {
  const int r = get_local_id(0), l = get_local_id(1), ln = get_global_id(1);
  __local float xs[LB][E], hs[LB][H], rhs[LB][H], ys[LB][E], dys[LB][E];
  __local float dzs[LB][H], drs[LB][H], dcs[LB][H];
  __local float erb[LB][8], sbb[LB][8], lbb[LB][8], gl[LB], dgb[LB][T];
  __local int ndb[LB][8], symb[LB][T];
  const uint t0 = w*T, lane = lo+ln;
  const int TT = (int)min((uint)T, cs-t0);
  // the lane's bytes, none for a padding lane (no overflow for any n)
  const uint i0 = lane<nl ? lane*cs : 0, len = lane<nl ? min(cs, n-i0) : 0;
  // AH: the states before each step and after the last; HS: the last window's
  // end starts this one
  float h = w==0 ? 0.0f : HS[lane*H+r];
  hs[l][r] = h;
  AH[ACT(0, ln)*H+r] = h;
  const float zb = Q[O_ZB+r], rb = Q[O_RB+r], cb = Q[O_CB+r], gw = Q[O_G+r];
  float lossacc = 0, my = 0, mg = 0;
  int s = t0==0 || t0>len ? A : IDX[D[i0+t0-1]];
  for( int t = 0; t<TT; t++ ) {
    const uint i = i0+t0+t;
    const bool valid = t0+t<len;
    const int sy = valid ? D[i] : 0;
    if( !valid ) s = A;
    if( r<E ) xs[l][r] = Q[O_E+s*E+r];
    if( r==0 ) { symb[l][t] = s; SYM[ACT(t, ln)] = s; }
    s = IDX[sy];                        // the next step's
    barrier(CLK_LOCAL_MEM_FENCE);
    const int a = ACT(t, ln)*H+r;
    fv u = 0, v = 0;
    EACH(j, E/BV) { const fv x = VL(j, xs[l]); u += VL(j*H+r, QF+O_ZX)*x; v += VL(j*H+r, QF+O_RX)*x; }
    EACH(j, H/BV) { const fv x = VL(j, hs[l]); u += VL(j*H+r, QF+O_ZH)*x; v += VL(j*H+r, QF+O_RH)*x; }
    const float az = zb+VSUM(u), ar = rb+VSUM(v);
    int mk = (az>-8.0f && az<8.0f ? 1 : 0)|(ar>-8.0f && ar<8.0f ? 2 : 0);
    const float z = sigm(clamp(az, -8.0f, 8.0f)), rr = sigm(clamp(ar, -8.0f, 8.0f));
    const float rh = rr*h;
    rhs[l][r] = rh;
    barrier(CLK_LOCAL_MEM_FENCE);
    u = 0;
    EACH(j, E/BV) u += VL(j*H+r, QF+O_CX)*VL(j, xs[l]);
    EACH(j, H/BV) u += VL(j*H+r, QF+O_CH)*VL(j, rhs[l]);
    const float ac = cb+VSUM(u);
    mk |= ac>-8.0f && ac<8.0f ? 4 : 0;
    const float c = 2.0f*sigm(2.0f*clamp(ac, -8.0f, 8.0f))-1.0f;
    h = (1.0f-z)*h+z*c;
    AH[a+NLP*H] = h; AZ[a] = z; AR[a] = rr; AC[a] = c; ARH[a] = rh; AMK[a] = (uchar)mk;
    hs[l][r] = h;                       // nobody reads hs after the last barrier but its owner
    barrier(CLK_LOCAL_MEM_FENCE);
    if( r<E ) {
      u = 0;
      EACH(j, H/BV) u += VL(j*E+r, QF+O_O)*VL(j, hs[l]);
      const float y = VSUM(u);
      my = y>-8.0f && y<8.0f ? 1.0f : 0.0f;
      ys[l][r] = clamp(y, -8.0f, 8.0f);
    }
    if( r==H-1 ) {
      u = 0;
      EACH(j, H/BV) u += VL(j, Q+O_G)*VL(j, hs[l]);
      const float ga = Q[O_GB]+VSUM(u);
      mg = ga>-1.0f && ga<4.0f ? 1.0f : ga>=4.0f ? 2.0f : -2.0f;      // as the host's (train.inc)
      gl[l] = clamp(ga, -1.0f, 4.0f);
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    if( r<8 ) {
      int nd = -1;
      float er = 0, sb = 0, lb = 0;
      if( valid ) {
        const int bit = (sy>>(7-r))&1;
        nd = TID[(sy|256)>>(8-r)];
        if( nd>=0 ) {
          u = 0;
          EACH(j, E/BV) u += VL(j, Q+O_V+nd*E)*VL(j, ys[l]);
          sb = ST[(size_t)i*8+r]*(1.0f/256)*alpha;
          const float p = sigm(clamp(sb*(1.0f+gl[l])+Q[O_VB+nd]+VSUM(u), -12.0f, 12.0f));
          lb = -log2(bit ? p : 1.0f-p);
          er = p-bit;
        }
      }
      erb[l][r] = er; sbb[l][r] = sb; ndb[l][r] = nd; lbb[l][r] = lb;
    }
    barrier(CLK_LOCAL_MEM_FENCE);
    if( r<E ) {
      float dy = 0;
      EACH(b, 8) {
        const int nd = ndb[l][b];
        if( nd>=0 ) {
          dy += erb[l][b]*Q[O_V+nd*E+r];
          VP[(ln*NN+nd)*E+r] += erb[l][b]*ys[l][r];
        }
      }
      ADY[ACT(t, ln)*E+r] = dy*my;
    }
    if( r==H-1 ) {
      float dg = 0;
      for( int b = 0; b<8; b++ ) {
        dg += erb[l][b]*sbb[l][b];
        lossacc += lbb[l][b];
        if( ndb[l][b]>=0 ) VBP[ln*NN+ndb[l][b]] += erb[l][b];
      }
      dgb[l][t] = mg==1.0f || mg*dg>0.0f ? dg : 0.0f;
    }
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  if( r==H-1 ) LOSS[lane] += lossacc;
  HS[lane*H+r] = h;
  // backward; dh: this row's gradient from the later steps.  A step's
  // activations are loaded while the one after it is worked on
  float dh = 0, sz = 0, sr = 0, sc = 0, sg = 0, sgb = 0;
  int a = ACT(TT-1, ln)*H+r, ay = ACT(TT-1, ln)*E+r;
  float z = AZ[a], c = AC[a], hp = AH[a], rr = AR[a], yd = r<E ? ADY[ay] : 0.0f;
  int mk = AMK[a];
  for( int t = TT-1; t>=0; t-- ) {
    if( r<E ) dys[l][r] = yd;
    const float z1 = z, c1 = c, hp1 = hp, rr1 = rr;
    const int mk1 = mk, a1 = a;
    if( t>0 ) { a -= NLP*H; ay -= NLP*E; z = AZ[a]; c = AC[a]; hp = AH[a]; rr = AR[a]; mk = AMK[a]; if( r<E ) yd = ADY[ay]; }
    barrier(CLK_LOCAL_MEM_FENCE);
    const float dg = dgb[l][t];
    fv u = 0, v = 0;
    EACH(j, E/BV) u += VL(j*H+r, QB+O_O)*VL(j, dys[l]);
    const float dhn = dh+dg*gw+VSUM(u);
    const float dz = dhn*(c1-hp1)*z1*(1.0f-z1)*(float)(mk1&1);
    const float dc = dhn*z1*(1.0f-c1*c1)*(float)((mk1>>2)&1);
    dcs[l][r] = dc;
    dzs[l][r] = dz;
    barrier(CLK_LOCAL_MEM_FENCE);
    EACH(j, H/BV) v += VL(j*H+r, QB+O_CH)*VL(j, dcs[l]);
    const float drh = VSUM(v);
    const float dr = drh*hp1*rr1*(1.0f-rr1)*(float)((mk1>>1)&1);
    drs[l][r] = dr;
    barrier(CLK_LOCAL_MEM_FENCE);
    u = 0;
    EACH(j, H/BV) u += VL(j*H+r, QB+O_ZH)*VL(j, dzs[l])+VL(j*H+r, QB+O_RH)*VL(j, drs[l]);
    dh = dhn*(1.0f-z1)+drh*rr1+VSUM(u);
    if( r<E ) {
      u = 0;
      EACH(j, H/BV) u += VL(j*E+r, QB+O_ZX)*VL(j, dzs[l])+VL(j*E+r, QB+O_RX)*VL(j, drs[l])+VL(j*E+r, QB+O_CX)*VL(j, dcs[l]);
      EP[(ln*(A+1)+symb[l][t])*E+r] += VSUM(u);
    }
    ADZ[a1] = dz; ADR[a1] = dr; ADC[a1] = dc;
    sz += dz; sr += dr; sc += dc; sg += dg*h; sgb += dg;
    h = hp1;
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  __global float* b = BP+ln*4*H+r;
  b[0] = sz; b[H] = sr; b[2*H] = sc; b[3*H] = sg;
  if( r==0 ) GBP[ln] = sgb;
}

// the gradients of all but the matrices (net_wgemm), one work-item a weight:
// the sum of the lanes' partial sums, cleared for the next window
__kernel void net_wgrad(__global float* EP, __global float* VP, __global float* VBP, __global float* BP, __global float* GBP,
                    __global float* G) {
  const int i = get_global_id(0);
  if( i>=NP ) return;
  __global float* p;
  int st;                               // a lane's part of the sums
  if( i<O_E+(A+1)*E ) { p = EP+i-O_E; st = (A+1)*E; }
  else if( i>=O_V && i<O_V+NN*E ) { p = VP+i-O_V; st = NN*E; }
  else if( i>=O_VB && i<O_VB+NN ) { p = VBP+i-O_VB; st = NN; }
  else if( i>=O_GB ) { p = GBP; st = 1; }
  else if( i>=O_G && i<O_G+H ) { p = BP+3*H+i-O_G; st = 4*H; }
  else if( i>=O_ZB && i<O_ZB+H ) { p = BP+i-O_ZB; st = 4*H; }
  else if( i>=O_RB && i<O_RB+H ) { p = BP+H+i-O_RB; st = 4*H; }
  else if( i>=O_CB && i<O_CB+H ) { p = BP+2*H+i-O_CB; st = 4*H; }
  else return;
  float s = 0;
  for( int ln = 0; ln<NLP; ln += 8, p += 8*st ) {
    const float a = p[0], b = p[st], c = p[2*st], d = p[3*st], e = p[4*st], f = p[5*st], g = p[6*st], h = p[7*st];
    s += ((a+b)+(c+d))+((e+f)+(g+h));
    EACH(q, 8) p[q*st] = 0;
  }
  G[i] = s;
}

// the matrices' gradients, a 16 x 16 tile per work-group: dW[r][c] = sum over
// the window's (step, lane) pairs k of DL[k][r]*IN[k][c], 64 pairs at a time
// through local memory (padding lanes hold zeros).  Tiles: ZX RX CX, ZH RH
// CH, then O.
#define TS 16
__kernel __attribute__((reqd_work_group_size(TS, TS, 1)))
void net_wgemm(__global const float* Q, __global const int* SYM,
               __global const float* AH, __global const float* ARH, __global const float* ADY, __global const float* ADZ, __global const float* ADR, __global const float* ADC,
               __global float* G, int TT) {
  __local float ld[4*TS][TS+1], li[4*TS][TS+1];
  const int tx = get_local_id(0), ty = get_local_id(1);
  const int nX = (H/TS)*(E/TS), nH = (H/TS)*(H/TS);
  int tile = get_group_id(0), C, o, ddim, inx = 0;
  __global const float* DL;
  __global const float* IN = AH;
  if( tile<3*nX ) {
    const int m = tile/nX;
    tile -= m*nX; C = E; ddim = H; inx = 1;
    o = m==0 ? O_ZX : m==1 ? O_RX : O_CX; DL = m==0 ? ADZ : m==1 ? ADR : ADC;
  } else if( tile<3*nX+3*nH ) {
    tile -= 3*nX;
    const int m = tile/nH;
    tile -= m*nH; C = H; ddim = H;
    o = m==0 ? O_ZH : m==1 ? O_RH : O_CH; DL = m==0 ? ADZ : m==1 ? ADR : ADC; IN = m==2 ? ARH : AH;
  } else {
    tile -= 3*nX+3*nH; C = H; ddim = E; o = O_O; DL = ADY; IN = AH+NLP*H;     // the states after each step
  }
  const int tc = C/TS, r0 = (tile/tc)*TS, c0 = (tile%tc)*TS;
  const int K = TT*NLP;                 // a multiple of 16
  float4 acc = 0;
  for( int k0 = 0; k0<K; k0 += 4*TS ) {
    float dv[4], iv[4];
    EACH(q, 4) {
      const int a = k0+q*TS+ty;
      dv[q] = iv[q] = 0;
      if( a<K ) { dv[q] = DL[a*ddim+r0+tx]; iv[q] = inx ? Q[O_E+SYM[a]*E+c0+tx] : IN[a*H+c0+tx]; }
    }
    EACH(q, 4) { ld[q*TS+ty][tx] = dv[q]; li[q*TS+ty][tx] = iv[q]; }
    barrier(CLK_LOCAL_MEM_FENCE);
    EACH(q, TS) acc += (float4)(ld[q*4][ty], ld[q*4+1][ty], ld[q*4+2][ty], ld[q*4+3][ty])*(float4)(li[q*4][tx], li[q*4+1][tx], li[q*4+2][tx], li[q*4+3][tx]);
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  G[o+(r0+ty)*C+c0+tx] = (acc.x+acc.y)+(acc.z+acc.w);
}

// the rate term and Adam, per weight; the weight average.  GSE: each
// weight's part of its group's step gradient
__kernel void net_update(__global float* W, __global const float* Q, __global float* M, __global float* V,
                     __global float* AVG, __global const float* G, __global float* GSE,
                     __global const float* LSX, __global const float* STAT,
                     float lr, float bc1, float bc2, float rate, int qon, int ema_mode, float ema, float wd) {
  const int i = get_global_id(0);
  if( i>=NP ) return;
  const int g = grp_of(i);
  float w = W[i], gr = G[i], gs = 0;
  if( qon ) {
    const float s = exp2(LSX[g*3]), is = 1.0f/s;
    gs = gr*(Q[i]-w)*0.693147f;
    if( rate>0 ) {
      const float x = w*is, sl = (fabs(x)<1.0f ? STAT[g*2] : STAT[g*2+1])*rate;
      gr += (x>0 ? sl : -sl)*is;
      gs -= sl*fabs(x)*0.693147f;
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
__kernel void net_step(__global const float* GSE, __global float* LSX, float lr, float bc1, float bc2) {
  __local float red[256];
  const int g = get_group_id(0), lid = get_local_id(0), ls = get_local_size(0);
  float s = 0;
  for( int i = grp_start(g)+lid; i<grp_end(g); i += ls ) s += GSE[i];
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

// The device side of one trainer: the buffers, the kernels, the loop.
struct NetCl {
  NetTrainer& T;
  OclDev& D;
  int LB = 4, NLP = 0, NP = 0, NLA = 0;   // lanes of a work-group, of a step (padded), weights, all lanes (padded)
  int off[NT_N] = {};                     // tensor offsets in the flat buffers, by step group
  int gb[NT_GRPS+1] = {};                 // group boundaries
  cl_kernel kq = 0, kst = 0, kfb = 0, kwg = 0, kgm = 0, kup = 0, kstep = 0;
  std::vector<cl_mem> bufs;
  cl_mem W = 0, Q = 0, QF = 0, QB = 0, M = 0, V = 0, AVG = 0, G = 0, GSE = 0, LSX = 0, STAT = 0;
  cl_mem Dd = 0, ST = 0, IDX = 0, TID = 0, SYM = 0;
  cl_mem HS = 0, AH = 0, AZ = 0, AR = 0, AC = 0, ARH = 0, AMK = 0, ADY = 0, ADZ = 0, ADR = 0, ADC = 0;
  cl_mem EP = 0, VP = 0, VBP = 0, BP = 0, GBP = 0, LOSS = 0;

  NetCl(NetTrainer& t, OclDev& d) : T(t), D(d) {}
  ~NetCl() {
    for( cl_kernel k : {kq, kst, kfb, kwg, kgm, kup, kstep} ) if( k ) p_clReleaseKernel(k);
    for( cl_mem m : bufs ) if( m ) p_clReleaseMemObject(m);
  }
  cl_mem Buf(size_t bytes) { cl_mem m = D.Buf(CL_MEM_READ_WRITE, bytes); bufs.push_back(m); return m; }
  cl_mem Zeros(size_t bytes) {
    cl_mem m = Buf(bytes);
    std::vector<byte> z(bytes, 0);
    D.Write(m, z.data(), bytes);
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
  // lanes per work-group: 4 share each weight read on a CPU; a GPU gets a
  // work-group per lane, to spread over its compute units
  static int DefaultLB(const OclDev& D, int h) {
    int lb = (D.type&CL_DEVICE_TYPE_GPU) ? 1 : std::max(1, std::min(4, 256/h));
    if( const char* e = getenv("GSTT2_CL_LB") ) lb = std::max(1, atoi(e));
    if( size_t(h)*lb>D.maxwg ) lb = std::max(1, int(D.maxwg/size_t(h)));
    return lb;
  }
  // the program's options: the shapes and the offsets
  static std::string Options(const OclDev& D, const NetShape& s, int T, int LB, int NLP, const int* off, const int* gb, int NP) {
    static const char* on[NT_N] = {"O_E", "O_ZX", "O_RX", "O_CX", "O_ZH", "O_RH", "O_CH", "O_O", "O_V", "O_G",
                                   "O_ZB", "O_RB", "O_CB", "O_VB", "O_GB"};
    std::string o = "-cl-std=CL1.2 -DH="+std::to_string(s.h)+" -DE="+std::to_string(s.e)+" -DT="+std::to_string(T)+
                    " -DLB="+std::to_string(LB)+" -DNLP="+std::to_string(NLP)+" -DNN="+std::to_string(std::max(1, s.nn))+
                    " -DA="+std::to_string(s.A)+" -DNP="+std::to_string(NP)+" -DQLIM="+std::to_string(int(NET_QLIM))+
                    " -DBV="+((D.type&CL_DEVICE_TYPE_GPU) || getenv("GSTT2_CL_BV") ? "4" : "1");
    for( int k = 0; k<NT_N; k++ ) o += std::string(" -D")+on[k]+"="+std::to_string(off[k]);
    for( int g = 1; g<NT_GRPS; g++ ) o += " -DGB"+std::to_string(g)+"="+std::to_string(gb[g]);
    return o;
  }

  bool Setup() {
    const NetShape& s = T.sh;
    if( s.e>s.h ) { say("gstt2: opencl: the trainer's kernels need e <= h\n"); return false; }
    if( size_t(s.h)>D.maxwg ) { say("gstt2: opencl: work-groups of %d needed, the device runs %zu\n", s.h, D.maxwg); return false; }
    LB = DefaultLB(D, s.h);
    NLP = T.nb*16;                               // LB is 1, 2 or 4
    NLA = T.ns*NLP;
    NP = Layout(s, off, gb);
    cl_program pr = D.Program(kNetClSrc, Options(D, s, T.o.T, LB, NLP, off, gb, NP), false, "net");
    if( !pr ) return false;
    kq = D.Kernel(pr, "net_quant", 0); kst = D.Kernel(pr, "net_stats", 256); kfb = D.Kernel(pr, "net_fwdbwd", size_t(s.h)*LB);
    kwg = D.Kernel(pr, "net_wgrad", 0); kgm = D.Kernel(pr, "net_wgemm", 256); kup = D.Kernel(pr, "net_update", 0); kstep = D.Kernel(pr, "net_step", 256);
    if( !D.ok ) return false;
    const size_t F = sizeof(float), np = size_t(NP);
    std::vector<float> flat(np);
    auto pack = [&](std::vector<float> NetTrainer::Ten::* f) {
      for( int k = 0; k<NT_N; k++ ) memcpy(&flat[off[k]], (T.P[k].*f).data(), T.P[k].w.size()*F);
    };
    W = Buf(np*F); pack(&NetTrainer::Ten::w); D.Write(W, flat.data(), np*F);
    Q = Zeros(np*F); QF = Zeros(np*F); QB = Zeros(np*F); M = Zeros(np*F); V = Zeros(np*F); AVG = Zeros(np*F); G = Zeros(np*F); GSE = Zeros(np*F);
    LSX = Zeros(NT_GRPS*3*F); STAT = Zeros(NT_GRPS*2*F);
    Dd = Buf(T.n); D.Write(Dd, T.d, T.n);
    ST = Buf(size_t(T.n)*8*sizeof(short)); D.Write(ST, T.st, size_t(T.n)*8*sizeof(short));
    IDX = Buf(256); D.Write(IDX, T.tree.sym, 256);
    TID = Buf(256*sizeof(short)); D.Write(TID, T.tree.id, 256*sizeof(short));
    const size_t L = size_t(NLP), Tw = size_t(T.o.T), h = size_t(s.h), e = size_t(s.e), nn = size_t(std::max(1, s.nn));
    HS = Zeros(size_t(NLA)*h*F);
    SYM = Zeros(Tw*L*sizeof(int)); AH = Zeros((Tw+1)*L*h*F);
    for( cl_mem* m : {&AZ, &AR, &AC, &ARH, &ADZ, &ADR, &ADC} ) *m = Zeros(Tw*L*h*F);
    AMK = Zeros(Tw*L*h);
    ADY = Zeros(Tw*L*e*F); BP = Zeros(L*4*h*F); GBP = Zeros(L*F);
    EP = Zeros(L*size_t(s.A+1)*e*F); VP = Zeros(L*nn*e*F); VBP = Zeros(L*nn*F); LOSS = Zeros(size_t(NLA)*F);
    return D.ok;
  }

  // the latent weights (and the average, the steps) back into the trainer
  bool Pull(bool avg) {
    const size_t F = sizeof(float);
    std::vector<float> flat(NP);
    if( !D.Read(W, flat.data(), NP*F) ) return false;
    for( int k = 0; k<NT_N; k++ ) memcpy(T.P[k].w.data(), &flat[off[k]], T.P[k].w.size()*F);
    if( avg ) {
      if( !D.Read(AVG, flat.data(), NP*F) ) return false;
      for( int k = 0; k<NT_N; k++ ) T.P[k].avg.assign(flat.begin()+off[k], flat.begin()+off[k]+T.P[k].w.size());
    }
    float lsx[NT_GRPS*3];
    if( !D.Read(LSX, lsx, sizeof(lsx)) ) return false;
    for( int g = 0; g<NT_GRPS; g++ ) for( int m = 0; kStepGrp[g][m]>=0; m++ ) T.P[kStepGrp[g][m]].ls = lsx[g*3];
    return true;
  }
  bool PushSteps() {
    float lsx[NT_GRPS*3] = {};
    for( int g = 0; g<NT_GRPS; g++ ) lsx[g*3] = T.P[kStepGrp[g][0]].ls;
    return D.Write(LSX, lsx, sizeof(lsx));
  }

  bool Train(double t0) {
    const NetOpt& o = T.o;
    const int steps = T.nw*T.ns;
    const long tot = long(o.epochs)*steps;
    long it = 0;
    const size_t np = size_t(NP), h = size_t(T.sh.h), he = h/16*(size_t(T.sh.e)/16);
    const size_t ntiles = 4*he+3*(h/16)*(h/16);                 // net_wgemm's: ZX RX CX and O, ZH RH CH
    const uint n = T.n, cs = T.cs, nl = uint(T.nl);
    int ema_started = 0;
    std::vector<float> loss(NLA);
    const std::vector<float> zero(NLA, 0.f);
    for( int E = 0; E<o.epochs && D.ok; E++ ) {
      for( int q = 0; q<steps && D.ok; q++, it++ ) {
        const int w = q/T.ns, lo = q%T.ns*NLP;
        const double fr = double(it)/tot;
        if( !T.qon && fr>=o.qf ) {
          if( !Pull(false) ) return false;
          T.StartQuant();
          if( !PushSteps() ) return false;
        }
        T.Schedule(fr);
        const int qon = T.qon ? 1 : 0;
        D.Run(kq, "quant", np, 0, {W, Q, QF, QB, LSX, qon});
        if( qon && T.lamt>0 ) D.Run(kst, "stats", NT_GRPS*256, 256, {Q, LSX, STAT});
        const uint TT = std::min<uint>(uint(o.T), cs-uint(w)*o.T);
        const float alpha = T.alpha;
        D.Run2(kfb, "fwdbwd", h, size_t(NLP), h, size_t(LB),
               {Q, QF, QB, Dd, ST, IDX, TID, HS, SYM, AH, AZ, AR, AC, ARH, AMK, ADY, ADZ, ADR, ADC,
                EP, VP, VBP, BP, GBP, LOSS, uint(w), uint(lo), n, cs, nl, alpha});
        D.Run(kwg, "wgrad", np, 0, {EP, VP, VBP, BP, GBP, G});
        D.Run2(kgm, "wgemm", ntiles*16, 16, 16, 16, {Q, SYM, AH, ARH, ADY, ADZ, ADR, ADC, G, int(TT)});
        const float lr = o.lr*NetTrainer::LrScale(it, fr);
        const float bc1 = 1-powf(0.9f, float(it+1)), bc2 = 1-powf(0.999f, float(it+1));
        const float rate = qon ? T.lamt*0.693147f/steps : 0.f;
        const int ema_mode = o.ema>0 && fr>0.8 ? (ema_started++ ? 2 : 1) : 0;
        const float ema = o.ema, wd = o.wd;
        D.Run(kup, "update", np, 0, {W, Q, M, V, AVG, G, GSE, LSX, STAT, lr, bc1, bc2, rate, qon, ema_mode, ema, wd}, q%8==7 ? qword(it+1) : 0);
        if( qon ) D.Run(kstep, "step", NT_GRPS*256, 256, {GSE, LSX, lr, bc1, bc2});
        if( q%8==7 ) D.Flush();
      }
      // the loss, and the weights for the model's size, in the epochs that
      // need them
      if( T.Prints(E) || T.Checks(E) ) {
        if( !D.Read(LOSS, loss.data(), loss.size()*sizeof(float)) ) return false;
        double s = 0;
        for( float x : loss ) s += x;
        if( T.qon ) { if( !Pull(false) ) return false; T.Quantize(); }
        if( T.EpochEnd(E, s/8, t0) ) { T.wins = it; g_prog.DevEnd(qword(it)); return true; }
      }
      // blocking, whether the loss was read or not: the queue holds one epoch
      D.Write(LOSS, zero.data(), zero.size()*sizeof(float));
    }
    if( !D.ok ) return false;
    T.wins = it;
    if( !Pull(ema_started>0) ) return false;
    if( !ema_started ) for( auto& t : T.P ) t.avg.clear();
    g_prog.DevEnd(qword(it));
    return true;
  }
};

static bool NetClTrain(NetTrainer& T) {
  if( !ClReopen(DEV_TRAIN) ) return false;       // (a device that failed before: opened again)
  OclDev* d = g_ocl;
  // the device keeps its own copy: a failure part-way leaves the trainer's
  // weights as they were, and the host trains from the start
  std::vector<std::vector<float>> w0(NT_N);
  for( int k = 0; k<NT_N; k++ ) w0[k] = T.P[k].w;
  const double t0 = wall();
  bool ok = false;
  // a device that fails part-way is opened again, and trains from the start
  for( bool again = false; ClReopen(DEV_TRAIN); again = true ) {
    if( again ) {
      for( int j = 0; j<NT_N; j++ ) { T.P[j].w = w0[j]; T.P[j].avg.clear(); }
      T.qon = false;
      say("gstt2: opencl: the training starts again\n");
      g_prog.Restart();
    }
    NetCl C(T, *d);
    ok = C.Setup() && C.Train(t0);
    if( ok || d->ok ) break;
    g_fails[DEV_TRAIN]++;
  }
  if( !ok ) {
    say("gstt2: opencl: training on the host instead\n");
    for( int k = 0; k<NT_N; k++ ) { T.P[k].w = w0[k]; T.P[k].avg.clear(); }
    T.qon = false;
  }
  return ok;
}

// gstt2 l -v: the trainer's kernels built on a device for the default
// network over a 256-symbol alphabet, and what each gets of the device
static void NetClListKernels(OclDev* D, FILE* f) {
  NetShape s;
  s.A = 256; s.nn = 255;
  int off[NT_N], gb[NT_GRPS+1];
  const int np = NetCl::Layout(s, off, gb), lb = NetCl::DefaultLB(*D, s.h);
  cl_program pr = D->Program(kNetClSrc, NetCl::Options(*D, s, 32, lb, 64, off, gb, np), false, "net");
  if( !pr ) { fprintf(f, "        trainer kernels    do not build here\n"); return; }
  fprintf(f, "        trainer (h%d e%d, 64 lanes, %d per work-group):\n", s.h, s.e, lb);
  static const char* names[] = {"net_quant", "net_stats", "net_fwdbwd", "net_wgrad", "net_wgemm", "net_update", "net_step"};
  for( const char* nm : names ) {
    cl_int e = CL_SUCCESS;
    cl_kernel k = p_clCreateKernel(pr, nm, &e);
    if( e!=CL_SUCCESS ) { fprintf(f, "          %-11s %s\n", nm, OclErr(e)); continue; }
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

static bool NetClTrain(NetTrainer&) { return false; }
static void NetClListKernels(OclDev*, FILE*) {}

#endif
