// mmabench [options] [device]: NVIDIA's tensor cores from OpenCL (inline PTX,
// mma.sync) against plain products, in the shape of net_cl.inc's trainer: 192 x
// 96 weights (the three gates of h64 e32) times the lanes' inputs, 32 steps of
// a window where each step's inputs are made of the last step's outputs, 64
// lanes a segment with weights of its own.
//   1. which products build on the device's driver (the log of those that do not)
//   2. each one's peak rate, on registers alone
//   3. the steps' time by lanes a work-group, with the weights in global memory
//      or copied to local memory at the launch's start
// Every number is a small integer, which each type holds exactly, so all
// products have to give the same bits: they are compared with the host's.
// A step is z+3r+5c of its gates' sums, folded to 8 bits, so one wrong sum
// changes all that follows.
// Build: gc.bat, or c++ -std=c++17 -O2 -pthread tools/mmabench.cpp -o mmabench -ldl
#include "../common.inc"
#include "../progress.inc"
#include "../ocl.inc"
#if !GSTT_OPENCL
int main() { fprintf(stderr, "mmabench: built without OpenCL's headers (CL/cl.h)\n"); return 1; }
#else
#define OCL_COMPUTE_CAPABILITY_MAJOR_NV 0x4000
#define OCL_COMPUTE_CAPABILITY_MINOR_NV 0x4001

// PTX ISA, "Matrix multiply-accumulate operation using mma instruction": which
// element of A (M x K) and B (K x 8) a warp's thread t has at place i, as
// row*64+column.  For the host, which lays the weights out, and for the kernel
// that stands in for mma (-e)
#define BOTH(...) static const char* const kMaps = #__VA_ARGS__ "\n"; __VA_ARGS__
enum { S8K32, S8K16, F16K16, F16K8, F16K4, TF32K8, NOP };
BOTH(
inline int mapA(int op, int t, int i) {
  const int g = t>>2; const int q = t&3;
  if( op==0 ) return (g+((i&4) ? 8 : 0))*64+q*4+(i&3)+(i>=8 ? 16 : 0);
  if( op==1 ) return g*64+q*4+i;
  if( op==2 ) return (g+((i&2) ? 8 : 0))*64+q*2+(i&1)+(i>=4 ? 8 : 0);
  if( op==3 ) return (g+((i&2) ? 8 : 0))*64+q*2+(i&1);
  if( op==4 ) return (q+(t<16 ? 0 : 4)+((t&15)>>2)*8)*64+i;
  return (g+((i&1) ? 8 : 0))*64+q+(i>=2 ? 4 : 0);
}
inline int mapB(int op, int t, int i) {
  const int g = t>>2; const int q = t&3;
  if( op==0 ) return (q*4+(i&3)+(i>=4 ? 16 : 0))*64+g;
  if( op==1 ) return (q*4+i)*64+g;
  if( op==2 ) return (q*2+(i&1)+(i>=2 ? 8 : 0))*64+g;
  if( op==3 ) return (q*2+i)*64+g;
  if( op==4 ) return i*64+q+(t<16 ? 0 : 4);
  return (q+(i ? 4 : 0))*64+g;
}
)

// M rows and K inputs an instruction (of 8 lanes), the 32-bit words of A, B
// and C that a thread has, an element's bytes, the first chip that has it.
// m8n8k4 is 4 products of 8 rows each: here 32 rows with B four times
static const struct Mma { const char *name, *text, *atom; int M, K, aw, bw, cw, eb, cc; } kOp[NOP] = {
  {"int8 mma.m16n8k32", "m16n8k32.row.col.s32.s8.s8.s32", "r", 16, 32, 4, 2, 4, 1, 80},
  {"int8 mma.m8n8k16", "m8n8k16.row.col.s32.s8.s8.s32", "r", 8, 16, 1, 1, 2, 1, 75},
  {"fp16 mma.m16n8k16", "m16n8k16.row.col.f32.f16.f16.f32", "f", 16, 16, 4, 2, 4, 2, 80},
  {"fp16 mma.m16n8k8", "m16n8k8.row.col.f32.f16.f16.f32", "f", 16, 8, 2, 1, 4, 2, 75},
  {"fp16 mma.m8n8k4", "m8n8k4.row.col.f32.f16.f16.f32", "f", 32, 4, 2, 2, 8, 2, 70},
  {"tf32 mma.m16n8k8", "m16n8k8.row.col.f32.tf32.tf32.f32", "f", 16, 8, 4, 2, 4, 4, 80},
};

static const char* const kSrc = R"CLSRC(
#define H 64
#define KT 96                            // a row's inputs: the state and the embedding
#define LOC barrier(CLK_LOCAL_MEM_FENCE)
#if defined(NV)
#define ALL(i, n) _Pragma("unroll") for( int i = 0; i<(n); i++ )
#define PRAG(x) _Pragma(#x)
#define EACH(i, n, u) PRAG(unroll u) for( int i = 0; i<(n); i++ )
#else
#define ALL(i, n) for( int i = 0; i<(n); i++ )
#define EACH(i, n, u) for( int i = 0; i<(n); i++ )
#endif
#if KIND==0
#define CT float
inline float dot4(float z, uint4 w, uint4 x) {
  const float4 a = as_float4(w), b = as_float4(x);
  return mad(a.w, b.w, mad(a.z, b.z, mad(a.y, b.y, mad(a.x, b.x, z))));
}
#elif KIND==1
#define CT int
#if defined(NV)
inline int dp4(int z, uint a, uint b) { int r; ASM volatile("dp4a.s32.s32 %0, %1, %2, %3;" : "=r"(r) : "r"(a), "r"(b), "r"(z)); return r; }
#else
inline int dp4(int z, uint a, uint b) { return z+(char)a*(char)b+(char)(a>>8)*(char)(b>>8)+(char)(a>>16)*(char)(b>>16)+(char)(a>>24)*(char)(b>>24); }
#endif
inline int dot4(int z, uint4 w, uint4 x) { return dp4(dp4(dp4(dp4(z, w.x, x.x), w.y, x.y), w.z, x.z), w.w, x.w); }
#else                                    // a warp's M x 8 sums += its A B
#if OP<2
#define CT int
#else
#define CT float
#endif
#if !defined(EMU)
#define A1 "r"(a[0])
#define A2 A1, "r"(a[1])
#define A4 A2, "r"(a[2]), "r"(a[3])
#define B1 "r"(b[0])
#define B2 B1, "r"(b[1])
#define CO2 "=" CR(c[0]), "=" CR(c[1])
#define CO4 CO2, "=" CR(c[2]), "=" CR(c[3])
#define CO8 CO4, "=" CR(c[4]), "=" CR(c[5]), "=" CR(c[6]), "=" CR(c[7])
#define CI2 CR(c[0]), CR(c[1])
#define CI4 CI2, CR(c[2]), CR(c[3])
#define CI8 CI4, CR(c[4]), CR(c[5]), CR(c[6]), CR(c[7])
#if OP<2
#define CR "r"
#else
#define CR "f"
#endif
inline void mma(CT* c, const uint* a, const uint* b) {
#if OP==0 || OP==2 || OP==5
  ASM volatile(MMA " {%0, %1, %2, %3}, {%4, %5, %6, %7}, {%8, %9}, {%10, %11, %12, %13};" : CO4 : A4, B2, CI4);
#elif OP==1
  ASM volatile(MMA " {%0, %1}, {%2}, {%3}, {%4, %5};" : CO2 : A1, B1, CI2);
#elif OP==3
  ASM volatile(MMA " {%0, %1, %2, %3}, {%4, %5}, {%6}, {%7, %8, %9, %10};" : CO4 : A2, B1, CI4);
#else
  ASM volatile(MMA " {%0, %1, %2, %3, %4, %5, %6, %7}, {%8, %9}, {%10, %11}, {%12, %13, %14, %15, %16, %17, %18, %19};" : CO8 : A2, B2, CI8);
#endif
}
#define MMUL(c, a, b) mma(c, a, b)
#else                                    // the same through local memory
// (by their bits: these are registers, and a pointer to another type of them
// is none the compiler has to respect)
#if EB==1
#define ELEM(p, i) (int)(char)((p)[(i)>>2]>>(((i)&3)*8))
#elif EB==2
inline int hval(uint h) { const int v = (int)((h&1023u)|1024u)>>(25-(int)((h>>10)&31u)); return !(h&0x7fffu) ? 0 : h&0x8000u ? -v : v; }
#define ELEM(p, i) hval(((p)[(i)>>1]>>(((i)&1)*16))&0xffffu)
#else
#define ELEM(p, i) (int)as_float((p)[i])
#endif
#define MMUL(c, a, b) { \
  const int m = ((int)get_local_id(0)>>5), t_ = (int)get_local_id(0)&31, p_ = OP==4 ? (t_&15)>>2 : 0; \
  LOC; \
  for( int i_ = 0; i_<AW*4/EB; i_++ ) { const int z_ = mapA(OP, t_, i_); ea[m][z_>>6][z_&63] = ELEM(a, i_); } \
  for( int i_ = 0; i_<BW*4/EB; i_++ ) { const int z_ = mapB(OP, t_, i_); eb[m][p_][z_>>6][z_&63] = ELEM(b, i_); } \
  LOC; \
  for( int i_ = 0; i_<CW; i_++ ) { int s_ = 0; for( int k_ = 0; k_<K; k_++ ) s_ += ea[m][ROWC(i_)][k_]*eb[m][p_][k_][COLC(i_)]; (c)[i_] += s_; } \
}
#endif
// the sums' row and lane at place i of thread t
#if OP==4
#define ROWC(i) ((lid&1)+((i)&2)+((lid&16) ? 4 : 0)+((lid&15)>>2)*8)
#define COLC(i) (((i)&4)+(lid&2)+((i)&1))
#define COLB ((lid&3)+((lid&16) ? 4 : 0))                 // the lane of the thread's B, and its place in it
#define PARTB 0
#else
#define ROWC(i) (((lid&31)>>2)+((i)>>1)*8)
#define COLC(i) ((lid&3)*2+((i)&1))
#define COLB ((lid&31)>>2)
#define PARTB (lid&3)
#endif
#endif

#ifdef PEAK
// n times 8 products on registers, each sum from its last value
__kernel __attribute__((reqd_work_group_size(256, 1, 1)))
void go(__global uint* R, uint n) {
  const uint s = (uint)get_global_id(0)*2654435761u;
#if KIND==2
  CT c[8][CW];
  uint a[AW], b[BW];
  ALL(i, AW) a[i] = (s>>i)&0x01010101u;
  ALL(i, BW) b[i] = (s>>(i+4))&0x01010101u;
  ALL(k, 8) ALL(i, CW) c[k][i] = (CT)k;
  for( uint j = 0; j<n; j++ ) ALL(k, 8) mma(c[k], a, b);
  uint x = 0;
  ALL(k, 8) ALL(i, CW) x ^= (uint)as_int(c[k][i]);
#else
  CT c[8];
#if KIND==0
  const float a = (s>>24)/256.0f, b = (s&255)/256.0f;
#else
  const uint a = s&0x01010101u, b = (s>>4)&0x01010101u;
#endif
  ALL(k, 8) c[k] = (CT)k;
  for( uint j = 0; j<n; j++ ) ALL(k, 8)
#if KIND==0
    c[k] = mad(c[k], a, b);
#else
    c[k] = dp4(c[k], a, b);
#endif
  uint x = 0;
  ALL(k, 8) x ^= (uint)as_int(c[k]);
#endif
  if( x==0x12345678u ) R[0] = x;
}
#else

#define KW (KT*EB/4)                     // words of a lane's inputs
#define HW (H*EB/4)                      // of them the state's, then the embedding's
#define EW (KW-HW)
#define NW4 (3*H*KT*EB/16)               // the weights, in 16 bytes
#if KIND==2
typedef struct { uint w[AW]; } AT;       // a thread's A, one behind the other: 32 of them an instruction
#define RB (H/M)
#define TASKS (RB*LN/8)
#define NT (TASKS*32/WG)                 // M rows by 8 lanes of each gate: a warp's tasks
#define NV_ CW                           // a work-item's new states in each
#else
#define NT (LN*16/WG)                    // a row by 4 lanes
#define NV_ 4
#endif

// X0: each lane's first state, then its embedding step by step; FIN: the last
// state; RAW: the first step's sums, if raw
__kernel __attribute__((reqd_work_group_size(WG, 1, 1)))
void go(__global const uint4* W0, __global const uint* X0, __global char* FIN, __global int* RAW, int raw) {
  __local uint4 xl[LN*XS/4];
  __local uint* const x = (__local uint*)xl;
#if defined(EMU) && KIND==2
  __local short ea[WG/32][M][K], eb[WG/32][4][K][8];
#endif
  const int lid = (int)get_local_id(0), gl = (int)get_group_id(0)*LN;
  W0 += (size_t)(gl/64)*NW4;
#if LOCALW
  __local uint4 wl[NW4];
  for( int i = lid; i<NW4; i += WG ) wl[i] = W0[i];
  __local const uint4* const W = wl;
#else
  __global const uint4* const W = W0;
#endif
  const int XR = HW+EW*T;
  for( int i = lid; i<LN*HW; i += WG ) x[i/HW*XS+i%HW] = X0[(gl+i/HW)*XR+i%HW];
  for( int i = lid; i<LN*EW; i += WG ) x[i/EW*XS+HW+i%EW] = X0[(gl+i/EW)*XR+HW+i%EW];
  LOC;
  for( int t = 0; t<T; t++ ) {
    int nh[NT][NV_];
    ALL(p, NT) {
#if KIND==2
      const int task = (lid>>5)+p*(WG/32), rb = task%RB, l8 = task/RB*8;
      CT c[3][CW];
      ALL(g, 3) ALL(i, CW) c[g][i] = 0;
      EACH(k, KT/K, KU) {
        uint b[BW];
#if BW==2
        const uint2 bv = ((__local const uint2*)x)[((l8+COLB)*XS+k*(K*EB/4))/2+PARTB];
        b[0] = bv.x; b[1] = bv.y;
#else
        b[0] = x[(l8+COLB)*XS+k*(K*EB/4)+PARTB];
#endif
        ALL(g, 3) {
          const int at = ((g*RB+rb)*(KT/K)+k)*32+(lid&31);
          uint a[AW];
#if AW==4
          const uint4 av = W[at];
          a[0] = av.x; a[1] = av.y; a[2] = av.z; a[3] = av.w;
#elif AW==2
#if LOCALW
          const uint2 av = ((__local const uint2*)W)[at];
#else
          const uint2 av = ((__global const uint2*)W)[at];
#endif
          a[0] = av.x; a[1] = av.y;
#else
#if LOCALW
          a[0] = ((__local const uint*)W)[at];
#else
          a[0] = ((__global const uint*)W)[at];
#endif
#endif
          MMUL(c[g], a, b);
        }
      }
#define ROW_(i) (rb*M+ROWC(i))
#define LANE_(i) (l8+COLC(i))
#else
      const int rb = lid&63, l4 = ((lid>>6)*NT+p)*4;
      CT c[3][4];
      ALL(g, 3) ALL(i, 4) c[g][i] = 0;
      EACH(k, KW/4, 4) {
        uint4 w[3];
        ALL(g, 3) w[g] = W[(g*(KW/4)+k)*H+rb];
        ALL(i, 4) { const uint4 v = xl[(l4+i)*(XS/4)+k]; ALL(g, 3) c[g][i] = dot4(c[g][i], w[g], v); }
      }
#define ROW_(i) rb
#define LANE_(i) (l4+(i))
#endif
      if( raw && !t ) ALL(g, 3) ALL(i, NV_) RAW[((gl+LANE_(i))*3+g)*H+ROW_(i)] = (int)c[g][i];
      ALL(i, NV_) { const int v = (int)c[0][i]+3*(int)c[1][i]+5*(int)c[2][i]; nh[p][i] = (int)((uint)(v+(v>>7))<<24)>>24; }
    }
    LOC;
    ALL(p, NT) {
#if KIND==2
      const int task = (lid>>5)+p*(WG/32), rb = task%RB, l8 = task/RB*8;
#else
      const int rb = lid&63, l4 = ((lid>>6)*NT+p)*4;
#endif
      ALL(i, NV_) {
        __local uint* const z = x+LANE_(i)*XS;
#if EB==1
        ((__local char*)z)[ROW_(i)] = (char)nh[p][i];
#elif EB==2
        vstore_half((float)nh[p][i], ROW_(i), (__local half*)z);
#else
        z[ROW_(i)] = as_uint((float)nh[p][i]);
#endif
      }
    }
    if( t+1<T ) for( int i = lid; i<LN*EW; i += WG ) x[i/EW*XS+HW+i%EW] = X0[(gl+i/EW)*XR+HW+EW*(t+1)+i%EW];
    LOC;
  }
  for( int i = lid; i<LN*H; i += WG ) {
    __local const uint* const z = x+i/H*XS;
#if EB==1
    FIN[gl*H+i] = ((__local const char*)z)[i%H];
#elif EB==2
    FIN[gl*H+i] = (char)(int)vload_half(i%H, (__local const half*)z);
#else
    FIN[gl*H+i] = (char)(int)as_float(z[i%H]);
#endif
  }
}
#endif
)CLSRC";

enum { H = 64, KT = 96 };
// a product: kind 0 float, 1 dp4a, 2 mma; where its weights are
struct Var { int kind, op; bool local; std::string name; int eb; };

static word Half(float f) {                      // of a small integer
  if( f==0 ) return 0;
  int e;
  const float m = frexpf(fabsf(f), &e);          // m in [1/2, 1)
  return word((f<0 ? 0x8000 : 0)|(e+14)<<10|(int(m*2048)&1023));
}
static void PutEl(byte* p, size_t i, int eb, int v) {
  if( eb==1 ) p[i] = byte(v);
  else if( eb==2 ) { const word h = Half(float(v)); memcpy(p+i*2, &h, 2); }
  else { const float f = float(v); memcpy(p+i*4, &f, 4); }
}

struct Bench {
  OclDev D;
  bool nv = false, emu = false, verbose = false;
  int cc = 0, segs = 0, T = 32, wmax = 127, dev = 0;
  double ms = 60;
  cl_ulong lmem = 0;
  std::string dir, kw;                           // -o; the keyword that the driver takes for inline PTX
  std::vector<signed char> W, X, fin;            // segment, gate, row, input; lane: the state, the steps' embeddings; the last states
  std::vector<int> raw;                          // the first step's sums: lane, gate, row
  int bad = 0;
  std::string said;                              // the product whose build log is printed

  // (what it finds goes to stdout, in order; the OpenCL layer's own messages to stderr)
  void Tell(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); fflush(stdout); }

  // the host's data and results
  void Host() {
    const int L = segs*64, XR = H+(KT-H)*T;
    uint s = 12345;
    auto rnd = [&]() { s ^= s<<13; s ^= s>>17; s ^= s<<5; return s>>4; };
    W.resize(size_t(segs)*3*H*KT); X.resize(size_t(L)*XR);
    for( auto& w : W ) w = (signed char)(int(rnd()%uint(2*wmax+1))-wmax);
    for( auto& x : X ) x = (signed char)(int(rnd()%256)-128);
    fin.resize(size_t(L)*H); raw.resize(size_t(L)*3*H);
    for( int l = 0; l<L; l++ ) {
      int x[KT], h[H];
      const signed char* x0 = &X[size_t(l)*XR];
      for( int r = 0; r<H; r++ ) x[r] = x0[r];
      for( int t = 0; t<T; t++ ) {
        for( int j = H; j<KT; j++ ) x[j] = x0[H+t*(KT-H)+j-H];
        for( int r = 0; r<H; r++ ) {
          int c[3];
          for( int g = 0; g<3; g++ ) {
            const signed char* w = &W[((size_t(l/64)*3+g)*H+r)*KT];
            int z = 0;
            for( int j = 0; j<KT; j++ ) z += w[j]*x[j];
            c[g] = z;
            if( !t ) raw[(size_t(l)*3+g)*H+r] = z;
          }
          const int v = c[0]+3*c[1]+5*c[2];
          h[r] = (signed char)(v+(v>>7));
        }
        for( int r = 0; r<H; r++ ) x[r] = h[r];
      }
      for( int r = 0; r<H; r++ ) fin[size_t(l)*H+r] = (signed char)x[r];
    }
  }
  // the weights and the inputs as a product's kernel has them
  std::vector<byte> Weights(const Var& v) const {
    std::vector<byte> b(W.size()*v.eb);
    const size_t one = 3*H*KT;
    for( int sg = 0; sg<segs; sg++ ) {
      const signed char* w = &W[sg*one];
      byte* p = &b[sg*one*v.eb];
      if( v.kind<2 ) {                           // 16 bytes of a row, then the next row's
        const int n = 16/v.eb;
        for( int g = 0; g<3; g++ ) for( int k = 0; k<KT/n; k++ ) for( int r = 0; r<H; r++ ) for( int i = 0; i<n; i++ )
          PutEl(p, ((size_t(g)*(KT/n)+k)*H+r)*n+i, v.eb, w[(g*H+r)*KT+k*n+i]);
        continue;
      }
      // the thread that has row k of B, and where: a lane's inputs are in the order of the threads
      const Mma& o = kOp[v.op];
      int in[32];
      const int bn = o.bw*4/v.eb;
      for( int t = 0; t<(v.op==F16K4 ? 1 : 4); t++ ) for( int i = 0; i<bn; i++ ) in[mapB(v.op, t, i)>>6] = t*bn+i;
      const int an = o.aw*4/v.eb;
      for( int g = 0; g<3; g++ ) for( int rb = 0; rb<H/o.M; rb++ ) for( int k = 0; k<KT/o.K; k++ ) for( int t = 0; t<32; t++ ) for( int i = 0; i<an; i++ ) {
        const int z = mapA(v.op, t, i);
        PutEl(p, (((size_t(g)*(H/o.M)+rb)*(KT/o.K)+k)*32+t)*an+i, v.eb, w[(g*H+rb*o.M+(z>>6))*KT+k*o.K+in[z&63]]);
      }
    }
    return b;
  }

  // the first lines of a build log
  static std::string Head(const std::string& s) {
    const size_t z = std::min(s.find_first_not_of("\r\n\t "), s.size());
    size_t a = z;
    for( int i = 0; i<6 && a!=std::string::npos; i++ ) a = s.find('\n', a+1);
    return "    "+(a==std::string::npos ? s.substr(z) : s.substr(z, a-z)+"\n    ...");
  }
  // a program; 0: it does not build (log: why)
  cl_program Make(const Var& v, const std::string& def, std::string& log) {
    std::string o = "-cl-std=CL1.2 -cl-mad-enable -DKIND="+std::to_string(v.kind)+" -DEB="+std::to_string(v.eb)+" -DLOCALW="+std::to_string(int(v.local))+def;
    if( v.kind==2 ) {
      const Mma& m = kOp[v.op];
      o += " -DOP="+std::to_string(v.op)+" -DM="+std::to_string(m.M)+" -DK="+std::to_string(m.K)+" -DAW="+std::to_string(m.aw)+" -DBW="+std::to_string(m.bw)+" -DCW="+std::to_string(m.cw)+
           " -DKU="+std::to_string(KT/m.K<=6 ? KT/m.K : 4);
    }
    if( emu ) o += " -DEMU";
    if( nv ) o += " -DNV";
    if( D.nvopt ) o += " -cl-nv-verbose";
    std::string src = std::string(v.kind==2 ? kMaps : "")+kSrc;
    if( v.kind==2 ) src = std::string("#define MMA \"mma.sync.aligned.")+kOp[v.op].text+"\"\n"+src;
    cl_program p = 0;
    for( const char* k : {"asm", "__asm__"} ) {  // (the keyword that the driver takes for inline PTX)
      if( p || (!kw.empty() && kw!=k) ) continue;
      const char* c = src.c_str();
      cl_int e = CL_SUCCESS;
      p = p_clCreateProgramWithSource(D.ctx, 1, &c, 0, &e);
      if( e!=CL_SUCCESS ) { log = OclErr(e); return 0; }
      e = p_clBuildProgram(p, 1, &D.dev, (nv ? o+" -DASM="+k : o).c_str(), 0, 0);
      if( e==CL_SUCCESS ) { if( nv && v.kind ) kw = k; log.clear(); break; }
      if( log.empty() ) { log = D.Log(p); if( log.empty() ) log = OclErr(e); }
      p_clReleaseProgram(p);
      p = 0;
    }
    if( p && !dir.empty() ) {
      std::string n = v.name+(v.local ? " local" : v.kind==2 || v.kind==1 ? " global" : "")+def;
      for( char& c : n ) if( !isalnum((unsigned char)c) ) c = '_';
      std::string b = D.Binary(p);
      while( !b.empty() && !b.back() ) b.pop_back();
      const char* e = D.Put(dir+"/"+n+(OclDev::IsPtx(b) ? ".ptx" : ".bin"), b);
      if( !e ) e = D.Put(dir+"/"+n+".txt", o+"\n\n"+D.Log(p));
      if( e ) Tell("mmabench: cannot write to %s: %s\n", dir.c_str(), e);
    }
    return p;
  }
  // the device again after a failure
  bool Up() {
    if( D.ok ) return true;
    Tell("mmabench: the device is opened again\n");
    D.Close();
    return D.Open(dev, 1);
  }
  // the best of 5 rounds: us a launch; 0: a failure
  double Best(const std::function<int()>& run, const char* kn) {
    double best = 0;
    long n = 1;
    for( int r = 0; r<6 && D.ok; ) {
      if( !D.Finish() ) return 0;
      const double m0 = D.kst[kn].ms;
      for( long i = 0; i<n; i++ ) if( !run() ) return 0;
      if( !D.Finish() ) return 0;
      const double d = D.kst[kn].ms-m0;
      if( !(d>0) ) return 0;
      if( r==0 && d<ms/5 && n<4096 ) { n = std::min(4096L, std::max(n*2, long(n*ms/5/d))); continue; }
      if( r++ ) best = best ? std::min(best, d*1000/n) : d*1000/n;
    }
    return D.ok ? best : 0;
  }
  // multiply-adds a second on registers
  double Peak(const Var& v, std::string& log, int& regs) {
    cl_program p = Make(v, " -DPEAK", log);
    if( !p ) return -1;
    regs = OclDev::Regs(D.Log(p), "go");
    if( v.kind==0 && nv ) {                      // what the driver's own PTX is
      const std::string b = D.Binary(p);
      for( const char* w : {".version ", ".target "} ) {
        const size_t a = b.find(w);
        if( a!=std::string::npos ) Tell("  (the driver's PTX: %s%s)\n", w, b.substr(a+strlen(w), b.find_first_of("\r\n", a)-a-strlen(w)).c_str());
      }
    }
    cl_int e = CL_SUCCESS;
    cl_kernel k = p_clCreateKernel(p, "go", &e);
    double r = 0;
    if( e==CL_SUCCESS ) {
      const size_t items = size_t(D.cu)*1024;
      const double each = 8.0*(v.kind==0 ? 1 : v.kind==1 ? 4 : kOp[v.op].M*8*kOp[v.op].K/32.0);
      cl_mem R = D.Buf(CL_MEM_READ_WRITE, 64);
      uint n = 64;
      double us = 0;
      for( ; D.ok; n *= 2 ) {                    // to a launch of 3 ms
        us = Best([&] { return D.Run(k, "peak", items, 256, {R, n}); }, "peak");
        if( us<=0 || us>3000 || n>=1u<<20 ) break;
      }
      if( us>0 ) r = double(items)*n*each/us*1e6;
      if( R ) p_clReleaseMemObject(R);
      p_clReleaseKernel(k);
    } else log = OclErr(e);
    p_clReleaseProgram(p);
    return r;
  }
  struct Res { double us = 0; std::string note; };   // us 0: no time, note says why
  // the window's steps with LN lanes a work-group
  Res Steps(const Var& v, int LN) {
    Res r;
    int wg, xs = KT*v.eb/4;
    if( v.kind==2 ) wg = 32*std::min(8, H/kOp[v.op].M*LN/8); else wg = LN==8 ? 128 : 256;
    // (besides: some bytes of the driver's, 16 on a 3090, and the stand-in's arrays)
    const size_t wb = (v.local ? size_t(3)*H*KT*v.eb : 0)+64+(emu && v.kind==2 ? size_t(wg/32)*(kOp[v.op].M+32)*kOp[v.op].K*2 : 0);
    // (lanes 8 words past a multiple of 32: without it the bank conflicts are 4- and 8-fold)
    const int pad = xs%32==24 ? xs : xs+8;
    if( wb+size_t(LN)*pad*4<=lmem ) xs = pad;
    if( wb+size_t(LN)*xs*4>lmem ) { r.note = "no room"; return r; }
    std::string log;
    cl_program p = Make(v, " -DLN="+std::to_string(LN)+" -DT="+std::to_string(T)+" -DWG="+std::to_string(wg)+" -DXS="+std::to_string(xs), log);
    if( !p ) {
      r.note = "no build"; bad++;
      if( said!=v.name ) Tell("%s, %d lanes: does not build:\n%s\n", v.name.c_str(), LN, Head(log).c_str());
      said = v.name;
      return r;
    }
    const int regs = OclDev::Regs(D.Log(p), "go");
    cl_int e = CL_SUCCESS;
    cl_kernel k = p_clCreateKernel(p, "go", &e);
    size_t mw = 0;
    if( e==CL_SUCCESS ) p_clGetKernelWorkGroupInfo(k, D.dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof(mw), &mw, 0);
    if( e!=CL_SUCCESS || mw<size_t(wg) ) { r.note = e!=CL_SUCCESS ? "no kernel" : "small wg"; p_clReleaseProgram(p); return r; }
    const int L = segs*64;
    std::vector<byte> w = Weights(v), x(X.size()*v.eb);
    for( size_t i = 0; i<X.size(); i++ ) PutEl(x.data(), i, v.eb, X[i]);
    std::vector<signed char> f(fin.size(), 99);
    std::vector<int> ra(raw.size(), 0x7f7f7f7f);
    cl_mem bw = D.Buf(CL_MEM_READ_ONLY, w.size()), bx = D.Buf(CL_MEM_READ_ONLY, x.size()), bf = D.Buf(CL_MEM_READ_WRITE, f.size()), br = D.Buf(CL_MEM_READ_WRITE, ra.size()*4);
    auto run = [&](int rw) { return D.Run(k, "steps", size_t(L/LN)*wg, wg, {bw, bx, bf, br, rw}); };
    bool ok = D.Write(bw, w.data(), w.size()) && D.Write(bx, x.data(), x.size()) && D.Write(bf, f.data(), f.size()) && D.Write(br, ra.data(), ra.size()*4);
    ok = ok && run(1) && D.Read(bf, f.data(), f.size()) && D.Read(br, ra.data(), ra.size()*4);
    if( ok ) {
      size_t n0 = 0, n1 = 0;
      long long big = 0;
      for( size_t i = 0; i<ra.size(); i++ ) if( ra[i]!=raw[i] ) { n0++; big = std::max(big, std::llabs((long long)ra[i]-raw[i])); }
      for( size_t i = 0; i<f.size(); i++ ) n1 += f[i]!=fin[i];
      if( n0 || n1 ) {
        bad++;
        r.note = "WRONG";
        Tell("%s, %d lanes: WRONG: %zu of the first step's %zu sums (by %lld at most), %zu of the %zu last states\n", v.name.c_str(), LN, n0, ra.size(), big, n1, f.size());
      }
      r.us = Best([&] { return run(0); }, "steps");
      // (the times are of launches that do not write RAW: their last states once more)
      if( r.us>0 && r.note.empty() && D.Read(bf, f.data(), f.size()) && memcmp(f.data(), fin.data(), f.size()) ) { bad++; r.note = "WRONG"; Tell("%s, %d lanes: WRONG in the timed launches\n", v.name.c_str(), LN); }
    }
    if( !D.ok || r.us<=0 ) { r.us = 0; if( r.note.empty() ) r.note = "failed"; bad++; }
    if( verbose ) Tell("  %s %s, %d lanes: work-groups of %d%s\n", v.name.c_str(), v.local ? "local" : "global", LN, wg, regs ? (", "+std::to_string(regs)+" registers").c_str() : "");
    D.Drain();
    for( cl_mem m : {bw, bx, bf, br} ) if( m ) p_clReleaseMemObject(m);
    p_clReleaseKernel(k);
    p_clReleaseProgram(p);
    return r;
  }

  int Main(bool all) {
    if( !D.Open(dev, 1) ) return 1;
    const std::string ext = OclDevStr(D.dev, CL_DEVICE_EXTENSIONS);
    nv = ext.find("cl_nv_")!=std::string::npos;
    cl_uint a = 0, b = 0;
    if( nv && OclGet(D.dev, OCL_COMPUTE_CAPABILITY_MAJOR_NV, a) && OclGet(D.dev, OCL_COMPUTE_CAPABILITY_MINOR_NV, b) ) cc = int(a*10+b);
    OclGet(D.dev, CL_DEVICE_LOCAL_MEM_SIZE, lmem);
    cl_uint mhz = 0;
    OclGet(D.dev, CL_DEVICE_MAX_CLOCK_FREQUENCY, mhz);
    if( !segs ) segs = (D.type&CL_DEVICE_TYPE_GPU) ? 32 : 2;
    printf("%s, driver %s\n%u compute units at up to %u MHz, %d KB of local memory", D.name.c_str(), OclDevStr(D.dev, CL_DRIVER_VERSION).c_str(), D.cu, mhz, int(lmem>>10));
    if( cc ) printf(", compute capability %d.%d", cc/10, cc%10);
    printf("\n");
    for( const char* x : {"cl_khr_cooperative_matrix", "cl_khr_integer_dot_product", "cl_khr_fp16", "cl_intel_subgroup_matrix_multiply_accumulate"} ) printf("  %s: %s\n", x, (ext+" ").find(std::string(x)+" ")!=std::string::npos ? "yes" : "no");

    std::vector<Var> vs = {{0, 0, false, "float", 4}, {1, 0, false, nv ? "int8 dp4a" : "int8, plain C", 1}};
    vs.push_back(vs[1]); vs[2].local = true;
    for( int o = 0; o<NOP; o++ ) {
      if( !emu && (!nv || cc<kOp[o].cc) ) continue;
      // (of a type's shapes, the largest that the chip has)
      if( !all && !emu && ((o==S8K16 && cc>=80) || (o==F16K8 && cc>=80) || (o==F16K4 && cc>=75)) ) continue;
      for( int l = 0; l<2; l++ ) if( !l || kOp[o].eb<4 ) vs.push_back({2, o, l!=0, kOp[o].name, kOp[o].eb});
    }
    if( !emu && vs.size()==3 ) printf("no tensor cores that this program knows: plain products only%s\n", nv ? "" : " (-e: mma's layouts and the kernels around it, with a stand-in)");

    std::vector<char> off(vs.size(), 0);
    if( !emu ) {
      printf("\npeak on registers, T multiply-adds/s\n");
      double p0 = 0;
      for( size_t i = 0; i<vs.size(); i++ ) {
        if( i && vs[i].name==vs[i-1].name ) { off[i] = off[i-1]; continue; }
        if( !Up() ) return 1;
        std::string log;
        int regs = 0;
        const double r = Peak(vs[i], log, regs);
        if( r<=0 ) {
          off[i] = r<0;
          bad++;
          Tell("  %-20s %s\n", vs[i].name.c_str(), r<0 ? ("DOES NOT BUILD:\n"+Head(log)).c_str() : log.empty() ? "FAILED" : ("FAILED: "+log).c_str());
          continue;
        }
        if( !i ) p0 = r;
        printf("  %-20s %8.2f", vs[i].name.c_str(), r/1e12);
        if( p0>0 ) printf("  %5.2fx", r/p0);
        printf("\n");
        fflush(stdout);
      }
    }
    Host();
    printf("\n%d segments of 64 lanes, %d steps of 192 x 96 weights: us a launch by lanes a work-group\n%-20s %-7s", segs, T, "", "weights");
    static const int ln[4] = {8, 16, 32, 64};
    for( int l : ln ) printf(" %9d", l);
    printf(" | %9s %9s %7s\n", "ns a step", "T madd/s", "");
    double b0 = 0;
    for( size_t i = 0; i<vs.size(); i++ ) {
      if( off[i] ) continue;
      Res r[4];
      double best = 0;
      for( int j = 0; j<4; j++ ) {
        if( !Up() ) return 1;
        r[j] = Steps(vs[i], ln[j]);
        if( r[j].us>0 && r[j].note.empty() ) best = best ? std::min(best, r[j].us) : r[j].us;
      }
      printf("%-20s %-7s", vs[i].name.c_str(), vs[i].local ? "local" : "global");
      for( auto& x : r ) if( x.note.empty() ) printf(" %9.1f", x.us); else printf(" %9s", x.note.c_str());
      if( best ) {
        if( !i ) b0 = best;
        printf(" | %9.1f %9.3f", best*1000/T, double(segs)*64*T*3*H*KT/best/1e6);
        if( b0 ) printf(" %6.2fx", b0/best);
      }
      printf("\n");
      fflush(stdout);
    }
    printf("%s\n", bad ? "NOT all right: see above" : "all results are the host's, to the bit");
    return bad ? 2 : 0;
  }
};

int main(int ac, char** av) {
  Bench B;
  bool all = false;
  for( int i = 1; i<ac; i++ ) {
    const std::string a = av[i];
    auto num = [&]() { if( i+1>=ac ) die("%s needs a number", a.c_str()); return atoi(av[++i]); };
    if( a=="-a" ) all = true;
    else if( a=="-e" ) B.emu = true;
    else if( a=="-v" ) B.verbose = true;
    else if( a=="-s" ) B.segs = std::max(1, num());
    else if( a=="-t" ) B.T = std::max(1, num());
    else if( a=="-w" ) B.wmax = std::min(127, std::max(1, num()));
    else if( a=="-m" ) B.ms = std::max(1, num());
    else if( a=="-o" && i+1<ac ) { B.dir = av[++i]; if( !MakeDir(B.dir.c_str()) ) die("cannot make %s", B.dir.c_str()); }
    else if( isdigit((unsigned char)a[0]) ) B.dev = atoi(a.c_str());
    else {
      fprintf(stderr, "mmabench [options] [device (0; gstt2 l lists them)]: tensor cores (mma.sync) against plain products\n"
        "  -a     every shape of mma that the chip has, not a type's largest only\n"
        "  -s N   segments (a GPU 32, others 2)   -t N  steps a launch (32)   -w N  the largest weight (127)\n"
        "  -m N   ms of launches a time is made of (60)\n"
        "  -v     work-groups and registers   -o dir  the built programs (PTX) and their logs\n"
        "  -e     mma replaced by a stand-in: a check of the rest on any device\n");
      return a=="-h" ? 0 : 1;
    }
  }
  return B.Main(all);
}
#endif
