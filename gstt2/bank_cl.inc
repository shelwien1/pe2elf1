// bank_cl.inc - the bank and the network's inference on an OpenCL device:
// decoding, encoding and costing a segment.  The device's results are the
// host's (bank.inc) bit for bit.
//
// An epoch is two launches:
//   bk_code  a work-group per lane codes the epoch's bytes.  The shared
//            models do not change meanwhile, so all 15 nodes of a half byte
//            are predicted at once, before its first bit is known: the
//            group waits for memory a few times per half byte instead of per
//            bit.  What the lane adds to the shared counts and gradients
//            goes out as atomic sums.
//   bk_upd   applies the sums, a work-item per entry, in any order.
// Nothing is read back until the segment is done.
//
// In bk_code the work-items share the lane's work by tasks (a context's
// nodes, a weight set's products, a row of the network): a stage's tasks are
// numbered from 0, and work-item i does i, i+W, ...; OFF spreads small
// stages over the group's warps.  Global loads that do not depend on each
// other are issued together, before anything uses them, and the network's
// products run while the slots load.

#if GSTT_OPENCL

static const char* kBankClSrc = R"CLSRC(
#pragma OPENCL EXTENSION cl_khr_global_int32_base_atomics : enable
#pragma OPENCL EXTENSION cl_khr_global_int32_extended_atomics : enable
#pragma OPENCL EXTENSION cl_khr_byte_addressable_store : enable
typedef long i64;
#define CLZ(x) ((uint)clz((uint)(x)))
#define SHARED_FN inline
inline uint bk_rate(uint k) { return 131072/(2*k+1); }
SHARED_CODE

#define MAPK (MAPN+RUNN)                // a context's map and run entries
#define MAPS (MAPN+2*RUNN)              // and their st's: a run entry's by the bit it expects
#define KP2 (KP/2)                      // the first layer's inputs, in pairs
#define LOC barrier(CLK_LOCAL_MEM_FENCE)
#define ALL barrier(CLK_LOCAL_MEM_FENCE|CLK_GLOBAL_MEM_FENCE)
#define OFF(o) ((lid+W-(o)%W)%W)
#define TASKS(q, n, o) for( int q = OFF(o); q<(n); q += W )
// a short loop, unrolled for a GPU's widths: what it indexes then stays in registers
#if W<32
#define EACH(q, n) for( int q = 0; q<(n); q++ )
#define EACH2(q, n) for( int q = 0; q<(n); q++ )
#else
#define EACH(q, n) _Pragma("unroll") for( int q = 0; q<(n); q++ )
// and by two: fewer loads in flight, fewer registers
#define EACH2(q, n) _Pragma("unroll 2") for( int q = 0; q<(n); q++ )
#endif
#define CODE8(p) ((CODE[(p)>>2]>>(8*((p)&3)))&255)

// gradients, in pairs: one 64-bit sum, the low half's borrow taken back by
// the reader, or two of 32
#ifdef cl_khr_int64_base_atomics
#pragma OPENCL EXTENSION cl_khr_int64_base_atomics : enable
#define GADD(p, a, b) atom_add((__global long*)(GR+(p)*2), (long)(((ulong)(uint)(b)<<32)+(ulong)(long)(a)))
#define GLO(p) (GR[(p)*2])
#define GHI(p) (GR[(p)*2+1]+(GR[(p)*2]<0))
#else
#define GADD(p, a, b) atomic_add(GR+(p)*2, a); atomic_add(GR+(p)*2+1, b)
#define GLO(p) (GR[(p)*2])
#define GHI(p) (GR[(p)*2+1])
#endif

typedef struct {
  i64 mh[3], mo, mg, gb, mv;            // the network's multipliers
  uint n, cs, nl, R;
  int K, S, B, lr, lr2, net, mode;      // mode 0: cost, 1: encode, 2: decode
  int dump, i2, rows;
  uint so[8];                           // the first row of each weight set
} Par;
typedef struct { uint seed, f[3], m[3], off, bits, pad[3]; } Ctx;
typedef struct {
  uint b1, b5, b9, b13, w0, w1, w2, wl, ls, fi;       // the last 16 bytes, the fields
  uint mlen[MAXM], mt[MAXM], mb[MAXM], cand[MAXM];
  uint last, x1, x2, x, sp, se;         // the last byte; the arithmetic coder, its place and end in the code
  ulong cost;                           // bits, in 1/65536
  int g, pad[3];
  int zs[2*H];                          // the network's products with its state
  short y[E];
  char h[H];
} Lane;
// 8- and 16-bit values are stored one by one and loaded by words
typedef union { short s[16*KP]; int i[16*KP2]; } Inputs;
typedef union { char c[H]; int i[H/4]; } State;            // -128..127
typedef union { short s[E]; int i[E/2]; } Code;
typedef union { uchar c[16*8]; uint i[16*2]; } Conf;
// the matches: one work-item keeps them, in local memory (they cost every
// work-item registers otherwise)
typedef struct { uint len[MAXM], t[MAXM], b[MAXM], cand[MAXM], sy[MAXM], v[MAXM][5], b1, b5, b9, b13; } Match;

inline uint swap4(uint x) { return as_uint(as_uchar4(x).wzyx); }
// the four bytes that end at position p, the last one highest
inline uint tail4(uint hi, uint lo, uint p) { return (uint)((((ulong)hi<<32)|lo)>>(8*((p&3)+1))); }
// products of pairs
inline int dot2(int a, int b) { return (int)(short)a*(short)b+(a>>16)*(b>>16); }
inline int dot8(int4 a, int4 b) { return dot2(a.x, b.x)+dot2(a.y, b.y)+dot2(a.z, b.z)+dot2(a.w, b.w); }
// z plus the products of 8 weights with 8 values of the state
#ifdef DP2A
inline int hdot8(int z, int4 w, int2 h) {
  DP2A("dp2a.lo.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(w.x), "r"(h.x), "r"(z));
  DP2A("dp2a.hi.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(w.y), "r"(h.x), "r"(z));
  DP2A("dp2a.lo.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(w.z), "r"(h.y), "r"(z));
  DP2A("dp2a.hi.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(w.w), "r"(h.y), "r"(z));
  return z;
}
#else
inline int hdot4(int a, int b, int h) { return (short)a*(char)h+(a>>16)*(char)(h>>8)+(short)b*(char)(h>>16)+(b>>16)*(h>>24); }
inline int hdot8(int z, int4 w, int2 h) { return z+hdot4(w.x, w.y, h.x)+hdot4(w.z, w.w, h.y); }
#endif
inline int clip(int x, int l) { return x<-l ? -l : x>l ? l : x; }
// a slot's use count
inline uint used(uint w0, uint w1) { return w0 ? (w1>>2)&1023 : 0; }
// node nd of a half byte: its depth, its number in the byte's tree
inline uint depth(uint nd) { return 31-CLZ(nd); }
inline uint treenode(uint c0, uint nd, uint dd) { return (c0<<dd)|(nd&((1u<<dd)-1)); }
inline uint slotkey(uint hit, uint rec, uint hf, uint y) { return (hit<<30)|(1u<<29)|(rec<<9)|(hf<<8)|y; }
// the confidence set's row: the classes of contexts 2-6, a byte each
inline uint confrow(__local const Conf* cf, uint nd) { return (((cf->i[nd*2]*0x40100401u)>>24)<<2)|(cf->i[nd*2+1]&3); }
// the row of set s for the node at tree node cn, bit bt; cr: the confidence set's
inline uint rowof(uint s, uint cn, uint bt, uint c1, uint c2, uint rc, uint cr) {
  return s==0 ? cn : s==2 ? cr : (s==1 ? c1 : s==3 ? c2 : rc)*8+bt;
}
// the network's part of a node's logit
inline int vdot(__global const int* NV, __global const i64* NC, i64 mv, __local const Code* ly, int id) {
  int z = 0;
  EACH2(a, E/8) z += dot8(vload4(0, NV+id*(E/2)+a*4), vload4(0, ly->i+a*4));
  return (int)((mv*z+NC[id])>>NETF);
}

#ifdef PROF
// GSTT2_CL_PROF: NVIDIA's clock as work-item 0 sees it, by phase.  A phase
// ends at a barrier (or where the half byte's updates end, for its own).
#define CLOCK(c) PROF volatile("mov.u32 %0, %%clock;" : "=r"(c))
#define TICK(k) if( lid==0 ) { uint c_; CLOCK(c_); lpf[k] += c_-pc; pc = c_; }
#else
#define TICK(k)
#endif

__kernel __attribute__((reqd_work_group_size(W, 1, 1)))
void bk_code(const Par P, __global Lane* LS, __constant Ctx* CX, __global uchar* D8, __global const uint* CODE, __global uchar* OUT, __global short* DUMP,
             __global const uint* TAB, __global uint* ACC, __global const short* MST, __global uint* MACC,
             __global const int* WS, __global const int* W2, __global int* GR, __global int* G2, __global uint* CNT, __global const ushort* APM, __global uint* AACC,
             __global const uint* MHT, __global ushort* I1, __global ushort* I2,
             __global const ushort* SQ, __global const short* ST, __global const ushort* PQ, __global const ushort* NQ, __global const short* SGT,
             __global const short* TID, __global const char* FORCE, __global const uchar* SYM,
             __global const i64* NX, __global const int* NH, __global const int* NO, __global const int* NV, __global const i64* NC,
             __global uint* RS, __global ushort* RT, __global uint* RY, __global uint* RA, __global uint* RM, __global ulong* PRF,
             uint t0, uint eb, uint ep) {
  __local Inputs lx;                    // by node, the first layer's inputs
  __local State lh, lrh;
  __local Code ly;
  __local Conf lcf;
  __local int lps[BLKS*15], lo2[16*8], lpo[16*8], lpr[16], lsb[16], lzn[16], lai[16*3], lrw[16*8], lz[H], lzs[2*H], lsum[2*H], lg[1];
  __local uint lmi[16*MAXK];            // by node and context: the map entry (bit 31: used)<<16, the run entry*2 + its bit (0: none)
  __local uint lF[F_N], lnib[1], li[16], lzz[1];
  __local Match lm;
  __local Lane st;                      // the lane's state, but for what is below
  __global const uint* D32 = (__global const uint*)D8;
  const int lid0 = get_local_id(0), lid = lid0;
  const uint b = get_group_id(0);
  const int K = P.K, S = P.S;
  const uint i0 = b*P.cs, len = min(P.cs, P.n-i0);
  __global uint* const CN = CNT+(ep&1)*P.rows;
  uint y = LS[b].last, c1 = LS[b].b1&255, c2 = (LS[b].b1>>8)&255, c3 = (LS[b].b1>>16)&255;
  // the matches: work-item 32 keeps them
  if( lid==32%W ) {
    lm.b1 = LS[b].b1; lm.b5 = LS[b].b5; lm.b9 = LS[b].b9; lm.b13 = LS[b].b13;
    EACH(m, MAXM) {
      lm.len[m] = LS[b].mlen[m]; lm.t[m] = LS[b].mt[m]; lm.b[m] = LS[b].mb[m]; lm.cand[m] = LS[b].cand[m];
      lm.sy[m] = 0;
      EACH(j, 5) lm.v[m][j] = 0;
      // what the byte before would have loaded
      if( lm.len[m] ) lm.sy[m] = D8[lm.b[m]+lm.t[m]];
      else if( lm.cand[m] ) {
        const uint q = lm.cand[m]-1, w = (q%P.nl*P.cs+q/P.nl)>>2;
        EACH(j, 5) lm.v[m][j] = D32[w>j ? w-j : 0];
      }
    }
  }
  uint x1 = 0, x2 = 0, xc = 0, sp = 0;
  if( lid==0 ) {
    st = LS[b];
    x1 = st.x1; x2 = st.x2; xc = st.x; sp = st.sp; lg[0] = st.g;
  }
  TASKS(q, H, 0) lh.c[q] = LS[b].h[q];
  TASKS(q, E, 0) ly.s[q] = LS[b].y[q];
  TASKS(q, 2*H, 0) lzs[q] = LS[b].zs[q];
  TASKS(q, 16*KP2, 0) lx.i[q] = q%KP2==K+MAXM/2 ? 77 : 0;
  uint hh[PC], s0[PC], h0[PC], ru[PC];
  EACH(p, PC) hh[p] = s0[p] = h0[p] = ru[p] = 0;
  if( lid==0 ) lzz[0] = 0;
#ifdef PROF
  __local uint lpf[8];                  // the phases' cycles, and the bytes
  uint pc = 0;
  if( lid==0 ) { EACH(k, 8) lpf[k] = 0; CLOCK(pc); }
#endif
  LOC;
  for( uint u = 0; u<eb; u++ ) {
    // this work-item's contexts: a quarter of the nodes of each
    int ck[PC], cq[PC];
    EACH(p, PC) { const int q = lid+p*W, k = q>>2; ck[p] = k<K ? k : -1; cq[p] = q&3; }
    const uint t = t0+u, i = i0+t, rec = b*(uint)P.B+u;
    if( t>=len ) { if( lid==0 ) RY[rec] = 0; continue; }
#ifdef PROF
    if( lid==0 ) lpf[7]++;
#endif
    // ---- the fields, from the last byte ----
    const uint ch = y, sy3 = P.net && t ? SYM[ch]*3 : 0;
    if( t ) { c3 = c2; c2 = c1; c1 = ch; }
    if( lid==0 ) {
      if( t ) {
        const uint lc = ch>='A' && ch<='Z' ? ch+32 : ch, o1 = st.b1&255, o2 = st.b1&0xFFFF, fi = st.fi;
        const uint n1 = ((fi<<8)|ch)&0xFFFF, n2 = ((fi>>8)&0xFF00)|ch, o = (o1<<8)|ch;
        uint a = u ? li[ch&15] : I1[b*256+ch]|(P.i2 ? (uint)I2[(size_t)b*65536+o]<<16 : 0);
        // entries written since: a byte before (what li's loader left out), and now
        if( u && ch==((st.b1>>8)&255) ) a = (a&0xFFFF0000u)|st.pad[0];
        if( u && o==((st.b1>>8)&0xFFFF) ) a = (a&0xFFFFu)|((uint)st.pad[1]<<16);
        if( t>1 ) { I1[b*256+o1] = (ushort)n1; if( ch==o1 ) a = (a&0xFFFF0000u)|n1; }
        if( t>2 && P.i2 ) { I2[(size_t)b*65536+o2] = (ushort)n2; if( o==o2 ) a = (a&0xFFFFu)|(n2<<16); }
        st.pad[0] = t>1 ? n1 : 0; st.pad[1] = t>2 && P.i2 ? n2 : 0;
        st.fi = a;
        st.b5 = (st.b5<<8)|(st.b1>>24); st.b1 = (st.b1<<8)|ch;
        if( (lc>='a' && lc<='z') || ch>=128 ) { st.w0 = bk_word(st.w0, lc); if( st.wl<15 ) st.wl++; }
        else { if( st.w0 ) { st.w2 = st.w1; st.w1 = st.w0; } st.w0 = 0; st.wl = 0; }
        if( ch==10 ) st.ls = t;
      }
      lF[F_B1] = st.b1; lF[F_B5] = st.b5; lF[F_W0] = st.w0; lF[F_W1] = st.w1; lF[F_W2] = st.w2; lF[F_I] = st.fi; lF[F_LANE] = b+1;
      lF[F_CL] = t ? min(t-st.ls, 255u)|(st.wl<<8) : 0;
      uint r = 0, rp = 0;
      if( P.R ) {
        const uint R = P.R;
        r = (t>=R ? D8[i-R] : 0)|((uint)(t>=R-1 ? D8[i-R+1] : 0)<<8)|((uint)(t>=R+1 ? D8[i-R-1] : 0)<<16)|((uint)(t>=2*R ? D8[i-2*R] : 0)<<24);
        rp = (t>=3*R ? D8[i-3*R] : 0)|((i%R)<<8);
      }
      lF[F_R] = r; lF[F_RP] = rp;
    }
    // ---- the matches ----
    if( lid==32%W ) {
      uint b1 = lm.b1, b5 = lm.b5, b9 = lm.b9, b13 = lm.b13;
      if( t ) { b13 = (b13<<8)|(b9>>24); b9 = (b9<<8)|(b5>>24); b5 = (b5<<8)|(b1>>24); b1 = (b1<<8)|ch; }
      lm.b1 = b1; lm.b5 = b5; lm.b9 = b9; lm.b13 = b13;
      EACH(m, MAXM) {
        const uint ml = m ? ML1 : ML0;
        uint len = lm.len[m], mt = lm.t[m], mb = lm.b[m];
        if( t ) {
          if( len ) { if( lm.sy[m]==ch ) { mt++; len = len<400 ? len+1 : 400; } else len = 0; }
          if( !len && lm.cand[m] ) {
            const uint q = lm.cand[m]-1, qt = q/P.nl, qb = (q-qt*P.nl)*P.cs, qp = qb+qt;
            const uint e0 = tail4(lm.v[m][0], lm.v[m][1], qp)^swap4(b1), e1 = tail4(lm.v[m][1], lm.v[m][2], qp)^swap4(b5);
            const uint e2 = tail4(lm.v[m][2], lm.v[m][3], qp)^swap4(b9), e3 = tail4(lm.v[m][3], lm.v[m][4], qp)^swap4(b13);
            uint z = e0 ? CLZ(e0)>>3 : e1 ? 4+(CLZ(e1)>>3) : e2 ? 8+(CLZ(e2)>>3) : e3 ? 12+(CLZ(e3)>>3) : 16;
            z = min(z, min(qt+1, t));
            if( z>=ml ) { len = z; mt = qt+1; mb = qb; }
          }
          if( len && (mt>=P.cs || mb+mt>=P.n || (mt>=t0 && (mb!=i0 || mt>=t))) ) len = 0;
        }
        uint x = bk_mix((uint)m, b1);
        if( ml==8 ) x = bk_mix(x, b5);
        x = t>=ml ? bk_mhash(x)>>(32-MHB) : ~0u;
        RM[rec*MAXM+m] = x;
        lm.cand[m] = t>=ml && !len ? MHT[((uint)m<<MHB)+x] : 0;
        lm.sy[m] = len ? D8[mb+mt] : 0;
        lm.len[m] = len; lm.t[m] = mt; lm.b[m] = mb;
      }
    }
    // ---- the network's gates: its products with the state are ready ----
    if( P.net && t ) TASKS(q, 2*H, 0) {
      const int g = q>=H, r = q-g*H;
      const int a = (int)clamp((NX[(sy3+g)*H+r]+P.mh[g]*lzs[q])>>NETF, (i64)-256, (i64)255);
      const int v = SGT[a+256];
      if( g ) lrh.c[r] = (char)((v*lh.c[r]+128)>>8); else lz[r] = v;
    }
    LOC;
    TICK(0);
    const uint rc = lF[F_R]&255;
    if( P.mode!=2 ) y = D8[i];
    uint c0 = 1;
    ulong win = 0;
    for( uint hf = 0; hf<2; hf++ ) {
      // Registers.  What a work-item computes from its number would otherwise
      // be computed once and held through the epoch, with every address that
      // derives from it: 226 registers on NVIDIA's compiler, two work-groups
      // an SM, the lanes in two rounds.  Its number plus a zero read from local
      // memory cannot be held: it is computed again each half byte, from the
      // kernel's arguments, which cost no registers (130; some 20% more
      // instructions).  HOLD (GSTT2_CL_OPT=-DHOLD): held, for a register cap
      // to spill instead.
#ifdef HOLD
      const int lid = lid0;
#else
      const int lid = lid0+(int)lzz[0];
#endif
      // ---- load the slots' two places, and the code ----
      uint a0[PC], a1[PC], u0[PC], u1[PC], va[PC][4], vb[PC][4], ix[PC];
      EACH(p, PC) {
        ix[p] = a0[p] = a1[p] = u0[p] = u1[p] = 0;
        EACH(j, 4) va[p][j] = vb[p][j] = 0;
        if( ck[p]<0 ) continue;
        __constant const Ctx* cx = CX+ck[p];
        hh[p] = hf ? bk_h2(hh[p], c0) : bk_fin(bk_mix(bk_mix(bk_mix(cx->seed, lF[cx->f[0]]&cx->m[0]), lF[cx->f[1]]&cx->m[1]), lF[cx->f[2]]&cx->m[2]));
        ix[p] = hh[p]>>(32-cx->bits);
        __global const uint* A = TAB+(size_t)(cx->off+ix[p])*16;
        __global const uint* Z = TAB+(size_t)(cx->off+(ix[p]^1))*16;
        a0[p] = A[0]; a1[p] = Z[0]; u0[p] = A[1]; u1[p] = Z[1];
        EACH(j, 4) { const int nd = 1+cq[p]+4*j; if( nd<16 ) { va[p][j] = A[nd]; vb[p][j] = Z[nd]; } }
      }
      if( P.mode==2 && lid==0 ) {                          // the next eight bytes of code: a half byte takes no more
        // (a corrupt stream runs past its end: the reads stay in the buffer)
        const uint w = min(sp, st.se)>>2, sh = (sp&3)*8, c = CODE[w], d = CODE[w+1], e = CODE[w+2];
        const uint lo = sh ? (c>>sh)|(d<<(32-sh)) : c, hi = sh ? (d>>sh)|(e<<(32-sh)) : d;
        win = ((ulong)swap4(lo)<<32)|swap4(hi);
        if( sp>=st.se ) win = 0; else if( st.se-sp<8 ) win &= ~(ulong)0<<(8*(8-(st.se-sp)));
      }
      // ---- meanwhile the network: its new state's products with the reset
      // state, in halves; in the second half byte, the next byte's products
      if( P.net && hf ) TASKS(q, 2*H, 0) {
        int s = 0;
        EACH(j, H/8) s = hdot8(s, vload4(0, NH+(((q/H)*(H/8)+j)*H+q%H)*4), vload2(0, lh.i+j*2));
        lzs[q] = s;
      }
      if( P.net && !hf && t ) TASKS(q, 2*H, 0) {
        const int r = q%H, a = (q/H)*(H/16);
        int s = 0;
        EACH(j, H/16) s = hdot8(s, vload4(0, NH+((2*(H/8)+a+j)*H+r)*4), vload2(0, lrh.i+(a+j)*2));
        lsum[q] = s;
      }
      if( hf ) LOC;                                        // the inputs of the first half have been read
      TICK(1);
      // ---- the inputs of every node ----
      uint en[PC][4], er[PC][4], hit[PC], sl[PC];
      EACH(p, PC) {
        const uint tag = bk_tag(hh[p]);
        const uint g0 = (a0[p]>>16)==tag, g1 = !g0 && (a1[p]>>16)==tag;
        hit[p] = ck[p]>=0 && (g0 || g1);
        sl[p] = CX[max(ck[p], 0)].off+(ix[p]^(g0 ? 0 : g1 ? 1 : used(a1[p], u1[p])<used(a0[p], u0[p])));
        if( hf==0 ) ru[p] = hit[p] ? (g0 ? a0[p] : a1[p])&0xFFFF : 0;
        // the run's symbol: the nodes of this half on its way
        const uint sy = ru[p]>>8, rn = min(ru[p]&255, 63u), sn = 16|(hf ? sy&15 : sy>>4);
        const uint way = rn && (hf==0 || (sy>>4)==(c0&15)) ? (1u<<1)|(1u<<(sn>>3))|(1u<<(sn>>2))|(1u<<(sn>>1)) : 0;
        EACH(j, 4) {
          const uint nd = 1+cq[p]+4*j, dd = nd<2 ? 0 : nd<4 ? 1 : nd<8 ? 2 : 3;
          const uint v = hit[p] ? (g0 ? va[p][j] : vb[p][j]) : 0;
          en[p][j] = NQ[v&1023]+PQ[v>>20];
          er[p][j] = (way>>nd)&1 ? (rn*8+hf*4+dd)*2+((sn>>(3-dd))&1) : 0;
        }
      }
      EACH(p, PC) if( ck[p]>=0 ) EACH(j, 4) {
        const int k = ck[p], nd = 1+cq[p]+4*j;
        const int a = MST[k*MAPS+(en[p][j]&0xFFF)], c = MST[k*MAPS+MAPN+er[p][j]];
        if( nd>15 ) continue;
        lx.i[nd*KP2+k] = (a&0xFFFF)|(c<<16);
        lmi[nd*MAXK+k] = (en[p][j]<<16)|er[p][j];
        if( k>=1 && k<6 ) lcf.c[nd*8+k-1] = (en[p][j]>>12)&3;
      }
      TASKS(nd, 16, 32) if( nd ) EACH(m, MAXM) {
        const uint dd = depth(nd), bt = hf*4+dd, sy = lm.sy[m], ml = lm.len[m], bit = (sy>>(7-bt))&1;
        const int r = MST[K*MAPS+m*MATN+bk_mlq(ml)*8+bt];
        lx.s[nd*KP+2*K+m] = (short)(ml && ((sy|256)>>(8-bt))==treenode(c0, nd, dd) ? (bit ? r : -r) : 0);
      }
      LOC;
      TICK(2);
      // ---- the first layer: load the weights, then the products ----
      // this work-item's products: for a node (0: none), 16 inputs (part dp) of a weight set
      int dn[PD], ds[PD], dp[PD], dq[PD];
      EACH(p, PD) {
        const int q = lid+p*W, s = q/15;
        dn[p] = s<S*(KP/16) ? q-s*15+1 : 0; dq[p] = q;
        dp[p] = s/S;
        ds[p] = s-dp[p]*S;
      }
      int4 wa[PD], wb[PD];
      EACH(p, PD) {
        wa[p] = wb[p] = (int4)0;
        const uint nd = dn[p];
        if( !nd ) continue;
        const uint dd = depth(nd), s = ds[p], cr = s==2 ? confrow(&lcf, nd) : 0;
        const uint row = P.so[s]+rowof(s, treenode(c0, nd, dd), hf*4+dd, c1, c2, rc, cr);
        if( dp[p]==0 ) lrw[nd*8+s] = row;
        __global const int* w = WS+row*KP2+dp[p]*8;
        wa[p] = vload4(0, w); wb[p] = vload4(0, w+4);
      }
      // the network's new state; its part of the second half's nodes
      if( P.net && !hf && t ) TASKS(r, H, 64) {
        const int a = (int)clamp((NX[(sy3+2)*H+r]+P.mh[2]*(lsum[r]+lsum[r+H]))>>NETF, (i64)-256, (i64)255);
        const int c = SGT[512+a+256], z = lz[r];
        lh.c[r] = (char)(((256-z)*lh.c[r]+z*c+128)>>8);
      }
      if( P.net && hf ) TASKS(nd, 16, 96) if( nd ) {
        const int id = TID[treenode(c0, nd, depth(nd))];
        lzn[nd] = id>=0 ? vdot(NV, NC, P.mv, &ly, id) : 0;
      }
      EACH(p, PD) if( dn[p] ) {
        __local const int* x = lx.i+dn[p]*KP2+dp[p]*8;
        lps[dq[p]] = dot8(wa[p], vload4(0, x))+dot8(wb[p], vload4(0, x+4));
      }
      LOC;
      TICK(3);
      // ---- the second layer and the final maps: the bank's P(1) of each node ----
      TASKS(nd, 16, 0) if( nd ) {
        const uint dd = depth(nd), cn = treenode(c0, nd, dd);
        const int8 w = vload8(0, W2+cn*8);
        int o[5];
        EACH(s, 5) {
          int z = 0;
          if( s<S ) EACH(a, KP/16) z += lps[(a*S+s)*15+nd-1];
          o[s] = clip(z>>12, STLIM);
          lo2[nd*8+s] = o[s];
          lpo[nd*8+s] = SQ[STFLIM+o[s]];
        }
        const int z = (w.s0>>16)*o[0]+(w.s1>>16)*o[1]+(w.s2>>16)*o[2]+(w.s3>>16)*o[3]+(w.s4>>16)*(S>4 ? o[4] : 77)+(S>4 ? (w.s5>>16)*77 : 0);
        const int f = clip(z>>12, STFLIM), oc = clip(f, STLIM)+2048, j = oc>>7, fr = oc&127;
        const uint e0 = cn*33+j, e1 = (256+(c1<<8|cn))*33+j, e2 = (256+65536+bk_ah2(c1<<8|c2, cn))*33+j;
        const uint p00 = APM[e0], p01 = APM[e0+1], p10 = APM[e1], p11 = APM[e1+1], p20 = APM[e2], p21 = APM[e2+1];
        const int pm = SQ[STFLIM+f], id = TID[cn];
        const int q = (int)(((p00*(128-fr)+p01*fr)>>7)+((p10*(128-fr)+p11*fr)>>7)+((p20*(128-fr)+p21*fr)>>7));
        const int pr = clamp((pm*2+q)/5, 4, 65535-3), sb = ST[pr>>4];
        lo2[nd*8+S] = 77;
        lpo[nd*8+S] = pm;
        lai[nd*3] = e0+(fr>>6); lai[nd*3+1] = e1+(fr>>6); lai[nd*3+2] = e2+(fr>>6);
        lsb[nd] = sb;
        lpr[nd] = P.net && hf && id>=0 ? SQ[STFLIM+clip((int)(((i64)sb*(256+lg[0]))>>8)+lzn[nd], STFLIM)] : pr;
      }
      if( P.net && !hf ) {
        // the network's output, then its part of the nodes
        if( t ) TASKS(r, E+1, 32) {
          int s = 0;
          EACH(j, H/8) s = hdot8(s, vload4(0, NO+(j*(E+1)+r)*4), vload2(0, lh.i+j*2));
          if( r<E ) ly.s[r] = (short)clamp((P.mo*s+((i64)1<<(NETF-1)))>>NETF, (i64)-256, (i64)255);
          else lg[0] = (int)clamp((P.mg*s+P.gb)>>NETF, (i64)-255, (i64)1023);
        }
        LOC;
        TASKS(nd, 16, 0) if( nd ) {
          const int id = TID[treenode(c0, nd, depth(nd))];
          if( id>=0 ) lpr[nd] = SQ[STFLIM+clip((int)(((i64)lsb[nd]*(256+lg[0]))>>8)+vdot(NV, NC, P.mv, &ly, id), STFLIM)];
        }
      }
      LOC;
      TICK(4);
      // ---- the half's four bits ----
      if( lid==0 ) {
        uint nd = 1, got = 0;
        for( uint dd = 0; dd<4; dd++ ) {
          const uint cn = treenode(c0, nd, dd), bt = hf*4+dd;
          uint bit = (y>>(7-bt))&1;
          if( TID[cn]<0 ) { if( P.mode==2 ) bit = FORCE[cn]>0; }
          else {
            const uint pr = lpr[nd];
            if( P.dump ) DUMP[(size_t)i*8+bt] = (short)lsb[nd];
            if( P.mode==0 ) st.cost += (uint)(65536.0f*16-65536.0f*log2((float)(bit ? pr : 65536-pr))+0.5f);
            else {
              const uint xm = x1+(uint)(((ulong)(x2-x1)*pr)>>16);
              if( P.mode==2 ) bit = xc<=xm;
              if( bit ) x2 = xm; else x1 = xm+1;
              while( ((x1^x2)>>24)==0 ) {
                if( P.mode==2 ) {
                  if( got<8 ) { xc = (xc<<8)|(uint)(win>>56); win <<= 8; }
                  else xc = (xc<<8)|(sp<st.se ? CODE8(sp) : 0);
                  got++;
                } else if( sp<st.se ) OUT[sp] = (uchar)(x2>>24);
                sp++;
                x1 <<= 8; x2 = (x2<<8)|255;
              }
            }
          }
          nd = nd*2+bit;
        }
        lnib[0] = nd;
        if( hf ) {                                         // the byte is known
          const uint yy = ((c0&15)<<4)|(nd&15);
          if( P.mode==2 ) D8[i] = (uchar)yy;
          RY[rec] = yy|256;
        }
      }
      if( hf ) ALL; else LOC;
      TICK(5);
      const uint nib = lnib[0];                            // 16..31
      if( hf ) y = ((c0&15)<<4)|(nib&15);
      // ---- what the half adds to the shared counts and gradients ----
      EACH(p, PC) if( ck[p]>=0 ) {                         // bit cq of context ck
        const uint dd = cq[p], nd = nib>>(4-dd), bit = (nib>>(3-dd))&1, e = lmi[nd*MAXK+ck[p]];
        if( hit[p] ) atomic_add(ACC+(size_t)sl[p]*16+nd, 1+(bit<<16));
        if( e>>31 ) atomic_add(MACC+ck[p]*MAPK+((e>>16)&0xFFF), 1+(bit<<16));
        if( e&0xFFFF ) atomic_add(MACC+ck[p]*MAPK+MAPN+((e&0xFFFF)>>1), 1+((uint)(bit==(e&1))<<16));
        // the slots, to be claimed once the byte is known
        if( hf==0 ) { s0[p] = sl[p]; h0[p] = (hit[p]<<16)|bk_tag(hh[p]); }
        else if( dd==0 ) {
          const size_t z = ((size_t)ck[p]*P.nl*P.B+rec)*2;
          const uint r = u*P.nl+b;
          RS[z] = s0[p]|((h0[p]>>16)<<31); RT[z] = (ushort)h0[p];
          RS[z+1] = sl[p]|(hit[p]<<31); RT[z+1] = (ushort)bk_tag(hh[p]);
          atomic_max(ACC+(size_t)s0[p]*16, slotkey(h0[p]>>16, r, 0, y));
          atomic_max(ACC+(size_t)sl[p]*16, slotkey(hit[p], r, 1, y));
        }
      }
      EACH(p, PG) {                                        // the first layer: a pair of inputs, a set, a bit
        const uint q = lid+p*W, z = q/KP2, j = q-z*KP2, dd = z&3, s = z>>2;
        if( s>=S ) continue;
        const uint nd = nib>>(4-dd), bit = (nib>>(3-dd))&1;
        const int er = (int)(bit<<16)-lpo[nd*8+s], x = lx.i[nd*KP2+j];
        const uint w = lrw[nd*8+s]*KP2+j;
        const int a = bk_grad((short)x, er), c = bk_grad(x>>16, er);
        if( a|c ) { GADD(w, a, c); }
      }
      TASKS(q, 4*8, 96) {                                  // the second, and the rows' uses
        const uint dd = q&3, s = q>>2;
        if( s>S ) continue;
        const uint nd = nib>>(4-dd), bit = (nib>>(3-dd))&1, cn = treenode(c0, nd, dd);
        atomic_inc(CN+(s==S ? P.so[S]+cn : lrw[nd*8+s]));
        atomic_add(G2+cn*8+s, bk_grad(lo2[nd*8+s], (int)(bit<<16)-lpo[nd*8+S]));
      }
      TASKS(q, 4*3, 80) {
        const uint dd = q&3, a = q>>2, nd = nib>>(4-dd), bit = (nib>>(3-dd))&1;
        const uint id = lai[nd*3+a];
        atomic_add(AACC+id, 1+(bit<<16));
        RA[((size_t)rec*8+hf*4+dd)*3+a] = id;
      }
      // (by the work-item that keeps the matches: the next byte's changes to
      // them come with no barrier before)
      if( lid==32%W ) EACH(dd, 4) EACH(m, MAXM) {
        const uint nd = nib>>(4-dd), bt = hf*4+dd, bit = (nib>>(3-dd))&1, sy = lm.sy[m], ml = lm.len[m];
        if( ml && ((sy|256)>>(8-bt))==treenode(c0, nd, dd) ) atomic_add(MACC+K*MAPK+m*MATN+bk_mlq(ml)*8+bt, 1+((uint)(bit==((sy>>(7-bt))&1))<<16));
      }
      if( hf==0 ) {
        // load ahead for the next byte: its indirect entries, one for each
        // low half that may come (but not those that this byte wrote), and
        // the bytes before the candidates
        TASKS(q, 16, 64) {
          const uint c = ((nib&15)<<4)|q, o = (c1<<8)|c;
          const uint a = c!=c2 ? I1[b*256+c] : 0, d = P.i2 && o!=((c3<<8)|c2) ? I2[(size_t)b*65536+o] : 0;
          li[q] = a|(d<<16);
        }
        if( lid==32%W ) EACH(m, MAXM) if( lm.cand[m] ) {
          const uint q = lm.cand[m]-1, w = (q%P.nl*P.cs+q/P.nl)>>2;
          EACH(j, 5) lm.v[m][j] = D32[w>j ? w-j : 0];
        }
        c0 = nib;
      }
      TICK(6);
    }
  }
#ifdef PROF
  if( lid==0 ) EACH(k, 8) PRF[b*8+k] += lpf[k];
#endif
  LOC;
  if( lid==0 ) {
    st.last = y; st.x1 = x1; st.x2 = x2; st.x = xc; st.sp = sp; st.g = lg[0];
    LS[b].b1 = st.b1; LS[b].b5 = st.b5; LS[b].w0 = st.w0; LS[b].w1 = st.w1; LS[b].w2 = st.w2; LS[b].wl = st.wl; LS[b].ls = st.ls; LS[b].fi = st.fi;
    LS[b].last = y; LS[b].x1 = x1; LS[b].x2 = x2; LS[b].x = xc; LS[b].sp = sp; LS[b].cost = st.cost; LS[b].g = st.g;
  }
  if( lid==32%W ) {
    LS[b].b9 = lm.b9; LS[b].b13 = lm.b13;
    EACH(m, MAXM) { LS[b].mlen[m] = lm.len[m]; LS[b].mt[m] = lm.t[m]; LS[b].mb[m] = lm.b[m]; LS[b].cand[m] = lm.cand[m]; }
  }
  TASKS(q, H, 0) LS[b].h[q] = lh.c[q];
  TASKS(q, E, 0) LS[b].y[q] = ly.s[q];
  TASKS(q, 2*H, 0) LS[b].zs[q] = lzs[q];
}

// map entry q's st where bk_code reads it
inline void setst(__global short* MST, uint K, uint q, int v) {
  const uint k = q/MAPK, j = q-k*MAPK;
  if( k>=K ) MST[K*MAPS+q-K*MAPK] = (short)v;
  else if( j<MAPN ) MST[k*MAPS+j] = (short)v;
  else { MST[k*MAPS+MAPN+(j-MAPN)*2] = (short)-v; MST[k*MAPS+MAPN+(j-MAPN)*2+1] = (short)v; }
}

// the epoch's sums into the models.  The work-items' ranges: slots, map
// entries, the weights in pairs, the second layer, the final maps, the match
// tables, the next epoch's use counts
__kernel void bk_upd(const Par P, __global uint* TAB, __global uint* ACC, __global uint* MAP, __global short* MST, __global uint* MACC,
                     __global int* WT, __global int* WS, __global int* W2, __global int* GR, __global int* G2, __global uint* CNT, __global ushort* APM, __global uint* AACC, __global uint* MHT,
                     __global const short* ST, __global const uint* ISQ,
                     __global const uint* RS, __global const ushort* RT, __global const uint* RY, __global const uint* RA, __global const uint* RM,
                     uint t0, uint eb, uint ep) {
  uint q = get_global_id(0);
  const uint ne = P.nl*eb, nr = P.nl*P.B;                  // records of the epoch, and places for them
  const int K = P.K, S = P.S;
  uint n = K*ne*2;
  if( q<n ) {
    const uint hf = q&1, j = q>>1, k = j/ne, r = j-k*ne, l = r/eb, u = r-l*eb, rec = l*P.B+u;
    const uint y = RY[rec];
    if( !y ) return;
    const size_t e = ((size_t)k*nr+rec)*2+hf;
    const uint s = RS[e]&0x7FFFFFFF, hit = RS[e]>>31, nib = 16|(hf ? y&15 : (y>>4)&15);
    const uint key = slotkey(hit, u*P.nl+l, hf, y&255);
    __global uint* A = ACC+(size_t)s*16;
    __global uint* Z = TAB+(size_t)s*16;
    if( hit ) {
      EACH(dd, 4) {
        const uint nd = nib>>(4-dd);
        const uint a = atomic_xchg(A+nd, 0);               // the first one here applies the sum
        if( a ) Z[nd] = bk_node(Z[nd], a);
      }
      if( atomic_cmpxchg(A, key, 0)==key && hf==0 ) {
        const uint w = Z[0], rn = w&0xFFFF, yy = y&255;
        Z[0] = (w&0xFFFF0000u)|((rn&255) && (rn>>8)==yy ? ((rn&255)<255 ? rn+1 : rn) : (yy<<8|1));
      }
    } else if( atomic_cmpxchg(A, key, 0)==key ) {
      Z[0] = ((uint)RT[e]<<16)|(hf ? 0 : (y&255)<<8|1);
      for( uint nd = 1; nd<16; nd++ ) {
        const uint dd = depth(nd);
        Z[nd] = (nib>>(4-dd))==nd ? bk_node(1u<<31, 1+(((nib>>(3-dd))&1)<<16)) : 1u<<31;
      }
    }
    return;
  }
  q -= n;
  n = K*MAPK+MAXM*MATN;
  if( q<n ) {
    const uint a = MACC[q];
    if( a ) { const uint v = bk_map(MAP[q], a); MAP[q] = v; setst(MST, K, q, ST[v>>20]); MACC[q] = 0; }
    return;
  }
  q -= n;
  n = (P.rows-256)*KP2;
  if( q<n ) {
    const uint u = CNT[(ep&1)*P.rows+q/KP2];
    if( !u ) return;
    const uint sh = bk_isqs(u), r = bk_wrate(ISQ[u>>(2*sh)], sh, P.lr);
    const int a = WT[q*2]+bk_wstep(GLO(q), r), c = WT[q*2+1]+bk_wstep(GHI(q), r);
    WT[q*2] = a; WT[q*2+1] = c;
    GR[q*2] = 0; GR[q*2+1] = 0;
    WS[q] = (int)((uint)a>>16)|(c&(int)0xFFFF0000);
    return;
  }
  q -= n;
  n = 256*8;
  if( q<n ) {
    const uint u = CNT[(ep&1)*P.rows+P.so[S]+q/8];
    if( !u ) return;
    const uint sh = bk_isqs(u);
    W2[q] += bk_wstep(G2[q], bk_wrate(ISQ[u>>(2*sh)], sh, P.lr2));
    G2[q] = 0;
    return;
  }
  q -= n;
  n = ne*24;
  if( q<n ) {
    const uint r = q/24, l = r/eb, rec = l*P.B+r-l*eb;
    if( !RY[rec] ) return;
    const uint id = RA[(size_t)rec*24+q-r*24];
    const uint a = atomic_xchg(AACC+id, 0);
    if( a ) APM[id] = (ushort)bk_apm(APM[id], a);
    return;
  }
  q -= n;
  n = ne*MAXM;
  if( q<n ) {
    const uint r = q/MAXM, m = q%MAXM, l = r/eb, u = r-l*eb, rec = l*P.B+u;
    if( !RY[rec] ) return;
    const uint x = RM[rec*MAXM+m];
    if( x!=~0u ) atomic_max(MHT+((uint)m<<MHB)+x, (t0+u)*P.nl+l+1);
    return;
  }
  q -= n;
  if( q<(uint)P.rows ) CNT[((ep&1)^1)*P.rows+q] = 0;
}

// the models before the first byte: zeros by 64 bytes, and the rest
__kernel void bk_zero(__global uint16* A) { A[get_global_id(0)] = (uint16)0; }
__kernel void bk_init(const Par P, __global uint* MAP, __global short* MST, __global int* WT, __global int* WS, __global int* W2, __global ushort* APM, __global const ushort* SQ, __global const short* ST) {
  uint q = get_global_id(0);
  const int K = P.K;
  uint n = K*MAPK+MAXM*MATN;
  if( q<n ) {
    const uint j = q<(uint)K*MAPK ? q%MAPK : MAPN+RUNN;
    const uint v = j<MAPN ? (uint)SQ[STFLIM+(int)(j%40)*4096/40+51-2048]<<16 : j<MAPK ? 5u<<29 : 3u<<30;
    MAP[q] = v;
    // what an unused node or run reads: 0, and never counted
    setst(MST, K, q, (j<MAPN && (j/40)%16==0) || (j>=MAPN && j<MAPN+8) ? 0 : ST[v>>20]);
    return;
  }
  q -= n;
  n = (P.rows-256)*KP2;
  if( q<n ) {
    const int x = (int)(((i64)5<<27)/(2*K)), j = q%KP2;    // each context's two, and the matches
    const int v = j<K+MAXM/2 ? x : 0;
    WT[q*2] = v; WT[q*2+1] = v;
    WS[q] = (int)((uint)v>>16)|(v&(int)0xFFFF0000);
    return;
  }
  q -= n;
  if( q<256*8 ) { W2[q] = (int)(q&7)<P.S ? (1<<28)/P.S : 0; return; }
  q -= 256*8;
  if( q<(256+65536+65536)*33 ) APM[q] = SQ[STFLIM+clip(((int)(q%33)-16)*128, STLIM)];
}
)CLSRC";

// The host's side: one per device, its buffers kept from one run to the next.
struct BankCl {
  struct Par {
    i64 mh[3], mo, mg, gb, mv;
    uint n, cs, nl, R;
    int K, S, B, lr, lr2, net, mode;
    int dump, i2, rows;
    uint so[8];
  };
  struct Ctx { uint seed, f[3], m[3], off, bits, pad[3]; };
  struct Lane {
    uint b1, b5, b9, b13, w0, w1, w2, wl, ls, fi;
    uint mlen[BK_MAXM], mt[BK_MAXM], mb[BK_MAXM], cand[BK_MAXM];
    uint last, x1, x2, x, sp, se;
    qword cost;
    int g, pad[3];                               // zs[2H], int; y[E], short; h[H], char
  };
  enum { LS, CX, D8, CODE, OUT, DUMP, TAB, ACC, MAP, MST, MACC, WT, WS, W2, GR, G2, CNT, APM, AACC, MHT, I1, I2, SQ, ST, PQ, NQ, SGT, ISQ,
         TID, FORCE, SYM, NX, NH, NO, NV, NC, RS, RT, RY, RA, RM, PRF, NB };
  struct Mem { cl_mem m = 0; size_t cap = 0; };
  OclDev& D;
  Mem b[NB];
  int W = 0, KP = 0, H = 0, E = 0;               // the program's shape
  bool prof = false;                             // and it has the profile of GSTT2_CL_PROF
  cl_kernel kc = 0, ku = 0, kz = 0, ki = 0;
  double run_s = 0;                              // the last run's time on the device

  BankCl(OclDev& d) : D(d) {}
  ~BankCl() { Drop(); for( auto& x : b ) if( x.m ) p_clReleaseMemObject(x.m); }
  void Drop() { for( cl_kernel* k : {&kc, &ku, &kz, &ki} ) { if( *k ) p_clReleaseKernel(*k); *k = 0; } KP = 0; }

  // the work-items of a lane; 0: the host codes faster than this device
  static int Width(const OclDev& D) {
    if( const char* e = getenv("GSTT2_CL_W") ) return std::max(0, atoi(e));
    return (D.type&CL_DEVICE_TYPE_GPU) ? 128 : 0;
  }
  static int Stride(int K) { return MixInputs(K)<=48 ? 48 : 80; }
  // the source and the build options for W = w, KP = kp and a network of h, e
  static void Source(int w, int kp, int h, int e, std::string& src, std::string& o) {
    src = kBankClSrc; o = "-cl-std=CL1.2";
    src.replace(src.find("SHARED_CODE"), 11, kBankShared);
    const int mk = kp==48 ? 22 : BK_MAXC, blks = BK_SETS*(kp/16);
    auto def = [&](const char* n, int v) { o += std::string(" -D")+n+"="+std::to_string(v); };
    def("W", w); def("KP", kp); def("H", h); def("E", e);
    def("PC", (4*mk+w-1)/w); def("PD", (blks*15+w-1)/w); def("BLKS", blks); def("MAXK", mk);
    def("PG", (4*BK_SETS*(kp/2)+w-1)/w);
    def("MAXM", BK_MAXM); def("ML0", int(BK_ML[0])); def("ML1", int(BK_ML[1])); def("MHB", BK_MHB);
    def("MAPN", BK_MAPN); def("RUNN", BK_RUNN); def("MATN", BK_MATN);
    def("STLIM", ST_LIM); def("STFLIM", ST_FLIM); def("NETF", NET_F); def("F_N", F_N);
    static const char* fn[F_N] = {"F_B1", "F_B5", "F_W0", "F_W1", "F_W2", "F_CL", "F_I", "F_R", "F_RP", "F_LANE"};
    for( int k = 0; k<F_N; k++ ) def(fn[k], k);
  }
  // NVIDIA: the registers a work-item may have.  An SM has 65536; at 128
  // with W = 128 it holds four work-groups, and 256 lanes run at once on a
  // GPU of 64 SMs or more.  bk_code needs about 130 (it had 253: two
  // work-groups an SM, the lanes in two rounds).  W = 64 fits four in any
  // case.  GSTT2_CL_REGS: another cap, 0 for none.
  static int RegCap(int w) {
    if( const char* e = getenv("GSTT2_CL_REGS") ) return std::max(0, atoi(e));
    const int r = 65536/(4*w)/8*8;
    return r>=255 ? 0 : std::max(r, 128);
  }
  static bool ProfOn() { const char* e = getenv("GSTT2_CL_PROF"); return e && atoi(e)>0; }
  // the program for W = w, KP = kp and a network of h, e.  NVIDIA's options:
  // the register cap; dp2a (products of 16 with 8 bits) and the clock for
  // GSTT2_CL_PROF (*prof: it has it), with the keyword its compiler takes;
  // verbose: the register use in the log.  GSTT2_CL_OPT: more options.
  // *how: the options beyond the shape that the build took.
  static cl_program Program(OclDev& D, int w, int kp, int h, int e, bool verbose = false, bool* prof = 0, std::string* how = 0) {
    std::string src, o;
    Source(w, kp, h, e, src, o);
    const size_t base = o.size();
    const std::string ext = OclDevStr(D.dev, CL_DEVICE_EXTENSIONS);
    const bool nv = ext.find("cl_nv_")!=std::string::npos;
    if( ext.find("cl_nv_compiler_options")!=std::string::npos ) {
      if( verbose ) o += " -cl-nv-verbose";
      if( const int r = RegCap(w) ) o += " -cl-nv-maxrregcount="+std::to_string(r);
    }
    if( const char* x = getenv("GSTT2_CL_OPT") ) { o += ' '; o += x; }
    if( prof ) *prof = false;
    if( nv ) for( int p = ProfOn(); p>=0; p-- ) for( const char* kw : {"asm", "__asm__"} ) {
      const std::string ok = o+" -DDP2A="+kw+(p ? std::string(" -DPROF=")+kw : "");
      if( cl_program pr = D.Program(src, ok, true) ) {
        if( prof ) *prof = p;
        if( how ) *how = ok.substr(base);
        return pr;
      }
    }
    if( how ) *how = o.substr(base);
    return D.Program(src, o);
  }
  bool Build(int w, int kp, int h, int e) {
    if( kc && W==w && KP==kp && H==h && E==e ) return true;
    Drop();
    std::string how;
    cl_program pr = Program(D, w, kp, h, e, false, &prof, &how);
    if( ProfOn() && !prof ) say("gstt2: opencl: GSTT2_CL_PROF: this device has no clock to read (NVIDIA only)\n");
    if( D.prof && pr ) say("opencl: the bank's kernels for W=%d, KP=%d, network %d/%d:%s\n", w, kp, h, e, how.empty() ? " none beyond the shape" : how.c_str());
    kc = D.Kernel(pr, "bk_code", size_t(w)); ku = D.Kernel(pr, "bk_upd", 0); kz = D.Kernel(pr, "bk_zero", 0); ki = D.Kernel(pr, "bk_init", 0);
    if( !D.ok ) return false;
    W = w; KP = kp; H = h; E = e;
    return true;
  }
  // buffer x with room for n bytes; what it held is lost if it grows
  void Need(int x, size_t n) {
    n = (n+63)/64*64;
    if( b[x].cap>=n && b[x].m ) return;
    if( b[x].m ) p_clReleaseMemObject(b[x].m);
    b[x].m = D.Buf(CL_MEM_READ_WRITE, n);
    b[x].cap = n;
  }
  template <class T> void Put(int x, const std::vector<T>& v) { Need(x, v.size()*sizeof(T)+64); D.Write(b[x].m, v.data(), v.size()*sizeof(T)); }
  template <class T> void Table(int x, const T* p, size_t n) { if( !b[x].m ) Put(x, std::vector<T>(p, p+n)); }
  void Zero(int x, size_t n) { D.Run(kz, "bk_zero", (n+63)/64, 0, {b[x].m}); }

  // Codes, decodes or costs a segment as Bank::Run does (mode 0: cost, 1:
  // encode, 2: decode into d).  code: the lanes' streams end to end, len
  // their lengths (decoding).  out, dump, cost: results, as the mode has them.
  // False: nothing done, the host has to.
  bool Run(int mode, const BankCfg& c, byte* d, uint n, const Tree& tr, const NetInt* net, uint steps,
           const byte* code, const std::vector<uint>& len, std::vector<std::vector<byte>>* out, short* dump, double* cost) {
    const int w = Width(D), K = int(c.ctx.size()), nl = int(NChunks(n, c.csize)), S = c.R ? 5 : 4;
    if( !D.ok || !w || nl<(getenv("GSTT2_CL_W") ? 1 : 32) || size_t(w)>D.maxwg ) return false;
    const qword tbytes = TableBytes(c, nl);
    // the largest buffers: two of the tables' size, the records, the indirect contexts
    const size_t nr = size_t(nl)*c.B;
    if( std::max<qword>(tbytes, size_t(n)*8*sizeof(short))>D.maxbuf || tbytes*2+(qword(1)<<28)+qword(nl)*131072+qword(n)*18>D.gmem/8*7 ) return false;
    if( !Build(w, Stride(K), net ? net->c.h : 64, net ? net->c.e : 32) ) return false;

    Par P;
    memset(&P, 0, sizeof(P));
    P.n = n; P.cs = c.csize; P.nl = uint(nl); P.R = c.R;
    P.K = K; P.S = S; P.B = c.B; P.lr = c.lr; P.lr2 = c.lr2; P.net = net!=0; P.mode = mode; P.dump = dump!=0;
    for( int s = 0; s<=S; s++ ) { P.so[s] = uint(P.rows); P.rows += s==S ? 256 : Bank::SetRows(s); }
    std::vector<Ctx> cx(K);
    uint slots = 0;
    for( int k = 0; k<K; k++ ) {
      const BCtx x = ParseCtx(c.ctx[k]);
      Ctx& y = cx[k];
      memset(&y, 0, sizeof(y));
      y.seed = x.seed;
      for( int j = 0; j<3; j++ ) { y.f[j] = x.f[j]; y.m[j] = x.m[j]; }
      y.off = slots; y.bits = uint(TabBits(c, k, nl));
      slots += 1u<<y.bits;
    }
    P.i2 = CtxUses2(c);
    // the constant tables
    const BTabs& T = Tb();
    Table(SQ, T.sq, 2*ST_FLIM+2); Table(ST, T.st, 4096); Table(PQ, T.pq, 4096); Table(NQ, T.nq, 1024); Table(ISQ, T.isq, 1024);
    if( !b[SGT].m ) { std::vector<short> v; for( int x : kSigT ) v.push_back(short(x)); for( int x : kTanhT ) v.push_back(short(x)); Put(SGT, v); }
    Put(CX, cx);
    Put(TID, std::vector<short>(tr.id, tr.id+256)); Put(FORCE, std::vector<signed char>(tr.force, tr.force+256)); Put(SYM, std::vector<byte>(tr.sym, tr.sym+256));
    // the network
    NetLane z0;
    memset(&z0, 0, sizeof(z0));
    if( net ) {
      const int h = H, e = E, A = net->c.A;
      const i64 half = 1ll<<(NET_F-1);
      for( int g = 0; g<3; g++ ) P.mh[g] = net->M[NT_ZH+g];
      P.mo = net->M[NT_O]; P.mg = net->M[NT_G]; P.mv = net->M[NT_V]; P.gb = net->M[NT_GB]*net->q[NT_GB][0]+half;
      auto pair = [](int x, int y) { return int((uint(x)&0xFFFF)|(uint(y)<<16)); };
      std::vector<i64> nx(size_t(A)*3*h), nc(net->c.nn);
      for( int a = 0; a<A; a++ ) for( int g = 0; g<3; g++ ) for( int r = 0; r<h; r++ )
        nx[(size_t(a)*3+g)*h+r] = net->M[NT_ZX+g]*Dot16(&net->w16[NT_ZX+g][size_t(r)*e], &net->w16[NT_E][size_t(a)*e], e)+net->M[NT_ZB+g]*net->q[NT_ZB+g][r]+half;
      for( int k = 0; k<net->c.nn; k++ ) nc[k] = net->M[NT_VB]*net->q[NT_VB][k]+half;
      // the matrices by eight columns, then rows, then four pairs: a warp's
      // loads are side by side
      std::vector<int> nh, no, nv;
      auto eight = [&](std::vector<int>& o, const int* q) { for( int j = 0; j<8; j += 2 ) o.push_back(pair(q[j], q[j+1])); };
      for( int g = 0; g<3; g++ ) for( int j = 0; j<h; j += 8 ) for( int r = 0; r<h; r++ ) eight(nh, &net->q[NT_ZH+g][size_t(r)*h+j]);
      for( int j = 0; j<h; j += 8 ) for( int r = 0; r<=e; r++ ) eight(no, r<e ? &net->q[NT_O][size_t(r)*h+j] : &net->q[NT_G][j]);
      for( size_t j = 0; j<net->q[NT_V].size(); j += 8 ) eight(nv, &net->q[NT_V][j]);
      Put(NX, nx); Put(NC, nc); Put(NH, nh); Put(NO, no); Put(NV, nv);
      net->Start(z0);
    } else for( int x : {NX, NC, NH, NO, NV} ) Need(x, 64);
    // the lanes
    const size_t hs = sizeof(Lane)+size_t(H)*2*sizeof(int), lb = hs+size_t(E)*sizeof(short)+H;
    std::vector<byte> ls(lb*nl, 0);
    qword co = 0;
    for( int k = 0; k<nl; k++ ) {
      Lane& l = *(Lane*)&ls[lb*k];
      const uint ln = std::min(c.csize, n-uint(k)*c.csize);
      l.x2 = ~0u;
      l.g = z0.g;
      if( net ) memcpy(&ls[lb*k+hs], z0.y, E*2);            // the state is 0
      l.sp = uint(co);
      if( mode==2 ) {
        for( uint j = 0; j<4; j++ ) l.x = (l.x<<8)|(j<len[k] ? code[co+j] : 0);
        co += len[k];
        l.se = uint(co);
        l.sp += std::min(4u, len[k]);
      } else if( mode==1 ) { co += ln+ln/8+64; l.se = uint(co); }
      if( co>0xFFFFFFF0u ) return false;
    }
    Put(LS, ls);
    Need(D8, size_t(n)+64);
    if( mode==2 ) { Need(CODE, size_t(co)+64); D.Write(b[CODE].m, code, size_t(co)); } else { D.Write(b[D8].m, d, n); Need(CODE, 64); }
    Need(OUT, mode==1 ? size_t(co)+64 : 64);
    Need(DUMP, dump ? size_t(n)*8*sizeof(short) : 64);
    // the models
    const size_t maps = size_t(K)*(BK_MAPN+BK_RUNN)+BK_MAXM*BK_MATN, apms = size_t(256+65536+65536)*33, wts = size_t(P.rows-256)*KP;
    Need(TAB, size_t(slots)*64); Need(ACC, size_t(slots)*64);
    Need(MAP, maps*4); Need(MST, (maps+size_t(K)*BK_RUNN)*2); Need(MACC, maps*4);
    Need(WT, wts*4); Need(WS, wts*2); Need(GR, wts*4); Need(W2, 256*8*4); Need(G2, 256*8*4); Need(CNT, size_t(P.rows)*8);
    Need(APM, apms*2); Need(AACC, apms*4);
    Need(MHT, size_t(4*BK_MAXM)<<BK_MHB); Need(I1, size_t(nl)*512); Need(I2, P.i2 ? size_t(nl)*131072 : 64);
    // the epoch's records
    Need(RS, nr*K*8); Need(RT, nr*K*4); Need(RY, nr*4); Need(RA, nr*24*4); Need(RM, nr*BK_MAXM*4); Need(PRF, prof ? size_t(nl)*64 : 64);
    if( !D.ok ) return false;
    D.Finish();
    const double t0 = wall();
    Zero(TAB, size_t(slots)*64); Zero(ACC, size_t(slots)*64); Zero(MACC, maps*4); Zero(GR, wts*4); Zero(G2, 256*8*4); Zero(CNT, size_t(P.rows)*8); Zero(AACC, apms*4);
    if( prof ) Zero(PRF, size_t(nl)*64);
    Zero(MHT, size_t(4*BK_MAXM)<<BK_MHB); Zero(I1, size_t(nl)*512); if( P.i2 ) Zero(I2, size_t(nl)*131072);
    const OclDev::Arg par(&P, sizeof(P));
    D.Run(ki, "bk_init", maps+wts/2+256*8+apms, 0, {par, b[MAP].m, b[MST].m, b[WT].m, b[WS].m, b[W2].m, b[APM].m, b[SQ].m, b[ST].m});
    D.Args(kc, "bk_code", 0, {par, b[LS].m, b[CX].m, b[D8].m, b[CODE].m, b[OUT].m, b[DUMP].m, b[TAB].m, b[ACC].m, b[MST].m, b[MACC].m, b[WS].m, b[W2].m, b[GR].m, b[G2].m, b[CNT].m, b[APM].m, b[AACC].m,
                               b[MHT].m, b[I1].m, b[I2].m, b[SQ].m, b[ST].m, b[PQ].m, b[NQ].m, b[SGT].m, b[TID].m, b[FORCE].m, b[SYM].m, b[NX].m, b[NH].m, b[NO].m, b[NV].m, b[NC].m,
                               b[RS].m, b[RT].m, b[RY].m, b[RA].m, b[RM].m, b[PRF].m});
    D.Args(ku, "bk_upd", 0, {par, b[TAB].m, b[ACC].m, b[MAP].m, b[MST].m, b[MACC].m, b[WT].m, b[WS].m, b[W2].m, b[GR].m, b[G2].m, b[CNT].m, b[APM].m, b[AACC].m, b[MHT].m, b[ST].m, b[ISQ].m,
                             b[RS].m, b[RT].m, b[RY].m, b[RA].m, b[RM].m});
    steps = std::min(steps, std::min(c.csize, n));
    const size_t ug = std::min<size_t>(128, D.maxwg);      // any size: its items are independent
    // the progress line: the device's bytes as it codes them (every 16th
    // epoch's event), the run's when it is done; none if it fails
    struct Done { qword u = 0; ~Done() { g_prog.DevEnd(u); } } done;
    for( uint t = 0, ep = 0, eb; t<steps && D.ok; t += eb, ep++ ) {
      eb = bk_epoch(t, uint(c.B));
      const size_t ne = size_t(nl)*eb;
      D.Args(kc, "bk_code", 40, {t, eb, ep});
      D.Launch(kc, "bk_code", 1, size_t(nl)*W, 1, size_t(W), 1);
      D.Args(ku, "bk_upd", 22, {t, eb, ep});
      D.Launch(ku, "bk_upd", 1, ne*2*K+maps+wts/2+256*8+ne*24+ne*BK_MAXM+P.rows, 1, ug, 1, ep%16==15 ? StepBytes(n, c.csize, t+eb) : 0);
      // keep the device fed, and the queue short
      if( ep%32==31 ) D.Flush();
      if( ep%2048==2047 ) D.Finish();
    }
    if( prof ) Profile(nl);
    // the results
    if( mode==2 ) D.Read(b[D8].m, d, n);
    else {
      if( !D.Read(b[LS].m, ls.data(), ls.size()) ) return false;
      qword bits = 0;
      for( int k = 0; k<nl; k++ ) { const Lane& l = *(Lane*)&ls[lb*k]; bits += l.cost; if( mode==1 && l.sp>l.se ) return false; }
      if( cost ) *cost = double(bits)/65536;
      if( mode==1 ) {
        std::vector<byte> o(size_t(co)+1);
        if( !D.Read(b[OUT].m, o.data(), size_t(co)) ) return false;
        out->assign(nl, std::vector<byte>());
        size_t p = 0;
        for( int k = 0; k<nl; k++ ) {
          const Lane& l = *(Lane*)&ls[lb*k];
          Encoder e;
          e.Start(&(*out)[k]);
          (*out)[k].assign(o.begin()+p, o.begin()+l.sp);
          e.x1 = l.x1; e.x2 = l.x2;
          e.Finish();
          p = l.se;
        }
      }
      if( dump ) D.Read(b[DUMP].m, dump, size_t(n)*8*sizeof(short));
    }
    run_s = wall()-t0;
    if( D.ok ) done.u = StepBytes(n, c.csize, steps);
    return D.ok;
  }
  // GSTT2_CL_PROF: where bk_code's time goes
  void Profile(int nl) {
    std::vector<qword> v(size_t(nl)*8);
    if( !D.Read(b[PRF].m, v.data(), v.size()*8) ) return;
    qword s[8] = {}, tot = 0;
    for( size_t i = 0; i<v.size(); i++ ) s[i%8] += v[i];
    for( int k = 0; k<7; k++ ) tot += s[k];
    if( !s[7] || !tot ) return;
    static const char* nm[7] = {"byte start", "slots", "inputs", "first layer", "second layer", "bits", "updates"};
    std::string o;
    char z[96];
    for( int k = 0; k<7; k++ ) { snprintf(z, sizeof(z), "%s%s %.0f (%.0f%%)", k ? ", " : "", nm[k], double(s[k])/s[7], 100.0*s[k]/tot); o += z; }
    say("gstt2: bk_code, clocks a byte of a lane (%llu bytes, work-item 0's clock): %s; in all %.0f\n", (unsigned long long)s[7], o.c_str(), double(tot)/s[7]);
  }
  // gstt2 l -v: the bank's kernels as a segment of up to 22 contexts with
  // the default network gets them, and what each gets of the device
  static void ListKernels(OclDev* D, FILE* f) {
    const int w = Width(*D) ? Width(*D) : 128;
    std::string how;
    cl_program pr = Program(*D, w, 48, 64, 32, true, 0, &how);
    if( !pr ) { fprintf(f, "        bank kernels       do not build here\n"); return; }
    fprintf(f, "        bank (%d work-items a lane%s):\n", w, Width(*D) ? "" : "; the host runs the bank on this device");
    fprintf(f, "          options:%s\n", how.empty() ? " none beyond the shape" : how.c_str());
    for( const char* nm : {"bk_code", "bk_upd", "bk_init", "bk_zero"} ) {
      cl_int e = CL_SUCCESS;
      cl_kernel k = p_clCreateKernel(pr, nm, &e);
      if( e!=CL_SUCCESS ) { fprintf(f, "          %-11s %s\n", nm, OclErr(e)); continue; }
      size_t wg = 0;
      cl_ulong lm = 0, pm = 0;
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof(wg), &wg, 0);
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_LOCAL_MEM_SIZE, sizeof(lm), &lm, 0);
      p_clGetKernelWorkGroupInfo(k, D->dev, CL_KERNEL_PRIVATE_MEM_SIZE, sizeof(pm), &pm, 0);
      fprintf(f, "          %-11s work-groups up to %zu, local %llu B, private %llu B\n", nm, wg, (unsigned long long)lm, (unsigned long long)pm);
      p_clReleaseKernel(k);
    }
    // NVIDIA's verbose log: registers and spills by kernel
    const std::string log = D->Log(pr);
    for( size_t a = 0; a<log.size(); ) {
      size_t z = log.find('\n', a);
      if( z==std::string::npos ) z = log.size();
      const std::string ln = log.substr(a, z-a);
      if( ln.find("ptxas")!=std::string::npos && (ln.find("registers")!=std::string::npos || ln.find("Compiling")!=std::string::npos || ln.find("spill")!=std::string::npos) )
        fprintf(f, "          %s\n", ln.c_str());
      a = z+1;
    }
  }
  static int CtxUses2(const BankCfg& c) {
    for( byte k : c.ctx ) { const BCtx x = ParseCtx(k); for( int j = 0; j<3; j++ ) if( x.f[j]==F_I && x.m[j]>>16 ) return 1; }
    return 0;
  }
};
static std::unique_ptr<BankCl> g_bankcl;
// the device's bank, if there is a device to use
static BankCl* DevBank() {
  OclDev* d = Ocl();
  if( !d || !BankCl::Width(*d) ) return 0;
  if( !g_bankcl ) g_bankcl.reset(new BankCl(*d));
  return g_bankcl.get();
}

#else

struct BankCl {
  double run_s = 0;
  static void ListKernels(OclDev*, FILE*) {}
  bool Run(int, const BankCfg&, byte*, uint, const Tree&, const NetInt*, uint, const byte*, const std::vector<uint>&, std::vector<std::vector<byte>>*, short*, double*) { return false; }
};
static std::unique_ptr<BankCl> g_bankcl;
static BankCl* DevBank() { return 0; }

#endif
