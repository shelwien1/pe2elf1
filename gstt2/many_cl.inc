// many_cl.inc - several segments decoded at once on an OpenCL device.
//
// bk_code (bank_cl.inc) gives a lane a work-group: its work-items share the
// lane's arithmetic, wait for each other a dozen times a half byte, and an SM
// has registers for 16 such lanes.  Here a lane is one work-item (bm_code): it
// decodes bit by bit, computes the nodes on the byte's way only, and meets no
// other.  An SM has registers for several hundred of them, more than its share
// of one segment's lanes; so a launch takes lanes of several segments, each
// with its own models, and the updates of all of them.
//
// A segment's models and records are at fixed places (build constants) of a
// part of its own of one buffer, SB; the largest arrays, the slots' tables and
// the second indirect contexts, have buffers of their own.  The updates are
// bank_cl.inc's kernels, the segment being their second dimension.

#if GSTT_OPENCL

static const char* kManyClSrc = R"CLSRC(
#if PART==3
#define NP (KC+MAXM/2+1)                 // the first layer's inputs, in pairs: the contexts', the matches', 77
#define SEG(t, o) ((__global t*)(S0+(o)))
#define TB(t, o) ((__global const t*)(T0+(o)))
#define FD(f) lF[(f)*LW+lid]
// the 16 bytes at a, of an array of int
#define L4(a) ld4((__global const int4*)(a))
#define L2(a) ld2((__global const int4*)(a))
// (a test of what the shared counts cost: -DX2G, X2M, X2C do the gradients',
// the maps' or the other counts' atomics twice, the second time adding zz, 0)
// timing tests (wrong output): NOAT leaves out atomics, 1 the sets' counts,
// 2 their gradients, 4 the node's counts and the second layer's gradients,
// 8 the maps' counts, 16 the marks; X2D, X2E add the sets' counts, their
// gradients once more, at scattered rows (no two lanes on one address)
#ifndef NOAT
#define NOAT 0
#endif
#define NA(b) (NOAT&(b))
#ifdef X2D
#define X2D(x) x
#else
#define X2D(x)
#endif
#ifdef X2E
#define X2E(x) x
#else
#define X2E(x)
#endif
#ifdef X2G
#define X2G(x) x
#else
#define X2G(x)
#endif
#ifdef X2M
#define X2M(x) x
#else
#define X2M(x)
#endif
#ifdef X2C
#define X2C(x) x
#else
#define X2C(x)
#endif
// and loads, another place each time: X2T the shared tables', X2S the maps'
// states', X2W the weights', X2N the slots' next nodes'
#define X2(f, x) X2_##f(x)
#ifdef X2T
#define X2_T(x) +zz*(x)
#else
#define X2_T(x)
#endif
#ifdef X2S
#define X2_S(x) +zz*(x)
#else
#define X2_S(x)
#endif
#ifdef X2W
#define X2_W(x) +zz*(x)
#else
#define X2_W(x)
#endif
#ifdef X2N
#define X2_N(x) +zz*(x)
#else
#define X2_N(x)
#endif

// The adds to what the byte's node picks, a warp's lanes together (NVIDIA,
// inline PTX 6.0): a byte's first bits have few nodes, and all lanes add to
// them.  The lanes at one node are found by ballots on its bits (match.any is
// slow on a V100), and their sums meet in the first of them over a tree of
// shuffles; that one does the atomic.  -DWAGG=bits: 1 the node's use counts,
// 4 the second layer's gradients, 8 the first set's gradients at the first
// WAGG>>4 bits (0: 3); unless set, 5 without a network and none with one
// (V100, enwik8 at 4 segments a launch: 24.9 MB/s against 24.6; with a
// network 18.7 against 19.3 at 4, 21.6 against 21.4 at 8, the default
// there).  Integer sums: the same result
#if defined(ASM) && !defined(WAGG) && !defined(NET)
#define WAGG 5
#endif
#if defined(WAGG) && defined(ASM)
#define WAGGB ((WAGG>>4) ? (WAGG>>4) : 3)
inline uint w_active(void) { uint m; ASM volatile("activemask.b32 %0;" : "=r"(m)); return m; }
inline uint w_lane(void) { uint l; ASM volatile("mov.u32 %0, %%laneid;" : "=r"(l)); return l; }
inline uint w_ballot(uint am, uint f) { uint r; ASM volatile("{ .reg .pred q; setp.ne.u32 q, %1, 0; vote.sync.ballot.b32 %0, q, %2; }" : "=r"(r) : "r"(f), "r"(am)); return r; }
inline uint w_shfl(uint am, uint v, uint l) { uint r; ASM volatile("shfl.sync.idx.b32 %0, %1, %2, 31, %3;" : "=r"(r) : "r"(v), "r"(l), "r"(am)); return r; }
inline uint w_first(uint g) { return 31-CLZ(g&(0u-g)); }
// the sum over group g of the lanes in am, a tree: whose value each lane adds
// in each round (5 bits each), whether it adds (bits 0-4), the rounds (bit 8 on)
inline uint2 w_plan(uint am, uint la, uint g) {
  uint rel = popcount(g&((1u<<la)-1)), up = g&~((2u<<la)-1), s = 0, a = 0, n = 0;
  while( w_ballot(am, up) ) {
    s |= (up ? w_first(up) : la)<<(5*n); a |= (uint)(up!=0)<<n;
    up &= ~w_ballot(am, rel&1); rel >>= 1; n++;
  }
  return VEC2(uint, s, a|(n<<8));
}
inline uint w_sum(uint am, uint2 pl, uint v) {
  for( uint i = 0; i<(pl.y>>8); i++ ) { const uint t = w_shfl(am, v, (pl.x>>(5*i))&31); if( (pl.y>>i)&1 ) v += t; }
  return v;
}
inline ulong w_sum2(uint am, uint2 pl, ulong v) {
  for( uint i = 0; i<(pl.y>>8); i++ ) {
    const uint l = (pl.x>>(5*i))&31, a = w_shfl(am, (uint)v, l), b = w_shfl(am, (uint)(v>>32), l);
    if( (pl.y>>i)&1 ) v += ((ulong)b<<32)|a;
  }
  return v;
}
#define WG(b) (WAGG&(b))
#else
#define WG(b) 0
#endif

// GSTT2_CL_MPROF=1 (NVIDIA): where a lane's clock goes, by phase (MPT(k):
// the time since the last mark to phase k), summed over the lanes in PF
#if defined(MPROF) && defined(ASM) && defined(cl_khr_int64_base_atomics)
#define MPN 12
#define MPT(k) { uint c_; ASM volatile("mov.u32 %0, %%clock;" : "=r"(c_)); lpf[(k)*LW+lid] += c_-pc_; pc_ = c_; }
#define MPROF_ARG , __global long* PF
#else
#define MPT(k)
#define MPROF_ARG
#endif

// a lane's bits, one after another
__kernel WGSIZE(LW)
void bm_code(__constant Par* PP, __constant Ctx* CX, __global const uint* LN, __global Lane* LS, __global uchar* SB, __global const uchar* T0, __global uchar* D8, __global const uint* CODE,
             __global const int* TA, __global const int* TB1, __global const int* TC, __global const int* TD, __global ushort* I2,
             uint t0, uint eb, uint ep MPROF_ARG) {
  LMEM uint lF[F_N*LW];
  const uint lid = get_local_id(0), ln = LN[get_global_id(0)], zz = eb>>8;
  if( ln==~0u ) return;
  const uint sg = ln>>16, b = ln&0xFFFF;
  __constant const Par* p = PP+sg;
  __constant const Ctx* cx = CX+sg*KC;
  __global uchar* const S0 = SB+(size_t)sg*SEGSZ;
  __global Lane* const LA = LS+p->l0+b;
  __global Head* const LH = &LA->a;
  const uint i0 = b*p->cs, len = min(p->cs, p->n-i0);
  if( t0>=len ) { for( uint u = 0; u<eb; u++ ) SEG(uint, O_RY)[b*BE+u] = 0; return; }
  __global const int* const TAB = p->tq==0 ? TA : p->tq==1 ? TB1 : p->tq==2 ? TC : TD;
  const uint zs = p->tz;                // the slot of zeros
  __global int* const GR = SEG(int, O_GR);
  __global uchar* const D = D8+p->d0;
  // the lane's state
  uint b1 = LH->b1, b5 = LH->b5, b9 = LH->b9, b13 = LH->b13, w0 = LH->w0, w1 = LH->w1, w2 = LH->w2, wl = LH->wl, ls = LH->ls, fi = LH->fi;
  uint y = LH->last, rg = LH->rg, lw = LH->lo, sp = LH->sp;
  const uint se = LH->se;
  uint ml[MAXM], mt[MAXM], mb[MAXM], mc[MAXM], ms[MAXM];
  EACH(m, MAXM) { ml[m] = LH->mlen[m]; mt[m] = LH->mt[m]; mb[m] = LH->mb[m]; mc[m] = LH->cand[m]; ms[m] = ml[m] ? D[mb[m]+mt[m]] : 0; }
#ifdef NET
  int g = LH->g, h[H/4], yl[E/4], yh[E/4];
  {
    __global const int* q = (__global const int*)LA->h;
    EACH(j, H/4) h[j] = q[j];           // (8 bytes aligned only: a Lane is 760 bytes at H=64, E=32)
    q = (__global const int*)LA->y;
    EACH(j, E/4) {                      // four values of 16 bits: their low bytes, and their high ones
      const uint v = q[j*2], x = q[j*2+1];
      yl[j] = (int)((v&255)|((v>>8)&0xFF00)|((x&255)<<16)|((x&0xFF0000)<<8));
      yh[j] = (int)(((v>>8)&255)|((v>>16)&0xFF00)|((x&0xFF00)<<8)|(x&0xFF000000u));
    }
  }
#endif
  uint hh[KC], ru[KC], sb[KC], mk[KC];
  EACH(k, KC) hh[k] = ru[k] = sb[k] = mk[k] = 0;
  FD(F_LANE) = b+1;
#if WG(13)
  // the warp's lanes of this segment (a warp holds two where a segment's
  // lanes are not a multiple of 32): work-items l0 on, nl of them
  const uint wb = (uint)get_global_id(0)&~31u, s0 = max(p->l0, wb)-wb, s1 = min(p->l0+p->nl, wb+32)-wb;
  const uint sgm = (s1>=32 ? ~0u : (1u<<s1)-1)&~((1u<<s0)-1);
#endif
#if defined(MPROF) && defined(ASM) && defined(cl_khr_int64_base_atomics)
  LMEM uint lpf[MPN*LW];
  EACH(k, MPN) lpf[k*LW+lid] = 0;
  uint pc_;
  ASM volatile("mov.u32 %0, %%clock;" : "=r"(pc_));
#endif
  MPT(0)
  for( uint u = 0; u<eb; u++ ) {
    const uint t = t0+u, i = i0+t, rec = b*BE+u;
    if( t>=len ) { SEG(uint, O_RY)[rec] = 0; continue; }
    // ---- the fields, from the last byte ----
    const uint ch = y;
    if( t ) {
      const uint lc = ch>='A' && ch<='Z' ? ch+32 : ch, o1 = b1&255, o2 = b1&0xFFFF, o = (o1<<8)|ch;
      if( t>1 ) SEG(ushort, O_I1)[b*256+o1] = (ushort)((fi<<8)|ch);
      if( t>2 && p->i2 ) I2[p->i20+((b<<16)|o2)] = (ushort)(((fi>>8)&0xFF00)|ch);
      fi = SEG(ushort, O_I1)[b*256+ch];
      if( p->i2 ) fi |= (uint)I2[p->i20+((b<<16)|o)]<<16;
      b13 = (b13<<8)|(b9>>24); b9 = (b9<<8)|(b5>>24); b5 = (b5<<8)|(b1>>24); b1 = (b1<<8)|ch;
      const bool al = (lc>='a' && lc<='z') || ch>=128;
      if( al ) { w0 = bk_word(w0, lc); wl = min(wl+1, 15u); }
      else { if( w0 ) { w2 = w1; w1 = w0; } w0 = 0; wl = 0; }
      if( ch==10 ) ls = t;
    }
    const uint c1 = b1&255, c2 = (b1>>8)&255;
    FD(F_B1) = b1; FD(F_B5) = b5; FD(F_W0) = w0; FD(F_W1) = w1; FD(F_W2) = w2; FD(F_I) = fi;
    FD(F_CL) = t ? min(t-ls, 255u)|(wl<<8) : 0;
#if SETS>4
    uint rc = 0;
    {
      const uint R = p->R;
      const uint r = (t>=R ? D[i-R] : 0)|((uint)(t>=R-1 ? D[i-R+1] : 0)<<8)|((uint)(t>=R+1 ? D[i-R-1] : 0)<<16)|((uint)(t>=2*R ? D[i-2*R] : 0)<<24);
      FD(F_R) = r; FD(F_RP) = (t>=3*R ? D[i-3*R] : 0)|((i%R)<<8);
      rc = r&255;
    }
#else
    FD(F_R) = 0; FD(F_RP) = 0;
#endif
    // ---- the matches ----
    uint now[MAXM];
    EACH(m, MAXM) {
      const uint mn = m==0 ? ML0 : m==1 ? ML1 : ML2;
      if( t ) {
        if( ml[m] ) { if( ms[m]==ch ) { mt[m]++; ml[m] = min(ml[m]+1, 400u); } else ml[m] = 0; }
        if( !ml[m] && mc[m] ) {                            // looked up a byte ago: does it agree?
          const uint q = mc[m]-1, qt = q/p->nl, qb = (q-qt*p->nl)*p->cs, qp = qb+qt, w = qp>>2;
          __global const uint* D32 = (__global const uint*)D;
          uint v[5];
          EACH(j, 5) v[j] = D32[w>(uint)j ? w-j : 0];
          const uint e0 = tail4(v[0], v[1], qp)^swap4(b1), e1 = tail4(v[1], v[2], qp)^swap4(b5);
          const uint e2 = tail4(v[2], v[3], qp)^swap4(b9), e3 = tail4(v[3], v[4], qp)^swap4(b13);
          uint z = e0 ? CLZ(e0)>>3 : e1 ? 4+(CLZ(e1)>>3) : e2 ? 8+(CLZ(e2)>>3) : e3 ? 12+(CLZ(e3)>>3) : 16;
          z = min(z, min(qt+1, t));
          if( z>=mn ) { ml[m] = z; mt[m] = qt+1; mb[m] = qb; }
        }
        if( ml[m] && (mt[m]>=p->cs || mb[m]+mt[m]>=p->n || (mt[m]>=t0 && (mb[m]!=i0 || mt[m]>=t))) ) ml[m] = 0;
      }
      uint x = bk_mix((uint)m, b1);
      if( mn==8 ) x = bk_mix(x, b5);
      if( m==2 ) {                                         // the lane's own table, at once
        SEG(uint, O_RM)[rec*MAXM+m] = ~0u;
        mc[m] = 0;
        if( t>=mn ) {
          __global uint* const lt = SEG(uint, O_MHT)+(2u<<MHB)+(b<<LMB)+(bk_mhash(x)>>(32-LMB));
          const uint pv = *lt;
          if( !ml[m] && pv ) mc[m] = pv*p->nl+b+1;
          *lt = t;
        }
      } else {
      x = t>=mn ? bk_mhash(x)>>(32-MHB) : ~0u;
      SEG(uint, O_RM)[rec*MAXM+m] = x;
      mc[m] = t>=mn && !ml[m] ? SEG(const uint, O_MHT)[((uint)m<<MHB)+x] : 0;
      }
      ms[m] = ml[m] ? D[mb[m]+mt[m]] : 0;
      now[m] = ml[m] ? (1u<<31)|(bk_mlq(ml[m])<<8)|ms[m] : 0;
    }
    uint2 ha[KC], hb[KC];
    ulong win = 0;
    // the slots' two places: their first words, side by side
#define PLACES \
    EACH(k, KC) { \
      const uint ix = cx[k].off+(hh[k]>>(32-cx[k].bits)); \
      ha[k] = as_uint2(L2(TAB+(size_t)ix*16)); hb[k] = as_uint2(L2(TAB+(size_t)(ix^1)*16)); \
    }
    EACH(k, KC) hh[k] = bk_fin(bk_mix(bk_mix(bk_mix(cx[k].seed, FD(cx[k].f[0])&cx[k].m[0]), FD(cx[k].f[1])&cx[k].m[1]), FD(cx[k].f[2])&cx[k].m[2]));
    PLACES
    MPT(1)
#ifdef NET
    // ---- the network, while they load ----
    if( t ) {
      const uint sy3 = SEG(const uchar, O_SYM)[ch]*3;
      __global const i64* X = SEG(const i64, O_NX)+sy3*H;
      int rh[H/4], hq[H/4];             // the reset state; the state, the word in turn first
      EACH(j, H/4) { rh[j] = 0; hq[j] = h[j]; }
      for( int w = 0; w<H/4; w++ ) {
        uint o = 0;
        const int hw = hq[0];
        EACH(j, 4) {
          const int r = w*4+j;
          int s = 0;
          EACH(a, H/16) { const int4 v = L4(SEG(const int, O_NH)+((H/16+a)*H+r)*4); s = dp4ss(dp4ss(dp4ss(dp4ss(s, v.x, h[a*4]), v.y, h[a*4+1]), v.z, h[a*4+2]), v.w, h[a*4+3]); }
          const int z = (int)clamp((X[H+r]+(i64)p->mh[1]*s)>>NETF, (i64)-256, (i64)255);
          const int v = TB(short, O_SGT)[z+256];
          o |= (uint)(((v*(int)(char)(hw>>(8*j))+128)>>8)&255)<<(8*j);
        }
        EACH(j, H/4-1) { rh[j] = rh[j+1]; hq[j] = hq[j+1]; }
        rh[H/4-1] = (int)o; hq[H/4-1] = hw;
      }
      int hn[H/4];
      EACH(j, H/4) hn[j] = 0;
      for( int w = 0; w<H/4; w++ ) {
        uint o = 0;
        const int hw = hq[0];
        EACH(j, 4) {
          const int r = w*4+j;
          int s = 0, x = 0;
          EACH(a, H/16) { const int4 v = L4(SEG(const int, O_NH)+(a*H+r)*4); s = dp4ss(dp4ss(dp4ss(dp4ss(s, v.x, h[a*4]), v.y, h[a*4+1]), v.z, h[a*4+2]), v.w, h[a*4+3]); }
          EACH(a, H/16) { const int4 v = L4(SEG(const int, O_NH)+((2*(H/16)+a)*H+r)*4); x = dp4ss(dp4ss(dp4ss(dp4ss(x, v.x, rh[a*4]), v.y, rh[a*4+1]), v.z, rh[a*4+2]), v.w, rh[a*4+3]); }
          const int q = (int)clamp((X[r]+(i64)p->mh[0]*s)>>NETF, (i64)-256, (i64)255);
          const int z = (int)clamp((X[2*H+r]+(i64)p->mh[2]*x)>>NETF, (i64)-256, (i64)255);
          const int zv = TB(short, O_SGT)[q+256], cv = TB(short, O_SGT)[512+z+256];
          o |= (uint)((((256-zv)*(int)(char)(hw>>(8*j))+zv*cv+128)>>8)&255)<<(8*j);
        }
        EACH(j, H/4-1) { hn[j] = hn[j+1]; hq[j] = hq[j+1]; }
        hn[H/4-1] = (int)o; hq[H/4-1] = hw;
      }
      EACH(j, H/4) h[j] = hn[j];
      for( int w = 0; w<E/4; w++ ) {
        uint o = 0, o9 = 0;
        EACH(j, 4) {
          const int r = w*4+j;
          int s = 0;
          EACH(a, H/16) { const int4 v = L4(SEG(const int, O_NO)+(a*(E+1)+r)*4); s = dp4ss(dp4ss(dp4ss(dp4ss(s, v.x, h[a*4]), v.y, h[a*4+1]), v.z, h[a*4+2]), v.w, h[a*4+3]); }
          const int q = (int)clamp(((i64)p->mo*s+(1<<(NETF-1)))>>NETF, (i64)-256, (i64)255);
          o |= (uint)(q&255)<<(8*j); o9 |= (uint)((q>>8)&255)<<(8*j);
        }
        EACH(j, E/4-1) { yl[j] = yl[j+1]; yh[j] = yh[j+1]; }
        yl[E/4-1] = (int)o; yh[E/4-1] = (int)o9;
      }
      {
        int s = 0;
        EACH(a, H/16) { const int4 v = L4(SEG(const int, O_NO)+(a*(E+1)+E)*4); s = dp4ss(dp4ss(dp4ss(dp4ss(s, v.x, h[a*4]), v.y, h[a*4+1]), v.z, h[a*4+2]), v.w, h[a*4+3]); }
        if( p->gx ) { int x = 0; EACH(a, H/16) { const int4 v = L4(SEG(const int, O_NO)+((H/16)*(E+1)+a)*4); x = dp4ss(dp4ss(dp4ss(dp4ss(x, v.x, h[a*4]), v.y, h[a*4+1]), v.z, h[a*4+2]), v.w, h[a*4+3]); } s += x*256; }
        g = (int)clamp(((i64)p->mg*s+p->gb)>>NETF, (i64)-255, (i64)1023);
      }
    }
#endif
    MPT(2)
    // ---- the byte's bits ----
    uint c0 = 1, nv[KC];
    EACH(k, KC) nv[k] = 0;
    uint2 rj = VEC2(uint, 0, 0);
    // whether the first layer learns from a bit that it predicted well
    const uint smp = (t*p->nl+b+1)*0x9E3779B1u;
    for( uint bt = 0; bt<8; bt++ ) {
      const uint dd = bt&3, hf = bt>>2;
      if( dd==0 ) {
        // the slots, found or to be replaced
        if( hf ) { EACH(k, KC) hh[k] = bk_h2(hh[k], c0); PLACES }
        {                                                  // the next eight bytes of code: a half byte takes no more
          const uint w = min(sp, se)>>2, sh = (sp&3)*8, c = CODE[w], d = CODE[w+1], e = CODE[w+2];
          const uint lo = sh ? (c>>sh)|(d<<(32-sh)) : c, hi = sh ? (d>>sh)|(e<<(32-sh)) : d;
          win = ((ulong)swap4(lo)<<32)|swap4(hi);
          if( sp>=se ) win = ~(ulong)0; else if( se-sp<8 ) win |= ~(ulong)0>>(8*(se-sp));       // 0xFF past the end
        }
        EACH(k, KC) {
          const uint tag = bk_tag(hh[k]), ix = cx[k].off+(hh[k]>>(32-cx[k].bits));
          const bool g0 = (ha[k].x>>16)==tag, g1 = !g0 && (hb[k].x>>16)==tag, hit = g0 || g1;
          const uint sl = ix^(g0 ? 0 : g1 ? 1 : used(hb[k].x, hb[k].y)<used(ha[k].x, ha[k].y)), m = markof(sl), z = ((u*KC+k)*2+hf)*p->nl+b;
          SEG(uint, O_RS)[z] = sl|((uint)hit<<31); SEG(ushort, O_RT)[z] = (ushort)tag;
          mk[k] = m|((atomic_or(SEG(uint, O_MRK)+(m>>4), 1u<<((m&15)*2))>>((m&15)*2))<<31);
          if( !hf ) ru[k] = hit ? (g0 ? ha[k].x : hb[k].x)&0xFFFF : 0;
          nv[k] = hit ? (g0 ? ha[k].y : hb[k].y) : 0;
          sb[k] = hit ? sl : zs;
        }
      }
      MPT(3)
      // ---- the inputs ----
      int x[NP];
      uint en[KC], er[KC], cf = 0;
      EACH(k, KC) {
        en[k] = TB(ushort, O_NQ)[nv[k]&1023]+TB(uchar, O_PQ)[nv[k]>>20] X2(T, TB(ushort, O_NQ)[(nv[k]+1)&1023]+TB(uchar, O_PQ)[(nv[k]>>20)^1]);
        const uint sy = ru[k]>>8, rn = min(ru[k]&255, 63u);
        er[k] = rn && ((sy|256)>>(8-bt))==c0 ? (rn*8+bt)*2+((sy>>(7-bt))&1) : 0;
        if( k>=1 && k<6 ) cf |= ((en[k]>>12)&3)<<(2*(5-k));
      }
      EACH(k, KC) {
        const int a = SEG(const short, O_MST)[k*MAPS+(en[k]&0xFFF)] X2(S, SEG(const short, O_MST)[k*MAPS+((en[k]+1)&0xFFF)]), c = SEG(const short, O_MST)[k*MAPS+MAPN+er[k]] X2(S, SEG(const short, O_MST)[k*MAPS+MAPN+(er[k]^1)]);
        x[k] = (a&0xFFFF)|(c<<16);
      }
      MPT(4)
      uint mr[MAXM];                    // the matches' entries, + 1<<31 if they say 1; ~0: none
      {
        int v[MAXM];
        EACH(m, MAXM) {
          const uint w = now[m], sy = w&255, bit = (sy>>(7-bt))&1;
          const bool on = w && ((sy|256)>>(8-bt))==c0;
          const uint e = KC*MAPS+m*MATN+((w>>8)&63)*8+bt;
          const int r = SEG(const short, O_MST)[e];
          v[m] = on ? (bit ? r : -r) : 0;
          mr[m] = on ? (e+KC*MAPK-KC*MAPS)|(bit<<31) : ~0u;
        }
        x[KC] = (v[0]&0xFFFF)|(v[1]<<16);
        x[KC+1] = 77|(v[2]<<16);
      }
      // ---- the first layer ----
      uint row[SETS];
      row[0] = c0; row[1] = p->so[1]+c1*8+bt; row[2] = p->so[2]+cf; row[3] = p->so[3]+c2*8+bt;
#if SETS>4
      row[4] = p->so[4]+rc*8+bt;
#endif
      int o[5];
      o[4] = 0;
      {
        int wv[SETS][(NP+3)/4*4];
        EACH(s, SETS) EACH(j, (NP+3)/4) {
          __global const int* q = SEG(const int, O_WS)+row[s]*KP2+j*4;
          if( NP-j*4<=2 ) { const int2 v = L2(q); wv[s][j*4] = v.x; wv[s][j*4+1] = v.y; }
          else { const int4 v = L4(q); wv[s][j*4] = v.x; wv[s][j*4+1] = v.y; wv[s][j*4+2] = v.z; wv[s][j*4+3] = v.w; }
#ifdef X2W
          if( NP-j*4>2 ) { const int4 v = L4(q+KP2*8); wv[s][j*4] += zz*v.x; wv[s][j*4+1] += zz*v.y; wv[s][j*4+2] += zz*v.z; wv[s][j*4+3] += zz*v.w; }
#endif
        }
        EACH(s, SETS) {
          int l = 0, z = 0;
          EACH(j, NP) { l = dotlo(l, x[j], wv[s][j]); z = dothi(z, x[j], wv[s][j]); }
          o[s] = clip((int)((uint)l+((uint)z<<8))>>12, STLIM);
        }
      }
      MPT(5)
      // ---- the second one and the final maps ----
      const int4 v2 = L4(SEG(const int, O_W2)+c0*8), v3 = L4(SEG(const int, O_W2)+c0*8+4);
      const int z2 = (v2.x>>16)*o[0]+(v2.y>>16)*o[1]+(v2.z>>16)*o[2]+(v2.w>>16)*o[3]+(v3.x>>16)*(SETS>4 ? o[4] : 77)+(SETS>4 ? (v3.y>>16)*77 : 0);
      const int f = clip(z2>>12, STFLIM), oc = clip(f, STLIM)+2048, jj = oc>>7, fr = oc&127;
      int q = 0;
      {
        __global const ushort* A = SEG(const ushort, O_APM)+jj;
        const uint e1 = (256+(c1<<8|c0))*33, e2 = (256+65536+bk_ah2(c1<<8|c2, c0))*33;
        const uint p00 = A[c0*33], p01 = A[c0*33+1], p10 = A[e1], p11 = A[e1+1], p20 = A[e2], p21 = A[e2+1];
        q = (int)(((p00*(128-fr)+p01*fr)>>7)+((p10*(128-fr)+p11*fr)>>7)+((p20*(128-fr)+p21*fr)>>7));
      }
      const int pm = TB(ushort, O_SQ)[STFLIM+f], id = SEG(const short, O_TID)[c0];
      uint pr = clamp((pm*2+q)/5, 4, 65535-3);
#ifdef NET
      {
        const int ix = id<0 ? 0 : id;
        int l = 0, z = 0;
        EACH(a, E/16) {
          const int4 v = L4(SEG(const int, O_NV)+(ix*(E/16)+a)*4);
          l = dp4su(dp4su(dp4su(dp4su(l, v.x, yl[a*4]), v.y, yl[a*4+1]), v.z, yl[a*4+2]), v.w, yl[a*4+3]);
          z = dp4ss(dp4ss(dp4ss(dp4ss(z, v.x, yh[a*4]), v.y, yh[a*4+1]), v.z, yh[a*4+2]), v.w, yh[a*4+3]);
        }
        const int n = (int)(((i64)p->mv*(l+z*256)+SEG(const i64, O_NC)[ix])>>NETF);
        pr = TB(ushort, O_SQ)[STFLIM+clip(((TB(short, O_ST)[pr>>4]*(256+g))>>8)+n, STFLIM)];
      }
#endif
      MPT(6)
      // ---- the bit (ac.inc) ----
      uint bit;
      if( id<0 ) bit = SEG(const char, O_FORCE)[c0]>0;
      else {
        const uint r = mul_hi(rg, pr<<16);
        bit = lw<r;
        if( bit ) rg = r; else { lw -= r; rg -= r; }
        while( rg<(1u<<24) ) { rg <<= 8; lw = (lw<<8)|(uint)(win>>56); win <<= 8; sp++; }
      }
      const uint cn = c0;
      c0 = c0*2+bit;
      // the next nodes load while this bit's counts and gradients go out
      if( dd<3 ) EACH(k, KC) nv[k] = (uint)TAB[(size_t)sb[k]*16+((c0&((2u<<dd)-1))|(2u<<dd))] X2(N, (uint)TAB[(size_t)(sb[k]==zs ? zs : sb[k]^2)*16+((c0&((2u<<dd)-1))|(2u<<dd))]);
      MPT(7)
      // ---- what it adds to the shared counts and gradients ----
#if WG(13)
      // the lanes at node cn: all of the segment at the first bit (the same
      // bit and byte)
      const uint am = w_active(), la = w_lane();
      uint p0 = am&sgm;
      for( uint i = 0; i<bt; i++ ) { const uint f = (cn>>i)&1, v = w_ballot(am, f); p0 &= f ? v : ~v; }
      const uint2 pl = w_plan(am, la, p0);
      const bool ld = la==w_first(p0);
#endif
      if( !NA(8) ) EACH(k, KC) {
        if( en[k]>>15 ) { atomic_add(SEG(uint, O_MACC)+(bt>>p->ws)*MAPT+k*MAPK+(en[k]&0xFFF), 1+(bit<<16)); X2M(atomic_add(SEG(uint, O_MACC)+(bt>>p->ws)*MAPT+k*MAPK+(en[k]&0xFFF), zz)); }
        if( er[k] ) { atomic_add(SEG(uint, O_MACC)+k*MAPK+MAPN+(er[k]>>1), 1+((uint)(bit==(er[k]&1))<<16)); X2M(atomic_add(SEG(uint, O_MACC)+k*MAPK+MAPN+(er[k]>>1), zz)); }
      }
      if( !NA(8) ) EACH(m, MAXM) if( mr[m]!=~0u ) { atomic_add(SEG(uint, O_MACC)+(mr[m]&0x7FFFFFFF), 1+((uint)(bit==mr[m]>>31)<<16)); X2M(atomic_add(SEG(uint, O_MACC)+(mr[m]&0x7FFFFFFF), zz)); }
      MPT(8)
      const bool rare = p->gl && !((smp+bt*0x85EBCA6Bu)>>(32-p->gl));
      EACH(s, SETS) {
        int e = (int)(bit<<16)-TB(ushort, O_SQ)[STFLIM+o[s]];
        if( abs(e)<p->gs ) e = rare ? e*(1<<p->gl) : 0;
        const uint sr = ((uint)b*2654435761u^(uint)s*0x85EBCA6Bu^bt*0x27D4EB2Fu)%ROWS;
        X2D(atomic_add(SEG(uint, O_CNT)+(ep&1)*ROWS+sr, zz));
        if( !NA(1) ) {
#if WG(1)
        if( s==0 ) { if( ld ) atomic_add(SEG(uint, O_CNT)+(ep&1)*ROWS+row[0], popcount(p0)); } else
#endif
        atomic_inc(SEG(uint, O_CNT)+(ep&1)*ROWS+row[s]);
        }
        X2C(atomic_add(SEG(uint, O_CNT)+(ep&1)*ROWS+row[s], zz));
#if WG(8)
        if( s==0 && bt<WAGGB ) {                           // (the same for all of am)
          EACH(j, NP) {
            const int a = bk_grad((short)x[j], e, p->s1), c = bk_grad(x[j]>>16, e, p->s1);
#ifdef cl_khr_int64_base_atomics
            const ulong v = w_sum2(am, pl, ((ulong)(uint)c<<32)+(ulong)(long)a);
            if( ld && v ) atom_add((__global long*)(GR+(row[0]*KP2+j)*2), (long)v);
#else
            const uint va = w_sum(am, pl, (uint)a), vc = w_sum(am, pl, (uint)c);
            if( ld && (va|vc) ) { GADD(row[0]*KP2+j, (int)va, (int)vc); }
#endif
          }
        } else
#endif
        if( e && !NA(2) ) EACH(j, NP) {
          const int sh = s==2 ? p->s2 : p->s1, a = bk_grad((short)x[j], e, sh), c = bk_grad(x[j]>>16, e, sh);
          if( a|c ) { GADD(row[s]*KP2+j, a, c); X2G(GADD(row[s]*KP2+j, (int)zz, (int)zz)); X2E(GADD(sr*KP2+j, (int)zz, (int)zz)); }
        }
      }
#if WG(1)
      if( ld && !NA(4) ) atomic_add(SEG(uint, O_CNT)+(ep&1)*ROWS+p->so[SETS]+cn, popcount(p0));
#else
      if( !NA(4) ) atomic_inc(SEG(uint, O_CNT)+(ep&1)*ROWS+p->so[SETS]+cn);
#endif
      MPT(9)
      X2C(atomic_add(SEG(uint, O_CNT)+(ep&1)*ROWS+p->so[SETS]+cn, zz));
      if( !NA(4) ) {
        const int e = (int)(bit<<16)-pm;
#if WG(4)
        EACH(s, SETS) { const uint v = w_sum(am, pl, (uint)bk_grad(o[s], e, p->s1)); if( ld && v ) atomic_add(SEG(int, O_G2)+cn*8+s, (int)v); }
        { const uint v = w_sum(am, pl, (uint)bk_grad(77, e, p->s1)); if( ld && v ) atomic_add(SEG(int, O_G2)+cn*8+SETS, (int)v); }
#else
        EACH(s, SETS) { atomic_add(SEG(int, O_G2)+cn*8+s, bk_grad(o[s], e, p->s1)); X2C(atomic_add(SEG(int, O_G2)+cn*8+s, (int)zz)); }
        atomic_add(SEG(int, O_G2)+cn*8+SETS, bk_grad(77, e, p->s1));
        X2C(atomic_add(SEG(int, O_G2)+cn*8+SETS, (int)zz));
#endif
      }
      if( bt<4 ) rj.x |= (uint)(jj+(fr>>6))<<(8*bt); else rj.y |= (uint)(jj+(fr>>6))<<(8*(bt-4));
      if( dd==3 && !NA(16) ) EACH(k, KC) if( mk[k]>>31 ) { const uint m = mk[k]&0x7FFFFFFF; atomic_or(SEG(uint, O_MRK)+(m>>4), 2u<<((m&15)*2)); }
      MPT(10)
    }
    y = c0&255;
    D[i] = (uchar)y;
    SEG(uint, O_RY)[rec] = y|256|(c1<<24)|(c2<<16);
    SEG(uint, O_RJ)[rec*2] = rj.x; SEG(uint, O_RJ)[rec*2+1] = rj.y;
  }
  LH->b1 = b1; LH->b5 = b5; LH->b9 = b9; LH->b13 = b13; LH->w0 = w0; LH->w1 = w1; LH->w2 = w2; LH->wl = wl; LH->ls = ls; LH->fi = fi;
  LH->last = y; LH->rg = rg; LH->lo = lw; LH->sp = sp;
  EACH(m, MAXM) { LH->mlen[m] = ml[m]; LH->mt[m] = mt[m]; LH->mb[m] = mb[m]; LH->cand[m] = mc[m]; }
#ifdef NET
  LH->g = g;
  {
    __global int* q = (__global int*)LA->h;
    EACH(j, H/4) q[j] = h[j];
    q = (__global int*)LA->y;
    EACH(j, E/4) {
      const uint a = yl[j], c = yh[j];
      q[j*2] = (int)((a&255)|((c&255)<<8)|((a&0xFF00)<<8)|((c&0xFF00)<<16));
      q[j*2+1] = (int)(((a>>16)&255)|((c>>8)&0xFF00)|((a>>8)&0xFF0000)|(c&0xFF000000u));
    }
  }
#endif
#if defined(MPROF) && defined(ASM) && defined(cl_khr_int64_base_atomics)
  MPT(11)
  EACH(k, MPN) atom_add(PF+k, (long)lpf[k*LW+lid]);
  atom_add(PF+MPN, (long)1);
#endif
}
#endif
)CLSRC";

// The host's side: one per device, its buffers kept from one run to the next.
struct ManyCl {
  typedef BankCl::Par Par;
  typedef BankCl::Ctx Ctx;
  typedef BankCl::Lane Lane;
  enum { TABS = 4, MAXSEGS = 32 };
  // bm_code's work-group: GSTT2_CL_LW=N (a multiple of 32; 32 unless set).
  // It uses so many registers that an SM holds one group of 256, and a
  // segment's 1312 lanes would keep only 6 SMs busy: small groups spread over
  // all
  static int Lw() { const char* e = getenv("GSTT2_CL_LW"); const int w = e ? atoi(e) : 32; return w>=32 && w<=1024 && w%32==0 ? w : 32; }
  // a segment to decode
  struct Job { const BankCfg* c; byte* d; uint n; const Tree* tr; const NetInt* net; const byte* code; const std::vector<uint>* len; };
  // what a program is built for
  struct Shape {
    int K, S, h, e, B, nl;                       // contexts, weight sets, the network's sizes (0: none), an epoch's bytes, the most lanes of a segment
    bool operator==(const Shape& o) const { return K==o.K && S==o.S && h==o.h && e==o.e && B==o.B && nl==o.nl; }
  };
  // the places of a segment's arrays, in bytes
  enum { NH, NO, NV, NC, TID, FORCE, SYM, NX, MST, W2, G2, CNT, WS, MACC, MRK, RY, RJ, RM, RT, RS, I1, GR, MHT, APM, WT, MAP, AK, AS, AACC, NO_ };
  enum { SQ, ST, PQ, NQ, SGT, ISQ, NT };
  struct Prog { Shape z; cl_kernel kc, ku, ka, ki, kz; size_t at[NO_], seg, t[NT], tn; int regs, ab2; };
  OclDev& D;
  std::deque<Prog> progs;
  enum { PP, CX, LN, LS, SB, T0, D8, CODE, TA, TZ = TA+TABS, I2 = TZ, PF, NB };
  BankCl::Mem b[NB];
  uint most = ~0u;                               // the steps at most (a test's)
  const Prog* tab_of = 0;                        // whose tables T0 holds
  double run_s = 0;
  std::atomic<double>* began = 0;                // when the run's kernels were there
  std::vector<const std::atomic<bool>*> stop;    // a run ends early when all of them are set
  bool Stopped() const { for( auto x : stop ) if( !x->load(std::memory_order_relaxed) ) return false; return !stop.empty(); }
  std::atomic<qword>* done = 0;

  ManyCl(OclDev& d) : D(d) {}
  ~ManyCl() { for( auto& p : progs ) for( cl_kernel k : {p.kc, p.ku, p.ka, p.ki, p.kz} ) if( k ) p_clReleaseKernel(k); for( auto& x : b ) if( x.m ) p_clReleaseMemObject(x.m); }

  // the segments a launch at most: GSTT2_CL_SEGS=N, 0: not this decoder but
  // bk_code, a segment at a time.  Which is faster depends on the chip
  // (enwik8 with a network): a V100 (compute capability 7.0) 21.4 MB/s here,
  // 15.0 with bk_code; an RTX 3090 (8.6) 19.9 here, 30.8 with bk_code.  So
  // NVIDIA's chips from 8.0 on take bk_code, other GPUs 4 segments, 8 with a
  // network (V100: 24.9 MB/s at 4 against 23.7 at 8; with a network 21.4 at 8
  // against 19.3 at 4)
  static int Segs(const OclDev& D, bool net = false) {
    if( const char* e = getenv("GSTT2_CL_SEGS") ) return std::max(0, std::min(int(MAXSEGS), atoi(e)));
    if( getenv("GSTT2_CL_W") ) return 0;
    return (D.type&CL_DEVICE_TYPE_GPU) && D.cc<80 ? (net ? 8 : 4) : 0;
  }
  static Shape ShapeOf(const BankCfg& c, const NetInt* net) { return {int(c.ctx.size()), c.R ? 5 : 4, net ? net->c.h : 0, net ? net->c.e : 0, c.B, BK_MAXLANES}; }
  // whether this decoder does a segment
  static bool Can(const OclDev& D, const BankCfg& c, uint n, const NetInt* net) {
    return Segs(D) && D.maxwg>=size_t(Lw()) && c.ctx.size()<=14 && c.ctx.size()>=1 && (!net || (BankCl::Fits(*net) && BankCl::ByBytes(*net) && net->c.e%16==0)) && NChunks(n, c.csize)<=BK_MAXLANES;
  }
  // the device memory of a segment, about
  static qword Bytes(const BankCfg& c, uint n) {
    const int nl = int(NChunks(n, c.csize));
    return TableBytes(c, nl)+(BankCl::CtxUses2(c) ? qword(nl)<<17 : 0)+(qword(nl)<<(BK_LMB+2))+(qword(80)<<20)+n*2;
  }
  static qword Room(const OclDev& D) { return D.gmem/16*15-(qword(256)<<20); }

  // where a segment's arrays are, as the kernels' options too
  static std::string Places(Prog& p) {
    const Shape& z = p.z;
    const int K = z.K, H = z.h ? z.h : 64, E = z.h ? z.e : 32, KP = 32;
    int rows = 256;
    for( int s = 0; s<z.S; s++ ) rows += Bank::SetRows(s);
    const size_t nr = size_t(z.nl)*z.B, maps = size_t(K)*(BK_MAPN+BK_RUNN)+BK_MAXM*BK_MATN, wts = size_t(rows-256)*KP, apms = size_t(256+65536+65536)*33;
    p.ab2 = 10;
    while( (size_t(1)<<p.ab2)<=nr*K*2 ) p.ab2++;
    const size_t sums = (size_t(1)<<18)+(size_t(1)<<p.ab2)+8;
    size_t sz[NO_];
    sz[NH] = size_t(3)*H*H; sz[NO] = size_t(H)*(E+2); sz[NV] = size_t(256)*E; sz[NC] = 256*8; sz[TID] = 512; sz[FORCE] = 256; sz[SYM] = 256; sz[NX] = size_t(256)*3*H*8;
    sz[MST] = (maps+size_t(K)*BK_RUNN)*2; sz[W2] = 256*8*4; sz[G2] = 256*8*4; sz[CNT] = size_t(rows)*8; sz[WS] = wts*2; sz[MACC] = maps*32; sz[MRK] = (size_t(1)<<BankCl::MKB)/4;
    sz[RY] = nr*4; sz[RJ] = nr*8; sz[RM] = nr*BK_MAXM*4; sz[RT] = nr*K*4; sz[RS] = nr*K*8; sz[I1] = size_t(z.nl)*512; sz[GR] = wts*4+size_t(rows-256)*8; sz[MHT] = (size_t(8)<<BK_MHB)+(size_t(z.nl)<<(BK_LMB+2));
    sz[APM] = apms*2; sz[WT] = wts*4; sz[MAP] = maps*4; sz[AK] = sums*8; sz[AS] = sums*32; sz[AACC] = apms*4;
    p.seg = 0;
    for( int k = 0; k<NO_; k++ ) { p.at[k] = p.seg; p.seg += (sz[k]+255)/256*256; }
    static const size_t tz[NT] = {(2*ST_FLIM+2)*2, 4096*2, 4096, 1024*2, 1024*2, 1024*4};
    p.tn = 0;
    for( int k = 0; k<NT; k++ ) { p.t[k] = p.tn; p.tn += (tz[k]+127)/128*128; }
    std::string def;
    auto d = [&](const char* n, size_t v) { def += std::string(" -D")+n+"="+std::to_string(v); };
    static const char* const on[NO_] = {"O_NH", "O_NO", "O_NV", "O_NC", "O_TID", "O_FORCE", "O_SYM", "O_NX", "O_MST", "O_W2", "O_G2", "O_CNT", "O_WS", "O_MACC", "O_MRK", "O_RY", "O_RJ", "O_RM", "O_RT", "O_RS", "O_I1", "O_GR", "O_MHT", "O_APM", "O_WT", "O_MAP", "O_AK", "O_AS", "O_AACC"};
    static const char* const tn[NT] = {"O_SQ", "O_ST", "O_PQ", "O_NQ", "O_SGT", "O_ISQ"};
    d("MANY", 1); d("SEGSZ", p.seg);
    for( int k = 0; k<NO_; k++ ) d(on[k], p.at[k]);
    for( int k = 0; k<NT; k++ ) d(tn[k], p.t[k]);
    d("KC", K); d("BE", z.B); d("ROWS", rows); d("MAPT", maps); d("LW", Lw());
    if( z.h ) d("NET", 1);
    return def;
  }
  static void Source(const Shape& z, int part, std::string& src, std::string& o) {
    BankCl::Source({part==2 ? 0 : 32, 32, z.S, z.h ? z.h : 64, z.h ? z.e : 32, 0, 0, 1, 1, z.K}, src, o);
    o.replace(o.find("PART=")+5, 1, std::to_string(part));
    src += kManyClSrc;
  }
  static bool MProf() { const char* e = getenv("GSTT2_CL_MPROF"); return e && atoi(e)>0; }
  const Prog* Get(const Shape& z) {
    for( auto& p : progs ) if( p.z==z ) return &p;
    progs.push_back(Prog());
    Prog& p = progs.back();
    p.z = z; p.kc = p.ku = p.ka = p.ki = p.kz = 0; p.regs = 0;
    const int K = z.K;
    const std::string def = Places(p);
    for( int part = 3; part>=2 && D.ok; part-- ) {
      std::string src, o, how;
      Source(z, part, src, o);
      const std::string tag = (part==3 ? "bm_code-K" : "bm_upd-K")+std::to_string(K)+"-S"+std::to_string(z.S)+(z.h ? "-N"+std::to_string(z.h)+"x"+std::to_string(z.e) : "")+"-B"+std::to_string(z.B);
      cl_program pr = Build(src, o+def+(part==3 && MProf() ? " -DMPROF" : ""), tag, part==3 ? "bm_code" : "", &how, &p.regs);
      if( !pr ) return 0;
      if( D.prof ) say("opencl: %s:%s\n", tag.c_str(), how.c_str());
      if( part==3 ) p.kc = D.Kernel(pr, "bm_code", Lw());
      else { p.ku = D.Kernel(pr, "bk_upd", BankCl::AW); p.ka = D.Kernel(pr, "bk_apl", BankCl::AW); p.ki = D.Kernel(pr, "bk_init", 0); p.kz = D.Kernel(pr, "bk_zero", 0); }
    }
    return D.ok ? &p : 0;
  }
  // NVIDIA's inline PTX if the compiler takes it, a register cap with GSTT2_CL_REGS
  cl_program Build(const std::string& src, std::string o, const std::string& tag, const std::string& kn, std::string* how, int* regs) {
    if( const char* x = getenv("GSTT2_CL_OPT") ) { o += ' '; o += x; }
    if( D.nvopt ) o += " -cl-nv-verbose";
    cl_program pr = 0;
    const char* const as[3] = {" -DASM=asm -DWIDE", " -DASM=__asm__ -DWIDE", ""};
    const bool nv = OclDevStr(D.dev, CL_DEVICE_EXTENSIONS).find("cl_nv_")!=std::string::npos;
    for( int a = nv ? 0 : 2; a<3 && !pr && D.ok; a++ ) { pr = D.Program(src, o+as[a], a<2, tag); if( pr ) *how += as[a]; }
    if( !pr ) return 0;
    if( D.cached ) *how += " (from the kernel cache)";
    if( kn.empty() ) return pr;
    int r = OclDev::Regs(D.Log(pr), kn);
    const char* e = getenv("GSTT2_CL_REGS");
    const int cap = e ? atoi(e) : 0;
    if( D.nvopt && cap ) {
      const char* why;
      if( cl_program x = D.Capped(pr, kn.c_str(), cap, "-cl-nv-verbose", why, tag) ) { *how += " ("+std::to_string(r)+" registers; .maxnreg "+std::to_string(cap)+")"; pr = x; r = OclDev::Regs(D.Log(x), kn); }
    }
    if( r ) *how += " "+std::to_string(r)+" registers";
    *regs = r;
    return pr;
  }
  void Need(int x, size_t n) {
    n = (n+63)/64*64;
    if( b[x].cap>=n && b[x].m ) return;
    if( b[x].m ) p_clReleaseMemObject(b[x].m);
    b[x].m = D.Buf(CL_MEM_READ_WRITE, n);
    b[x].cap = n;
  }
  template <class T> void Put(int x, const std::vector<T>& v) { Need(x, v.size()*sizeof(T)+64); D.Write(b[x].m, v.data(), v.size()*sizeof(T)); }

  // Decodes the segments, all of one Shape.  False: nothing done
  bool Run(const std::vector<Job>& js) {
    const double t0 = wall();
    const int N = int(js.size());
    if( !N || N>MAXSEGS || !D.ok ) return false;
    const Shape z = ShapeOf(*js[0].c, js[0].net);
    const Prog* p = Get(z);
    if( !p ) return false;
    if( began ) began->store(wall());
    // the shared tables
    if( tab_of!=p || !b[T0].m ) {
      std::vector<byte> v(p->tn, 0);
      const BTabs& T = Tb();
      memcpy(&v[p->t[SQ]], T.sq, sizeof(T.sq)); memcpy(&v[p->t[ST]], T.st, sizeof(T.st)); memcpy(&v[p->t[NQ]], T.nq, sizeof(T.nq)); memcpy(&v[p->t[ISQ]], T.isq, sizeof(T.isq));
      for( int k = 0; k<4096; k++ ) v[p->t[PQ]+k] = byte(T.pq[k]);
      for( int k = 0; k<1024; k++ ) ((short*)&v[p->t[SGT]])[k] = short(k<512 ? kSigT[k] : kTanhT[k-512]);
      Put(T0, v);
      tab_of = p;
    }
    // the segments' constants and places
    std::vector<BankCl::Seg> gs(N);
    std::vector<Par> pp(N);
    std::vector<Ctx> cx;
    std::vector<uint> ln;
    size_t tabs[TABS] = {}, d8 = 0, code = 0, i2 = 0, items_u = 0, items_a = 0;
    int nt = 0;
    uint steps = 0;
    // the slots' buffers: as many segments in one as the device gives (an
    // NVIDIA one gives more than CL_DEVICE_MAX_MEM_ALLOC_SIZE says)
    const size_t room = getenv("GSTT2_CL_BUF") ? size_t(atof(getenv("GSTT2_CL_BUF"))*1048576) : D.nvopt ? size_t(D.gmem) : size_t(D.maxbuf);
    for( int s = 0; s<N; s++ ) {
      const Job& j = js[s];
      BankCl::MakeSeg(gs[s], *j.c, j.n, j.net, true);
      Par& P = gs[s].P;
      const size_t tb = size_t(gs[s].slots)*64;
      if( tabs[nt] && tabs[nt]+tb+64>room ) nt++;
      if( nt>=TABS || tb+64>room ) return false;
      for( Ctx& x : gs[s].cx ) { x.off += uint(tabs[nt]/64); cx.push_back(x); }
      P.tq = uint(nt); tabs[nt] += tb;
      P.l0 = uint(ln.size()); P.d0 = uint(d8); P.i20 = uint(i2);
      d8 += (size_t(j.n)+127)/64*64;
      if( P.i2 ) i2 += size_t(P.nl)<<16;
      for( uint l = 0; l<P.nl; l++ ) ln.push_back(uint(s)<<16|l);
      for( uint x : *j.len ) code += x;
      steps = std::max(steps, std::min(P.cs, P.n));
      if( d8>0xFFFFFFF0u || code>0xFFFFFFF0u || i2>0xFFFFFFF0u ) return false;
    }
    for( auto& g : gs ) g.P.tz = uint(tabs[g.P.tq]/64);
    for( int s = 0; s<N; s++ ) pp[s] = gs[s].P;
    const size_t lanes = ln.size();
    while( ln.size()%Lw() ) ln.push_back(~0u);
    // the lanes, the code
    const int H = z.h ? z.h : 64, E = z.h ? z.e : 32;
    const size_t hs = sizeof(Lane)+size_t(H)*2*sizeof(int), lb = hs+size_t(E)*sizeof(short)+H;
    std::vector<byte> ls(lb*lanes, 0);
    size_t co = 0, li = 0;
    for( const Job& j : js ) {
      NetLane z0;
      memset(&z0, 0, sizeof(z0));
      if( j.net ) j.net->Start(z0);
      size_t q = 0;
      for( uint x : *j.len ) {
        Lane& l = *(Lane*)&ls[lb*li];
        l.rg = ~0u; l.g = z0.g;
        if( j.net ) memcpy(&ls[lb*li+hs], z0.y, E*2);
        for( uint k = 0; k<4; k++ ) l.lo = (l.lo<<8)|(k<x ? j.code[q+k] : 255);
        l.sp = uint(co+q)+std::min(4u, x);
        q += x;
        l.se = uint(co+q);
        li++;
      }
      co += q;
    }
    if( li!=lanes ) return false;
    Put(PP, pp); Put(CX, cx); Put(LN, ln); Put(LS, ls);
    Need(CODE, code+64); Need(D8, d8+64); Need(SB, p->seg*N); Need(I2, i2 ? i2*2 : 64);
    for( int k = 0; k<TABS; k++ ) Need(TA+k, tabs[k]+64);
    if( !D.ok ) return false;
    co = 0;
    for( const Job& j : js ) { size_t q = 0; for( uint x : *j.len ) q += x; D.Write(b[CODE].m, j.code, q, co); co += q; }
    auto zero = [&](int x, size_t n) { D.Run(p->kz, "bk_zero", (n+63)/64, 0, {b[x].m}); };
    for( int k = 0; k<TABS; k++ ) zero(TA+k, tabs[k]+64);
    zero(SB, p->seg*N);
    if( i2 ) zero(I2, i2*2);
    for( int s = 0; s<N; s++ ) {
      std::vector<byte> v(p->at[MST], 0);
      const BankCl::Seg& g = gs[s];
      const Tree& tr = *js[s].tr;
      for( int k = 0; k<256; k++ ) { ((short*)&v[p->at[TID]])[k] = short(tr.id[k]); v[p->at[FORCE]+k] = byte(tr.force[k]); v[p->at[SYM]+k] = byte(tr.sym[k]); }
      auto cp = [&](int x, const void* a, size_t n) { if( n ) memcpy(&v[p->at[x]], a, n); };
      cp(NH, g.nh.data(), g.nh.size()*4); cp(NO, g.no.data(), g.no.size()*4); cp(NV, g.nv.data(), g.nv.size()*4); cp(NC, g.nc.data(), g.nc.size()*8); cp(NX, g.nx.data(), g.nx.size()*8);
      D.Write(b[SB].m, v.data(), v.size(), p->seg*s);
    }
    const size_t maps = pp[0].mz, wts = size_t(pp[0].rows-256)*32, apms = size_t(256+65536+65536)*33;
    #define SEG_BUFS b[PP].m, b[SB].m, b[T0].m, b[TA].m, b[TA+1].m, b[TA+2].m, b[TA+3].m
    D.RunN(p->ki, "bk_init", 2, maps+wts/2+256*8+apms, N, 0, 0, {SEG_BUFS});
    D.Args(p->kc, "bm_code", 0, {b[PP].m, b[CX].m, b[LN].m, b[LS].m, b[SB].m, b[T0].m, b[D8].m, b[CODE].m, b[TA].m, b[TA+1].m, b[TA+2].m, b[TA+3].m, b[I2].m});
    const bool mprof = MProf() && D.nvopt;
    if( mprof ) {
      const std::vector<qword> z0(16, 0);
      Put(PF, z0);
      D.Args(p->kc, "bm_code", 16, {b[PF].m});
    }
    D.Args(p->ku, "bk_upd", 0, {SEG_BUFS});
    D.Args(p->ka, "bk_apl", 0, {SEG_BUFS});
    #undef SEG_BUFS
    struct End { const int slot; qword u = 0; ~End() { g_prog.DevEnd(slot, u); } } end{D.slot};
    const bool split = getenv("GSTT2_CL_SPLIT") && atoi(getenv("GSTT2_CL_SPLIT"))>0;
    const std::string cn = "bm_code"+(p->regs ? "/"+std::to_string(p->regs) : std::string())+", "+std::to_string(N)+(N>1 ? " segments" : " segment");
    const int K = z.K, AW = BankCl::AW;
    auto bytes = [&](uint t) { qword u = 0; for( const Par& P : pp ) u += StepBytes(P.n, P.cs, std::min(t, P.cs)); return u; };
    bool cut = false;
    steps = std::min(steps, this->most);
    Pace pace;
    for( uint t = 0, ep = 0, eb; t<steps && D.ok; t += eb, ep++ ) {
      if( Stopped() ) { cut = true; break; }
      eb = bk_epoch(t, uint(z.B));
      const bool full = eb==uint(z.B);
      const qword mark = ep%16==15 ? bytes(t+eb) : 0;
      D.Args(p->kc, "bm_code", 13, {t, eb, ep});
      D.Launch(p->kc, full ? cn.c_str() : "bm_code, ramp", 1, ln.size(), 1, Lw(), 1);
      // each part as long as the segment with the most lanes needs
      size_t up[7] = {}, ap[4] = {};
      for( const Par& P : pp ) {
        const size_t ne = size_t(P.nl)*eb;
        const size_t u[7] = {ne*2*K, maps, size_t(P.rows-256), 256*8, ne*8, ne*BK_MAXM, size_t(P.rows)}, a[4] = {(size_t(1)<<P.ab)+(size_t(1)<<(P.ab2-3)), 256*33, ne*8, (size_t(1)<<BankCl::MKB)/256};
        size_t su = 0, sa = 0, nu = 0, na = 0;
        for( size_t x : u ) su += x;
        for( size_t x : a ) sa += x;
        for( size_t x : up ) nu += x;
        for( size_t x : ap ) na += x;
        if( su>nu ) memcpy(up, u, sizeof(u));
        if( sa>na ) memcpy(ap, a, sizeof(a));
        items_u = std::max(su, nu); items_a = std::max(sa, na);
      }
      D.Args(p->ku, "bk_upd", 7, {t, eb, ep});
      D.Args(p->ka, "bk_apl", 7, {t, eb, ep});
      bool same = true;                          // (the parts one by one only if they are where they are in all)
      for( const Par& P : pp ) same = same && P.nl==pp[0].nl && P.ab==pp[0].ab && P.ab2==pp[0].ab2;
      if( split && full && same ) {
        static const char* const un[7] = {"bk_upd: slots", "bk_upd: maps", "bk_upd: weights", "bk_upd: 2nd layer", "bk_upd: final maps", "bk_upd: matches", "bk_upd: counts"};
        static const char* const an[4] = {"bk_apl: slots", "bk_apl: map 0", "bk_apl: maps 1-2", "bk_apl: marks"};
        for( size_t i = 0, q = 0; i<7; q += up[i++] ) { D.Args(p->ku, "bk_upd", 10, {uint(q), uint(q+up[i])}); D.Launch(p->ku, un[i], 2, up[i], N, AW, 1); }
        for( size_t i = 0, q = 0; i<4; q += ap[i++] ) { D.Args(p->ka, "bk_apl", 10, {uint(q), uint(q+ap[i])}); D.Launch(p->ka, an[i], 2, ap[i], N, AW, 1, i==3 ? mark : 0); }
      } else {
        D.Args(p->ku, "bk_upd", 10, {0u, ~0u});
        D.Launch(p->ku, full ? "bk_upd" : "bk_upd, ramp", 2, items_u, N, AW, 1);
        D.Args(p->ka, "bk_apl", 10, {0u, ~0u});
        D.Launch(p->ka, full ? "bk_apl" : "bk_apl, ramp", 2, items_a, N, AW, 1, mark);
      }
      if( ep%32==31 ) D.Flush();
      if( ep%2048==2047 || (!stop.empty() && !D.nvopt && pace.Due(ep)) ) {
        D.Finish();
        pace.Did(ep);
        if( done ) done->store(bytes(t+eb), std::memory_order_relaxed);
      }
    }
    if( cut ) { D.Finish(); return false; }
    for( int s = 0; s<N && D.ok; s++ ) D.Read(b[D8].m, js[s].d, js[s].n, pp[s].d0);
    if( mprof && D.ok ) {
      qword f[16];
      D.Read(b[PF].m, f, sizeof(f), 0);
      static const char* const ph[12] = {"lane's state in", "byte: fields, matches, slots", "byte: network", "nibble: slots, code",
                                         "bit: maps' inputs", "bit: first layer", "bit: second, final maps", "bit: decoding, next nodes",
                                         "bit: maps' counts", "bit: sets' counts, gradients", "bit: node's counts, 2nd layer's", "lane's state out"};
      qword all = 0;
      for( int k = 0; k<12; k++ ) all += f[k];
      say("opencl: bm_code by phase (%d segments, %llu lane runs, %.0f clocks a lane's byte):\n", N, (unsigned long long)f[12], double(all)/std::max(1.0, double(bytes(steps))));
      for( int k = 0; k<12; k++ ) say("  %-34s %5.1f%%\n", ph[k], 100.0*f[k]/std::max<qword>(all, 1));
    }
    run_s = wall()-t0;
    if( D.ok ) end.u = bytes(steps);
    return D.ok;
  }
};
#endif
