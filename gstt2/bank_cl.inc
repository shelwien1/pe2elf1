// bank_cl.inc - the bank and the network's inference on an OpenCL device:
// decoding, encoding and costing a segment.  The device's results are the
// host's (bank.inc) bit for bit.
//
// An epoch is three launches:
//   bk_code  a work-group per lane codes the epoch's bytes.  The shared
//            models do not change meanwhile, so all 15 nodes of a half byte
//            are predicted at once, before its first bit is known: the
//            group waits for memory a few times per half byte instead of per
//            bit.  What the lane adds to the small models goes out as atomic
//            sums, the slots and the final maps it used as records.
//   bk_upd   applies the sums, a work-item per entry, in any order, and the
//            records of the slots that one record used; it sums the others.
//   bk_apl   applies those.
// Nothing is read back until the segment is done.
//
// The slots are the traffic that matters: up to 1 GiB of tables, at random
// places, and a GPU's cache of a few MB forgets a line within a byte or two.
// So a slot is read once, by bk_code, and most are written once, by bk_upd:
// bk_code marks each slot it uses in a table small enough to stay in the
// cache (two bits by the slot's hash: used, used again), and only slots used
// again (half the records of a text, in far fewer slots), or taken for it by
// their hash, have their sums collected, in a small table of their own.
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
typedef ulong u64;
#define CLZ(x) ((uint)clz((uint)(x)))
#define CLZ64(x) ((uint)clz((ulong)(x)))
#define SHARED_FN inline
// a kernel's local arrays, its work-group's size, alignment, vectors by
// their parts, a byte swap and a global pointer's address for inline PTX:
// macros, so that tools/clcuda.h can make the source CUDA's
#ifndef LMEM
#define LMEM __local
#define WGSIZE(n) __attribute__((reqd_work_group_size(n, 1, 1)))
#define ALIGNED(n) __attribute__((aligned(n)))
#define VEC2(t, a, b) ((t##2)(a, b))
#define VEC4(t, a, b, c, d) ((t##4)(a, b, c, d))
#define BSWAP(x) as_uint(as_uchar4(x).wzyx)
#define GADDR(p) ((ulong)(p))
#endif
inline uint bk_rate(uint k) { return 131072/(2*k+1); }
SHARED_CODE

#define MAPK (MAPN+RUNN)                // a context's map and run entries
#define MAPS (MAPN+2*RUNN)              // and their st's: a run entry's by the bit it expects
#define KP2 (KP/2)                      // the first layer's inputs, in pairs
#ifndef LG
#define LG 1                            // lanes a work-group (of bk_code: W work-items each)
#endif
#define LOC barrier(CLK_LOCAL_MEM_FENCE)
#define ALL barrier(CLK_LOCAL_MEM_FENCE|CLK_GLOBAL_MEM_FENCE)
// after the block in which work-item 0 codes a half's bits.  The first half needs
// the local fence only, but a barrier that depends on hf is safe on NVIDIA's
// compiler alone: AMD's (AMD-APP 1214.3, W=128) copies it into that block, which
// itself ends with an if( hf ), and the group's wave with item 0 then passes
// more barriers than the other: they read what is not yet written, and add to
// addresses made of it
#ifdef __NV_CL_C_VERSION
#define HALF_DONE if( hf ) ALL; else LOC
#else
#define HALF_DONE ALL
#endif
#define OFF(o) ((int)(((uint)lid+W-(o)%W)%W))   // (lid is never negative: unsigned, so % by a power of two is an and)
#define S SETS                          // the first layer's weight sets
#define TASKS(q, n, o) for( int q = OFF(o); q<(n); q += W )
// a short loop, unrolled for a GPU's widths: what it indexes then stays in registers
#if W*LG<32
#define EACH(q, n) for( int q = 0; q<(n); q++ )
#define EACH2(q, n) for( int q = 0; q<(n); q++ )
#else
#define EACH(q, n) _Pragma("unroll") for( int q = 0; q<(n); q++ )
// and by two: fewer loads in flight, fewer registers
#define EACH2(q, n) _Pragma("unroll 2") for( int q = 0; q<(n); q++ )
#endif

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
  i64 gb;
  int mh[3], mo, mg, mv;                // the network's multipliers
  uint n, cs, nl, R;
  int K, B, lr, lr2, net, mode;         // mode 0: cost, 1: encode, 2: decode
  int dump, i2, rows;
  uint so[8];                           // the first row of each weight set
  int gx;                               // W8: the gate has weights beyond a byte
  int ab, ab2;                          // log2 of the entries of the slots' sums, and of their second part
  int gs, gl;                           // of the bits with |error| < gs the first layer learns from 1 in 2^gl (0: none), the step 2^gl times
  uint ws, mz;                          // the nodes' map counts bit b of a byte in its copy b>>ws, of mz entries
  int s1, s2, lim;                      // BRule's
  uint tq, tz, l0, d0, i20;             // MANY: the buffer of the slots, its slot of zeros; the first lane, the first byte, the first entry of I2
  uint ss, sw, sm;                      // STREAMS: a lane's bytes in them (the search's sample), the columns, the matches' column
} Par;
typedef struct { uint seed, f[3], m[3], off, bits, pad[3]; } Ctx;
typedef struct {
  uint b1, b5, b9, b13, w0, w1, w2, wl, ls, fi;       // the last 16 bytes, the fields
  uint mlen[MAXM], mt[MAXM], mb[MAXM], cand[MAXM];
  uint last, rg, lo, hi, sp, se;        // the last byte; the coder: its range, its low or (lo) the decoder's code, its place and end in the code
  ulong cost;                           // bits, in 1/65536
  int g, pad[3];
} Head;
typedef struct {
  Head a;
  int zs[2*H];                          // the network's products with its state
  short y[E];
  char h[H];
} Lane;
// 8- and 16-bit values are stored one by one and loaded by words
typedef union { short s[16*KP]; int i[16*KP2]; int4 v[2*KP]; } Inputs;
typedef union { char c[H]; int2 v[H/8]; int4 v4[H/16]; } State;   // -128..127
typedef union { short s[E]; int4 v[E/8]; } Code;
// W8 (every weight of the network's products in a byte): the code by bytes,
// its low bytes (0..255) then its high ones (0 or -1)
typedef union { uchar c[2*E]; int4 v[E/8]; } CodeB;
#ifdef W8
#define YB8(r, y) { lyb.c[r] = (uchar)(y); lyb.c[E+(r)] = (uchar)((y)>>8); }
#define VY &lyb
#else
#define YB8(r, y)
#define VY &ly
#endif
typedef union { uchar c[16*8]; uint i[16*2]; } Conf;
// the matches: one work-item keeps them, in local memory (they cost every
// work-item registers otherwise)
typedef struct {
  uint len[MAXM], t[MAXM], b[MAXM], cand[MAXM], sy[MAXM], v[MAXM][5], b1, b5, b9, b13;
  uint now[2][MAXM];                    // for the others, by the byte's parity: 1<<31, the length's bucket<<8, the symbol; 0: none
} Match;

inline uint swap4(uint x) { return BSWAP(x); }
// the coder's low takes a (ac.inc): 1 if it carries out of its 64 bits.  By
// halves: AMD's old compiler for GCN 1 (Tahiti) cannot compare a 64-bit sum
// with a part of it, and ends the process ("LLVM ERROR: Cannot select")
inline uint low_add(ulong* lw, uint a) {
  const uint lo = (uint)*lw+a, c = lo<a, hi = (uint)(*lw>>32)+c;
  *lw = ((ulong)hi<<32)|lo;
  return c && !hi;
}
// the four bytes that end at position p, the last one highest
inline uint tail4(uint hi, uint lo, uint p) { return (uint)((((ulong)hi<<32)|lo)>>(8*((p&3)+1))); }
// products of pairs
inline int dot2(int a, int b) { return (int)(short)a*(short)b+(a>>16)*(b>>16); }
inline int dot8(int4 a, int4 b) { return dot2(a.x, b.x)+dot2(a.y, b.y)+dot2(a.z, b.z)+dot2(a.w, b.w); }
// z plus the products of 8 weights with 8 values of the state
#ifdef ASM
inline int hdot8(int z, int4 w, int2 h) {
  ASM("dp2a.lo.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(w.x), "r"(h.x), "r"(z));
  ASM("dp2a.hi.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(w.y), "r"(h.x), "r"(z));
  ASM("dp2a.lo.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(w.z), "r"(h.y), "r"(z));
  ASM("dp2a.hi.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(w.w), "r"(h.y), "r"(z));
  return z;
}
#else
inline int hdot4(int a, int b, int h) { return (short)a*(char)h+(a>>16)*(char)(h>>8)+(short)b*(char)(h>>16)+(b>>16)*(h>>24); }
inline int hdot8(int z, int4 w, int2 h) { return z+hdot4(w.x, w.y, h.x)+hdot4(w.z, w.w, h.y); }
#endif
// products of four bytes: signed with signed (ss) or with unsigned (su)
#ifdef ASM
inline int dp4ss(int z, int a, int b) { ASM("dp4a.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(a), "r"(b), "r"(z)); return z; }
inline int dp4su(int z, int a, int b) { ASM("dp4a.s32.u32 %0, %1, %2, %3;" : "=r"(z) : "r"(a), "r"(b), "r"(z)); return z; }
#else
inline int dp4ss(int z, int a, int b) { return z+(char)a*(char)b+(char)(a>>8)*(char)(b>>8)+(char)(a>>16)*(char)(b>>16)+(a>>24)*(b>>24); }
inline int dp4su(int z, int a, int b) { return z+(char)a*(int)(b&255)+(char)(a>>8)*(int)((b>>8)&255)+(char)(a>>16)*(int)((b>>16)&255)+(a>>24)*(int)((uint)b>>24); }
#endif
// z plus the products of 16 weights of a byte with 16 values of the state
inline int hdot16(int z, int4 w, int4 h) { return dp4ss(dp4ss(dp4ss(dp4ss(z, w.x, h.x), w.y, h.y), w.z, h.z), w.w, h.w); }
// 16 and 8 bytes of memory that the kernel does not write.  Of a plain vector
// load LLVM makes one of each part when the parts are used one by one, and a
// load costs an SM's 16 load/store units two clocks whatever its width.
// (volatile: else the compiler may load ahead of the test that guards the load.
// NVIDIA's did in every kernel of W = 64 and 128: the network's weights in a run
// without one, and for work-items that have no row, from past a buffer's end)
#ifdef WIDE
inline int4 ld4(__global const int4* p) {
  int a, b, c, d;
  ASM volatile("ld.global.v4.u32 {%0, %1, %2, %3}, [%4];" : "=r"(a), "=r"(b), "=r"(c), "=r"(d) : "l"(GADDR(p)));
  return VEC4(int, a, b, c, d);
}
inline int2 ld2(__global const int4* p) {
  int a, b;
  ASM volatile("ld.global.v2.u32 {%0, %1}, [%2];" : "=r"(a), "=r"(b) : "l"(GADDR(p)));
  return VEC2(int, a, b);
}
#else
#ifdef ALIGNCHECK
// (a test: wide accesses that a GPU would refuse)
inline int4 ld4(__global const int4* p) { if( (size_t)p&15 ) printf("ld4 %lx\n", (ulong)p); return vload4(0, (__global const int*)p); }
inline int2 ld2(__global const int4* p) { if( (size_t)p&7 ) printf("ld2 %lx\n", (ulong)p); return vload2(0, (__global const int*)p); }
#else
inline int4 ld4(__global const int4* p) { return *p; }
inline int2 ld2(__global const int4* p) { return *(__global const int2*)p; }
#endif
#endif
// the network's state in registers, for a loop of such loads: the compiler does
// not keep local memory's contents over them
#ifdef W8
#define STATE_REGS(a) int4 a[H/16]; EACH(j_, H/16) a[j_] = lh.v4[j_]
#else
#define STATE_REGS(a) int2 a[H/8]; EACH(j_, H/8) a[j_] = lh.v[j_]
#endif
inline int clip(int x, int l) { return x<-l ? -l : x>l ? l : x; }
// a coded bit's cost in 1/65536 bit, q its probability: a costing run's
// (bk_code) and the search's (cs_mix) alike
inline uint bk_bitcost(uint q) { return (uint)(65536.0f*16-65536.0f*log2((float)q)+0.5f); }
// a slot's use count
inline uint used(uint w0, uint w1) { return w0 ? (w1>>2)&1023 : 0; }
// node nd of a half byte: its depth, its number in the byte's tree
inline uint depth(uint nd) { return 31-CLZ(nd); }
inline uint treenode(uint c0, uint nd, uint dd) { return (c0<<dd)|(nd&((1u<<dd)-1)); }
// the place of a record among those of its slot (the greatest one gives word 0,
// or the new slot), with what it takes to do that: its number in the epoch by
// bytes, then lanes (16 bits), context (5) and half, and the symbol
inline uint slotkey(uint hit, uint rec, uint k, uint hf, uint y) { return (hit<<31)|(1u<<30)|(rec<<14)|(k<<9)|(hf<<8)|y; }
// the confidence set's row: the classes of contexts 2-6, a byte each
inline uint confrow(__local const Conf* cf, uint nd) { return (((cf->i[nd*2]*0x40100401u)>>24)<<2)|(cf->i[nd*2+1]&3); }
// the row of set s for the node at tree node cn, bit bt; cr: the confidence set's
inline uint rowof(uint s, uint cn, uint bt, uint c1, uint c2, uint rc, uint cr) {
  return s==0 ? cn : s==2 ? cr : (s==1 ? c1 : s==3 ? c2 : rc)*8+bt;
}
// the place of a slot record: byte u of the epoch, context k, half hf, lane l
#define RECOF(u, k, hf, l) ((((uint)(u)*(uint)P.K+(uint)(k))*2+(uint)(hf))*P.nl+(uint)(l))
// a slot's marks: their place, in a table of 1<<MKB pairs of bits
inline uint markof(uint s) { return (s*0x9E3779B1u)>>(32-MKB); }
// The first layer's weights: a pair of 16 bits a, b has a's low byte, b's, a's
// high byte and b's, so its products with a pair of inputs are two dp2a, the
// low bytes' (unsigned) and the high ones'
inline uint wpair(int a, int b) { const uint x = (uint)a>>16, y = (uint)b>>16; return (x&255)|((y&255)<<8)|((x>>8)<<16)|((y>>8)<<24); }
inline int dotlo(int z, int x, int w) {
#ifdef ASM
  ASM("dp2a.lo.s32.u32 %0, %1, %2, %3;" : "=r"(z) : "r"(x), "r"(w), "r"(z));
  return z;
#else
  return z+(short)x*(w&255)+(x>>16)*((w>>8)&255);
#endif
}
inline int dothi(int z, int x, int w) {
#ifdef ASM
  ASM("dp2a.hi.s32.s32 %0, %1, %2, %3;" : "=r"(z) : "r"(x), "r"(w), "r"(z));
  return z;
#else
  return z+(short)x*(char)(w>>16)+(x>>16)*(w>>24);
#endif
}
inline int dot16(int4 x, int4 u, int4 v, int4 w) {         // of x, u with v, w
  const int l = dotlo(dotlo(dotlo(dotlo(dotlo(dotlo(dotlo(dotlo(0, x.x, v.x), x.y, v.y), x.z, v.z), x.w, v.w), u.x, w.x), u.y, w.y), u.z, w.z), u.w, w.w);
  const int h = dothi(dothi(dothi(dothi(dothi(dothi(dothi(dothi(0, x.x, v.x), x.y, v.y), x.z, v.z), x.w, v.w), u.x, w.x), u.y, w.y), u.z, w.z), u.w, w.w);
  return (int)((uint)l+((uint)h<<8));
}
// the network's part of a node's logit: its weights by bytes, as the first
// layer's (wpair)
#ifdef W8
inline int vdot(__global const int4* NV, __global const i64* NC, int mv, __local const CodeB* yb, int id) {
  int l = 0, h = 0;
  EACH2(a, E/16) {
    const int4 w = ld4(NV+id*(E/16)+a), x = yb->v[a], y = yb->v[E/16+a];
    l = dp4su(dp4su(dp4su(dp4su(l, w.x, x.x), w.y, x.y), w.z, x.z), w.w, x.w);
    h = dp4ss(dp4ss(dp4ss(dp4ss(h, w.x, y.x), w.y, y.y), w.z, y.z), w.w, y.w);
  }
  return (int)(((i64)mv*(l+h*256)+NC[id])>>NETF);
}
#else
inline int vdot(__global const int4* NV, __global const i64* NC, int mv, __local const Code* ly, int id) {
  int l = 0, h = 0;
  EACH2(a, E/8) {
    const int4 w = ld4(NV+id*(E/8)+a), x = ly->v[a];
    l = dotlo(dotlo(dotlo(dotlo(l, x.x, w.x), x.y, w.y), x.z, w.z), x.w, w.w);
    h = dothi(dothi(dothi(dothi(h, x.x, w.x), x.y, w.y), x.z, w.z), x.w, w.w);
  }
  return (int)(((i64)mv*(int)((uint)l+((uint)h<<8))+NC[id])>>NETF);
}
#endif

#ifdef PROF
// GSTT2_CL_PROF: NVIDIA's clock as work-item 0 sees it, by phase.  A phase
// ends at a barrier (or where the half byte's updates end, for its own).
#define CLOCK(c) ASM volatile("mov.u32 %0, %%clock;" : "=r"(c))
#define TICK(k) if( lid==0 ) { uint c_; CLOCK(c_); lpf[k] += c_-pc; pc = c_; }
#define NPF 10                          // the phases (TICK 0 to 8) and the bytes
// the time in ns (low half), and the SM that runs the lane
#define NOW(t) ASM volatile("mov.u32 %0, %%globaltimer_lo;" : "=r"(t))
#define SMID(m) ASM volatile("mov.u32 %0, %%smid;" : "=r"(m))
#else
#define TICK(k)
#endif

#if PART==1
typedef char bk_lge_fits[BLKS*16>=8*SETS ? 1 : -1];   // lge in lps
// LG>1: a warp's lanes, W work-items each.  The narrow stages (a byte's
// fields, the matches, the bits, the 15 nodes' second layer) take one
// work-item of a lane or 16: at W = 32 the warp runs them for one lane, here
// for LG at once.  A lane that has ended while another of its group has not
// runs on with it, but writes nothing that counts (act)
__kernel WGSIZE(W*LG)
void bk_code(const Par P, __global Lane* LS, __constant Ctx* CX, __global uchar* D8, __global const uint* CODE, __global uchar* OUT, __global ushort* DUMP,
             __global const int4* TAB, __global uint* MRK, __global const short* MST, __global uint* MACC,
             __global const int4* WS, __global const int4* W2, __global int* GR, __global int* G2, __global uint* CNT, __global const ushort* APM,
             __global const uint* MHT, __global ushort* I1, __global ushort* I2,
             __global const ushort* SQ, __global const short* ST, __global const uchar* PQ, __global const ushort* NQ, __global const short* SGT,
             __global const short* TID, __global const char* FORCE, __global const uchar* SYM,
             __global const i64* NX, __global const int4* NH, __global const int4* NO, __global const int4* NV, __global const i64* NC,
             __global uint* RS, __global ushort* RT, __global uint* RY, __global uchar* RJ, __global uint* RM, __global ulong* PRF,
             uint t0, uint eb, uint ep
#ifdef STREAMS
             , __global uint* STR, __global uchar* SCF
#endif
             ) {
  // the lane's local memory (LG>1: each lane its own; the names below are its)
  LMEM Inputs lx_[LG];               // by node, the first layer's inputs
  LMEM State lh_[LG], lrh_[LG];
  LMEM Code ly_[LG];
#ifdef W8
  LMEM CodeB lyb_[LG];
#endif
  LMEM Conf lcf_[LG];
  // (lps: the first layer's sums by block; between the second layer and the
  // next half's first layer, lge: the half's first-layer rows, the error to
  // learn from, node and place. The NVIDIA compilers give each work-group 1 KB
  // of shared memory besides its own, and an SM 100 KB: with 16 lanes an SM
  // a lane has 5,376 bytes, 680 more than KP=32 with 4 sets takes)
  LMEM ALIGNED(8) int lps_[LG][BLKS*16];   // (before the name: MSVC's __declspec)
  LMEM int lpr_[LG][16], lsb_[LG][16], lzn_[LG][16], lzs_[LG][2*H], lsum_[LG][2*H], lg_[LG][1];
  LMEM short lo2_[LG][16*8], lz_[LG][H];
  LMEM ushort lpo_[LG][16], lrw_[LG][16*8];     // lpo: by node, the second layer's output squashed
  LMEM uchar laj_[LG][16];           // by node, the entry of the final maps' rows to learn
  LMEM uint lmi_[LG][16*MAXK];       // by node and context: the map entry (bit 31: used)<<16, the run entry*2 + its bit (0: none)
  LMEM uint lF_[LG][F_N], lnib_[LG][1], li_[LG][16], lzz_[LG][1];
  LMEM Match lm_[LG];
  LMEM Head st_[LG];                 // the lane's state, but for what is below
#ifdef PROF
  LMEM uint lpf_[LG][NPF], lpt_[LG][2];  // the phases' cycles, and the bytes; the lane's start
#endif
  const int sub = LG>1 ? (int)(get_local_id(0)/W) : 0;    // the lane, of the group's
#define lx lx_[sub]
#define lh lh_[sub]
#define lrh lrh_[sub]
#define ly ly_[sub]
#define lyb lyb_[sub]
#define lcf lcf_[sub]
#define lps lps_[sub]
#define lpr lpr_[sub]
#define lsb lsb_[sub]
#define lzn lzn_[sub]
#define lzs lzs_[sub]
#define lsum lsum_[sub]
#define lg lg_[sub]
#define lo2 lo2_[sub]
#define lz lz_[sub]
#define lpo lpo_[sub]
#define lrw lrw_[sub]
#define lge ((__local int2*)lps_[sub])
#define laj laj_[sub]
#define lmi lmi_[sub]
#define lF lF_[sub]
#define lnib lnib_[sub]
#define li li_[sub]
#define lzz lzz_[sub]
#define lm lm_[sub]
#define st st_[sub]
#define lpf lpf_[sub]
#define lpt lpt_[sub]
  __global const uint* D32 = (__global const uint*)D8;
  const int lid0 = LG>1 ? (int)(get_local_id(0)&(W-1)) : (int)get_local_id(0), lid = lid0;
  const uint b = get_group_id(0)*LG+sub;
  const int K = P.K;
#if LG>1
  // the lane's bytes (none: a lane past the last), and the group's first lane's: the most
  const uint i0 = b*P.cs, len = i0<P.n ? min(P.cs, P.n-i0) : 0, g0 = (b-sub)*P.cs, glen = min(P.cs, P.n-g0);
#else
  const uint i0 = b*P.cs, len = min(P.cs, P.n-i0), glen = len;
#endif
  __global uint* const CN = CNT+(ep&1)*P.rows;
  __global Head* const LH = &LS[b].a;
  uint y = LH->last, c1 = LH->b1&255, c2 = (LH->b1>>8)&255, c3 = (LH->b1>>16)&255;
  // the matches: work-item 32 keeps them
  if( lid==32%W ) {
    lm.b1 = LH->b1; lm.b5 = LH->b5; lm.b9 = LH->b9; lm.b13 = LH->b13;
    EACH(m, MAXM) {
      lm.len[m] = LH->mlen[m]; lm.t[m] = LH->mt[m]; lm.b[m] = LH->mb[m]; lm.cand[m] = LH->cand[m];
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
  uint rg = 0, sp = 0;
  ulong lw = 0;                         // the coder's low, or the decoder's code
  if( lid==0 ) {
    st = *LH;
    rg = st.rg; lw = ((ulong)st.hi<<32)|st.lo; sp = st.sp; lg[0] = st.g;
  }
  TASKS(q, H, 0) lh.c[q] = LS[b].h[q];
  TASKS(q, E, 0) { const short y = LS[b].y[q]; ly.s[q] = y; YB8(q, y); }
  TASKS(q, 2*H, 0) lzs[q] = LS[b].zs[q];
  TASKS(q, 16*KP2, 0) lx.i[q] = q%KP2==K+MAXM/2 ? 77 : 0;
  uint hh[PC], ru[PC];
  EACH(p, PC) hh[p] = ru[p] = 0;
  if( lid==0 ) lzz[0] = 0;
#ifdef PROF
  uint pc = 0;
  if( lid==0 ) { EACH(k, NPF) lpf[k] = 0; uint x; NOW(x); lpt[0] = x; CLOCK(pc); lpt[1] = pc; }
#endif
  LOC;
  for( uint u = 0; u<eb; u++ ) {
    // this work-item's contexts: a quarter of the slot of each
    int ck[PC], cq[PC];
    EACH(p, PC) { const int q = lid+p*W, k = q>>2; ck[p] = k<K ? k : -1; cq[p] = q&3; }
    const uint t = t0+u, i = i0+t, rec = b*(uint)P.B+u;
    const bool act = LG==1 || t<len;
    if( t>=glen ) { if( lid==0 && b<P.nl ) RY[rec] = 0; continue; }
#ifdef PROF
    if( lid==0 ) lpf[NPF-1]++;
#endif
    // ---- the fields, from the last byte ----
    const uint ch = y, sy3 = P.net && t ? SYM[ch]*3 : 0;
    if( t ) { c3 = c2; c2 = c1; c1 = ch; }
    if( lid==0 ) {
      if( t && act ) {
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
      if( P.R && act ) {
        const uint R = P.R;
        r = (t>=R ? D8[i-R] : 0)|((uint)(t>=R-1 ? D8[i-R+1] : 0)<<8)|((uint)(t>=R+1 ? D8[i-R-1] : 0)<<16)|((uint)(t>=2*R ? D8[i-2*R] : 0)<<24);
        rp = (t>=3*R ? D8[i-3*R] : 0)|((i%R)<<8);
      }
      lF[F_R] = r; lF[F_RP] = rp;
    }
    // ---- the matches ----
    if( lid==32%W && act ) {
      uint b1 = lm.b1, b5 = lm.b5, b9 = lm.b9, b13 = lm.b13;
      if( t ) { b13 = (b13<<8)|(b9>>24); b9 = (b9<<8)|(b5>>24); b5 = (b5<<8)|(b1>>24); b1 = (b1<<8)|ch; }
      lm.b1 = b1; lm.b5 = b5; lm.b9 = b9; lm.b13 = b13;
      EACH(m, MAXM) {
        const uint ml = m==0 ? ML0 : m==1 ? ML1 : ML2;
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
        if( m==2 ) {                                       // the lane's own table, at once
          RM[rec*MAXM+m] = ~0u;
          lm.cand[m] = 0;
          if( t>=ml ) {
            __global uint* const lt = MHT+(2u<<MHB)+((size_t)b<<LMB)+(bk_mhash(x)>>(32-LMB));
            const uint pv = *lt;
            if( !len && pv ) lm.cand[m] = pv*P.nl+b+1;
            *lt = t;
          }
        } else {
        x = t>=ml ? bk_mhash(x)>>(32-MHB) : ~0u;
        RM[rec*MAXM+m] = x;
        lm.cand[m] = t>=ml && !len ? MHT[((uint)m<<MHB)+x] : 0;
        }
        lm.sy[m] = len ? D8[mb+mt] : 0;
        lm.len[m] = len; lm.t[m] = mt; lm.b[m] = mb;
        lm.now[u&1][m] = len ? (1u<<31)|(bk_mlq(len)<<8)|lm.sy[m] : 0;
      }
    }
    // ---- the network's gates: its products with the state are ready ----
    if( P.net && t ) TASKS(q, 2*H, 0) {
      const int g = q>=H, r = q-g*H;
      const int a = (int)clamp((NX[(sy3+g)*H+r]+(i64)P.mh[g]*lzs[q])>>NETF, (i64)-256, (i64)255);
      const int v = SGT[a+256];
      if( g ) lrh.c[r] = (char)((v*lh.c[r]+128)>>8); else lz[r] = v;
    }
    LOC;
    TICK(0);
    const uint rc = lF[F_R]&255;
    if( P.mode!=2 && act ) y = D8[i];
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
      uint2 ha[PC], hb[PC];
      uint4 va[PC], vb[PC];
      uint ix[PC];
      EACH(p, PC) {
        ix[p] = 0; ha[p] = hb[p] = VEC2(uint, 0, 0); va[p] = vb[p] = VEC4(uint, 0, 0, 0, 0);
        if( ck[p]<0 ) continue;
        __constant const Ctx* cx = CX+ck[p];
        hh[p] = hf ? bk_h2(hh[p], c0) : bk_fin(bk_mix(bk_mix(bk_mix(cx->seed, lF[cx->f[0]]&cx->m[0]), lF[cx->f[1]]&cx->m[1]), lF[cx->f[2]]&cx->m[2]));
        ix[p] = hh[p]>>(32-cx->bits);
        __global const int4* A = TAB+(size_t)(cx->off+ix[p])*4;
        __global const int4* Z = TAB+(size_t)(cx->off+(ix[p]^1))*4;
        ha[p] = as_uint2(ld2(A)); hb[p] = as_uint2(ld2(Z));
        va[p] = as_uint4(ld4(A+cq[p])); vb[p] = as_uint4(ld4(Z+cq[p]));
      }
      if( P.mode==2 && lid==0 ) {                          // the next eight bytes of code: a half byte takes no more
        // (a corrupt stream runs past its end: the reads stay in the buffer)
        const uint w = min(sp, st.se)>>2, sh = (sp&3)*8, c = CODE[w], d = CODE[w+1], e = CODE[w+2];
        const uint lo = sh ? (c>>sh)|(d<<(32-sh)) : c, hi = sh ? (d>>sh)|(e<<(32-sh)) : d;
        win = ((ulong)swap4(lo)<<32)|swap4(hi);
        if( sp>=st.se ) win = ~(ulong)0; else if( st.se-sp<8 ) win |= ~(ulong)0>>(8*(st.se-sp));       // 0xFF past the end
      }
      // ---- meanwhile the network: its new state's products with the reset
      // state, in halves; in the second half byte, the next byte's products
      if( P.net && hf ) {
        STATE_REGS(hv);
        TASKS(q, 2*H, 0) {
          const int g = q>=H;
          int s = 0;
#ifdef W8
          EACH(j, H/16) s = hdot16(s, ld4(NH+(g*(H/16)+j)*H+q-g*H), hv[j]);
#else
          EACH(j, H/8) s = hdot8(s, ld4(NH+(g*(H/8)+j)*H+q-g*H), hv[j]);
#endif
          lzs[q] = s;
        }
      }
      if( P.net && !hf && t ) TASKS(q, 2*H, 0) {
#ifdef W8
        const int g = q>=H, r = q-g*H, a = g*(H/32);
        int s = 0;
        EACH(j, H/32) s = hdot16(s, ld4(NH+(2*(H/16)+a+j)*H+r), lrh.v4[a+j]);
#else
        const int g = q>=H, r = q-g*H, a = g*(H/16);
        int s = 0;
        EACH(j, H/16) s = hdot8(s, ld4(NH+(2*(H/8)+a+j)*H+r), lrh.v[a+j]);
#endif
        lsum[q] = s;
      }
      if( hf ) LOC;                                        // the inputs of the first half have been read
      TICK(1);
      // ---- the inputs of every node ----
      uint en[PC][4], er[PC][4], mk[PC];
      EACH(p, PC) {
        const uint tag = bk_tag(hh[p]);
        const uint g0 = (ha[p].x>>16)==tag, g1 = !g0 && (hb[p].x>>16)==tag, hit = ck[p]>=0 && (g0 || g1);
        if( hf==0 ) ru[p] = hit ? (g0 ? ha[p].x : hb[p].x)&0xFFFF : 0;
        // the record of the slot, found or to be replaced, and its marks
        mk[p] = 0;
        if( ck[p]>=0 && cq[p]==0 && act ) {
          const uint sl = CX[ck[p]].off+(ix[p]^(g0 ? 0 : g1 ? 1 : used(hb[p].x, hb[p].y)<used(ha[p].x, ha[p].y))), h = markof(sl);
          const uint z = RECOF(u, ck[p], hf, b);
          RS[z] = sl|(hit<<31); RT[z] = (ushort)tag;
          mk[p] = h|((atomic_or(MRK+(h>>4), 1u<<((h&15)*2))>>((h&15)*2))<<31);
        }
        // the run's symbol: the nodes of this half on its way
        const uint sy = ru[p]>>8, rn = min(ru[p]&255, 63u), sn = 16|(hf ? sy&15 : sy>>4);
        const uint way = rn && (hf==0 || (sy>>4)==(c0&15)) ? (1u<<1)|(1u<<(sn>>3))|(1u<<(sn>>2))|(1u<<(sn>>1)) : 0;
        const uint4 v = hit ? (g0 ? va[p] : vb[p]) : VEC4(uint, 0, 0, 0, 0);
        const uint vn[4] = {v.x, v.y, v.z, v.w};
        EACH(j, 4) {
          const uint nd = cq[p]*4+j, dd = nd<2 ? 0 : nd<4 ? 1 : nd<8 ? 2 : 3;
          en[p][j] = NQ[vn[j]&1023]+PQ[vn[j]>>20];
          er[p][j] = (way>>nd)&1 ? (rn*8+hf*4+dd)*2+((sn>>(3-dd))&1) : 0;
        }
      }
      EACH(p, PC) if( ck[p]>=0 ) EACH(j, 4) {
        const int k = ck[p], nd = cq[p]*4+j;
        const int a = MST[k*MAPS+(en[p][j]&0xFFF)], c = MST[k*MAPS+MAPN+er[p][j]];
        if( !nd ) continue;                                // the slot's word 0
        lx.i[nd*KP2+k] = (a&0xFFFF)|(c<<16);
        lmi[nd*MAXK+k] = (en[p][j]<<16)|er[p][j];
        if( k>=1 && k<6 ) lcf.c[nd*8+k-1] = (en[p][j]>>12)&3;
      }
      TASKS(nd, 16, 32) if( nd ) EACH(m, MAXM) {
        const uint dd = depth(nd), bt = hf*4+dd, w = lm.now[u&1][m], sy = w&255, bit = (sy>>(7-bt))&1;
        const int r = MST[K*MAPS+m*MATN+((w>>8)&63)*8+bt];
        lx.s[nd*KP+2*K+(m<2 ? m : 3)] = (short)(w && ((sy|256)>>(8-bt))==treenode(c0, nd, dd) ? (bit ? r : -r) : 0);
      }
      LOC;
      TICK(2);
#ifdef STREAMS
      // the search's streams (PART 4): by bit of the sample (t*lanes+lane)*8 +
      // bit, a column a pool context (CX's pad[0]) and the matches' (P.sm):
      // the inputs of the node on the byte's way; and the classes of the
      // half's four, a byte a context
      if( act && t<P.ss ) {
        const uint nb = 16|(hf ? y&15 : y>>4);
        const size_t bi = ((size_t)t*P.nl+b)*8+hf*4;
        TASKS(q, 4*K+8, 0) {
          const uint dd = q&3, k = q>>2, nd = nb>>(4-dd);
          if( k<(uint)K ) STR[(bi+dd)*P.sw+CX[k].pad[0]] = lx.i[nd*KP2+k];
          else STR[(bi+dd)*P.sw+P.sm+k-K] = lx.i[nd*KP2+k];        // the matches' pairs: 0 and 1, the bias and 2
        }
        TASKS(k, K, 0) {
          uint v = 0;
          EACH(dd, 4) v |= ((lmi[(nb>>(4-dd))*MAXK+k]>>28)&3)<<(2*dd);
          SCF[(size_t)CX[k].pad[0]*P.ss*P.nl*2+((size_t)t*P.nl+b)*2+hf] = (uchar)v;
        }
      }
#endif
      // ---- the first layer: load the weights, then the products ----
      // this work-item's products: for a node (0: none), 16 inputs (part dp) of a weight set
      int dn[PD], ds[PD], dp[PD];
      EACH(p, PD) {
        const uint q = lid+p*W, z = q>>4;
        dn[p] = z<BLKS ? q&15 : 0;
        dp[p] = z/S;
        ds[p] = z-dp[p]*S;
      }
      int4 wa[PD], wb[PD];
      EACH(p, PD) {
        wa[p] = wb[p] = VEC4(int, 0, 0, 0, 0);
        const uint nd = dn[p];
        if( !nd ) continue;
        const uint dd = depth(nd), s = ds[p], cr = s==2 ? confrow(&lcf, nd) : 0;
        const uint row = P.so[s]+rowof(s, treenode(c0, nd, dd), hf*4+dd, c1, c2, rc, cr);
        if( dp[p]==0 ) lrw[nd*8+s] = (ushort)row;
        __global const int4* w = WS+row*(KP/8)+dp[p]*2;
        wa[p] = ld4(w); wb[p] = ld4(w+1);
      }
      // the network's new state; its part of the second half's nodes
      if( P.net && !hf && t ) TASKS(r, H, 64) {
        const int a = (int)clamp((NX[(sy3+2)*H+r]+(i64)P.mh[2]*(lsum[r]+lsum[r+H]))>>NETF, (i64)-256, (i64)255);
        const int c = SGT[512+a+256], z = lz[r];
        lh.c[r] = (char)(((256-z)*lh.c[r]+z*c+128)>>8);
      }
      if( P.net && hf ) TASKS(nd, 16, 96) if( nd ) {
        const int id = TID[treenode(c0, nd, depth(nd))];
        lzn[nd] = id>=0 ? vdot(NV, NC, P.mv, VY, id) : 0;
      }
      EACH(p, PD) if( dn[p] ) {
        __local const int4* x = lx.v+dn[p]*(KP/8)+dp[p]*2;
        lps[(dp[p]*S+ds[p])*16+dn[p]] = dot16(x[0], x[1], wa[p], wb[p]);
      }
      LOC;
      TICK(3);
      // ---- the second layer and the final maps: the bank's P(1) of each node ----
      TASKS(nd, 16, 0) if( nd ) {
        const uint dd = depth(nd), cn = treenode(c0, nd, dd);
        const int4 w = ld4(W2+cn*2), w4 = ld4(W2+cn*2+1);
        int o[5];
        EACH(s, 5) {
          int z = 0;
          if( s<S ) EACH(a, KP/16) z += lps[(a*S+s)*16+nd];
          o[s] = clip(z>>12, STLIM);
          lo2[nd*8+s] = (short)o[s];
        }
        const int z = (w.x>>16)*o[0]+(w.y>>16)*o[1]+(w.z>>16)*o[2]+(w.w>>16)*o[3]+(w4.x>>16)*(S>4 ? o[4] : 77)+(S>4 ? (w4.y>>16)*77 : 0);
        const int f = clip(z>>12, STFLIM), oc = clip(f, STLIM)+2048, j = oc>>7, fr = oc&127;
        const uint e0 = cn*33+j, e1 = (256+(c1<<8|cn))*33+j, e2 = (256+65536+bk_ah2(c1<<8|c2, cn))*33+j;
        const uint p00 = APM[e0], p01 = APM[e0+1], p10 = APM[e1], p11 = APM[e1+1], p20 = APM[e2], p21 = APM[e2+1];
        const int pm = SQ[STFLIM+f], id = TID[cn];
        const int q = (int)(((p00*(128-fr)+p01*fr)>>7)+((p10*(128-fr)+p11*fr)>>7)+((p20*(128-fr)+p21*fr)>>7));
        const int pr = clamp((pm*2+q)/5, 4, 65535-3), sb = ST[pr>>4];
        lo2[nd*8+S] = 77;
        lpo[nd] = (ushort)pm;
        laj[nd] = (uchar)(j+(fr>>6));
        lsb[nd] = sb;
        lpr[nd] = P.net && hf && id>=0 ? SQ[STFLIM+clip(((sb*(256+lg[0]))>>8)+lzn[nd], STFLIM)] : pr;
      }
      TICK(4);
      if( P.net && !hf ) {
        // the network's output, then its part of the nodes
        if( t ) {
          STATE_REGS(hv);
          TASKS(r, E+1, 32) {
            int s = 0;
#ifdef W8
            EACH(j, H/16) s = hdot16(s, ld4(NO+j*(E+1)+r), hv[j]);
#else
            EACH(j, H/8) s = hdot8(s, ld4(NO+j*(E+1)+r), hv[j]);
#endif
            if( r<E ) { const short y = (short)clamp(((i64)P.mo*s+(1<<(NETF-1)))>>NETF, (i64)-256, (i64)255); ly.s[r] = y; YB8(r, y); }
            else {
#ifdef W8
              if( P.gx ) { int x = 0; EACH(j, H/16) x = hdot16(x, ld4(NO+(H/16)*(E+1)+j), hv[j]); s += x*256; }
#endif
              lg[0] = (int)clamp(((i64)P.mg*s+P.gb)>>NETF, (i64)-255, (i64)1023);
            }
          }
        }
        LOC;
        TASKS(nd, 16, 0) if( nd ) {
          const int id = TID[treenode(c0, nd, depth(nd))];
          if( id>=0 ) lpr[nd] = SQ[STFLIM+clip(((lsb[nd]*(256+lg[0]))>>8)+vdot(NV, NC, P.mv, VY, id), STFLIM)];
        }
      }
      LOC;
      TICK(5);
      // ---- the half's four bits ----
      if( lid==0 ) {
        uint nd = act ? 1 : 16;
        if( act ) for( uint dd = 0; dd<4; dd++ ) {
          const uint cn = treenode(c0, nd, dd), bt = hf*4+dd;
          uint bit = (y>>(7-bt))&1;
          if( TID[cn]<0 ) { if( P.mode==2 ) bit = FORCE[cn]>0; }
          else {
            const uint pr = lpr[nd];
            if( P.dump ) DUMP[(size_t)i*8+bt] = (ushort)pr;   // the bank's p: a dump has no network
            if( P.mode==0 ) st.cost += bk_bitcost(bit ? pr : 65536-pr);
            else {
              // (ac.inc) the 1 has the range's lower part
              const uint r = mul_hi(rg, pr<<16);
              if( P.mode==2 ) bit = (uint)lw<r;
              const uint a = bit ? 0 : r;
              rg = bit ? r : rg-r;
              if( P.mode==2 ) lw = (uint)lw-a;
              else if( low_add(&lw, a) ) { uint j = sp; do j--; while( j<st.se && ++OUT[j]==0 ); }     // a carry
              while( rg<(1u<<24) ) {                       // a byte; four bits take eight at most
                rg <<= 8;
                if( P.mode==2 ) { lw = (uint)(lw<<8)|(uint)(win>>56); win <<= 8; }
                else { if( sp<st.se ) OUT[sp] = (uchar)(lw>>56); lw <<= 8; }
                sp++;
              }
            }
          }
          nd = nd*2+bit;
        }
        lnib[0] = nd;
        if( hf ) {                                         // the byte is known
          const uint yy = ((c0&15)<<4)|(nd&15);
          if( P.mode==2 && act ) D8[i] = (uchar)yy;
          if( b<P.nl ) RY[rec] = act ? yy|256|(c1<<24)|(c2<<16) : 0;
        }
      }
      HALF_DONE;
      TICK(6);
      const uint nib = lnib[0];                            // 16..31
      if( hf ) y = ((c0&15)<<4)|(nib&15);
      // the first layer's rows, by depth and set: the error to learn from (0:
      // none), the node and the gradients' place; once for the work-items of each
      TASKS(z, 4*S, 0) {
        const uint dd = z&3, s = z>>2, nd = nib>>(4-dd), bit = (nib>>(3-dd))&1;
        int er = act ? (int)(bit<<16)-SQ[STFLIM+lo2[nd*8+s]] : 0;     // (squashed here: 16 values, not all nodes' 75)
        if( abs(er)<P.gs )                                 // a bit it predicted well: 1 in 2^gl learn, by 2^gl
          er = P.gl && !((((t*P.nl+b+1)*0x9E3779B1u)+(hf*4+dd)*0x85EBCA6Bu)>>(32-P.gl)) ? er*(1<<P.gl) : 0;
        lge[z] = VEC2(int, er, (int)(lrw[nd*8+s]*KP2|nd<<24));
      }
      LOC;
      // ---- what the half adds to the shared counts and gradients ----
      // (timing only, GSTT2_CL_OPT: XM leaves out the maps' counts, XK the
      // second marks, XG the first layer's gradients, XC the rows' uses and
      // the second layer's gradients, XA all four; the code is then wrong)
      if( act ) EACH(p, PC) if( ck[p]>=0 ) {               // bit cq of context ck
        const uint dd = cq[p], nd = nib>>(4-dd), bit = (nib>>(3-dd))&1, e = lmi[nd*MAXK+ck[p]];
#if !defined(XM) && !defined(XA)
        if( e>>31 ) atomic_add(MACC+((hf*4+dd)>>P.ws)*P.mz+ck[p]*MAPK+((e>>16)&0xFFF), 1+(bit<<16));
        if( e&0xFFFF ) atomic_add(MACC+ck[p]*MAPK+MAPN+((e&0xFFFF)>>1), 1+((uint)(bit==(e&1))<<16));
#endif
#if !defined(XK) && !defined(XA)
        if( mk[p]>>31 ) { const uint h = mk[p]&0x7FFFFFFF; atomic_or(MRK+(h>>4), 2u<<((h&15)*2)); }      // used before
#endif
      }
      EACH(p, PG) {                                        // the first layer: a pair of inputs of a row
        const uint q = lid+p*W, z = q/KP2, j = q-z*KP2;
        if( z>=4*S ) continue;
        const int2 g = lge[z];
        if( !g.x ) continue;
        const int x = lx.i[(g.y>>24)*KP2+j];
        const int s = z>>2==2 ? P.s2 : P.s1, a = bk_grad((short)x, g.x, s), c = bk_grad(x>>16, g.x, s);
#if !defined(XG) && !defined(XA)
        if( a|c ) { GADD((uint)(g.y&0xFFFFFF)+j, a, c); }
#endif
      }
      TICK(7);
      TASKS(q, 4*8, 96) {                                  // the second, and the rows' uses
        const uint dd = q&3, s = q>>2;
        if( !act || s>S ) continue;
        const uint nd = nib>>(4-dd), bit = (nib>>(3-dd))&1, cn = treenode(c0, nd, dd);
#if !defined(XC) && !defined(XA)
        atomic_inc(CN+(s==S ? P.so[S]+cn : lrw[nd*8+s]));
        atomic_add(G2+cn*8+s, bk_grad(lo2[nd*8+s], (int)(bit<<16)-lpo[nd], P.s1));
#endif
      }
      if( act ) TASKS(dd, 4, 80) RJ[rec*8+hf*4+dd] = laj[nib>>(4-dd)];
      if( act ) TASKS(q, 4*MAXM, 96) {                     // the matches (the next byte's changes to them are in the other half of now)
        const uint dd = q&3, m = q>>2, nd = nib>>(4-dd), bt = hf*4+dd, bit = (nib>>(3-dd))&1, w = lm.now[u&1][m], sy = w&255;
#if !defined(XM) && !defined(XA)
        if( w && ((sy|256)>>(8-bt))==treenode(c0, nd, dd) ) atomic_add(MACC+K*MAPK+m*MATN+((w>>8)&63)*8+bt, 1+((uint)(bit==((sy>>(7-bt))&1))<<16));
#endif
      }
      if( hf==0 ) {
        // load ahead for the next byte: its indirect entries, one for each
        // low half that may come (but not those that this byte wrote), and
        // the bytes before the candidates.  The entries are held while the
        // bytes load: one wait for memory, not two (at W = 32 both are the
        // one warp's)
        uint la = 0;
        int lq = -1;
        TASKS(q, 16, 64) {
          const uint c = ((nib&15)<<4)|q, o = (c1<<8)|c;
          const uint a = c!=c2 ? I1[b*256+c] : 0, d = P.i2 && o!=((c3<<8)|c2) ? I2[(size_t)b*65536+o] : 0;
#if W>=16
          la = a|(d<<16); lq = q;                          // (one task a work-item)
#else
          li[q] = a|(d<<16);
#endif
        }
        if( lid==32%W ) EACH(m, MAXM) if( lm.cand[m] ) {
          const uint q = lm.cand[m]-1, w = (q%P.nl*P.cs+q/P.nl)>>2;
          EACH(j, 5) lm.v[m][j] = D32[w>j ? w-j : 0];
        }
        if( lq>=0 ) li[lq] = la;
        c0 = nib;
      }
      TICK(8);
    }
  }
#ifdef PROF
  if( lid==0 && b<P.nl ) EACH(k, NPF) PRF[b*NPF+k] += lpf[k];
#endif
  LOC;
  if( lid==0 ) {
    st.last = y; st.rg = rg; st.lo = (uint)lw; st.hi = (uint)(lw>>32); st.sp = sp; st.g = lg[0];
    LH->b1 = st.b1; LH->b5 = st.b5; LH->w0 = st.w0; LH->w1 = st.w1; LH->w2 = st.w2; LH->wl = st.wl; LH->ls = st.ls; LH->fi = st.fi;
    LH->last = y; LH->rg = rg; LH->lo = (uint)lw; LH->hi = (uint)(lw>>32); LH->sp = sp; LH->cost = st.cost; LH->g = st.g;
  }
  if( lid==32%W ) {
    LH->b9 = lm.b9; LH->b13 = lm.b13;
    EACH(m, MAXM) { LH->mlen[m] = lm.len[m]; LH->mt[m] = lm.t[m]; LH->mb[m] = lm.b[m]; LH->cand[m] = lm.cand[m]; }
  }
  TASKS(q, H, 0) LS[b].h[q] = lh.c[q];
  TASKS(q, E, 0) LS[b].y[q] = ly.s[q];
  TASKS(q, 2*H, 0) LS[b].zs[q] = lzs[q];
#ifdef PROF
  if( lid==0 && eb==(uint)P.B && b<P.nl && t0+eb<=len ) { // of the last full epoch of each eighth of the lane's bytes
    uint c, x, m; CLOCK(c); NOW(x); SMID(m);
    __global ulong* q = PRF+P.nl*NPF+(min(7u, t0*8/P.cs)*P.nl+b)*4;
    q[0] = lpt[0]; q[1] = x; q[2] = c-lpt[1]; q[3] = m+1;
  }
#endif
#undef lx
#undef lh
#undef lrh
#undef ly
#undef lyb
#undef lcf
#undef lps
#undef lpr
#undef lsb
#undef lzn
#undef lzs
#undef lsum
#undef lg
#undef lo2
#undef lz
#undef lpo
#undef lrw
#undef lge
#undef laj
#undef lmi
#undef lF
#undef lnib
#undef li
#undef lzz
#undef lm
#undef st
#undef lpf
#undef lpt
}
#endif

#if PART==2
// MANY (many_cl.inc): several segments, the kernels' second dimension; a
// segment's arrays are at fixed places O_ of its part of SB, SEGSZ bytes, the
// tables for all kernels in T0, the slots of all in up to four buffers
#ifdef MANY
#define SEG_ARGS __constant Par* PP, __global uchar* SB, __global const uchar* T0, __global uint* TA, __global uint* TB1, __global uint* TC, __global uint* TD
#define SEG_IN \
  const uint sg = get_global_id(1); \
  __global uchar* const S0 = SB+(size_t)sg*SEGSZ; \
  const Par P = PP[sg];
#define SLOTS(t) (__global t*)(P.tq==0 ? TA : P.tq==1 ? TB1 : P.tq==2 ? TC : TD)
#define SEG(t, o) (__global t*)(S0+(o))
#endif
// map entry q's st where bk_code reads it
inline void setst(__global short* MST, uint K, uint q, int v) {
  const uint k = q/MAPK, j = q-k*MAPK;
  if( k>=K ) MST[K*MAPS+q-K*MAPK] = (short)v;
  else if( j<MAPN ) MST[k*MAPS+j] = (short)v;
  else { MST[k*MAPS+MAPN+(j-MAPN)*2] = (short)-v; MST[k*MAPS+MAPN+(j-MAPN)*2+1] = (short)v; }
}
// word 0 of a slot after symbol y: check, last symbol, its run
inline uint slotrun(uint w, uint y) {
  const uint r = w&0xFFFF;
  return (w&0xFFFF0000u)|((r&255) && (r>>8)==y ? ((r&255)<255 ? r+1 : r) : (y<<8|1));
}
// a new slot, after half hf of symbol y
inline void newslot(__global uint* Z, uint tag, uint hf, uint y) {
  const uint nib = 16|(hf ? y&15 : y>>4);
  Z[0] = (tag<<16)|(hf ? 0 : y<<8|1);
  EACH(j, 15) { const uint nd = j+1, dd = depth(nd); Z[nd] = (nib>>(4-dd))==nd ? bk_node(1u<<31, 1+(((nib>>(3-dd))&1)<<16)) : 1u<<31; }
}
// the entry of final map a (0-2) for bit bt of the byte that ry and jj record
inline uint apmof(uint a, uint ry, uint bt, uint jj) {
  const uint cn = ((ry&255)|256)>>(8-bt), c = ry>>16;
  return (a==0 ? cn : a==1 ? 256+(c&0xFF00)+cn : 256+65536+bk_ah2(c, cn))*33+jj;
}

// The sums of the slots that several of the epoch's records use: a table small
// enough to stay in the cache, since a thousandth of the slots or so get any.
// Entry j: AK[2*j] its slot + 1 (0: free), AK[2*j+1] the greatest slotkey,
// AS[8*j] on the uses by nibble in 16 bits each.  A slot that finds no place
// in PROBES tries goes to a second part with room for every record's, and
// AK's last word gets the epoch's number + 1: bk_apl looks there as well
#define PROBES 32
#define SUMS ((1u<<P.ab)+(1u<<P.ab2))
inline uint sumsof(volatile __global uint* AK, int ab, int ab2, uint ep, uint s) {
  uint h = (s*0x9E3779B1u)>>(32-ab), m = (1u<<ab)-1, o = 0;
  for( uint i = 1; ; i++ ) {
    const uint j = o+h;
    uint x = AK[j*2];
    if( !x ) x = atomic_cmpxchg(AK+j*2, 0u, s+1);
    if( !x || x==s+1 ) return j;
    h = (h+i)&m;                                           // (triangular steps: every place in turn)
    if( i==PROBES && !o ) {
      o = m+1; m = (1u<<ab2)-1; h = (s*0x85EBCA6Bu)>>(32-ab2); i = 0;
      atomic_max(AK+(o+m+1)*2, ep+1);
    }
  }
}
// where a work-group's items with one key meet: the last to write its number
// here, if it has the key too, collects for them
#define MEET(k) (((k)*0x9E3779B1u)>>23)

// the epoch's sums into the models.  The work-items' ranges: slots, map
// entries, the weights in pairs, the second layer, the final maps' sums, the
// match tables, the next epoch's use counts.  A text's records crowd on few
// slots and entries (a slot of 963 lanes' records got 2832, an entry of a
// final map 4497), so a work-group adds up its own first (NOMERGE: not)
__kernel WGSIZE(AW)
#ifdef MANY
void bk_upd(SEG_ARGS, uint t0, uint eb, uint ep, uint q0, uint q1) {
  SEG_IN
  __global uint* const TAB = SLOTS(uint);
  volatile __global uint* const AK = SEG(uint, O_AK);
  __global uint* const AS = SEG(uint, O_AS);
  __global const uint* const MRK = SEG(const uint, O_MRK);
  __global uint* const MAP = SEG(uint, O_MAP);
  __global short* const MST = SEG(short, O_MST);
  __global uint* const MACC = SEG(uint, O_MACC);
  __global int* const WT = SEG(int, O_WT);
  __global int* const WS = SEG(int, O_WS);
  __global int* const W2 = SEG(int, O_W2);
  __global int* const GR = SEG(int, O_GR);
  __global int* const G2 = SEG(int, O_G2);
  __global uint* const CNT = SEG(uint, O_CNT);
  __global uint* const AACC = SEG(uint, O_AACC);
  __global uint* const MHT = SEG(uint, O_MHT);
  __global const short* const ST = (__global const short*)(T0+O_ST);
  __global const uint* const ISQ = (__global const uint*)(T0+O_ISQ);
  __global const uint* const RS = SEG(const uint, O_RS);
  __global const ushort* const RT = SEG(const ushort, O_RT);
  __global const uint* const RY = SEG(const uint, O_RY);
  __global uchar* const RJ = SEG(uchar, O_RJ);
  __global const uint* const RM = SEG(const uint, O_RM);
#else
void bk_upd(const Par P, __global uint* TAB, volatile __global uint* AK, __global uint* AS, __global const uint* MRK, __global uint* MAP, __global short* MST, __global uint* MACC,
            __global int* WT, __global int* WS, __global int* W2, __global int* GR, __global int* G2, __global uint* CNT, __global uint* AACC, __global uint* MHT,
            __global const short* ST, __global const uint* ISQ,
            __global const uint* RS, __global const ushort* RT, __global const uint* RY, __global uchar* RJ, __global const uint* RM,
            uint t0, uint eb, uint ep, uint q0, uint q1) {
#endif
#ifndef NOMERGE
  LMEM uchar own[3*512];
  LMEM uint lk[3*AW], lc[4*AW];
#endif
  const uint lid = get_local_id(0);
  uint q = get_global_id(0)+q0, g = q-lid;                 // items q0 to q1 (GSTT2_CL_SPLIT: a part a launch); the group's first
  const uint ne = P.nl*eb;
  const int K = P.K;
  const bool on = q<q1;
  uint n = K*ne*2;
  if( g<n ) {
    uint s = 0, key = 0, nib = 0;                          // key: the slot has others' records too, or it looks so
    if( on && q<n ) {
      // the last bytes' first: some of their slots are still in the cache
      const uint v = q/(2*K*P.nl), u = eb-1-v, x = q-v*2*K*P.nl, k = x/(2*P.nl), z = x-k*2*P.nl, hf = z<P.nl, l = hf ? z : z-P.nl;
      const uint ry = RY[l*P.B+u], y = ry&255;
      if( ry ) {
        const uint e = RECOF(u, k, hf, l), w = RS[e], hit = w>>31;
        s = w&0x7FFFFFFF; nib = 16|(hf ? y&15 : y>>4);
        const uint m = markof(s);
        __global uint* Z = TAB+(size_t)s*16;
        if( (MRK[m>>4]>>((m&15)*2))&2 ) key = slotkey(hit, u*P.nl+l, k, hf, y);
        else if( hit ) {
          uint v[4];
          const uint v0 = Z[0];
          EACH(dd, 4) v[dd] = Z[nib>>(4-dd)];
          EACH(dd, 4) Z[nib>>(4-dd)] = bk_node(v[dd], 1+(((nib>>(3-dd))&1)<<16));
          if( !hf ) Z[0] = slotrun(v0, y);
        } else newslot(Z, RT[e], hf, y);
      }
    }
#ifndef NOMERGE
    // the group's sums: by nibble in 8 bits each
    lk[lid] = s; lk[AW+lid] = 0;
    EACH(i, 4) lc[i*AW+lid] = 0;
    if( key ) own[MEET(s)] = (uchar)lid;
    LOC;
    if( key ) {
      uint o = own[MEET(s)];
      if( lk[o]!=s ) o = lid;
      if( key>>31 ) atomic_add(lc+((nib&15)>>2)*AW+o, 1u<<(8*(nib&3)));
      atomic_max(lk+AW+o, key);
    }
    LOC;
    key = lk[AW+lid];
    if( key ) {
      const uint j = sumsof(AK, P.ab, P.ab2, ep, s);
      EACH(i, 4) {
        const uint a = lc[i*AW+lid], a0 = (a&255)|((a&0xFF00)<<8), a1 = ((a>>16)&255)|((a>>24)<<16);
        if( a0 ) atomic_add(AS+j*8+i*2, a0);
        if( a1 ) atomic_add(AS+j*8+i*2+1, a1);
      }
      atomic_max(AK+j*2+1, key);
    }
#else
    if( key ) {
      const uint j = sumsof(AK, P.ab, P.ab2, ep, s);
      if( key>>31 ) atomic_add(AS+j*8+((nib&15)>>1), 1u<<(16*(nib&1)));
      atomic_max(AK+j*2+1, key);
    }
#endif
  }
  if( on && q<n ) return;                                  // (the last group with slots has other items as well)
  const uint m0 = n+K*MAPK+MAXM*MATN+(P.rows-256)+256*8;
  if( g+AW>m0 && g<m0+ne*8 ) {                             // a bit's entries of the final maps, by bits
    uint id[3] = {0, 0, 0}, a = 0, at = 0, jj = 0;
    if( on && q>=m0 && q<m0+ne*8 ) {
      const uint x = q-m0, bt = x/ne, r = x-bt*ne, l = r/eb, rec = l*P.B+r-l*eb, ry = RY[rec];
      if( ry ) {
        at = rec*8+bt; jj = RJ[at]; a = 1+(((ry>>(7-bt))&1)<<16);
        EACH(i, 3) id[i] = apmof(i, ry, bt, jj);
      }
    }
#ifndef NOMERGE
    EACH(i, 3) { lk[i*AW+lid] = id[i]; lc[i*AW+lid] = 0; if( a ) own[i*512+MEET(id[i])] = (uchar)lid; }
    LOC;
    if( a ) EACH(i, 3) {
      uint o = own[i*512+MEET(id[i])];
      if( lk[i*AW+o]!=id[i] ) o = lid;
      atomic_add(lc+i*AW+o, a);
    }
    LOC;
    if( a ) {
      const uint a0 = lc[lid], a1 = lc[AW+lid], a2 = lc[2*AW+lid];
#else
    if( a ) {
      const uint a0 = a, a1 = a, a2 = a;
#endif
      if( a0 ) atomic_add(AACC+id[0], a0);
      // who comes first to an entry of the large ones applies its sum
      uint f1 = 0, f2 = 0;
      if( a1 ) f1 = !atomic_add(AACC+id[1], a1);
      if( a2 ) f2 = !atomic_add(AACC+id[2], a2);
      if( f1|f2 ) RJ[at] = (uchar)(jj|(f1<<6)|(f2<<7));
    }
  }
  if( !on ) return;
  q -= n;
  n = K*MAPK+MAXM*MATN;
  if( q<n ) {
    // (an entry of the nodes' may be used for all bits of an epoch, up to
    // lanes*B*8: each copy has at most 65535 of them)
    const uint m = q<(uint)K*MAPK && q%MAPK<MAPN ? 8u>>P.ws : 1u;
    uint c = 0, o = 0;
    for( uint i = 0; i<m; i++ ) {
      const uint a = MACC[i*P.mz+q];
      if( a ) { c += a&0xFFFF; o += a>>16; MACC[i*P.mz+q] = 0; }
    }
    if( c|o ) { const uint v = bk_map(MAP[q], c, o); MAP[q] = v; setst(MST, K, q, ST[v>>20]); }
    return;
  }
  q -= n;
  n = P.rows-256;
  if( q<n ) {                                              // a row of the first layer, by RMSProp (bk_rv): its V after GR's
    if( !CNT[(ep&1)*P.rows+q] ) return;
    const int s = q>=P.so[2] && q<P.so[3] ? P.s2 : P.s1;
    __global ulong* const RV = (__global ulong*)(GR+(size_t)n*KP);
    const uint p0 = q*KP2;
    u64 sq = 0;
    EACH(j, KP2) sq += bk_rsq(GLO(p0+j), s)+bk_rsq(GHI(p0+j), s);
    const u64 v = bk_rv(RV[q], sq, s, (uint)(2*K+4));
    RV[q] = v;
    const uint sh = bk_rsh(v), r = bk_rrate(ISQ[bk_risq(v, sh)], sh, P.lr);
    EACH(j, KP2) {
      const uint p = p0+j;
      const int a = bk_wstep(WT[p*2], GLO(p), r, s, P.lim), c = bk_wstep(WT[p*2+1], GHI(p), r, s, P.lim);
      WT[p*2] = a; WT[p*2+1] = c;
      GR[p*2] = 0; GR[p*2+1] = 0;
      WS[p] = (int)wpair(a, c);
    }
    return;
  }
  q -= n;
  n = 256*8;
  if( q<n ) {
    const uint u = CNT[(ep&1)*P.rows+P.so[S]+q/8];
    if( !u ) return;
    const uint sh = bk_isqs(u);
    W2[q] = bk_wstep(W2[q], G2[q], bk_wrate(ISQ[u>>(2*sh)], sh, P.lr2), P.s1, P.lim);
    G2[q] = 0;
    return;
  }
  q -= n;
  n = ne*8;
  if( q<n ) return;                                        // the final maps: above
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

// the slots with sums, the final maps, and the marks cleared.  Less than half
// of the sums' places are taken: a work-group collects its own first
__kernel WGSIZE(AW)
#ifdef MANY
void bk_apl(SEG_ARGS, uint t0, uint eb, uint ep, uint q0, uint q1) {
  SEG_IN
  __global uint4* const TAB = SLOTS(uint4);
  __global uint* const AK = SEG(uint, O_AK);
  __global uint4* const AS = SEG(uint4, O_AS);
  __global uint16* const MRK = SEG(uint16, O_MRK);
  __global ushort* const APM = SEG(ushort, O_APM);
  __global uint* const AACC = SEG(uint, O_AACC);
  __global const ushort* const RT = SEG(const ushort, O_RT);
  __global const uint* const RY = SEG(const uint, O_RY);
  __global const uchar* const RJ = SEG(const uchar, O_RJ);
#else
void bk_apl(const Par P, __global uint4* TAB, __global uint* AK, __global uint4* AS, __global uint16* MRK, __global ushort* APM, __global uint* AACC,
            __global const ushort* RT, __global const uint* RY, __global const uchar* RJ, uint t0, uint eb, uint ep, uint q0, uint q1) {
#endif
  LMEM uint lq[AW], ln[1];
  const uint lid = get_local_id(0), ne = P.nl*eb;
  uint q = get_global_id(0)+q0;
  const uint n1 = 1u<<P.ab, g = q-lid;
  uint n = n1+(1u<<(P.ab2-3));                             // the second part: 8 places an item
  const bool on = q<q1;
  if( g<n ) for( uint i = 0, m = AK[SUMS*2]==ep+1 ? 8 : 1; i<m; i++ ) {
    if( lid==0 ) ln[0] = 0;
    LOC;
    if( on && (q<n1 ? !i : q<n && m>1) ) {
      const uint j = q<n1 ? q : n1+(q-n1)*8+i;
      if( AK[j*2] ) lq[atomic_inc(ln)] = j;
    }
    LOC;
    if( lid<ln[0] ) {
      const uint j = lq[lid], s = AK[j*2]-1, key = AK[j*2+1], y = key&255, hf = (key>>8)&1;
      __global uint4* A = AS+(size_t)j*2;
      __global uint4* Z = TAB+(size_t)s*4;
      AK[j*2] = 0; AK[j*2+1] = 0;
      if( key>>31 ) {
        const uint4 a2 = A[0], a3 = A[1], z0 = Z[0], z1 = Z[1], z2 = Z[2], z3 = Z[3];
        A[0] = A[1] = VEC4(uint, 0, 0, 0, 0);
        uint v[16] = {z0.x, z0.y, z0.z, z0.w, z1.x, z1.y, z1.z, z1.w, z2.x, z2.y, z2.z, z2.w, z3.x, z3.y, z3.z, z3.w};
        // the nodes' uses and ones, from the leaves up
        uint a[16] = {0, 0, 0, 0, 0, 0, 0, 0, a2.x, a2.y, a2.z, a2.w, a3.x, a3.y, a3.z, a3.w};
        EACH(t, 8) a[8+t] += a[8+t]>>16;
        EACH(t, 7) { const uint nd = 7-t, x = a[nd*2]&0xFFFF, o = a[nd*2+1]&0xFFFF; a[nd] = (x+o)|(o<<16); }
        EACH(t, 15) if( a[t+1] ) v[t+1] = bk_node(v[t+1], a[t+1]);
        if( !hf ) v[0] = slotrun(v[0], y);
        Z[0] = VEC4(uint, v[0], v[1], v[2], v[3]); Z[1] = VEC4(uint, v[4], v[5], v[6], v[7]);
        Z[2] = VEC4(uint, v[8], v[9], v[10], v[11]); Z[3] = VEC4(uint, v[12], v[13], v[14], v[15]);
      } else {                                             // new: the last record's
        const uint r = (key>>14)&0xFFFF, u = r/P.nl, l = r-u*P.nl, k = (key>>9)&31;
        newslot((__global uint*)Z, RT[RECOF(u, k, hf, l)], hf, y);
      }
    }
    LOC;
  }
  if( !on || q<n ) return;
  q -= n;
  n = 256*33;
  if( q<n ) {
    const uint a = AACC[q];
    if( a ) { APM[q] = (ushort)bk_apm(APM[q], a); AACC[q] = 0; }
    return;
  }
  q -= n;
  n = ne*8;
  if( q<n ) {
    const uint r = q>>3, bt = q&7, l = r/eb, rec = l*P.B+r-l*eb, ry = RY[rec], jj = RJ[rec*8+bt];
    if( ry ) EACH(i, 2) if( (jj>>(6+i))&1 ) {
      const uint id = apmof(1+i, ry, bt, jj&63), a = AACC[id];
      APM[id] = (ushort)bk_apm(APM[id], a); AACC[id] = 0;
    }
    return;
  }
  q -= n;
  if( q<(1u<<MKB)/256 ) MRK[q] = (uint16)0;
}

// the models before the first byte: zeros by 64 bytes, and the rest
__kernel void bk_zero(__global uint16* A) { A[get_global_id(0)] = (uint16)0; }
#ifdef MANY
__kernel void bk_init(SEG_ARGS) {
  SEG_IN
  __global uint* const MAP = SEG(uint, O_MAP);
  __global short* const MST = SEG(short, O_MST);
  __global int* const WT = SEG(int, O_WT);
  __global int* const WS = SEG(int, O_WS);
  __global int* const W2 = SEG(int, O_W2);
  __global ushort* const APM = SEG(ushort, O_APM);
  __global const ushort* const SQ = (__global const ushort*)(T0+O_SQ);
  __global const short* const ST = (__global const short*)(T0+O_ST);
#else
__kernel void bk_init(const Par P, __global uint* MAP, __global short* MST, __global int* WT, __global int* WS, __global int* W2, __global ushort* APM, __global const ushort* SQ, __global const short* ST) {
#endif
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
    const int x = (int)(((i64)5<<27)/(2*K)), j = q%KP2;    // each context's two, and the matches (not the bias)
    const int v = j<=K ? x : 0, c = j<=K+1 ? x : 0;
    WT[q*2] = v; WT[q*2+1] = c;
    WS[q] = (int)wpair(v, c);
    return;
  }
  q -= n;
  if( q<256*8 ) { W2[q] = (q&7)<S ? (1<<28)/S : 0; return; }
  q -= 256*8;
  if( q<(256+65536+65536)*33 ) APM[q] = SQ[STFLIM+clip(((int)(q%33)-16)*128, STLIM)];
}
#endif

#if PART==3
// The encoder's coding pass with a network: the bank's p of every coded bit
// is in its record, so only the network runs, a work-group a lane over all
// of its bytes in one launch, and the lane's coder; bk_code's arithmetic,
// so the streams are the host's (CodeRecord).  LST: by lane its buffer's
// start and end, then the coder's place, low and range
typedef struct { i64 gb; int mh[3], mo, mg, mv; uint n, cs, nl; int g0, gx; } NPar;
__kernel WGSIZE(W)
void nr_code(const NPar P, __global const uchar* D8, __global const ushort* REC, __global uchar* OUT, __global uint* LST,
             __global const ushort* SQ, __global const short* ST, __global const short* SGT, __global const short* TID, __global const uchar* SYM,
             __global const i64* NX, __global const int4* NH, __global const int4* NO, __global const int4* NV, __global const i64* NC) {
  LMEM State lh, lrh;
  LMEM Code ly;
#ifdef W8
  LMEM CodeB lyb;
#endif
  LMEM int lzs[2*H], lsum[2*H], lg[1];
  LMEM short lz[H];
  LMEM ushort lpr[8];
  const int lid = (int)get_local_id(0);
  const uint b = get_group_id(0), i0 = b*P.cs, len = min(P.cs, P.n-i0), se = LST[b*5+1];
  uint rg = ~0u, sp = LST[b*5];
  ulong lw = 0;
  TASKS(q, H, 0) lh.c[q] = 0;
  TASKS(q, E, 0) { ly.s[q] = 0; YB8(q, 0); }          // the zero state's output (Start's)
  if( lid==0 ) lg[0] = P.g0;
  LOC;
  for( uint t = 0; t<len; t++ ) {
    const uint i = i0+t, y = D8[i];
    // the byte's bits: their final probabilities
    TASKS(bt, 8, 0) {
      const uint cn = (y|256)>>(8-bt);
      const int id = TID[cn];
      lpr[bt] = id>=0 ? (ushort)SQ[STFLIM+clip(((ST[REC[(size_t)i*8+bt]>>4]*(256+lg[0]))>>8)+vdot(NV, NC, P.mv, VY, id), STFLIM)] : 0;
    }
    // the state's products for the update and reset gates
    {
      STATE_REGS(hv);
      TASKS(q, 2*H, 8) {
        const int g = q>=H;
        int s = 0;
#ifdef W8
        EACH(j, H/16) s = hdot16(s, ld4(NH+(g*(H/16)+j)*H+q-g*H), hv[j]);
#else
        EACH(j, H/8) s = hdot8(s, ld4(NH+(g*(H/8)+j)*H+q-g*H), hv[j]);
#endif
        lzs[q] = s;
      }
    }
    LOC;
    // the coder (ac.inc: the 1 has the range's lower part), while the
    // others go on to the gates
    if( lid==0 ) for( uint bt = 0; bt<8; bt++ ) {
      const uint pr = lpr[bt];
      if( !pr ) continue;
      const uint bit = (y>>(7-bt))&1, r = mul_hi(rg, pr<<16), a = bit ? 0 : r;
      rg = bit ? r : rg-r;
      if( low_add(&lw, a) ) { uint j = sp; do j--; while( j<se && ++OUT[j]==0 ); }                         // a carry
      while( rg<(1u<<24) ) {
        rg <<= 8;
        if( sp<se ) OUT[sp] = (uchar)(lw>>56);
        lw <<= 8;
        sp++;
      }
    }
    // the step by the byte's symbol: the gates, the reset state's products, the new state
    const uint sy3 = SYM[y]*3;
    TASKS(q, 2*H, 0) {
      const int g = q>=H, r = q-g*H;
      const int a = (int)clamp((NX[(sy3+g)*H+r]+(i64)P.mh[g]*lzs[q])>>NETF, (i64)-256, (i64)255);
      const int v = SGT[a+256];
      if( g ) lrh.c[r] = (char)((v*lh.c[r]+128)>>8); else lz[r] = (short)v;
    }
    LOC;
    TASKS(q, 2*H, 0) {
#ifdef W8
      const int g = q>=H, r = q-g*H, a = g*(H/32);
      int s = 0;
      EACH(j, H/32) s = hdot16(s, ld4(NH+(2*(H/16)+a+j)*H+r), lrh.v4[a+j]);
#else
      const int g = q>=H, r = q-g*H, a = g*(H/16);
      int s = 0;
      EACH(j, H/16) s = hdot8(s, ld4(NH+(2*(H/8)+a+j)*H+r), lrh.v[a+j]);
#endif
      lsum[q] = s;
    }
    LOC;
    TASKS(r, H, 0) {
      const int a = (int)clamp((NX[(sy3+2)*H+r]+(i64)P.mh[2]*(lsum[r]+lsum[r+H]))>>NETF, (i64)-256, (i64)255);
      const int c = SGT[512+a+256], z = lz[r];
      lh.c[r] = (char)(((256-z)*lh.c[r]+z*c+128)>>8);
    }
    LOC;
    // its output
    {
      STATE_REGS(hv);
      TASKS(r, E+1, 0) {
        int s = 0;
#ifdef W8
        EACH(j, H/16) s = hdot16(s, ld4(NO+j*(E+1)+r), hv[j]);
#else
        EACH(j, H/8) s = hdot8(s, ld4(NO+j*(E+1)+r), hv[j]);
#endif
        if( r<E ) { const short v = (short)clamp(((i64)P.mo*s+(1<<(NETF-1)))>>NETF, (i64)-256, (i64)255); ly.s[r] = v; YB8(r, v); }
        else {
#ifdef W8
          if( P.gx ) { int x = 0; EACH(j, H/16) x = hdot16(x, ld4(NO+(H/16)*(E+1)+j), hv[j]); s += x*256; }
#endif
          lg[0] = (int)clamp(((i64)P.mg*s+P.gb)>>NETF, (i64)-255, (i64)1023);
        }
      }
    }
    LOC;
  }
  if( lid==0 ) { LST[b*5] = sp; LST[b*5+2] = (uint)lw; LST[b*5+3] = (uint)(lw>>32); LST[b*5+4] = rg; }
}
#endif
#if PART==4
// ---------------------------------------------------------------------------
// The search's mixers (gstt2.cpp: BankCosts).  What a context gives the mixer
// depends on the data alone (bank.inc: The bank), so bk_code writes it once a
// segment for the pool's contexts (STREAMS): by bit of the sample, a column a
// context.  A step's candidates then run as mixers only, all of them at once.
// An epoch's bits go by the row they use, of each weight set: the rows of
// sets 0, 1, 3 and 4 depend on the data, set 2's on the candidate's contexts
// 2-6 (its key).  A work-group takes a task, up to CH bits of one row, for all
// candidates: the outputs, and the row's gradients, which add up there and
// step the row (several tasks of one row: by atomics, then cs_upd).  The
// second layer and final map 0 go by the partial byte (set 0's rows), maps 1
// and 2 by atomics, as bk_code's.  All of it bk_code's integers, so the costs
// are DevCost's to the bit.  Needs 64-bit atomics.
#define CW 256                          // work-items a work-group
#define NBB 32                          // bits a round of cs_rows
#ifndef CMAX
#define CMAX 64                         // candidates at most (the build's: 8, 16, 32 or 64)
#endif
#define PPI ((CMAX*NPM+CW-1)/CW)        // a work-item's pairs of weights in cs_rows (CW*PPI: all candidates' at most)
#define NPM 34                          // a candidate's pairs at most: 32 contexts, the matches, the bias
#define SWM 66                          // the streams' columns: the pool's contexts, the matches' two pairs (0 and 1; the bias and 2)
#define CH 512                          // a task's bits at most
#define FIRST 0x80000000u               // in a task's row: the first task of a row of several
#define APMN ((256+65536+65536)*33)     // a candidate's final maps' entries
typedef struct {
  uint nl, cs, n, T, sw, nh, ne;        // lanes, lane length, bytes; the sample's bytes a lane; the streams' columns; halves (T*nl*2); epochs
  int sets, R, gs, gl, s1, s2, lim;     // weight sets; record; BankCfg's gt, gn as bk_code has them; BRule's
  uint nc, rows, wst;                   // candidates; the first layer's rows; a row's pairs, as stored
  uint e, t0, eb, base, tm, nb;         // the epoch: number, first byte, bytes, first bit; tasks an epoch, at most; bits in all
  uint g, set, k[5];                    // cs_key: the grouping, its set, set 2's columns
  uint so[8];                           // the sets' first rows
} CPar;
// P.so[s] and a set's shift; outside NVIDIA not from a computed address of P (net_cl.inc's SPI has why)
#ifdef __NV_CL_C_VERSION
#define SO(s) P.so[s]
#define SH(s) ((s)==2 ? P.s2 : P.s1)
#else
inline uint so_of(const uint* a, uint s) { uint r = 0; EACH(j, 8) r = select(r, a[j], (uint)((uint)j==s)); return r; }
#define SO(s) so_of(P.so, s)
#define SH(s) select(P.s1, P.s2, (int)((s)==2))
#endif
typedef struct { int K, np, lr, lr2; ushort col[NPM]; } Cand;   // a candidate: contexts, pairs, rates, the pairs' columns
typedef struct { uint row, start, cnt, total; } Task;           // a row (| FIRST); its bits in PERM; of the row's in the epoch
typedef struct { uint g, set, c0, nc, w0, pad[3]; } Sec;        // a part of a launch: grouping, set, candidates (CL), first work-group

// the bit at index bi: byte t of lane b, bit bt; whether the lane has it
#define BIT_AT(bi) const uint t_ = (bi)/(P.nl*8), r_ = (bi)-t_*P.nl*8, b_ = r_>>3, bt_ = r_&7, i_ = b_*P.cs+t_
#define LIVE (t_<min(P.cs, P.n-b_*P.cs))
// a gradient sum as bk_upd reads GR (GLO, GHI)
inline void gsplit(long s, int* lo, int* hi) { *lo = (int)s; *hi = (int)(s>>32)+(*lo<0); }
// a row's sum of squares by candidate (bk_rsq, a pair's two below 2^45,
// at most NPM of them): in local halves of 25 bits, exact in any order
inline void rsq_add(__local uint* L, uint c, u64 x) { atomic_add(L+c, (uint)x&0x1FFFFFFu); atomic_add(L+CMAX+c, (uint)(x>>25)); }
// then the candidates' V of the row (bk_rv) and their rates, in L[2*CMAX+c]
inline void row_rates(uint rows, __global const Cand* CD, __local const uchar* lci, uint nc, uint row, int sh, __global const uint* ISQ, __global ulong* RV, __local uint* L) {
  const uint lid = get_local_id(0);
  if( lid<nc ) {
    const uint c = lci[lid];
    const size_t x = (size_t)c*rows+row;
    const u64 v = bk_rv(RV[x], ((u64)L[CMAX+c]<<25)+L[c], sh, (uint)(2*CD[c].K+4));
    RV[x] = v;
    const uint vs = bk_rsh(v);
    L[2*CMAX+c] = bk_rrate(ISQ[bk_risq(v, vs)], vs, (uint)CD[c].lr);
  }
}

// fills n words from at with v
__kernel void cs_fill(__global uint* A, ulong at, uint n, uint v) { const uint q = get_global_id(0); if( q<n ) A[at+q] = v; }

// a grouping's rows: each bit's, and their counts by epoch
__kernel void cs_key(const CPar P, __global const uchar* D8, __global const uchar* SCF, __global const uint* EPI, __global ushort* ROW, __global uint* HIST) {
  const uint bi = get_global_id(0);
  if( bi>=P.nb ) return;
  BIT_AT(bi);
  if( !LIVE ) return;
  const uint y = D8[i_], c1 = t_ ? D8[i_-1] : 0, c2 = t_>1 ? D8[i_-2] : 0;
  uint row;
  if( P.set==0 ) row = (y|256)>>(8-bt_);
  else if( P.set==1 ) row = c1*8+bt_;
  else if( P.set==3 ) row = c2*8+bt_;
  else if( P.set==4 ) row = ((uint)P.R && t_>=(uint)P.R ? D8[i_-P.R] : 0)*8+bt_;
  else {                                                   // set 2: confrow
    const size_t h = ((size_t)t_*P.nl+b_)*2+(bt_>>2);
    row = 0;
    EACH(j, 5) row = row*4+((SCF[(size_t)P.k[j]*P.nh+h]>>(2*(bt_&3)))&3);
  }
  ROW[bi] = (ushort)row;
  atomic_inc(HIST+((size_t)P.g*P.ne+EPI[t_])*2048+row);
}
// an epoch's rows in turn: where their bits go, and their tasks
__kernel WGSIZE(CW)
void cs_scan(const CPar P, __global const uint* EPB, __global uint* HIST, __global uint* NT, __global Task* TK) {
  LMEM uint ls[CW], lt[CW];
  const uint e = get_group_id(0), lid = get_local_id(0), nr = P.set==0 ? 256 : P.set==2 ? 1024 : 2048, per = nr/CW;
  __global uint* HS = HIST+((size_t)P.g*P.ne+e)*2048;
  uint c[8], s = 0, n = 0;
  EACH(j, 8) { c[j] = (uint)j<per ? HS[lid*per+j] : 0; s += c[j]; n += (c[j]+CH-1)/CH; }
  ls[lid] = s; lt[lid] = n;
  LOC;
  for( uint d = 1; d<CW; d <<= 1 ) {
    const uint a = lid>=d ? ls[lid-d] : 0, x = lid>=d ? lt[lid-d] : 0;
    LOC;
    ls[lid] += a; lt[lid] += x;
    LOC;
  }
  uint off = EPB[e]*P.nl*8+ls[lid]-s, tp = lt[lid]-n;
  __global Task* T = TK+((size_t)P.g*P.ne+e)*P.tm;
  EACH(j, 8) if( (uint)j<per ) {
    const uint r = lid*per+j, m = c[j], k = (m+CH-1)/CH;
    for( uint q = 0; q<k; q++ ) {
      Task x;
      x.row = r|(k>1 && !q ? FIRST : 0); x.start = off+q*CH; x.cnt = min((uint)CH, m-q*CH); x.total = m;
      T[tp+q] = x;
    }
    HS[r] = off;
    off += m; tp += k;
  }
  if( lid==CW-1 ) NT[P.g*P.ne+e] = lt[CW-1];
}
// the bits to their places
__kernel void cs_scat(const CPar P, __global const uint* EPI, __global const ushort* ROW, __global uint* HIST, __global uint* PERM) {
  const uint bi = get_global_id(0);
  if( bi>=P.nb ) return;
  BIT_AT(bi);
  if( !LIVE ) return;
  const uint pos = atomic_inc(HIST+((size_t)P.g*P.ne+EPI[t_])*2048+ROW[bi]);
  PERM[(size_t)P.g*P.nb+pos] = bi;
}

// the candidates' mixers before the first byte, as bk_init has them
__kernel void cs_init(const CPar P, __global const Cand* CD, __global const ushort* SQ, __global int* WT, __global int* WV, __global long* GR,
                      __global int* W2, __global int* G2, __global ushort* APM, __global uint* AACC, __global ulong* COST) {
  size_t q = get_global_id(0);
  const size_t nw = (size_t)P.nc*P.rows*P.wst;
  if( q<nw ) {
    const uint c = (uint)(q/((size_t)P.rows*P.wst)), k = (uint)(q%P.wst);
    const int K = CD[c].K, x = (int)(((i64)5<<27)/(2*K)), v = k<=(uint)K ? x : 0, h = k<=(uint)K+1 ? x : 0;     // (not the bias)
    WT[q*2] = v; WT[q*2+1] = h; WV[q] = (int)(((uint)v>>16)|((uint)h&0xFFFF0000u)); GR[q] = 0;
    return;
  }
  q -= nw;
  if( q<(size_t)P.nc*P.rows ) { GR[nw+q] = 0; return; }   // the rows' V (bk_rv), after the gradients
  q -= (size_t)P.nc*P.rows;
  if( q<(size_t)P.nc*2048 ) { W2[q] = (int)(q&7)<P.sets ? (1<<28)/P.sets : 0; G2[q] = 0; return; }
  q -= (size_t)P.nc*2048;
  if( q<(size_t)P.nc*APMN ) { APM[q] = SQ[STFLIM+clip(((int)(q%33)-16)*128, STLIM)]; AACC[q] = 0; return; }
  q -= (size_t)P.nc*APMN;
  if( q<P.nc ) COST[q] = 0;
}

// a work-group's part (sc) and task (tk) of an epoch's launch; false: none
#define TASK_OF \
  const uint wg = get_group_id(0); \
  uint si = 0; \
  while( si+1<nsec && wg>=SC[P.e*nsec+si+1].w0 ) si++; \
  const Sec sc = SC[P.e*nsec+si]; \
  const Task tk = TK[((size_t)sc.g*P.ne+P.e)*P.tm+wg-sc.w0];

// the first layer, a task of one row of set sc.set: the candidates' outputs
// of its bits (O), their gradients; the row's step if the task has all of its bits
__kernel WGSIZE(CW)
void cs_rows(const CPar P, __global const Sec* SC, uint nsec, __global const uchar* CL, __global const Cand* CD, __global const Task* TK,
             __global const uint* PERM, __global const int* STR, __global const uchar* D8, __global const ushort* SQ, __global const uint* ISQ,
             __global int* WT, __global int* WV, __global long* GR, __global short* O) {
  LMEM int lw[CMAX*NPM];                // by candidate: the row's weights, as pairs of their top halves
  LMEM ushort lcol[CMAX*NPM];           // and the pairs' columns
  LMEM int lx[NBB*(SWM+1)];             // a round's bits: their inputs (and 77 in column sw, not used)
  LMEM int ler[NBB*CMAX];               // the errors they learn from, by candidate
  LMEM uint lb[NBB];                    // a bit: its place in the epoch | sampled<<30 | the bit<<31
  LMEM uint lsl[CMAX+1];                // the task's candidates' first pairs, in turn
  LMEM uchar lci[CMAX];                 // the task's candidates
  LMEM uint lsq[3*CMAX];                // by candidate: the row's sum of squares (rsq_add), then its rate
  const uint lid = get_local_id(0);
  TASK_OF
  const uint s = sc.set, row = SO(s)+(tk.row&~FIRST), nc = sc.nc, sw = P.sw, swp = sw+1;
  const int sh = SH(s);
  if( lid<nc ) lci[lid] = CL[sc.c0+lid];
  if( lid<2*CMAX ) lsq[lid] = 0;
  LOC;
  if( lid==0 ) { uint a = 0; for( uint i = 0; i<nc; i++ ) { lsl[i] = a; a += (uint)CD[lci[i]].np; } lsl[nc] = a; }
  for( uint q = lid; q<nc*NPM; q += CW ) {
    const uint i = q/NPM, k = q-i*NPM, c = lci[i];
    const uint np = (uint)CD[c].np;
    lcol[c*NPM+k] = k<np ? CD[c].col[k] : 0;
    lw[c*NPM+k] = k<np ? WV[((size_t)c*P.rows+row)*P.wst+k] : 0;
  }
  LOC;
  // this work-item's pairs: candidate, pair (NPM: none)
  uint pc[PPI], pk[PPI];
  const uint M = lsl[nc];
  EACH(i, PPI) {
    const uint p = lid+(uint)i*CW;
    uint a = 0;
    if( p<M ) while( lsl[a+1]<=p ) a++;
    pc[i] = lci[a]; pk[i] = p<M ? p-lsl[a] : NPM;
  }
  long ga[PPI];
  int gc[PPI];
  EACH(i, PPI) { ga[i] = 0; gc[i] = 0; }
  for( uint r0 = 0; r0<tk.cnt; r0 += NBB ) {
    const uint nb = min((uint)NBB, tk.cnt-r0);
    for( uint q = lid; q<nb*swp; q += CW ) {
      const uint bb = q/swp, col = q-bb*swp, bi = PERM[(size_t)sc.g*P.nb+tk.start+r0+bb];
      lx[bb*swp+col] = col<sw ? STR[(size_t)bi*sw+col] : 77;
      if( !col ) {
        BIT_AT(bi);
        const uint bit = (D8[i_]>>(7-bt_))&1;
        const uint smp = P.gl && !((((t_*P.nl+b_+1)*0x9E3779B1u)+bt_*0x85EBCA6Bu)>>(32-P.gl));
        lb[bb] = (bi-P.base)|(smp<<30)|(bit<<31);
      }
    }
    LOC;
    for( uint q = lid; q<nb*nc; q += CW ) {
      const uint bb = q/nc, c = lci[q-bb*nc], np = (uint)CD[c].np;
      uint z = 0;
      for( uint k = 0; k<np; k++ ) {
        const int x = lx[bb*swp+lcol[c*NPM+k]], w = lw[c*NPM+k];
        z += (uint)((short)x*(short)w)+(uint)((x>>16)*(w>>16));
      }
      const int o = clip((int)z>>12, STLIM);
      const uint f = lb[bb];
      O[((size_t)(f&0x3FFFFFFF)*P.sets+s)*P.nc+c] = (short)o;
      int er = (int)((f>>31)<<16)-SQ[STFLIM+o];
      if( abs(er)<P.gs ) er = (f>>30)&1 ? er*(1<<P.gl) : 0;
      ler[bb*CMAX+c] = er;
    }
    LOC;
    EACH(i, PPI) if( pk[i]<NPM ) {
      const uint c = pc[i], col = lcol[c*NPM+pk[i]];
      for( uint bb = 0; bb<nb; bb++ ) {
        const int x = lx[bb*swp+col], er = ler[bb*CMAX+c];
        ga[i] += bk_grad((short)x, er, sh);
        gc[i] += bk_grad(x>>16, er, sh);
      }
    }
    LOC;
  }
  if( tk.cnt<tk.total ) {                                 // cs_upd steps the row
    EACH(i, PPI) if( pk[i]<NPM ) {
      const long sm = (long)(((ulong)(uint)gc[i]<<32)+(ulong)ga[i]);
      if( sm ) atom_add(GR+((size_t)pc[i]*P.rows+row)*P.wst+pk[i], sm);
    }
    return;
  }
  int lo[PPI], hi[PPI];
  EACH(i, PPI) if( pk[i]<NPM ) {
    gsplit((long)(((ulong)(uint)gc[i]<<32)+(ulong)ga[i]), &lo[i], &hi[i]);
    rsq_add(lsq, pc[i], bk_rsq(lo[i], sh)+bk_rsq(hi[i], sh));
  }
  LOC;
  row_rates(P.rows, CD, lci, nc, row, sh, ISQ, (__global ulong*)(GR+(size_t)P.nc*P.rows*P.wst), lsq);
  LOC;
  EACH(i, PPI) if( pk[i]<NPM ) {
    const uint c = pc[i], r = lsq[2*CMAX+c];
    const size_t q = ((size_t)c*P.rows+row)*P.wst+pk[i];
    const int a = bk_wstep(WT[q*2], lo[i], r, sh, P.lim), b = bk_wstep(WT[q*2+1], hi[i], r, sh, P.lim);
    WT[q*2] = a; WT[q*2+1] = b; WV[q] = (int)(((uint)a>>16)|((uint)b&0xFFFF0000u));
  }
}

// the second layer and the final maps, a task of set 0's (a partial byte cn):
// the bits' p and costs; the gradients of cn's second-layer weights and the
// uses of map 0's entries, stepped here if the task has all of cn's bits;
// maps 1 and 2 by atomics, applied by the first bit to add (cs_apl)
__kernel WGSIZE(CW)
void cs_mid(const CPar P, __global const Cand* CD, __global const uint* NT, __global const Task* TK, __global const uint* PERM,
            __global const uchar* D8, __global const short* TID, __global const ushort* SQ, __global const uint* ISQ, __global const short* O,
            __global int* W2, __global int* G2, __global ushort* APM, __global uint* AACC, __global uchar* JJF, __global ulong* COST) {
  LMEM int lw2[CMAX*8];
  LMEM ushort lap[CMAX*34];
  LMEM uint lac[CMAX*33];
  LMEM int lg[CW*6];
  const uint lid = get_local_id(0), j = get_group_id(0), nc = P.nc;
  if( j>=NT[P.e] ) return;
  const Task tk = TK[(size_t)P.e*P.tm+j];
  const uint cn = tk.row&~FIRST;
  for( uint q = lid; q<nc*8; q += CW ) lw2[q] = W2[(q/8)*2048+cn*8+q%8];
  for( uint q = lid; q<nc*33; q += CW ) { const uint c = q/33, x = q-c*33; lap[c*34+x] = APM[(size_t)c*APMN+cn*33+x]; lac[q] = 0; }
  LOC;
  const uint ns = CW/nc, sub = lid/nc, c = lid-sub*nc;
  int g2[6] = {0, 0, 0, 0, 0, 0};
  uint cost = 0;
  const bool coded = TID[cn]>=0;
  if( sub<ns ) for( uint r = sub; r<tk.cnt; r += ns ) {
    const uint bi = PERM[tk.start+r];
    BIT_AT(bi);
    const uint y = D8[i_], bit = (y>>(7-bt_))&1, c1 = t_ ? D8[i_-1] : 0, c2 = t_>1 ? D8[i_-2] : 0, eb = bi-P.base;
    int o[6];
    EACH(s, 6) o[s] = s<P.sets ? O[((size_t)eb*P.sets+s)*nc+c] : 77;
    __local const int* w = lw2+c*8;
    const int z = (w[0]>>16)*o[0]+(w[1]>>16)*o[1]+(w[2]>>16)*o[2]+(w[3]>>16)*o[3]+(w[4]>>16)*o[4]+(P.sets>4 ? (w[5]>>16)*77 : 0);
    const int f = clip(z>>12, STFLIM), oc = clip(f, STLIM)+2048, jx = oc>>7, fr = oc&127;
    const uint e1 = (256+(c1<<8|cn))*33, e2 = (256+65536+bk_ah2(c1<<8|c2, cn))*33;
    __global const ushort* A = APM+(size_t)c*APMN;
    const uint p00 = lap[c*34+jx], p01 = lap[c*34+jx+1], p10 = A[e1+jx], p11 = A[e1+jx+1], p20 = A[e2+jx], p21 = A[e2+jx+1];
    const int pm = SQ[STFLIM+f];
    const int q = (int)(((p00*(128-fr)+p01*fr)>>7)+((p10*(128-fr)+p11*fr)>>7)+((p20*(128-fr)+p21*fr)>>7));
    const int pr = clamp((pm*2+q)/5, 4, 65535-3);
    if( coded ) cost += bk_bitcost(bit ? pr : 65536-pr);
    const int ev = (int)(bit<<16)-pm;
    EACH(s, 6) if( s<=P.sets ) g2[s] += bk_grad(o[s], ev, P.s1);
    const uint jj = jx+(fr>>6), a = 1+(bit<<16);
    atomic_add(lac+c*33+jj, a);
    __global uint* Z = AACC+(size_t)c*APMN;
    const uint f1 = !atomic_add(Z+e1+jj, a), f2 = !atomic_add(Z+e2+jj, a);
    JJF[(size_t)eb*nc+c] = (uchar)(jj|(f1<<6)|(f2<<7));
  }
  if( sub<ns && cost ) atom_add(COST+c, (ulong)cost);
  EACH(s, 6) lg[lid*6+s] = g2[s];
  LOC;
  const bool whole = tk.cnt==tk.total;
  const uint u = tk.total, us = bk_isqs(u);
  for( uint q = lid; q<nc*6; q += CW ) {
    const uint cc = q/6, s = q-cc*6;
    if( s>(uint)P.sets ) continue;
    int sm = 0;
    for( uint k = 0; k<ns; k++ ) sm += lg[(k*nc+cc)*6+s];
    if( whole ) W2[cc*2048+cn*8+s] = bk_wstep(lw2[cc*8+s], sm, bk_wrate(ISQ[u>>(2*us)], us, (uint)CD[cc].lr2), P.s1, P.lim);
    else if( sm ) atomic_add(G2+cc*2048+cn*8+s, sm);
  }
  for( uint q = lid; q<nc*33; q += CW ) {
    const uint a = lac[q], cc = q/33, x = q-cc*33;
    if( !a ) continue;
    if( whole ) APM[(size_t)cc*APMN+cn*33+x] = (ushort)bk_apm(lap[cc*34+x], a);
    else atomic_add(AACC+(size_t)cc*APMN+cn*33+x, a);
  }
}

// the steps of rows of several tasks (their first tasks); with set 0's, the
// partial byte's second layer and map 0
__kernel WGSIZE(CW)
void cs_upd(const CPar P, __global const Sec* SC, uint nsec, __global const uchar* CL, __global const Cand* CD, __global const Task* TK, __global const uint* ISQ,
            __global int* WT, __global int* WV, __global long* GR, __global int* W2, __global int* G2, __global ushort* APM, __global uint* AACC) {
  const uint lid = get_local_id(0);
  TASK_OF
  if( !(tk.row&FIRST) ) return;
  const uint s = sc.set, lr = tk.row&~FIRST, row = SO(s)+lr, nc = sc.nc, u = tk.total, us = bk_isqs(u);
  const int sh = SH(s);
  LMEM uint lsq[3*CMAX];                // as cs_rows'
  LMEM uchar lci[CMAX];
  if( lid<nc ) lci[lid] = CL[sc.c0+lid];
  if( lid<2*CMAX ) lsq[lid] = 0;
  LOC;
  for( uint q = lid; q<nc*NPM; q += CW ) {
    const uint i = q/NPM, k = q-i*NPM, c = lci[i];
    if( k>=(uint)CD[c].np ) continue;
    int lo, hi;
    gsplit(GR[((size_t)c*P.rows+row)*P.wst+k], &lo, &hi);
    rsq_add(lsq, c, bk_rsq(lo, sh)+bk_rsq(hi, sh));
  }
  LOC;
  row_rates(P.rows, CD, lci, nc, row, sh, ISQ, (__global ulong*)(GR+(size_t)P.nc*P.rows*P.wst), lsq);
  LOC;
  for( uint q = lid; q<nc*NPM; q += CW ) {
    const uint i = q/NPM, k = q-i*NPM, c = lci[i];
    if( k>=(uint)CD[c].np ) continue;
    const size_t x = ((size_t)c*P.rows+row)*P.wst+k;
    int lo, hi;
    gsplit(GR[x], &lo, &hi);
    GR[x] = 0;
    const uint r = lsq[2*CMAX+c];
    const int a = bk_wstep(WT[x*2], lo, r, sh, P.lim), b = bk_wstep(WT[x*2+1], hi, r, sh, P.lim);
    WT[x*2] = a; WT[x*2+1] = b; WV[x] = (int)(((uint)a>>16)|((uint)b&0xFFFF0000u));
  }
  if( s ) return;
  for( uint q = lid; q<nc*8; q += CW ) {
    const uint c = CL[sc.c0+q/8], k = q%8, x = c*2048+lr*8+k;
    if( k>(uint)P.sets ) continue;
    const int g = G2[x];
    G2[x] = 0;
    W2[x] = bk_wstep(W2[x], g, bk_wrate(ISQ[u>>(2*us)], us, (uint)CD[c].lr2), P.s1, P.lim);
  }
  for( uint q = lid; q<nc*33; q += CW ) {
    const size_t x = (size_t)CL[sc.c0+q/33]*APMN+lr*33+q%33;
    const uint a = AACC[x];
    if( a ) { APM[x] = (ushort)bk_apm(APM[x], a); AACC[x] = 0; }
  }
}

// final maps 1 and 2: the epoch's sums applied, each by the bit that added first
__kernel void cs_apl(const CPar P, __global const uchar* D8, __global const uchar* JJF, __global ushort* APM, __global uint* AACC) {
  const size_t q = get_global_id(0);
  if( q>=(size_t)P.nl*P.eb*8*P.nc ) return;
  const uint eb = (uint)(q/P.nc), c = (uint)(q-(size_t)eb*P.nc), bi = P.base+eb;
  BIT_AT(bi);
  if( !LIVE ) return;
  const uint f = JJF[q];
  if( !(f&0xC0) ) return;
  const uint y = D8[i_], c1 = t_ ? D8[i_-1] : 0, c2 = t_>1 ? D8[i_-2] : 0, cn = (y|256)>>(8-bt_), jj = f&63;
  __global ushort* A = APM+(size_t)c*APMN;
  __global uint* Z = AACC+(size_t)c*APMN;
  if( f&64 ) { const uint id = (256+(c1<<8|cn))*33+jj; A[id] = (ushort)bk_apm(A[id], Z[id]); Z[id] = 0; }
  if( f&128 ) { const uint id = (256+65536+bk_ah2(c1<<8|c2, cn))*33+jj; A[id] = (ushort)bk_apm(A[id], Z[id]); Z[id] = 0; }
}
#endif
)CLSRC";

// The host's side: one per device, its buffers kept from one run to the next.
struct BankCl {
  enum { kNpf = 10 };                   // GSTT2_CL_PROF: bk_code's NPF, a lane's phases and bytes
  struct Par {
    i64 gb;
    int mh[3], mo, mg, mv;
    uint n, cs, nl, R;
    int K, B, lr, lr2, net, mode;
    int dump, i2, rows;
    uint so[8];
    int gx;
    int ab, ab2;
    int gs, gl;
    uint ws, mz;
    int s1, s2, lim;
    uint tq, tz, l0, d0, i20;
    uint ss, sw, sm;
  };
  struct Ctx { uint seed, f[3], m[3], off, bits, pad[3]; };
  struct Lane {
    uint b1, b5, b9, b13, w0, w1, w2, wl, ls, fi;
    uint mlen[BK_MAXM], mt[BK_MAXM], mb[BK_MAXM], cand[BK_MAXM];
    uint last, rg, lo, hi, sp, se;
    qword cost;
    int g, pad[3];                               // zs[2H], int; y[E], short; h[H], char
  };
  enum { LS, CX, D8, CODE, OUT, DUMP, TAB, AK, AS, MRK, MAP, MST, MACC, WT, WS, W2, GR, G2, CNT, APM, AACC, MHT, I1, I2, SQ, ST, PQ, NQ, SGT, ISQ,
         TID, FORCE, SYM, NX, NH, NO, NV, NC, RS, RT, RY, RJ, RM, PRF,
         // the search's (SrchCosts)
         CSTR, CSCF, CD8, CTID, CROW, CPERM, CHIST, CNT2, CTK, CEPI, CEPB, CCD, CCL, CSEC, CWT, CWV, CGR, CW2, CG2, CAPM, CAACC, CO, CJJF, CCOST, NB };
  enum { MKB = 20, AW = 128 };                   // log2 of the slots' marks; bk_apl's work-groups
  struct Mem { cl_mem m = 0; size_t cap = 0; };
  OclDev& D;
  Mem b[NB];
  // what a program is built for: the lanes' work-items (0: the kernels of the
  // updates, the same for all), the mixer's inputs and weight sets, the
  // network's sizes; with the profile's clock; NVIDIA's register cap
  struct Shape {
    int w, kp, s, h, e, prof, cap, w8, lg = 1;   // lg: lanes a work-group of bk_code (w work-items each)
    int mk = 0;                                   // bk_code's contexts at most (0: MaxK(kp))
    int part = 0;                                 // 3: nr_code (w work-items a lane), 4: the search's mixers; 0: bk_code or the updates', by w
    int str = 0;                                  // bk_code writes the search's streams
    int cm = 0;                                   // the search's mixers: candidates at most
    bool operator==(const Shape& o) const { return w==o.w && kp==o.kp && s==o.s && h==o.h && e==o.e && prof==o.prof && cap==o.cap && w8==o.w8 && lg==o.lg && mk==o.mk && part==o.part && str==o.str && cm==o.cm; }
    bool Like(const Shape& o) const { return kp==o.kp && s==o.s && h==o.h && e==o.e && prof==o.prof && w8==o.w8 && mk==o.mk; }
  };
  struct Prog { Shape z; cl_kernel k[10]; bool prof; int regs; };      // bk_code, or bk_upd, bk_apl, bk_zero, bk_init, or nr_code, or the search's; bk_code's registers
  std::deque<Prog> progs;                        // (a run holds pointers to several)
  // What a segment codes to does not depend on the lanes' work-items, so the
  // widths race on full epochs of a long run (8 bytes a lane, after the first
  // 128), and the segments like it (the same kernels, as many lanes an SM)
  // get the fastest.  Fewer work-items a lane take longer over a byte, but
  // more of the lanes run at once.  Lanes that do not fit run as a second
  // wave, and one that is nearly empty takes almost as long as a full one: on
  // an RTX 3090 a full epoch at W = 64 took 220 us at 812 lanes, all at once,
  // and 357 at 1018.  So fewer registers can be worth some spills.
  static constexpr int RACE_EP = 8;              // epochs of a heat
  struct Way { int w, cap, lg; bool operator==(const Way& o) const { return w==o.w && cap==o.cap && lg==o.lg; } };
  struct Fit { Shape z; int lanes; };
  std::vector<Fit> fits;
  qword seen = 0;                                // bytes the device has coded: the first few MB do not pay for the kernels' builds
  int W = 0;                                     // the last run's width
  double run_s = 0;                              // the last run's time on the device
  const std::atomic<bool>* stop = 0;             // set: a run ends early, and gives nothing (false)
  std::atomic<qword>* done = 0;                  // where to tell how many bytes are done, now and then
  std::atomic<double>* began = 0;                // and when the run's kernels were there
  bool Stop() const { return stop && stop->load(std::memory_order_relaxed); }

  BankCl(OclDev& d) : D(d) { if( D.prof ) say("opencl: the bank's kernel source: %08x\n", SrcId()); }
  ~BankCl() { for( auto& p : progs ) for( cl_kernel k : p.k ) if( k ) p_clReleaseKernel(k); for( auto& x : b ) if( x.m ) p_clReleaseMemObject(x.m); }

  // the work-items of a lane, before a race; 0: the host codes faster than
  // this device.  *lg: the lanes of a work-group (GSTT2_CL_W=16x2: two lanes
  // of 16)
  static int Width(const OclDev& D, int* lg = 0) {
    if( lg ) *lg = 1;
    if( const char* e = getenv("GSTT2_CL_W") ) {
      if( lg && strchr(e, 'x') ) *lg = std::max(1, atoi(strchr(e, 'x')+1));
      return std::max(0, atoi(e));
    }
    return (D.type&CL_DEVICE_TYPE_GPU) ? 128 : 0;
  }
  // whether device `index` runs the bank, before it is opened: 0: it does not
  // (a CPU's: the host's own code is faster on the same processors); -1: there
  // is no such device
  static int Runs(int index) {
    const cl_device_type t = OclDev::TypeOf(index);
    OclDev d;
    d.type = t;
    return !t ? -1 : Width(d)>0;
  }
  static std::string WName(int w, int lg) { return std::to_string(w)+(lg>1 ? "x"+std::to_string(lg) : std::string()); }
  // the kernels' names in -v's table; the epochs of the first 128 bytes, of
  // fewer bytes, apart
  static std::string CodeName(int w, int lg, int regs, bool full) {
    if( !full ) return "bk_code, ramp";
    return "bk_code W="+WName(w, lg)+(regs ? (regs<0 ? "/<=" : "/")+std::to_string(abs(regs)) : std::string());
  }
  // the mixer's inputs a kernel is built for, and the most contexts of it
  static int Stride(int K) { const int n = MixInputs(K); return n<=32 ? 32 : n<=48 ? 48 : 80; }
  static int MaxK(int kp) { return kp==32 ? 14 : kp==48 ? 22 : BK_MAXC; }
  // tells the kernels' versions apart in a log: a hash of their source
  static uint SrcId() {
    std::string s, o;
    Source({64, 32, 4, 64, 32, 0, 0, 0}, s, o);
    uint h = 2166136261u;
    for( char c : s ) if( c!='\r' ) h = (h^byte(c))*16777619u;
    return h;
  }
  // the source and the build options for a shape
  static void Source(const Shape& z, std::string& src, std::string& o) {
    src = kBankClSrc; o = "-cl-std=CL1.2";
    src.replace(src.find("SHARED_CODE"), 11, kBankShared);
    const int w = z.w ? z.w : int(AW), mk = z.mk ? z.mk : MaxK(z.kp), blks = z.s*(z.kp/16);
    auto def = [&](const char* n, int v) { o += std::string(" -D")+n+"="+std::to_string(v); };
    def("PART", z.part ? z.part : z.w ? 1 : 2); def("W", w); if( z.w && z.w8 ) def("W8", 1); if( z.str ) def("STREAMS", 1); if( z.cm ) def("CMAX", z.cm);
    // two lanes a warp: 8 warps an SM hold 16 lanes, with registers to spare
    // for what a work-item would otherwise compute again each half byte
    if( z.w && z.lg>1 ) { def("LG", z.lg); o += " -DHOLD"; } def("KP", z.kp); def("SETS", z.s); def("H", z.h); def("E", z.e); def("AW", AW); def("MKB", MKB);
    def("PC", (4*mk+w-1)/w); def("PD", (blks*16+w-1)/w); def("BLKS", blks); def("MAXK", mk);
    def("PG", (4*z.s*(z.kp/2)+w-1)/w);
    def("MAXM", BK_MAXM); def("ML0", int(BK_ML[0])); def("ML1", int(BK_ML[1])); def("ML2", int(BK_ML[2])); def("MHB", BK_MHB); def("LMB", BK_LMB);
    def("MAPN", BK_MAPN); def("RUNN", BK_RUNN); def("MATN", BK_MATN);
    def("STLIM", ST_LIM); def("STFLIM", ST_FLIM); def("NETF", NET_F); def("F_N", F_N);
    static const char* fn[F_N] = {"F_B1", "F_B5", "F_W0", "F_W1", "F_W2", "F_CL", "F_I", "F_R", "F_RP", "F_LANE"};
    for( int k = 0; k<F_N; k++ ) def(fn[k], k);
  }
  // NVIDIA: the registers a work-item may have, for per lanes an SM.  An SM
  // has 65536 in four parts; a warp's 32 items take theirs in one part, so
  // its warps have to be spread over them: at W = 32, 2 lanes a part (8 an SM)
  // need no cap, 3 (12) a cap of 168, 4 (16, as many work-groups as an SM
  // runs) 128.  W = 64 and 128: 128, 8 or 4 lanes an SM (a lower cap for all
  // lanes at once lost to W = 32 on the 3090: the spills cost more).  The
  // driver may ignore the option: the cap is put in the PTX (Program).
  // GSTT2_CL_REGS: another cap, 0: none.
  static int RegCap(int w, int per, int lg = 1) {
    if( const char* e = getenv("GSTT2_CL_REGS") ) return std::max(0, atoi(e));
    if( lg>1 ) return 0;
    if( w>=64 ) return 128;
    const int wp = ((per ? per : 13)*(w/32)+3)/4;        // warps a part (not known: as many as fit at 128)
    return wp<=2 ? 0 : wp<=3 ? 168 : 128;
  }
  // the lanes an SM has to hold if all are to run at once; 0: not known, or
  // not a device with NVIDIA's options
  static int PerSM(const OclDev& D, int nl) { return D.nvopt && D.cu ? (nl+int(D.cu)-1)/int(D.cu) : 0; }
  // the widths and register caps worth a race, the likely best first.  On an
  // RTX 3090 the first won every race; what lost all of its own there (W = 64
  // from 9 lanes an SM, by 1 to 20%, and two lanes of 16 a warp) is left out
  static std::vector<Way> Ways(int per) {
    std::vector<Way> v;
    auto add = [&](int w, int cap, int lg = 1) { const Way x = {w, getenv("GSTT2_CL_REGS") ? RegCap(w, per, lg) : cap, lg}; if( std::find(v.begin(), v.end(), x)==v.end() ) v.push_back(x); };
    if( !per ) { add(128, 128); add(64, 128); add(32, RegCap(32, 0)); }
    else if( per<=4 ) { add(128, 128); add(64, 128); }
    else if( per<=8 ) { add(64, 128); add(32, RegCap(32, per)); }
    else { add(32, RegCap(32, per)); add(32, 128); }        // (above 12: one way, no race)
    return v;
  }
  static bool ProfOn() { const char* e = getenv("GSTT2_CL_PROF"); return e && atoi(e)>0; }
  // "5296 B local": bk_code's shared memory a work-group, which with the
  // registers decides how many lanes an SM runs at once
  static std::string LocalBytes(OclDev& D, cl_program pr) {
    cl_int e = CL_SUCCESS;
    cl_kernel k = p_clCreateKernel(pr, "bk_code", &e);
    if( e!=CL_SUCCESS ) return "";
    cl_ulong lm = 0;
    const bool ok = p_clGetKernelWorkGroupInfo(k, D.dev, CL_KERNEL_LOCAL_MEM_SIZE, sizeof(lm), &lm, 0)==CL_SUCCESS;
    p_clReleaseKernel(k);
    return ok ? std::to_string(lm)+" B local" : "";
  }
  // GSTT2_CL_EXT=dir (NVIDIA): bk_code's source for other compilers, as
  // dir/tag.cl: its options as #defines, the device's extensions that the
  // source tests (clang's nvcl target has no cl_khr_int64_base_atomics: its
  // bk_code then added the gradients in two halves, which the driver's
  // bk_upd read as one sum), then the source (tools/clcuda.h
  // makes it CUDA's for nvcc, tools/clnvptx.h has the builtins for clang;
  // cu.bat).  If dir/tag.ptx is there, it is the kernel, with the cap, in
  // place of the driver's build (clang's kernel that only calls a function
  // with its body: that body in it, PtxInlineStub).
  static cl_program External(OclDev& D, const Shape& z, const std::string& src, const std::string& o, const std::string& tag, bool* prof, std::string* how, int* regs) {
    const char* dir = getenv("GSTT2_CL_EXT");
    if( !dir || !*dir ) return 0;
    const std::string f = std::string(dir)+"/"+tag;
    char id[16];
    snprintf(id, sizeof(id), "%08x", SrcId());
    std::string cl = "// gstt2 "+tag+", kernel source "+id+"\n";
    cl += "#ifndef ASM\n#define ASM __asm__\n#endif\n";       // (clcuda.h: asm)
    if( OclDevStr(D.dev, CL_DEVICE_EXTENSIONS).find("cl_khr_int64_base_atomics")!=std::string::npos )
      cl += "#ifndef cl_khr_int64_base_atomics\n#define cl_khr_int64_base_atomics 1\n#endif\n";
    const std::string all = o+" -DWIDE"+(z.prof ? " -DPROF" : "");
    for( size_t a = 0, b; a<all.size(); a = b+1 ) {
      b = all.find(' ', a);
      if( b==std::string::npos ) b = all.size();
      const std::string t = all.substr(a, b-a);
      if( t.compare(0, 2, "-D")!=0 ) continue;
      const size_t q = t.find('=');
      cl += "#define "+(q==std::string::npos ? t.substr(2)+" 1" : t.substr(2, q-2)+" "+t.substr(q+1))+"\n";
    }
    cl += src;
    auto read = [](const std::string& n, std::string& s) {
      FILE* h = fopen(n.c_str(), "rb");
      if( !h ) return false;
      char b[65536];
      s.clear();
      for( size_t r; (r = fread(b, 1, sizeof(b), h))>0; ) s.append(b, r);
      fclose(h);
      return true;
    };
    std::string old;
    if( !read(f+".cl", old) || old!=cl ) if( const char* e = D.Put(f+".cl", cl) ) say("gstt2: opencl: GSTT2_CL_EXT: cannot write %s.cl: %s\n", f.c_str(), e);
    std::string s;
    if( !read(f+".ptx", s) ) return 0;
    const int in = OclDev::PtxInlineStub(s, "bk_code");    // (clang's kernel as a call)
    if( in<0 ) say("gstt2: opencl: GSTT2_CL_EXT: %s.ptx: bk_code calls __clang_ocl_kern_imp_bk_code, which gstt2 cannot move into it; loaded as it is\n", f.c_str());
    OclDev::PtxForCl(s);
    OclDev::PtxReqntid(s, "bk_code", z.w*z.lg);
    if( z.cap ) OclDev::PtxCap(s, "bk_code", z.cap);
    std::string log;
    cl_program pr = D.FromBinary(s+'\0', "-cl-nv-verbose", &log);
    if( !pr ) {
      say("gstt2: opencl: GSTT2_CL_EXT: %s.ptx does not build, the driver builds the kernel:\n%s\n", f.c_str(), log.c_str());
      return 0;
    }
    const int r = OclDev::Regs(D.Log(pr), "bk_code");
    if( prof ) *prof = z.prof;
    if( regs ) *regs = r;
    if( how ) *how = " (from "+f+".ptx"+(in>0 ? ", clang's call inlined" : "")+(z.cap ? ", .maxnreg "+std::to_string(z.cap) : std::string())+")"+(r ? " "+std::to_string(r)+" registers" : std::string());
    return pr;
  }
  // the program for a shape.  NVIDIA's options: the register cap; ASM, the
  // keyword its compiler takes for inline PTX (dp2a: products of 16 with 8
  // bits; the clock for the profile, *prof: it has it), and WIDE if it takes
  // the loads' too; the register use in the log.  GSTT2_CL_OPT: more options.
  // With a cap the program is built again from its PTX with the cap in it:
  // the driver may ignore the option, and the registers would depend on
  // whether its cache kept the log (581.57: 128 at caps of 72 to 168).  *how: the options beyond the shape that
  // the build took (with bk_code's registers), *regs: its registers, if known.
  static cl_program Program(OclDev& D, const Shape& z, bool* prof = 0, std::string* how = 0, int* regs = 0) {
    std::string src, o;
    Source(z, src, o);
    const size_t base = o.size();
    const std::string ext = OclDevStr(D.dev, CL_DEVICE_EXTENSIONS);
    const bool nv = z.w && ext.find("cl_nv_")!=std::string::npos;
    const char* kn = z.part==3 ? "nr_code" : z.part==4 ? "cs_rows" : "bk_code";
    if( D.nvopt ) {
      o += " -cl-nv-verbose";
      if( z.w && z.cap ) o += " -cl-nv-maxrregcount="+std::to_string(z.cap);
    }
    if( const char* x = getenv("GSTT2_CL_OPT") ) { o += ' '; o += x; }
    if( prof ) *prof = false;
    static const char* const as[4] = {" -DASM=asm -DWIDE", " -DASM=__asm__ -DWIDE", " -DASM=asm", " -DASM=__asm__"};
    static std::atomic<int> a0{0};               // the first of them that builds
    // its name in GSTT2_CL_CACHE
    std::string tag = z.part==4 ? "cs_mix-C"+std::to_string(z.cm) : z.part==3 ? "nr_code-W"+std::to_string(z.w)+"-N"+std::to_string(z.h)+"x"+std::to_string(z.e) :
                      z.w ? "bk_code-W"+WName(z.w, z.lg)+"-KP"+std::to_string(z.kp)+"-S"+std::to_string(z.s)+"-N"+std::to_string(z.h)+"x"+std::to_string(z.e) : "bk_upd";
    if( z.w8 ) tag += "-bytes";
    if( z.str ) tag += "-str";
    if( z.mk ) tag += "-K"+std::to_string(z.mk);
    if( z.prof ) tag += "-prof";
    if( z.cap && D.nvopt ) tag += "-cap"+std::to_string(z.cap);
    if( nv && !z.part ) if( cl_program pr = External(D, z, src, o, tag, prof, how, regs) ) return pr;
    if( nv ) for( int p = z.prof; p>=0; p-- ) for( int a = a0; a<4; a++ ) {
      const std::string ok = o+as[a]+(p ? " -DPROF" : "");
      if( cl_program pr = D.Program(src, ok, true, tag) ) {
        a0 = a;
        if( prof ) *prof = p;
        std::string h = ok.substr(base);
        if( D.cached ) h += " (from the kernel cache)";
        int r = OclDev::Regs(D.Log(pr), kn);
        if( D.nvopt && z.cap ) {
          const char* why;
          h += r ? " ("+std::to_string(r)+" registers; " : " (";
          if( cl_program x = D.Capped(pr, "bk_code", z.cap, "-cl-nv-verbose", why, tag) ) {
            pr = x; r = OclDev::Regs(D.Log(x), "bk_code");
            h += "built again from PTX with .maxnreg "+std::to_string(z.cap)+")";
          } else {
            h += std::string("no .maxnreg: ")+why;
            // the option as its specification has it, without the =
            std::string q = ok;
            q.replace(q.find("maxrregcount=")+12, 1, " ");
            if( cl_program y = D.Program(src, q, true, tag+"-sp") ) {
              const int k = OclDev::Regs(D.Log(y), "bk_code");
              h += "; the option without =: "+std::to_string(k);
              if( k && (!r || k<r) ) { pr = y; r = k; }
            }
            h += ")";
          }
        }
        if( r ) h += " "+std::to_string(r)+" registers";
        if( how ) *how = h;
        if( regs ) *regs = r;
        return pr;
      }
    }
    cl_program pr = D.Program(src, o, false, tag);
    if( how ) *how = o.substr(base)+(D.cached ? " (from the kernel cache)" : "");
    return pr;
  }
  // the kernels for a shape, built once; 0: a failure
  const Prog* Get(const Shape& z) {
    for( auto& p : progs ) if( p.z==z ) return &p;
    Prog p = {z, {}, false, 0};
    std::string how;
    cl_program pr = Program(D, z, &p.prof, &how, &p.regs);
    if( z.prof && !p.prof && ProfOn() ) say("gstt2: opencl: GSTT2_CL_PROF: this device has no clock to read (NVIDIA only)\n");
    if( z.part==4 ) {
      static const char* const kn[9] = {"cs_fill", "cs_key", "cs_scan", "cs_scat", "cs_init", "cs_rows", "cs_mid", "cs_upd", "cs_apl"};
      for( int i = 0; i<9; i++ ) p.k[i] = D.Kernel(pr, kn[i], i==2 || (i>=5 && i<=7) ? size_t(CS_CW) : 0);
      if( D.prof && pr ) say("opencl: the search's mixers:%s\n", how.empty() ? " no options beyond the shape" : how.c_str());
    } else if( z.part==3 ) {
      if( D.prof && pr ) say("opencl: the network's coding kernel for W=%d, network %d/%d%s:%s\n", z.w, z.h, z.e, z.w8 ? " by bytes" : "", how.empty() ? " no options beyond the shape" : how.c_str());
      p.k[0] = D.Kernel(pr, "nr_code", size_t(z.w));
    } else if( z.w ) {
      if( D.prof && pr ) {
        const std::string lb = LocalBytes(D, pr);
        say("opencl: the bank's kernel for W=%s, KP=%d%s, %d sets, network %d/%d%s:%s%s%s\n", WName(z.w, z.lg).c_str(), z.kp, z.mk ? (", up to "+std::to_string(z.mk)+" contexts").c_str() : "", z.s, z.h, z.e, z.w8 ? " by bytes" : "", how.empty() ? " no options beyond the shape" : how.c_str(), lb.empty() ? "" : ", ", lb.c_str());
      }
      p.k[0] = D.Kernel(pr, "bk_code", size_t(z.w*z.lg));
    } else {
      p.k[0] = D.Kernel(pr, "bk_upd", AW); p.k[1] = D.Kernel(pr, "bk_apl", AW); p.k[2] = D.Kernel(pr, "bk_zero", 0); p.k[3] = D.Kernel(pr, "bk_init", 0);
    }
    if( !D.ok ) return 0;
    progs.push_back(p);
    return &progs.back();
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
  void Zero(cl_kernel kz, int x, size_t n) { D.Run(kz, "bk_zero", (n+63)/64, 0, {b[x].m}); }

  // Codes, decodes or costs a segment as Bank::Run does (mode 0: cost, 1:
  // encode, 2: decode into d).  code: the lanes' streams end to end, len
  // their lengths (decoding).  out, dump, cost: results, as the mode has them.
  // False: nothing done, the host has to.
  // a failure's report: where the run was
  struct At { int mode, nl, kp, w, lg, cap; uint ep, t, steps; } at;
  bool Run(int mode, const BankCfg& c, byte* d, uint n, const Tree& tr, const NetInt* net, uint steps,
           const byte* code, const std::vector<uint>& len, std::vector<std::vector<byte>>* out, word* dump, double* cost) {
    const bool was = D.ok;
    memset(&at, 0, sizeof(at));
    at.mode = mode; at.nl = int(NChunks(n, c.csize));
    const bool r = Go(mode, c, d, n, tr, net, steps, code, len, out, dump, cost);
    if( was && !D.ok )
      say("gstt2: opencl: the bank failed %s, %d lanes, KP=%d, W=%s%s, by epoch %u (step %u of %u)\n",
          mode==0 ? "costing" : mode==1 ? "encoding" : "decoding", at.nl, at.kp, WName(at.w, at.lg).c_str(),
          at.cap ? (" (up to "+std::to_string(at.cap)+" registers)").c_str() : "", at.ep, at.t, at.steps);
    return r;
  }
  // whether the device's kernels can take a network's products: they multiply
  // by 32 bits; a trained network's are far smaller
  static bool Fits(const NetInt& net) {
    for( int k : {int(NT_ZH), NT_ZH+1, NT_ZH+2, int(NT_O), int(NT_G), int(NT_V)} ) if( net.M[k]!=int(net.M[k]) ) return false;
    return true;
  }
  // by bytes (dp4a), when every weight fits one; a trained network's do (the
  // size penalty keeps them small), but for one or two of the gate, whose
  // high bytes have a row of their own
  static bool ByBytes(const NetInt& net) {
    if( net.c.h%32 ) return false;
    for( int k : {int(NT_ZH), NT_ZH+1, NT_ZH+2, int(NT_O), int(NT_V)} ) for( int x : net.q[k] ) if( x<-128 || x>127 ) return false;
    return true;
  }
  // a segment's constants: the kernels' parameters, the contexts with their
  // tables' places, all tables' slots, and the network's weights as the
  // kernels load them
  struct Seg {
    Par P;
    std::vector<Ctx> cx;
    uint slots = 0;
    std::vector<i64> nx, nc;
    std::vector<int> nh, no, nv;
  };
  static void MakeSeg(Seg& g, const BankCfg& c, uint n, const NetInt* net, bool w8) {
    const int K = int(c.ctx.size()), nl = int(NChunks(n, c.csize)), S = c.R ? 5 : 4;
    const size_t nr = size_t(nl)*c.B;
    Par& P = g.P;
    memset(&P, 0, sizeof(P));
    P.n = n; P.cs = c.csize; P.nl = uint(nl); P.R = c.R;
    // the slots' sums: a slot that several records use has 5 of them or so,
    // so a place for every 4 records is twice what they need; the second
    // part has one for each
    P.ab = 10; P.ab2 = 10;
    while( P.ab<18 && (size_t(1)<<P.ab)<nr*K/2 ) P.ab++;
    while( (size_t(1)<<P.ab2)<=nr*K*2 ) P.ab2++;
    P.K = K; P.B = c.B; P.lr = c.lr; P.lr2 = c.lr2; P.gs = c.gt ? 128<<c.gt : 0; P.gl = c.gn; P.net = net!=0; P.mode = 2;
    for( int s = 0; s<=S; s++ ) { P.so[s] = uint(P.rows); P.rows += s==S ? 256 : Bank::SetRows(s); }
    g.cx.resize(K);
    uint slots = 0;
    for( int k = 0; k<K; k++ ) {
      const BCtx x = ParseCtx(c.ctx[k]);
      Ctx& y = g.cx[k];
      memset(&y, 0, sizeof(y));
      y.seed = x.seed;
      for( int j = 0; j<3; j++ ) { y.f[j] = x.f[j]; y.m[j] = x.m[j]; }
      y.off = slots; y.bits = uint(TabBits(c, k, nl));
      slots += 1u<<y.bits;
    }
    g.slots = slots;
    P.i2 = CtxUses2(c);
    // the copies of the maps' counts: 1, or as many as keep each below 65536
    // (an older archive's counts wrap, in one)
    const size_t maps = size_t(K)*(BK_MAPN+BK_RUNN)+BK_MAXM*BK_MATN;
    P.ws = 3; P.mz = uint(maps);
    const BRule br(c, uint(nl));
    if( br.wide ) while( P.ws && (nr<<P.ws)>0xFFFF ) P.ws--;
    P.s1 = br.s1; P.s2 = br.s2; P.lim = br.lim;
    if( net ) {
      const int h = net->c.h, e = net->c.e, A = net->c.A;
      const i64 half = 1ll<<(NET_F-1);
      for( int k = 0; k<3; k++ ) P.mh[k] = int(net->M[NT_ZH+k]);
      P.mo = int(net->M[NT_O]); P.mg = int(net->M[NT_G]); P.mv = int(net->M[NT_V]); P.gb = net->M[NT_GB]*net->q[NT_GB][0]+half;
      auto pair = [](int x, int y) { return int((uint(x)&0xFFFF)|(uint(y)<<16)); };
      std::vector<i64>& nx = g.nx;
      std::vector<i64>& nc = g.nc;
      nx.resize(size_t(A)*3*h); nc.resize(net->c.nn);
      for( int a = 0; a<A; a++ ) for( int k = 0; k<3; k++ ) for( int r = 0; r<h; r++ )
        nx[(size_t(a)*3+k)*h+r] = net->M[NT_ZX+k]*Dot16(&net->w16[NT_ZX+k][size_t(r)*e], &net->w16[NT_E][size_t(a)*e], e)+net->M[NT_ZB+k]*net->q[NT_ZB+k][r]+half;
      for( int k = 0; k<net->c.nn; k++ ) nc[k] = net->M[NT_VB]*net->q[NT_VB][k]+half;
      // the matrices by eight columns, then rows, then four pairs: a warp's
      // loads are side by side
      std::vector<int>& nh = g.nh;
      std::vector<int>& no = g.no;
      std::vector<int>& nv = g.nv;
      auto eight = [&](std::vector<int>& o, const int* q) { for( int j = 0; j<8; j += 2 ) o.push_back(pair(q[j], q[j+1])); };
      auto four = [](const int* q) { return int((uint(q[0])&255)|((uint(q[1])&255)<<8)|((uint(q[2])&255)<<16)|(uint(q[3])<<24)); };
      auto sixteen = [&](std::vector<int>& o, const int* q) { for( int j = 0; j<16; j += 4 ) o.push_back(four(q+j)); };
      if( w8 ) {                                        // by 16 columns of bytes
        for( int k = 0; k<3; k++ ) for( int j = 0; j<h; j += 16 ) for( int r = 0; r<h; r++ ) sixteen(nh, &net->q[NT_ZH+k][size_t(r)*h+j]);
        std::vector<int> gl(h), gh(h);
        for( int j = 0; j<h; j++ ) { const int x = net->q[NT_G][j]; gl[j] = ((x+128)&255)-128; gh[j] = (x-gl[j])/256; P.gx |= gh[j]!=0; }
        for( int j = 0; j<h; j += 16 ) for( int r = 0; r<=e; r++ ) sixteen(no, r<e ? &net->q[NT_O][size_t(r)*h+j] : &gl[j]);
        for( int j = 0; j<h; j += 16 ) sixteen(no, &gh[j]);
        for( size_t j = 0; j<net->q[NT_V].size(); j += 4 ) nv.push_back(four(&net->q[NT_V][j]));
      } else {
        for( int k = 0; k<3; k++ ) for( int j = 0; j<h; j += 8 ) for( int r = 0; r<h; r++ ) eight(nh, &net->q[NT_ZH+k][size_t(r)*h+j]);
        for( int j = 0; j<h; j += 8 ) for( int r = 0; r<=e; r++ ) eight(no, r<e ? &net->q[NT_O][size_t(r)*h+j] : &net->q[NT_G][j]);
        // (the output products' weights by bytes: a's low byte, b's, a's high byte, b's)
        auto bytes = [](int x, int y) { return int((uint(x)&255)|((uint(y)&255)<<8)|(((uint(x)>>8)&255)<<16)|(((uint(y)>>8)&255)<<24)); };
        for( size_t j = 0; j<net->q[NT_V].size(); j += 2 ) nv.push_back(bytes(net->q[NT_V][j], net->q[NT_V][j+1]));
      }
    }
  }
  bool Go(int mode, const BankCfg& c, byte* d, uint n, const Tree& tr, const NetInt* net, uint steps,
          const byte* code, const std::vector<uint>& len, std::vector<std::vector<byte>>* out, word* dump, double* cost) {
    int lg0 = 1, w = Width(D, &lg0);
    const int K = int(c.ctx.size()), nl = int(NChunks(n, c.csize)), S = c.R ? 5 : 4;
    if( !D.ok || !w || nl<(getenv("GSTT2_CL_W") ? 1 : 32) || size_t(w*lg0)>D.maxwg || D.maxwg<AW ) return false;
    // the lanes' buffers have room for a second lane of a pair (LG = 2: past the last, nothing that counts)
    const int nlp = (nl+1)&~1;
    const qword tbytes = TableBytes(c, nl);
    // the largest buffers: the tables, the records, the indirect contexts
    const size_t nr = size_t(nl)*c.B;
    if( std::max<qword>(tbytes, size_t(n)*8*sizeof(word))>D.maxbuf || tbytes+(qword(1)<<28)+qword(nl)*131072+qword(n)*18>D.gmem/8*7 ) return false;
    if( net && !Fits(*net) ) return false;
    const int H = net ? net->c.h : 64, E = net ? net->c.e : 32, KP = Stride(K);
    steps = std::min(steps, std::min(c.csize, n));
    const int per = PerSM(D, nl);
    int w8 = net && ByBytes(*net);
    if( getenv("GSTT2_CL_W8") ) w8 = w8 && atoi(getenv("GSTT2_CL_W8"))>0;
    const bool forced = getenv("GSTT2_CL_W")!=0;
    const std::vector<Way> ways = forced ? std::vector<Way>(1, Way{w, RegCap(w, per, lg0), lg0}) : Ways(per);
    w = ways[0].w;
    Shape sz = {w, KP, S, H, E, ProfOn(), ways[0].cap, w8, ways[0].lg};
    sz.str = sreq!=0;
    // up to 8 contexts: their 32 parts take one pass of 32 work-items (PC = 1)
    if( K<=8 ) sz.mk = 8;
    at.kp = KP; at.steps = steps;
    // a race if the lanes run to their end and a third of the full epochs
    // hold it (not in the search's samples: a sample's race would have its own
    // kernels built for a few ms of work)
    bool race = ways.size()>1 && steps>=std::min(c.csize, n) && steps>16u*c.B && (steps-16*c.B)/uint(c.B)>=3u*2*uint(ways.size())*RACE_EP;
    if( !forced ) for( auto& f : fits ) if( f.z.Like(sz) && (per ? PerSM(D, f.lanes)==per : abs(nl-f.lanes)*4<=f.lanes) ) {
      sz.w = w = f.z.w; sz.cap = f.z.cap; sz.lg = f.z.lg; race = false;
      break;
    }
    seen += qword(steps)*nl;
    race = race && seen>=(qword(8)<<20);
    // the kernels: of the updates, and of the coder at the widths in the race
    const Prog* pu = Get({0, KP, S, H, E, 0, 0, 0});
    std::vector<const Prog*> pc;
    if( race ) for( const Way& y : ways ) {
      sz.w = y.w; sz.cap = y.cap; sz.lg = y.lg;
      const Prog* p = Get(sz);
      if( !p ) return false;
      // a cap that changes nothing: the same kernel again
      bool same = false;
      for( const Prog* x : pc ) same |= x->z.w==p->z.w && x->z.lg==p->z.lg && x->regs && x->regs==p->regs;
      if( !same ) pc.push_back(p);
    } else pc.push_back(Get(sz));
    if( !pc[0] ) return false;
    const int nw = int(pc.size());               // one without a race
    race = race && nw>1;
    if( !pu ) return false;
    if( began ) began->store(wall());
    const bool prof = pc[0]->prof;
    const cl_kernel ku = pu->k[0], ka = pu->k[1], kz = pu->k[2], ki = pu->k[3];

    Seg g;
    MakeSeg(g, c, n, net, sz.w8);
    Par& P = g.P;
    if( sreq ) {                                 // the search's streams: a column a pool context
      for( int k = 0; k<K; k++ ) g.cx[k].pad[0] = c.ctx[k];
      P.ss = sreq->T; P.sw = CS_SW; P.sm = BK_POOL;
    }
    const std::vector<Ctx>& cx = g.cx;
    const uint slots = g.slots;
    const size_t maps = P.mz, macc = maps*(8>>P.ws);
    P.mode = mode; P.dump = dump!=0;
    // the constant tables
    const BTabs& T = Tb();
    Table(SQ, T.sq, 2*ST_FLIM+2); Table(ST, T.st, 4096); Table(NQ, T.nq, 1024); Table(ISQ, T.isq, 1024);
    if( !b[PQ].m ) Put(PQ, std::vector<byte>(T.pq, T.pq+4096));
    if( !b[SGT].m ) { std::vector<short> v; for( int x : kSigT ) v.push_back(short(x)); for( int x : kTanhT ) v.push_back(short(x)); Put(SGT, v); }
    Put(CX, cx);
    Put(TID, std::vector<short>(tr.id, tr.id+256)); Put(FORCE, std::vector<signed char>(tr.force, tr.force+256)); Put(SYM, std::vector<byte>(tr.sym, tr.sym+256));
    // the network
    NetLane z0;
    memset(&z0, 0, sizeof(z0));
    // (the network's buffers hold the largest that the kernel's loads can form,
    // with no network too: see ld4)
    for( int x : {NX, NC, NH, NO, NV} ) Need(x, size_t(4)*2*H*H);
    if( net ) { Put(NX, g.nx); Put(NC, g.nc); Put(NH, g.nh); Put(NO, g.no); Put(NV, g.nv); net->Start(z0); }
    // the lanes
    const size_t hs = sizeof(Lane)+size_t(H)*2*sizeof(int), lb = hs+size_t(E)*sizeof(short)+H;
    std::vector<byte> ls(lb*nlp, 0);
    if( nlp>nl ) ((Lane*)&ls[lb*nl])->rg = ~0u;
    qword co = 0;
    for( int k = 0; k<nl; k++ ) {
      Lane& l = *(Lane*)&ls[lb*k];
      const uint ln = std::min(c.csize, n-uint(k)*c.csize);
      l.rg = ~0u;
      l.g = z0.g;
      if( net ) memcpy(&ls[lb*k+hs], z0.y, E*2);            // the state is 0
      l.sp = uint(co);
      if( mode==2 ) {
        for( uint j = 0; j<4; j++ ) l.lo = (l.lo<<8)|(j<len[k] ? code[co+j] : 255);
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
    Need(DUMP, dump ? size_t(n)*8*sizeof(word) : 64);
    // the models
    const size_t sums = (size_t(1)<<P.ab)+(size_t(1)<<P.ab2);
    const size_t apms = size_t(256+65536+65536)*33, wts = size_t(P.rows-256)*KP;
    Need(TAB, size_t(slots)*64); Need(AK, (sums+8)*8); Need(AS, sums*32);
    Need(MAP, maps*4); Need(MST, (maps+size_t(K)*BK_RUNN)*2); Need(MACC, macc*4);
    Need(WT, wts*4); Need(WS, wts*2); Need(GR, wts*4+size_t(P.rows-256)*8); Need(W2, 256*8*4); Need(G2, 256*8*4); Need(CNT, size_t(P.rows)*8);
    Need(APM, apms*2); Need(AACC, apms*4);
    Need(MHT, (size_t(8)<<BK_MHB)+(size_t(nlp)<<(BK_LMB+2))); Need(I1, size_t(nlp)*512); Need(I2, P.i2 ? size_t(nlp)*131072 : 64);
    // the epoch's records, and the marks of its slots
    Need(RS, nr*K*8); Need(RT, nr*K*4); Need(RY, nr*4); Need(RJ, nr*8); Need(RM, nr*BK_MAXM*4); Need(PRF, prof ? size_t(nlp)*(kNpf+32)*8 : 64); Need(MRK, (size_t(1)<<MKB)/4);
    if( !D.ok ) return false;
    D.Finish();
    const double t0 = wall();
    Zero(kz, TAB, size_t(slots)*64); Zero(kz, AK, (sums+8)*8); Zero(kz, AS, sums*32); Zero(kz, MRK, (size_t(1)<<MKB)/4); Zero(kz, MACC, macc*4);
    Zero(kz, GR, wts*4+size_t(P.rows-256)*8); Zero(kz, G2, 256*8*4); Zero(kz, CNT, size_t(P.rows)*8); Zero(kz, AACC, apms*4);
    if( prof ) Zero(kz, PRF, (size_t(nl)*(kNpf+32)*8+63)/64*64);
    Zero(kz, MHT, (size_t(8)<<BK_MHB)+(size_t(nlp)<<(BK_LMB+2))); Zero(kz, I1, size_t(nlp)*512); if( P.i2 ) Zero(kz, I2, size_t(nlp)*131072);
    const OclDev::Arg par(&P, sizeof(P));
    D.Run(ki, "bk_init", maps+wts/2+256*8+apms, 0, {par, b[MAP].m, b[MST].m, b[WT].m, b[WS].m, b[W2].m, b[APM].m, b[SQ].m, b[ST].m});
    for( const Prog* p : pc ) D.Args(p->k[0], "bk_code", 0, {par, b[LS].m, b[CX].m, b[D8].m, b[CODE].m, b[OUT].m, b[DUMP].m, b[TAB].m, b[MRK].m, b[MST].m, b[MACC].m, b[WS].m, b[W2].m, b[GR].m, b[G2].m, b[CNT].m, b[APM].m,
                               b[MHT].m, b[I1].m, b[I2].m, b[SQ].m, b[ST].m, b[PQ].m, b[NQ].m, b[SGT].m, b[TID].m, b[FORCE].m, b[SYM].m, b[NX].m, b[NH].m, b[NO].m, b[NV].m, b[NC].m,
                               b[RS].m, b[RT].m, b[RY].m, b[RJ].m, b[RM].m, b[PRF].m});
    if( sreq ) for( const Prog* p : pc ) D.Args(p->k[0], "bk_code", 42, {sreq->str, sreq->scf});
    D.Args(ku, "bk_upd", 0, {par, b[TAB].m, b[AK].m, b[AS].m, b[MRK].m, b[MAP].m, b[MST].m, b[MACC].m, b[WT].m, b[WS].m, b[W2].m, b[GR].m, b[G2].m, b[CNT].m, b[AACC].m, b[MHT].m, b[ST].m, b[ISQ].m,
                             b[RS].m, b[RT].m, b[RY].m, b[RJ].m, b[RM].m});
    D.Args(ka, "bk_apl", 0, {par, b[TAB].m, b[AK].m, b[AS].m, b[MRK].m, b[APM].m, b[AACC].m, b[RT].m, b[RY].m, b[RJ].m});
    const bool split = getenv("GSTT2_CL_SPLIT") && atoi(getenv("GSTT2_CL_SPLIT"))>0;
    // the progress line: the device's bytes as it codes them (every 16th
    // epoch's event), the run's when it is done; none if it fails
    struct End { const int slot; qword u = 0; ~End() { g_prog.DevEnd(slot, u); } } end{D.slot};
    bool cut = false;
    std::vector<double> lap(nw);
    double th = 0;
    int cur = 0;                                 // the kernel in use, of pc
    uint r0 = ~0u;                               // the race's first epoch
    // GSTT2_CL_PROF: the launches' times by eighths of the lanes' bytes (tags
    // 0-7 bk_code, 8-15 bk_upd, 16-23 bk_apl), but for the race's
    if( prof ) { D.Times(); std::fill(D.tsum, D.tsum+24, 0.0); std::fill(D.tcnt, D.tcnt+24, 0L); }
    Pace pace;
    g_went.Start();
    for( uint t = 0, ep = 0, eb; t<steps && D.ok; t += eb, ep++ ) {
      if( Stop() ) { cut = true; g_went.Did(double(t)/steps); break; }
      eb = bk_epoch(t, uint(c.B));
      if( race && r0==~0u && eb==uint(c.B) ) r0 = ep;
      if( race && ep>=r0 && (ep-r0)%RACE_EP==0 ) {         // two heats a width, in turn; the better one counts
        const int i = int(ep-r0)/RACE_EP;
        if( !D.Finish() ) break;                 // (at: still the heat that failed)
        const double x = wall();
        if( i ) { double& l = lap[(i-1)%nw]; l = i<=nw ? x-th : std::min(l, x-th); }
        cur = i%nw;
        if( i==2*nw ) {
          cur = int(std::min_element(lap.begin(), lap.end())-lap.begin());
          race = false;
          sz.w = pc[cur]->z.w; sz.cap = pc[cur]->z.cap; sz.lg = pc[cur]->z.lg;
          fits.push_back({sz, nl});
          if( D.prof ) {
            std::string o;
            char z[96];
            for( int k = 0; k<nw; k++ ) {
              snprintf(z, sizeof(z), "%s%.0f us at W=%s", k ? ", " : "", lap[k]*1e6/RACE_EP, WName(pc[k]->z.w, pc[k]->z.lg).c_str()); o += z;
              if( pc[k]->regs ) { snprintf(z, sizeof(z), " (%d registers)", pc[k]->regs); o += z; }
              else if( D.nvopt && pc[k]->z.cap ) { snprintf(z, sizeof(z), " (up to %d registers)", pc[k]->z.cap); o += z; }
            }
            say("opencl: %d lanes%s, KP=%d, network %d/%d: a full epoch with its updates takes %s\n", nl, per ? (" ("+std::to_string(per)+" an SM)").c_str() : "", KP, net ? H : 0, net ? E : 0, o.c_str());
          }
          if( prof ) Zero(kz, PRF, (size_t(nl)*(kNpf+32)*8+63)/64*64);    // the winner's clocks only
        }
        w = pc[cur]->z.w;
        th = wall();
      }
      const size_t ne = size_t(nl)*eb;
      const cl_kernel kc = pc[cur]->k[0];
      const int lg = pc[cur]->z.lg;
      at.ep = ep; at.t = t; at.w = w; at.lg = lg; at.cap = pc[cur]->z.cap;
      D.Args(kc, "bk_code", 39, {t, eb, ep});
      const bool full = eb==uint(c.B);
      const int e8 = prof && full && !race ? int(std::min(7u, t*8/c.csize)) : -1;
      D.Launch(kc, CodeName(w, lg, pc[cur]->regs ? pc[cur]->regs : D.nvopt ? -pc[cur]->z.cap : 0, full).c_str(), 1, size_t((nl+lg-1)/lg)*w*lg, 1, size_t(w*lg), 1, 0, e8);
      // the updates' parts, one launch each with GSTT2_CL_SPLIT=1 (for -v's
      // table: the same work, a few more launches)
      const qword mark = ep%16==15 ? StepBytes(n, c.csize, t+eb) : 0;
      const size_t up[7] = {ne*2*K, maps, size_t(P.rows-256), 256*8, ne*8, ne*BK_MAXM, size_t(P.rows)}, ap[4] = {(size_t(1)<<P.ab)+(size_t(1)<<(P.ab2-3)), 256*33, ne*8, (size_t(1)<<MKB)/256};
      static const char* const un[7] = {"bk_upd: slots", "bk_upd: maps", "bk_upd: weights", "bk_upd: 2nd layer", "bk_upd: final maps", "bk_upd: matches", "bk_upd: counts"};
      static const char* const an[4] = {"bk_apl: slots", "bk_apl: map 0", "bk_apl: maps 1-2", "bk_apl: marks"};
      D.Args(ku, "bk_upd", 23, {t, eb, ep});
      D.Args(ka, "bk_apl", 10, {t, eb, ep});
      if( split && full ) {
        for( size_t i = 0, q = 0; i<7; q += up[i++] ) { D.Args(ku, "bk_upd", 26, {uint(q), uint(q+up[i])}); D.Launch(ku, un[i], 1, up[i], 1, AW, 1); }
        for( size_t i = 0, q = 0; i<4; q += ap[i++] ) { D.Args(ka, "bk_apl", 13, {uint(q), uint(q+ap[i])}); D.Launch(ka, an[i], 1, ap[i], 1, AW, 1, i==3 ? mark : 0); }
      } else {
        size_t nu = 0, na = 0;
        for( size_t x : up ) nu += x;
        for( size_t x : ap ) na += x;
        D.Args(ku, "bk_upd", 26, {0u, ~0u});
        D.Launch(ku, full ? "bk_upd" : "bk_upd, ramp", 1, nu, 1, AW, 1, 0, e8>=0 ? 8+e8 : -1);
        D.Args(ka, "bk_apl", 13, {0u, ~0u});
        D.Launch(ka, full ? "bk_apl" : "bk_apl, ramp", 1, na, 1, AW, 1, mark, e8>=0 ? 16+e8 : -1);
      }
      // keep the device fed, and the queue short
      if( ep%32==31 ) D.Flush();
      // (what may be stopped does not queue seconds of work on a slow device)
      if( ep%2048==2047 || (stop && !D.nvopt && pace.Due(ep)) ) {
        D.Finish();
        pace.Did(ep);
        if( done ) done->store(StepBytes(n, c.csize, t+eb), std::memory_order_relaxed);
      }
    }
    if( cut ) { D.Finish(); return false; }
    if( prof && D.Finish() ) Profile(nl);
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
          e.Resume(&(*out)[k], &o[p], l.sp-p, (qword(l.hi)<<32)|l.lo, l.rg);
          e.Finish();
          p = l.se;
        }
      }
      if( dump ) D.Read(b[DUMP].m, dump, size_t(n)*8*sizeof(word));
    }
    W = w;
    run_s = wall()-t0;
    if( D.ok ) end.u = StepBytes(n, c.csize, steps);
    return D.ok;
  }
  // The coding pass with a network, from the bank's record (nr_code): the
  // lanes' streams, as CodeRecord makes them.  False: not done, the host has
  // to.  The network's arrays are in the buffers of a run's (MakeSeg's
  // layout); the record goes in DUMP's, the lanes' coders in LS's
  bool CodeNet(const BankCfg& c, const byte* d, uint n, const Tree& tr, const NetInt& net, const word* rec, std::vector<std::vector<byte>>& out) {
    enum { NW = 64 };                            // work-items a lane
    const int nl = int(NChunks(n, c.csize)), H = net.c.h, E = net.c.e;
    if( !D.ok || !Fits(net) || D.maxwg<NW || size_t(n)*8*sizeof(word)>D.maxbuf || qword(n)*24+(qword(1)<<24)>D.gmem/8*7 ) return false;
    int w8 = ByBytes(net);
    if( getenv("GSTT2_CL_W8") ) w8 = w8 && atoi(getenv("GSTT2_CL_W8"))>0;
    Shape z = {NW, 32, 4, H, E, 0, 0, w8};
    z.part = 3;
    const Prog* pg = Get(z);
    if( !pg ) return false;
    Seg g;
    MakeSeg(g, c, n, &net, w8);
    struct NPar { i64 gb; int mh[3], mo, mg, mv; uint n, cs, nl; int g0, gx; } P;
    memset(&P, 0, sizeof(P));
    P.gb = g.P.gb; P.mo = g.P.mo; P.mg = g.P.mg; P.mv = g.P.mv; P.gx = g.P.gx;
    for( int k = 0; k<3; k++ ) P.mh[k] = g.P.mh[k];
    P.n = n; P.cs = c.csize; P.nl = uint(nl);
    NetLane z0;
    memset(&z0, 0, sizeof(z0));
    net.Start(z0);
    P.g0 = z0.g;
    for( int k = 0; k<E; k++ ) if( z0.y[k] ) return false;      // (the zero state's output is 0)
    const BTabs& T = Tb();
    Table(SQ, T.sq, 2*ST_FLIM+2); Table(ST, T.st, 4096);
    if( !b[SGT].m ) { std::vector<short> v; for( int x : kSigT ) v.push_back(short(x)); for( int x : kTanhT ) v.push_back(short(x)); Put(SGT, v); }
    Put(TID, std::vector<short>(tr.id, tr.id+256)); Put(SYM, std::vector<byte>(tr.sym, tr.sym+256));
    for( int x : {NX, NC, NH, NO, NV} ) Need(x, size_t(4)*2*H*H);
    Put(NX, g.nx); Put(NC, g.nc); Put(NH, g.nh); Put(NO, g.no); Put(NV, g.nv);
    // the lanes' buffers: as Go's, room for a lane's bytes and an eighth more
    std::vector<uint> ls(size_t(nl)*5, 0);
    qword co = 0;
    for( int k = 0; k<nl; k++ ) {
      const uint ln = std::min(c.csize, n-uint(k)*c.csize);
      ls[k*5] = uint(co);
      co += ln+ln/8+64;
      ls[k*5+1] = uint(co);
      if( co>0xFFFFFFF0u ) return false;
    }
    Put(LS, ls);
    Need(D8, size_t(n)+64); D.Write(b[D8].m, d, n);
    Need(DUMP, size_t(n)*8*sizeof(word)+64); D.Write(b[DUMP].m, rec, size_t(n)*8*sizeof(word));
    Need(OUT, size_t(co)+64);
    if( !D.ok ) return false;
    const double t0 = wall();
    const OclDev::Arg par(&P, sizeof(P));
    D.Run(pg->k[0], "nr_code", size_t(nl)*NW, NW, {par, b[D8].m, b[DUMP].m, b[OUT].m, b[LS].m, b[SQ].m, b[ST].m, b[SGT].m, b[TID].m, b[SYM].m,
                                                  b[NX].m, b[NH].m, b[NO].m, b[NV].m, b[NC].m}, n);
    if( !D.Read(b[LS].m, ls.data(), ls.size()*sizeof(uint)) ) return false;
    std::vector<byte> o(size_t(co)+1);
    if( !D.Read(b[OUT].m, o.data(), size_t(co)) ) return false;
    out.assign(nl, std::vector<byte>());
    for( int k = 0; k<nl; k++ ) {
      const uint* l = &ls[k*5];
      if( l[0]>l[1] ) return false;              // past the room it had
      Encoder e;
      e.Resume(&out[k], &o[k ? ls[(k-1)*5+1] : 0], l[0]-(k ? ls[(k-1)*5+1] : 0), (qword(l[3])<<32)|l[2], l[4]);
      e.Finish();
    }
    run_s = wall()-t0;
    return D.ok;
  }
  // GSTT2_CL_PROF: where bk_code's time goes
  void Profile(int nl) {
    std::vector<qword> v(size_t(nl)*(kNpf+32));
    if( !D.Read(b[PRF].m, v.data(), v.size()*8) ) return;
    qword s[kNpf] = {}, tot = 0;
    for( size_t i = 0; i<size_t(nl)*kNpf; i++ ) s[i%kNpf] += v[i];
    for( int k = 0; k<kNpf-1; k++ ) tot += s[k];
    if( !s[kNpf-1] || !tot ) return;
    static const char* nm[kNpf-1] = {"byte start", "slots", "inputs", "first layer", "second layer", "network", "bits", "counts and gradients", "other updates"};
    std::string o;
    char z[96];
    for( int k = 0; k<kNpf-1; k++ ) { snprintf(z, sizeof(z), "%s%s %.0f (%.0f%%)", k ? ", " : "", nm[k], double(s[k])/s[kNpf-1], 100.0*s[k]/tot); o += z; }
    say("gstt2: bk_code, clocks a byte of a lane (%llu bytes, work-item 0's clock): %s; in all %.0f\n", (unsigned long long)s[kNpf-1], o.c_str(), double(tot)/s[kNpf-1]);
    // the launches by eighths of the lanes' bytes, and the last full epoch
    // of each eighth: how long its lanes took, how many ran at once on an SM
    std::string tl[3], la, al;
    for( int k = 0; k<3; k++ ) for( int e = 0; e<8; e++ ) { snprintf(z, sizeof(z), " %.0f", D.tcnt[k*8+e] ? D.tsum[k*8+e]*1000/D.tcnt[k*8+e] : 0.0); tl[k] += z; }
    say("gstt2: by eighths of the lanes' bytes, us a full epoch: bk_code%s; bk_upd%s; bk_apl%s\n", tl[0].c_str(), tl[1].c_str(), tl[2].c_str());
    double clk = 0, ns = 0;
    int most = 0, sms = 0;
    for( int e8 = 0; e8<8; e8++ ) {
      struct Ev { uint sm, t; int d; };
      std::vector<Ev> ev;
      const qword* r = &v[size_t(nl)*(kNpf+e8*4)];
      uint z0 = 0;
      bool first = true;
      for( int k = 0; k<nl; k++ ) if( r[k*4+3] ) { if( first || int(uint(r[k*4])-z0)<0 ) z0 = uint(r[k*4]); first = false; }
      double sum = 0, mx = 0, last = 0;
      int n = 0;
      for( int k = 0; k<nl; k++, r += 4 ) if( r[3] ) {
        const uint a = uint(r[0])-z0, e = uint(r[1])-z0;
        ev.push_back({uint(r[3]), a, 1}); ev.push_back({uint(r[3]), e, -1});
        sum += e-a; clk += double(r[2]); ns += e-a; mx = std::max(mx, double(e-a)); last = std::max(last, double(e)); n++;
      }
      if( !n ) { la += " -"; al += " -"; continue; }
      std::sort(ev.begin(), ev.end(), [](const Ev& x, const Ev& y) { return x.sm!=y.sm ? x.sm<y.sm : x.t!=y.t ? x.t<y.t : x.d<y.d; });
      int m = 0, at = 0;
      for( size_t i = 0; i<ev.size(); i++ ) {
        if( !i || ev[i].sm!=ev[i-1].sm ) m++, at = 0;
        at += ev[i].d; most = std::max(most, at);
      }
      sms = std::max(sms, m);
      snprintf(z, sizeof(z), " %.0f/%.0f", sum/n/1e3, mx/1e3); la += z;
      snprintf(z, sizeof(z), " %.0f", last/1e3); al += z;
    }
    if( ns>0 ) say("gstt2: bk_code, the last full epoch of each eighth: a lane took%s us (average/most), all of them%s; %.0f MHz, up to %d lanes at once on one of %d SMs\n",
                   la.c_str(), al.c_str(), clk/ns*1e3, most, sms);
  }
  // gstt2 l -v: the bank's kernels as a segment of up to 22 contexts with
  // the default network gets them, and what each gets of the device
  static void ListKernels(OclDev* D, FILE* f) {
    // up to 14 contexts, without records: at the caps for up to 14 lanes an
    // SM; up to 22, with them; then the updates' kernels
    std::vector<Shape> zs;
    auto add = [&](int w, int kp, int s, int cap, int lg = 1) { const Shape z = {w, kp, s, 64, 32, 0, cap, 1, lg}; if( std::find(zs.begin(), zs.end(), z)==zs.end() ) zs.push_back(z); };
    int lg = 1;
    if( getenv("GSTT2_CL_W") && Width(*D, &lg) ) for( int kp : {32, 48} ) add(Width(*D), kp, kp==32 ? 4 : 5, RegCap(Width(*D), 0, lg), lg);
    else if( !D->nvopt ) for( int w : {128, 64, 32} ) add(w, 48, 5, 0);
    else {
      add(128, 32, 4, RegCap(128, 1)); add(64, 32, 4, RegCap(64, 1));
      for( int per : {8, 12, 13} ) add(32, 32, 4, RegCap(32, per));
      add(16, 32, 4, 0, 2);
      add(128, 48, 5, RegCap(128, 1)); add(64, 48, 5, RegCap(64, 1)); add(32, 48, 5, RegCap(32, 12)); add(16, 48, 5, 0, 2);
    }
    zs.push_back({0, 48, 5, 64, 32, 0, 0, 0});
    fprintf(f, "        bank%s: kernel source %08x\n", Width(*D) ? "" : " (the host runs it on this device)", SrcId());
    for( const Shape& z : zs ) {
      const int w = z.w;
      std::string how;
      cl_program pr = Program(*D, z, 0, &how);
      if( !pr ) { fprintf(f, "          the kernels do not build here\n"); return; }
      if( w ) fprintf(f, "          %d work-items a lane%s, KP=%d, %d sets, options:%s\n", w, z.lg>1 ? (", "+std::to_string(z.lg)+" lanes a work-group").c_str() : "", z.kp, z.s, how.empty() ? " none beyond the shape" : how.c_str());
      for( const char* nm : {"bk_code", "bk_upd", "bk_apl", "bk_init", "bk_zero"} ) if( (nm==std::string("bk_code"))==(w!=0) ) {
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
  }
  // ---- the search's mixers (PART 4): DevCost's costs of many candidates at once ----
  enum { CS_CW = 256, CS_CMAX = 64, CS_NPM = 34, CS_SW = BK_POOL+2, CS_CH = 512, CS_NG = 24 };
  static const uint CS_APMN = (256+65536+65536)*33;
  struct CPar {
    uint nl, cs, n, T, sw, nh, ne;
    int sets, R, gs, gl, s1, s2, lim;
    uint nc, rows, wst;
    uint e, t0, eb, base, tm, nb;
    uint g, set, k[5];
    uint so[8];
  };
  struct CCand { int K, np, lr, lr2; word col[CS_NPM]; };
  struct CSec { uint g, set, c0, nc, w0, pad[3]; };
  // a run's bk_code writes the search's streams (bk_code's STREAMS) to these
  struct StrReq { cl_mem str, scf; uint T; };
  const StrReq* sreq = 0;
  // the search under way: its segment and sample, the contexts with streams,
  // the groupings of the bits by row (set 0, 1, 3, 4, then set 2's by key)
  struct Grp { int set; byte key[5]; qword used; std::vector<uint> nt; };
  struct Srch {
    qword id = 0;                                // ChooseBank's number; 0: none
    BankCfg base;
    uint n = 0, nl = 0, T = 0, ne = 0, tm = 0, steps = 0;
    size_t nb = 0;
    std::vector<uint> t0, eb;                    // the epochs
    qword have = 0;                              // the pool's contexts that have streams
    std::vector<Grp> grp;
    qword stamp = 0;                             // the batch under way (a grouping's last: used)
  } sr;
  int i64at = -1;                                // the device has 64-bit atomics
  static int SrchNG() { static const int g = getenv("GSTT2_CL_NG") ? std::max(6, std::min(int(CS_NG), atoi(getenv("GSTT2_CL_NG")))) : int(CS_NG); return g; }
  // the search's kernels, built for up to cm candidates (8, 16, 32, 64: the
  // local memory and the registers of cs_rows and cs_mid as a batch needs)
  const Prog* SrchProg(int nc = 8) {
    Shape z = {CS_CW, 32, 4, 64, 32, 0, 0, 0, 1, 0, 4};
    for( z.cm = 8; z.cm<nc && z.cm<int(CS_CMAX); z.cm *= 2 ) {}
    return Get(z);
  }
  CPar SrchPar() const {
    CPar P;
    memset(&P, 0, sizeof(P));
    const BankCfg& c = sr.base;
    const int S = c.R ? 5 : 4;
    P.nl = sr.nl; P.cs = c.csize; P.n = sr.n; P.T = sr.T; P.sw = CS_SW; P.nh = sr.T*sr.nl*2; P.ne = sr.ne;
    P.sets = S; P.R = int(c.R); P.gs = c.gt ? 128<<c.gt : 0; P.gl = c.gn;
    const BRule br(c, sr.nl);
    P.s1 = br.s1; P.s2 = br.s2; P.lim = br.lim;
    P.rows = Bank::Off(S); P.tm = sr.tm; P.nb = uint(sr.nb);
    for( int s = 0; s<=S; s++ ) P.so[s] = Bank::Off(s);
    return P;
  }
  // the search's buffers given back (the bank pass and the trainer need the room)
  void SrchEnd() {
    for( int x = CSTR; x<NB; x++ ) if( b[x].m ) { p_clReleaseMemObject(b[x].m); b[x].m = 0; b[x].cap = 0; }
    sr = Srch();
  }
  bool SrchBegin(qword id, const BankCfg& c, const byte* d, uint n, const Tree& tr, uint steps) {
    SrchEnd();
    if( i64at<0 ) i64at = OclDevStr(D.dev, CL_DEVICE_EXTENSIONS).find("cl_khr_int64_base_atomics")!=std::string::npos;
    const uint nl = uint(NChunks(n, c.csize));
    if( !i64at || !BankCl::Width(D) || nl<(getenv("GSTT2_CL_W") ? 1u : 32u) || D.maxwg<size_t(CS_CW) ) return false;
    sr.base = c; sr.n = n; sr.nl = nl;
    sr.steps = steps = std::min(steps, std::min(c.csize, n));
    uint t = 0;
    for( uint e; t<steps; t += e ) { e = bk_epoch(t, uint(c.B)); sr.t0.push_back(t); sr.eb.push_back(e); }
    sr.T = std::min(t, c.csize); sr.ne = uint(sr.t0.size()); sr.nb = size_t(sr.T)*nl*8;
    sr.tm = 2048+(nl*uint(c.B)*8+CS_CH-1)/CS_CH;
    // the room: the streams, the groupings, a step's candidates, and a run of
    // bk_code's for the streams beside them
    const size_t str = sr.nb*CS_SW*4, perm = size_t(CS_NG)*sr.nb*4, tk = size_t(CS_NG)*sr.ne*sr.tm*16, cand = size_t(CS_CMAX)*(CS_APMN*6+size_t(7424)*CS_NPM*20);
    const qword all = qword(str)+perm+tk+cand+sr.nb*2+size_t(BK_POOL)*sr.T*nl*2+(qword(64)<<TabBits(c, 0, int(nl)))*BK_MAXC+(qword(1)<<29)+qword(n)*24;
    if( std::max(std::max(str, perm), size_t(CS_CMAX)*CS_APMN*4)>D.maxbuf || all>D.gmem/10*7 ) return false;
    const Prog* p = SrchProg();
    if( !p ) return false;
    Need(CSTR, str); Need(CSCF, size_t(BK_POOL)*sr.T*nl*2); Need(CD8, n+64); Need(CROW, sr.nb*2); Need(CPERM, perm);
    Need(CHIST, size_t(CS_NG)*sr.ne*2048*4); Need(CNT2, size_t(CS_NG)*sr.ne*4); Need(CTK, tk);
    D.Write(b[CD8].m, d, n);
    std::vector<uint> epi(sr.T);
    for( uint e = 0; e<sr.ne; e++ ) for( uint u = 0; u<sr.eb[e] && sr.t0[e]+u<sr.T; u++ ) epi[sr.t0[e]+u] = e;
    Put(CEPI, epi); Put(CEPB, sr.t0);
    Put(CTID, std::vector<short>(tr.id, tr.id+256));
    const BTabs& T = Tb();
    Table(SQ, T.sq, 2*ST_FLIM+2); Table(ISQ, T.isq, 1024);
    if( !D.ok ) return false;
    for( int s : {0, 1, 3, 4} ) if( (s<4 || c.R) && Group(s, 0)<0 ) return false;
    sr.id = id;
    return D.ok;
  }
  // grouping of set s (set 2: by key, its contexts 2-6): its number, built if new; -1: no room
  // (set 2's: in the place of the one unused longest, if all are taken,
  // never one of the batch under way)
  int Group(int s, const byte* key) {
    for( size_t g = 0; g<sr.grp.size(); g++ )
      if( sr.grp[g].set==s && (s!=2 || !memcmp(sr.grp[g].key, key, 5)) ) { sr.grp[g].used = sr.stamp; return int(g); }
    int g = int(sr.grp.size());
    if( g>=SrchNG() ) {
      g = -1;
      for( size_t i = 0; i<sr.grp.size(); i++ )
        if( sr.grp[i].set==2 && sr.grp[i].used<sr.stamp && (g<0 || sr.grp[i].used<sr.grp[g].used) ) g = int(i);
      if( g<0 ) return -1;
    }
    const Prog* p = SrchProg();
    if( !p ) return -1;
    CPar P = SrchPar();
    P.g = uint(g); P.set = uint(s);
    if( s==2 ) for( int j = 0; j<5; j++ ) P.k[j] = key[j];
    const OclDev::Arg par(&P, sizeof(P));
    const cl_ulong at = cl_ulong(g)*sr.ne*2048;
    const uint nh = sr.ne*2048, v0 = 0;
    D.Run(p->k[0], "cs_fill", nh, 0, {b[CHIST].m, OclDev::Arg(&at, sizeof(at)), nh, v0});
    D.Run(p->k[1], "cs_key", sr.nb, 0, {par, b[CD8].m, b[CSCF].m, b[CEPI].m, b[CROW].m, b[CHIST].m});
    D.Run(p->k[2], "cs_scan", size_t(sr.ne)*CS_CW, CS_CW, {par, b[CEPB].m, b[CHIST].m, b[CNT2].m, b[CTK].m});
    D.Run(p->k[3], "cs_scat", sr.nb, 0, {par, b[CEPI].m, b[CROW].m, b[CHIST].m, b[CPERM].m});
    Grp x;
    x.set = s;
    memset(x.key, 0, 5);
    if( s==2 ) memcpy(x.key, key, 5);
    x.used = sr.stamp;
    x.nt.resize(sr.ne);
    if( !D.Read(b[CNT2].m, x.nt.data(), size_t(sr.ne)*4, size_t(g)*sr.ne*4) ) return -1;
    if( g<int(sr.grp.size()) ) sr.grp[g] = x; else sr.grp.push_back(x);
    return g;
  }
  // the streams of the pool's contexts in need: runs of bk_code's on the sample
  bool SrchStreams(qword need, const byte* d, const Tree& tr) {
    need &= ~sr.have;
    while( need ) {
      BankCfg x = sr.base;
      x.ctx.clear();
      for( int k = 0; k<BK_POOL && x.ctx.size()<size_t(BK_MAXC); k++ ) if( (need>>k)&1 ) x.ctx.push_back(byte(k));
      // the pass's room filled with the pool's others that a round may add
      // (gstt2.cpp: ChooseBank), so that a round finds them there
      for( int k = 0; k<BK_POOL && x.ctx.size()<size_t(BK_MAXC); k++ )
        if( !((need|sr.have)>>k&1) && (x.R || !(CtxUses(k, F_R) || CtxUses(k, F_RP))) ) x.ctx.push_back(byte(k));
      const StrReq q = {b[CSTR].m, b[CSCF].m, sr.T};
      sreq = &q;
      g_prog.Grow(StepBytes(sr.n, x.csize, sr.steps));
      double cost = 0;
      const bool ok = Go(0, x, const_cast<byte*>(d), sr.n, tr, 0, sr.steps, 0, {}, 0, 0, &cost);
      sreq = 0;
      if( !ok ) return false;
      for( byte k : x.ctx ) { sr.have |= qword(1)<<k; need &= ~(qword(1)<<k); }
    }
    return D.ok;
  }
  // the costs (bytes) of the search's configurations c on its sample, as
  // DevCost has them, into z; false: not done (the caller costs them one by
  // one).  id: the search's, the same for the calls of one segment
  bool SrchCosts(qword id, const std::vector<BankCfg>& c, const byte* d, uint n, const Tree& tr, uint steps, double* z) {
    if( !D.ok || c.empty() || (getenv("GSTT2_CL_SEARCH") && atoi(getenv("GSTT2_CL_SEARCH"))<=0) ) return false;
    const BankCfg& c0 = c[0];
    for( const BankCfg& x : c )
      if( x.ctx.size()<6 || x.ctx.size()>size_t(BK_MAXC) || x.csize!=c0.csize || x.R!=c0.R || x.B!=c0.B || x.tb!=c0.tb || x.gt!=c0.gt || x.gn!=c0.gn || !x.wide ) return false;
    const BankCfg& s0 = sr.base;
    const uint st = std::min(steps, std::min(c0.csize, n));
    if( sr.id!=id || sr.n!=n || sr.steps!=st || s0.csize!=c0.csize || s0.R!=c0.R || s0.B!=c0.B || s0.tb!=c0.tb || s0.gt!=c0.gt || s0.gn!=c0.gn )
      if( !SrchBegin(id, c0, d, n, tr, steps) ) return false;
    qword need = 0;
    for( const BankCfg& x : c ) for( byte k : x.ctx ) need |= qword(1)<<k;
    if( !SrchStreams(need, d, tr) ) return false;
    // batches of up to cmax candidates, of up to CS_NG-4 keys of set 2's
    const int cmax = getenv("GSTT2_CL_CMAX") ? std::max(1, std::min(int(CS_CMAX), atoi(getenv("GSTT2_CL_CMAX")))) : int(CS_CMAX);
    std::vector<bool> done(c.size(), false);
    std::vector<BankCfg> bc;
    std::vector<size_t> at;
    std::vector<double> bz;
    for( size_t a = 0, dn = 0; a<c.size(); ) {
      bc.clear(); at.clear();
      std::vector<const byte*> keys;
      for( size_t i = a; i<c.size() && int(bc.size())<cmax; i++ ) {
        if( done[i] ) continue;
        const byte* k = &c[i].ctx[1];
        bool have = false;
        for( const byte* x : keys ) have |= !memcmp(x, k, 5);
        if( !have && keys.size()>=size_t(SrchNG()-4) ) continue;
        if( !have ) keys.push_back(k);
        bc.push_back(c[i]); at.push_back(i); done[i] = true;
      }
      while( a<c.size() && done[a] ) a++;
      bz.assign(bc.size(), 0);
      g_went.from = double(dn)/c.size(); g_went.of = double(bc.size())/c.size();
      dn += bc.size();
      if( !SrchBatch(bc.data(), int(bc.size()), bz.data()) ) return false;
      for( size_t i = 0; i<bc.size(); i++ ) z[at[i]] = bz[i];
      g_prog.Add(qword(bc.size())*StepBytes(n, c0.csize, st));
    }
    return D.ok;
  }
  bool SrchBatch(const BankCfg* c, int nc, double* z) {
    const Prog* p = SrchProg(nc);
    if( !p ) return false;
    sr.stamp++;
    const int S = sr.base.R ? 5 : 4;
    std::vector<CCand> cd(nc);
    uint wst = 0;
    for( int i = 0; i<nc; i++ ) {
      CCand& x = cd[i];
      memset(&x, 0, sizeof(x));
      const int K = int(c[i].ctx.size());
      x.K = K; x.np = K+2; x.lr = c[i].lr; x.lr2 = c[i].lr2;
      for( int k = 0; k<K; k++ ) x.col[k] = c[i].ctx[k];
      x.col[K] = BK_POOL; x.col[K+1] = BK_POOL+1;
      wst = std::max(wst, uint(x.np));
    }
    // the parts of a launch: sets 0, 1, 3, 4 for all candidates, set 2 by key
    struct Part { int g, set; uint c0, nc; };
    std::vector<Part> pt;
    std::vector<byte> cl;
    for( int i = 0; i<nc; i++ ) cl.push_back(byte(i));
    for( int s : {0, 1, 3, 4} ) if( s<S ) { const int g = Group(s, 0); if( g<0 ) return false; pt.push_back({g, s, 0, uint(nc)}); }
    std::vector<bool> done(nc, false);
    for( int i = 0; i<nc; i++ ) if( !done[i] ) {
      const int g = Group(2, &c[i].ctx[1]);
      if( g<0 ) return false;
      const uint c0 = uint(cl.size());
      for( int j = i; j<nc; j++ ) if( !done[j] && !memcmp(&c[j].ctx[1], &c[i].ctx[1], 5) ) { cl.push_back(byte(j)); done[j] = true; }
      pt.push_back({g, 2, c0, uint(cl.size())-c0});
    }
    const uint nsec = uint(pt.size());
    std::vector<CSec> sec(size_t(sr.ne)*nsec);
    std::vector<uint> nwg(sr.ne);
    for( uint e = 0; e<sr.ne; e++ ) {
      uint w = 0;
      for( uint i = 0; i<nsec; i++ ) {
        CSec& x = sec[size_t(e)*nsec+i];
        memset(&x, 0, sizeof(x));
        x.g = uint(pt[i].g); x.set = uint(pt[i].set); x.c0 = pt[i].c0; x.nc = pt[i].nc; x.w0 = w;
        w += sr.grp[pt[i].g].nt[e];
      }
      nwg[e] = w;
    }
    Put(CCD, cd); Put(CCL, cl); Put(CSEC, sec);
    CPar P = SrchPar();
    P.nc = uint(nc); P.wst = wst;
    const size_t nw = size_t(nc)*P.rows*wst;
    Need(CWT, nw*8); Need(CWV, nw*4); Need(CGR, (nw+size_t(nc)*P.rows)*8); Need(CW2, size_t(nc)*2048*4); Need(CG2, size_t(nc)*2048*4);
    Need(CAPM, size_t(nc)*CS_APMN*2); Need(CAACC, size_t(nc)*CS_APMN*4);
    Need(CO, size_t(sr.nl)*sr.base.B*8*S*nc*2); Need(CJJF, size_t(sr.nl)*sr.base.B*8*nc); Need(CCOST, size_t(nc)*8);
    if( !D.ok ) return false;
    const OclDev::Arg par(&P, sizeof(P));
    D.Run(p->k[4], "cs_init", nw+size_t(nc)*P.rows+size_t(nc)*2048+size_t(nc)*CS_APMN+nc, 0,
          {par, b[CCD].m, b[SQ].m, b[CWT].m, b[CWV].m, b[CGR].m, b[CW2].m, b[CG2].m, b[CAPM].m, b[CAACC].m, b[CCOST].m});
    const cl_kernel kr = p->k[5], km = p->k[6], ku = p->k[7], ka = p->k[8];
    D.Args(kr, "cs_rows", 1, {b[CSEC].m, nsec, b[CCL].m, b[CCD].m, b[CTK].m, b[CPERM].m, b[CSTR].m, b[CD8].m, b[SQ].m, b[ISQ].m, b[CWT].m, b[CWV].m, b[CGR].m, b[CO].m});
    D.Args(km, "cs_mid", 1, {b[CCD].m, b[CNT2].m, b[CTK].m, b[CPERM].m, b[CD8].m, b[CTID].m, b[SQ].m, b[ISQ].m, b[CO].m, b[CW2].m, b[CG2].m, b[CAPM].m, b[CAACC].m, b[CJJF].m, b[CCOST].m});
    D.Args(ku, "cs_upd", 1, {b[CSEC].m, nsec, b[CCL].m, b[CCD].m, b[CTK].m, b[ISQ].m, b[CWT].m, b[CWV].m, b[CGR].m, b[CW2].m, b[CG2].m, b[CAPM].m, b[CAACC].m});
    D.Args(ka, "cs_apl", 1, {b[CD8].m, b[CJJF].m, b[CAPM].m, b[CAACC].m});
    Pace pace;
    g_went.Start();
    for( uint e = 0; e<sr.ne && D.ok; e++ ) {
      P.e = e; P.t0 = sr.t0[e]; P.eb = sr.eb[e]; P.base = sr.t0[e]*sr.nl*8;
      if( nwg[e] ) { D.Args(kr, "cs_rows", 0, {par}); D.Launch(kr, "cs_rows", 1, size_t(nwg[e])*CS_CW, 1, CS_CW, 1); }
      if( sr.grp[0].nt[e] ) { D.Args(km, "cs_mid", 0, {par}); D.Launch(km, "cs_mid", 1, size_t(sr.grp[0].nt[e])*CS_CW, 1, CS_CW, 1); }
      if( nwg[e] ) { D.Args(ku, "cs_upd", 0, {par}); D.Launch(ku, "cs_upd", 1, size_t(nwg[e])*CS_CW, 1, CS_CW, 1); }
      D.Args(ka, "cs_apl", 0, {par});
      D.Launch(ka, "cs_apl", 1, size_t(sr.nl)*sr.eb[e]*8*nc, 1, 0, 1);
      if( e%32==31 ) D.Flush();
      if( stop && !D.nvopt && pace.Due(e) ) { D.Finish(); pace.Did(e); }
      if( Stop() ) { D.Finish(); g_went.Did(double(e+1)/sr.ne); return false; }
    }
    std::vector<qword> cost(nc);
    if( !D.Read(b[CCOST].m, cost.data(), size_t(nc)*8) ) return false;
    for( int i = 0; i<nc; i++ ) z[i] = double(cost[i])/65536/8;
    return D.ok;
  }
  static int CtxUses2(const BankCfg& c) {
    for( byte k : c.ctx ) { const BCtx x = ParseCtx(k); for( int j = 0; j<3; j++ ) if( x.f[j]==F_I && x.m[j]>>16 ) return 1; }
    return 0;
  }
};
static thread_local std::unique_ptr<BankCl> g_bankcl;       // (each device's thread its own)
// the device's bank, if there is a device to use
static BankCl* DevBank() {
  OclDev* d = Ocl();
  if( !d || !BankCl::Width(*d) ) return 0;
  if( !g_bankcl ) g_bankcl.reset(new BankCl(*d));
  return g_bankcl.get();
}
// The device for a part of the segment's work (what: DEV_BANK, DEV_TRAIN);
// false: the host has to do it.  A device that failed (a kernel's fault, a
// reset by the driver) is opened again after pauses of 1, 2 and 4 s; if it
// does not open, another process goes on (relaunch.inc); if none can, the
// host does the rest of the segment, and the next one tries again
static bool ClReopen(int what) {
  OclDev* d = g_ocl;
  if( !d ) return false;
  if( d->ok ) return g_fails[what]<2;
  static thread_local int off = -1;              // the segment the host does
  if( off==g_seg ) return false;
  g_bankcl.reset();                              // its kernels and buffers: the old context's
  const double t0 = wall();
  for( int k = 0; k<3; k++ ) {
    std::this_thread::sleep_for(std::chrono::seconds(1<<k));
    if( d->Reopen() ) { say("gstt2: opencl: the device is open again after %.1f s\n", wall()-t0); return g_fails[what]<2; }
  }
  if( !g_aide ) Relaunch();
  say("gstt2: opencl: device %d stays off, %s the rest of the segment\n", d->index, g_aide ? "the others do" : "the host does");
  off = g_seg;
  return false;
}
// a run of the device's bank (run(D) false: not run), repeated once if the
// device fails in it
template <class F> static bool DevRun(F run) {
  while( !(g_stop && *g_stop) && ClReopen(DEV_BANK) ) {
    BankCl* D = DevBank();
    if( !D ) return false;
    D->stop = g_stop;
    const bool r = run(D);
    D->stop = 0;
    if( r ) return true;
    if( g_ocl->ok ) return false;                // not run: the device is not for it
    g_fails[DEV_BANK]++;
  }
  return false;
}

#else

struct BankCl {
  double run_s = 0;
  static int Width(const OclDev&) { return 0; }
  static int Runs(int) { return -1; }
  static void ListKernels(OclDev*, FILE*) {}
  bool Run(int, const BankCfg&, byte*, uint, const Tree&, const NetInt*, uint, const byte*, const std::vector<uint>&, std::vector<std::vector<byte>>*, word*, double*) { return false; }
  bool CodeNet(const BankCfg&, const byte*, uint, const Tree&, const NetInt&, const word*, std::vector<std::vector<byte>>&) { return false; }
  bool SrchCosts(qword, const std::vector<BankCfg>&, const byte*, uint, const Tree&, uint, double*) { return false; }
  void SrchEnd() {}
};
static thread_local std::unique_ptr<BankCl> g_bankcl;       // (each device's thread its own)
static BankCl* DevBank() { return 0; }
static bool ClReopen(int) { return false; }
template <class F> static bool DevRun(F) { return false; }

#endif
