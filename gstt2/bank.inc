// bank.inc - the model bank: context mixing for many lanes in parallel.
//
// A segment is cut into lanes (up to 256, or more of 4 KB) that advance
// together, an epoch of B = 8 bytes at a time (shorter ones at first).  An
// epoch has two phases:
//   code     every lane codes its bytes with the shared models as the last
//            epoch left them; what it learns goes into records;
//   update   the records are applied.  Every rule of it is independent of
//            the order: counts are summed and applied once, weight steps
//            add up, a new slot goes to the record of the highest number.
// So lanes and jobs run anywhere, in any order: the result does not depend
// on the threads, the vector width or the device, and a GPU needs two
// launches an epoch and no other synchronization (bank_cl.inc is this file's
// twin).  All arithmetic is integer; tabs.inc has the shared rules.
//
// Models: per context a 64-byte slot for each half of the byte, holding the
// 15 nodes of its bit tree, a check and the last symbol seen with its run
// length.  A node is a probability, a use count and its last two bits; an
// adaptive map per context turns it into the probability mixed (so a count
// of 1 or 2 means what it has meant in this file).  Contexts are data: the
// encoder picks them from kPool, and the segment stores their numbers.  Some
// are private to a lane ("P"): the lane's own statistics.

enum { BK_MAXC = 32, BK_MAXM = 2, BK_SETS = 5, BK_MAXB = 16, BK_MHB = 18, BK_MAPN = 2560, BK_RUNN = 512, BK_MATN = 36*8 };

// Context descriptions.  oN: the last N bytes; bN[:m]: the byte N back [and
// mask m, hex]; rA,B[:m]: the byte A records and B bytes back; p: position in
// the record; w W V: hashes of the current word and the two before it; c:
// column in the line; l: length of the word; i1 i2: the two bytes that
// followed the last uses of the order-1/2 context; P: this lane only.
static const char* const kPool[] = {
  "o1", "o2", "o3", "o4", "o5", "o6", "o7", "o8",
  "w", "w+W", "w+V", "W+V", "c", "c+o1", "c+l", "o2+l",
  "b2", "b3", "b4", "b2+b3", "b1+b3", "b2+b4", "b3+b4", "b1+b4",
  "b2+b3+b4", "b1+b2+b4", "b4+b8", "b1+b5", "i1", "i2", "i1+o1", "i2+o1",
  "i1+o2", "b1:f0+b2:f0+b3:f0", "b1:e0+b2:e0+b3:e0+b4:e0", "p", "p+o1", "p+o2", "r1,0", "r1,0+o1",
  "r1,0+r2,0", "r1,0+r1,-1+r1,1", "r1,-1:e0+r1,0+r1,1:7+b1:1f", "r1,0+r2,0+b1:f", "r1,0+r2,0+r3,0", "r1,0+b2", "r1,0+r1,1", "r1,0+r1,-1",
  "P", "P+o1", "P+o2", "P+o3", "P+o4", "P+b2", "P+b3", "P+i1",
  "P+r1,0", "P+p", "P+w", "P+b2+b3", "P+b4", "P+r1,0+o1", "w+b1", "P+c",
};
enum { BK_POOL = sizeof(kPool)/sizeof(kPool[0]) };

// The fields a context is made of, a few words per lane and byte.
enum { F_B1, F_B5, F_W0, F_W1, F_W2, F_CL, F_I, F_R, F_RP, F_LANE, F_N };
// B1: the last four bytes, the last one lowest; B5: the four before them;
// CL: column (up to 255) | word length (up to 15)<<8; I: i1 | i2<<16; R: the
// bytes r1,0 | r1,-1<<8 | r1,1<<16 | r2,0<<24; RP: r3,0 | the position in the
// record<<8; LANE: the lane+1

// a context: up to three masked fields, hashed in order from a seed
struct BCtx { uint seed; uint f[3], m[3]; };

static BCtx ParseCtx(int pool) {
  BCtx c = {0x2F0F3D35u*uint(pool+1), {}, {}};
  int k = 0;
  auto put = [&](uint f, uint m) {
    for( int j = 0; j<k; j++ ) if( c.f[j]==f ) { c.m[j] |= m; return; }
    if( k==3 ) die("internal: context %s has too many fields", kPool[pool]);
    c.f[k] = f; c.m[k++] = m;
  };
  for( const char* s = kPool[pool]; *s; ) {
    const char t = *s++;
    auto num = [&]() { int sg = 1, x = 0; if( *s=='-' ) { sg = -1; s++; } while( *s>='0' && *s<='9' ) x = x*10+*s++-'0'; return sg*x; };
    int a = 0, b = 0;
    uint m = 255;
    if( (*s>='0' && *s<='9') || *s=='-' ) a = num();
    if( *s==',' ) { s++; b = num(); }
    if( *s==':' ) { char* e; m = uint(strtoul(s+1, &e, 16)); s = e; }
    if( *s=='+' ) s++;
    switch( t ) {
      case 'o': put(F_B1, a>=4 ? ~0u : (1u<<(8*a))-1); if( a>4 ) put(F_B5, a==8 ? ~0u : (1u<<(8*(a-4)))-1); break;
      case 'b': put(a<=4 ? F_B1 : F_B5, m<<(8*((a-1)&3))); break;
      case 'r': if( a==3 ) put(F_RP, m); else put(F_R, m<<(a==2 ? 24 : b==0 ? 0 : b<0 ? 8 : 16)); break;
      case 'w': put(F_W0, ~0u); break;
      case 'W': put(F_W1, ~0u); break;
      case 'V': put(F_W2, ~0u); break;
      case 'c': put(F_CL, 255); break;
      case 'l': put(F_CL, 15<<8); break;
      case 'p': put(F_RP, ~255u); break;
      case 'i': put(F_I, a==1 ? 0xFFFFu : 0xFFFF0000u); break;
      case 'P': put(F_LANE, ~0u); break;
      default: die("internal: context %s", kPool[pool]);
    }
  }
  return c;
}
static bool CtxUses(int pool, uint field) {
  const BCtx c = ParseCtx(pool);
  for( int j = 0; j<3; j++ ) if( c.m[j] && c.f[j]==field ) return true;
  return false;
}

// ---------------------------------------------------------------------------
// The bank
// ---------------------------------------------------------------------------
struct BankCfg {
  std::vector<byte> ctx;         // kPool numbers; the second to the sixth select a weight set
  uint R = 0;                    // record length (0: none)
  int lr = 18;                   // the first layer's rate, 1/1000
  int lr2 = 8;                   // the second layer's
  int tb = 19;                   // log2 of a table's slots, at most
  uint csize = 0;                // lane length
  int B = 8;                     // bytes of an epoch, a power of two
  int gt = 0;                    // of the bits with |error| < 128<<gt (gt 1-9; 0: none), the first
  int gn = 0;                    // layer learns from 1 in 2^gn (0: none) of them, with 2^gn times the step
};

// whether the first layer learns from bit bt of the byte at pos (t*lanes+lane+1),
// and with what error
static INLINE bool BLearn(const BankCfg& c, uint pos, int bt, int& e) {
  if( !c.gt || abs(e)>=128<<c.gt ) return true;
  if( !c.gn || ((pos*0x9E3779B1u+uint(bt)*0x85EBCA6Bu)>>(32-c.gn)) ) return false;
  e *= 1<<c.gn;
  return true;
}

// log2 of the slots of context k's table: no more than its values can use
static int TabBits(const BankCfg& c, int k, int lanes) {
  const BCtx x = ParseCtx(c.ctx[k]);
  int b = 5;                     // the first half's values and the slots' own spread
  for( int j = 0; j<3; j++ ) if( x.m[j] ) switch( x.f[j] ) {
    case F_W0: case F_W1: case F_W2: b += 32; break;
    case F_LANE: b += ilog2up(lanes); break;
    case F_RP: b += (x.m[j]&255 ? 8 : 0)+(x.m[j]>>8 ? ilog2up(c.R+1) : 0); break;
    default: b += __builtin_popcount(x.m[j]);
  }
  return std::min(c.tb, b);
}
// the coder's limit on all the tables of a segment; the decoder refuses more
static const qword BK_MAXTAB = qword(1)<<30;
static qword TableBytes(const BankCfg& c, int lanes) {
  qword b = 0;
  for( size_t k = 0; k<c.ctx.size(); k++ ) b += qword(64)<<TabBits(c, int(k), lanes);
  return b;
}
// the mixer's inputs: each context's map and run, the matches, the bias; padded
static int MixInputs(int K) { return (2*K+BK_MAXM+1+15)&~15; }

static const uint NODE_INIT = 1u<<31;
static const uint BK_ML[BK_MAXM] = {4, 8};       // the bytes a match starts from

// what context k's update job reads of a record, in one line: the job runs
// on any core
struct alignas(64) BCRec {
  uint h[2];                     // the hashes of the two halves
  uint ix[2];                    // their slots, | 1<<31 if found: else the one to replace
  word m[8], r[8];               // by bit: the map entry used | 1<<15, the run entry *2 +
                                 // the expected bit (0: none)
  word ru;                       // the first slot's last symbol and its run
};
// the rest of a record: a lane's byte
struct BRec {
  byte y, live;
  uint pos;                      // t*lanes+lane+1: the match tables' entry for it
  uint mh[BK_MAXM];              // where the match tables get it
  int se[BK_SETS+1][16];         // per weight set, the second layer last: the row used, then its probability
  short xi[BK_MAXM][8];          // match entries used, *2 + the expected bit
  int ai[3][8];                  // entries of the final maps
};

struct BLane {
  uint F[F_N];                   // the fields
  uint ls;                       // the line's start
  uint mlen[BK_MAXM], mt[BK_MAXM], mb[BK_MAXM];   // a match: its length, the step and the lane's start it points to
  uint cand[BK_MAXM];            // where one may start, once the next byte agrees
  word i1[256];
  std::vector<word> i2;
  int c0;                        // the byte so far, with a leading 1
  Encoder enc;
  Decoder dec;
  double cost;
};

struct Bank {
  const BankCfg& c;
  const uint n, cs;
  const int nl, K, B;
  const int KP;                  // the mixer's inputs
  const int S;                   // weight sets of the first layer
  int need_i2 = 0;
  std::vector<BCtx> cx;
  std::vector<AVec<uint>> tab;
  std::vector<int> tb;
  std::vector<uint> map, run, mctr, mht[BK_MAXM];
  std::vector<short> ms;         // by context, the st of its map's and run's entries, a run's by the expected bit
  AVec<int> w[BK_SETS+1], grad[BK_SETS+1];     // the weights, w[S] the second layer's, and the epoch's gradients
  AVec<int> X, X2;               // the layers' inputs by record and bit
  std::vector<uint> cnt[BK_SETS+1];
  std::vector<word> apm[3];
  std::vector<BLane> L;
  std::vector<BRec> U;           // the epoch's records, by lane and byte
  AVec<BCRec> CR;                // by context, lane and byte
  const Tree& tree;              // the alphabet's bit tree: which bits are coded
  const NetInt* net;             // the network, or none
  std::vector<NetLane> ns;       // its lane states
  word* dump = 0;                // cost mode: the bank's p of every coded bit
  bool prog = true;              // counts its bytes on the progress line
  // an update job's scratch: the slots the epoch touched, found by a hash
  struct Ent { uint ix, key, tag, hits, at; ALIGN(64) uint e[16]; };
  struct Scr { std::vector<word> hash; std::vector<uint> ac; std::vector<int> tl; AVec<Ent> en; };
  std::vector<Scr> sc;

  Bank(const BankCfg& cfg, uint nn, const Tree& tr, const NetInt* nt = 0) : c(cfg), n(nn), cs(cfg.csize), nl(int(NChunks(nn, cfg.csize))), K(int(cfg.ctx.size())), B(cfg.B),
      KP(MixInputs(K)), S(cfg.R ? 5 : 4), tree(tr), net(nt) {
    for( int k = 0; k<K; k++ ) {
      cx.push_back(ParseCtx(c.ctx[k]));
      for( int j = 0; j<3; j++ ) if( cx[k].f[j]==F_I && cx[k].m[j]>>16 ) need_i2 = 1;
      tb.push_back(TabBits(c, k, nl));
    }
    tab.resize(K);
    for( int k = 0; k<K; k++ ) tab[k].resize(size_t(16)<<tb[k], false);   // zeroed by Run's threads
    // the initial models; bank_cl.inc's bk_init has the same
    map.resize(size_t(K)*BK_MAPN);
    for( size_t j = 0; j<map.size(); j++ ) map[j] = uint(Tb().sq[ST_FLIM+int(j%40)*4096/40+51-2048])<<16;
    run.assign(size_t(K)*BK_RUNN, 5u<<29);                 // 0.625
    mctr.assign(BK_MAXM*BK_MATN, 3u<<30);                  // 0.75
    // no use, no run: 0
    ms.assign(size_t(K)*MS_N, 0);
    for( int k = 0; k<K; k++ ) {
      for( int j = 0; j<BK_MAPN; j++ ) if( (j/40)%16 ) SetMap(k, j);
      for( int j = 8; j<BK_RUNN; j++ ) SetRun(k, j);
    }
    for( auto& m : mht ) m.assign(size_t(1)<<BK_MHB, 0);
    for( int s = 0; s<S; s++ ) {
      const int rows = SetRows(s);
      w[s].resize(size_t(rows)*KP);
      for( int q = 0; q<rows; q++ ) for( int k = 0; k<2*K+BK_MAXM; k++ ) w[s][size_t(q)*KP+k] = int((5ll<<27)/(2*K));
      cnt[s].assign(rows, 0);
    }
    w[S].resize(256*16);                         // the second layer, by the partial byte
    for( int q = 0; q<256; q++ ) for( int s = 0; s<S; s++ ) w[S][q*16+s] = (1<<28)/S;
    cnt[S].assign(256, 0);
    for( int s = 0; s<=S; s++ ) grad[s].resize(w[s].n);
    const size_t nr = size_t(nl)*B;
    X.resize(nr*8*KP);
    X2.resize(nr*8*16);
    const int an[3] = {256, 65536, 65536};
    word row[33];
    for( int j = 0; j<33; j++ ) row[j] = Tb().sq[ST_FLIM+Clip((j-16)*128, ST_LIM)];
    for( int a = 0; a<3; a++ ) { apm[a].resize(size_t(an[a])*33); for( int i = 0; i<an[a]; i++ ) memcpy(&apm[a][size_t(i)*33], row, sizeof(row)); }
    L.resize(nl);                                // all zeros
    for( int b = 0; b<nl; b++ ) L[b].F[F_LANE] = uint(b)+1;
    if( need_i2 ) for( auto& l : L ) l.i2.assign(65536, 0);
    U.resize(nr);
    CR.resize(nr*K);
    if( net ) { ns.resize(nl); for( auto& z : ns ) net->Start(z); }
    sc.resize(Jobs());
  }

  // weight sets, selected by: the partial byte; order 1; the confidence of
  // contexts 2-6; order 2; the byte a record back
  static int SetRows(int s) { return s==0 ? 256 : s==2 ? 1024 : 2048; }
  // the bytes of lane b (no uint overflow for any n)
  uint Len(int b) const { return std::min(cs, n-uint(b)*cs); }

  // lane b's fields and contexts for its byte at step t of the epoch from
  // t0 (position i, byte u of the epoch)
  void Contexts(int b, const byte* d, uint i, uint t, uint t0) {
    BLane& l = L[b];
    uint* F = l.F;
    BRec& R = U[size_t(b)*B+(t-t0)];
    if( t ) {
      const uint ch = d[i-1], lc = ch>='A' && ch<='Z' ? ch+32 : ch;
      F[F_B5] = (F[F_B5]<<8)|(F[F_B1]>>24);
      F[F_B1] = (F[F_B1]<<8)|ch;
      uint wl = F[F_CL]>>8;
      if( (lc>='a' && lc<='z') || ch>=128 ) { F[F_W0] = bk_word(F[F_W0], lc); if( wl<15 ) wl++; }
      else { if( F[F_W0] ) { F[F_W2] = F[F_W1]; F[F_W1] = F[F_W0]; } F[F_W0] = wl = 0; }
      if( ch==10 ) l.ls = t;
      F[F_CL] = std::min<uint>(t-l.ls, 255)|(wl<<8);
      const uint b2 = (F[F_B1]>>8)&255;
      if( t>1 ) l.i1[b2] = word((l.i1[b2]<<8)|ch);
      F[F_I] = l.i1[ch];
      if( need_i2 ) {
        if( t>2 ) { word& a = l.i2[(F[F_B1]>>8)&0xFFFF]; a = word((a<<8)|ch); }
        F[F_I] |= uint(l.i2[F[F_B1]&0xFFFF])<<16;
      }
    }
    if( c.R ) {
      auto By = [&](uint j) -> uint { return t>=j ? d[i-j] : 0; };
      F[F_R] = By(c.R)|(By(c.R-1)<<8)|(By(c.R+1)<<16)|(By(2*c.R)<<24);
      F[F_RP] = By(3*c.R)|((i%c.R)<<8);
    }
    for( int k = 0; k<K; k++ ) {
      const BCtx& x = cx[k];
      const uint h = bk_fin(bk_mix(bk_mix(bk_mix(x.seed, F[x.f[0]]&x.m[0]), F[x.f[1]]&x.m[1]), F[x.f[2]]&x.m[2]));
      Cr(k, b, t-t0).h[0] = h;
      __builtin_prefetch(&tab[k][size_t(h>>(32-tb[k]))*16]);
    }
    // matches: they point at bytes this lane knows: any lane's before the
    // epoch, its own before t
    for( int m = 0; m<BK_MAXM; m++ ) {
      uint& len = l.mlen[m];
      if( t ) {
        const uint ch = d[i-1];
        if( len ) { if( d[l.mb[m]+l.mt[m]]==ch ) { l.mt[m]++; if( len<400 ) len++; } else len = 0; }
        if( !len && l.cand[m] ) {                          // looked up a byte ago
          const uint q = l.cand[m]-1, qt = q/uint(nl), qp = q%uint(nl)*cs+qt;      // where that byte would be
          uint z = 0;
          while( z<16 && z<=qt && z<t && d[qp-z]==d[i-1-z] ) z++;
          if( z>=BK_ML[m] ) { len = z; l.mt[m] = qt+1; l.mb[m] = qp-qt; }
        }
        if( len && (l.mt[m]>=cs || l.mb[m]+l.mt[m]>=n || (l.mt[m]>=t0 && (l.mb[m]!=i-t || l.mt[m]>=t))) ) len = 0;
      }
      R.mh[m] = ~0u;
      l.cand[m] = 0;
      if( t>=BK_ML[m] ) {
        uint x = bk_mix(uint(m), F[F_B1]);
        if( BK_ML[m]==8 ) x = bk_mix(x, F[F_B5]);
        x = bk_mhash(x)>>(32-BK_MHB);
        R.mh[m] = x;
        if( !len ) l.cand[m] = mht[m][x];
      }
    }
  }
  INLINE BCRec& Cr(int k, int b, uint u) { return CR[(size_t(k)*nl+b)*B+u]; }

  // the slot of hash h in context k's table: found, or the less used of its
  // two places, to be replaced
  static INLINE uint Uses(const uint* s) { return s[0] ? (s[1]>>2)&1023 : 0; }
  INLINE const uint* Find(int k, uint h, uint& at) const {
    ALIGN(64) static const uint zero[16] = {};
    const uint tag = bk_tag(h), ix = h>>(32-tb[k]);
    const uint* t = tab[k].p;
    const uint* s = t+size_t(ix)*16;
    if( (s[0]>>16)==tag ) { at = ix|1u<<31; return s; }
    const uint* q = t+size_t(ix^1)*16;
    if( (q[0]>>16)==tag ) { at = (ix^1)|1u<<31; return q; }
    at = Uses(q)<Uses(s) ? ix^1 : ix;
    return zero;
  }

  static INLINE int StP(uint p32) { return Tb().st[p32>>20]; }
  enum { MS_N = BK_MAPN+2*BK_RUNN };
  INLINE void SetMap(int k, int j) { ms[size_t(k)*MS_N+j] = short(StP(map[size_t(k)*BK_MAPN+j])); }
  INLINE void SetRun(int k, int j) {
    const int v = StP(run[size_t(k)*BK_RUNN+j]);
    short* p = &ms[size_t(k)*MS_N+BK_MAPN+j*2];
    p[0] = short(-v); p[1] = short(v);
  }

  // codes four bits of lane b; half 0 or 1.  y: the byte (encoding)
  template <int MODE> void Half(int b, const byte* d, uint i, uint u, int half, int y) {
    BLane& l = L[b];
    BRec& R = U[size_t(b)*B+u];
    const BTabs& T = Tb();
    const uint* sp[BK_MAXC];
    BCRec* cr[BK_MAXC];
    uint way[BK_MAXC], re[BK_MAXC], sn[BK_MAXC]; // the runs: the nodes on the symbol's way, the entries, its bits
    const uint c4 = uint(l.c0)&15;
    for( int k = 0; k<K; k++ ) {
      BCRec& q = Cr(k, b, u);
      cr[k] = &q;
      sp[k] = Find(k, q.h[half], q.ix[half]);
      if( !half ) q.ru = word(sp[k][0]);
      const uint sy = uint(q.ru>>8), rn = std::min<uint>(q.ru&255, 63), s = 16|(half ? sy&15 : sy>>4);
      way[k] = rn && (!half || (sy>>4)==c4) ? (1u<<1)|(1u<<(s>>3))|(1u<<(s>>2))|(1u<<(s>>1)) : 0;
      re[k] = (rn*8+uint(half)*4)*2; sn[k] = s;
    }
    const int c1 = l.F[F_B1]&255, c2 = (l.F[F_B1]>>8)&255, rc = l.F[F_R]&255;
    int nd = 1;
    for( int bt = half*4; bt<half*4+4; bt++ ) {
      const int c0 = l.c0;
      // a bit forced by the alphabet is not coded, but the models still
      // learn from it: they predict the coded bits better (book1: -0.6%)
      const int forced = tree.id[c0]<0 ? (MODE==2 ? std::max(0, int(tree.force[c0])) : (y>>(7-bt))&1) : -1;
      const size_t xr = (size_t(b)*B+u)*8+bt;
      int* x = &X[xr*KP];
      const uint dd = uint(bt)&3;
      uint en[BK_MAXC];
      const short* mp = ms.data();
      for( int k = 0; k<K; k++, mp += MS_N ) {
        const uint v = sp[k][nd], e = uint(T.nq[v&1023])+T.pq[v>>20];
        const uint q = (0-((way[k]>>nd)&1))&(re[k]+dd*2+((sn[k]>>(3-dd))&1));
        x[2*k] = int(uint(mp[e&4095])<<16);
        x[2*k+1] = int(uint(mp[BK_MAPN+q])<<16);
        cr[k]->m[bt] = word(e); cr[k]->r[bt] = word(q);
        en[k] = e;
      }
      int cf = 0;
      for( int k = 1; k<6; k++ ) cf = cf*4+int((en[k]>>12)&3);
      for( int m = 0; m<BK_MAXM; m++ ) {
        int r = 0;
        R.xi[m][bt] = -1;
        if( l.mlen[m] ) {
          const int sy = d[l.mb[m]+l.mt[m]];
          if( ((sy|256)>>(8-bt))==c0 ) {
            const int eb = (sy>>(7-bt))&1, q = int(bk_mlq(l.mlen[m]))*8+bt;
            R.xi[m][bt] = short(q*2+eb);
            r = StP(mctr[m*BK_MATN+q]);
            if( !eb ) r = -r;
          }
        }
        x[2*K+m] = int(uint(r)<<16);
      }
      x[2*K+BK_MAXM] = 77<<16;
      const int sel[BK_SETS] = {c0, c1*8+bt, cf, c2*8+bt, rc*8+bt};
      int* x2 = &X2[xr*16];
      for( int s = 0; s<S; s++ ) {
        R.se[s][bt] = sel[s];
        const int o = Clip(BDot(x, &w[s][size_t(sel[s])*KP], KP)>>12, ST_LIM);
        x2[s] = int(uint(o)<<16);
        R.se[s][8+bt] = T.sq[ST_FLIM+o];
      }
      x2[S] = 77<<16;
      const int o = Clip(BDot(x2, &w[S][size_t(c0)*16], 16)>>12, ST_FLIM);
      const int pm = T.sq[ST_FLIM+o];
      R.se[S][bt] = c0;
      R.se[S][8+bt] = pm;
      // three adaptive maps of the final probability
      const int oc = Clip(o, ST_LIM)+2048, j = oc>>7, fr = oc&127;
      const uint ah[3] = {uint(c0), uint(c1<<8|c0), bk_ah2(uint(c1<<8|c2), uint(c0))};
      int q = 0;
      for( int a = 0; a<3; a++ ) {
        const uint id = ah[a]*33+uint(j);
        q += int((apm[a][id]*uint(128-fr)+apm[a][id+1]*uint(fr))>>7);
        R.ai[a][bt] = int(id+(fr>>6));
      }
      int p = (pm*2+q)/5;
      p = std::min(65535-3, std::max(4, p));
      if( forced<0 ) {
        if( dump ) dump[size_t(i)*8+bt] = word(p);
        if( net ) p = T.sq[ST_FLIM+NetInt::Final(T.st[p>>4], ns[b].g, net->Node(ns[b], tree.id[c0]))];
      }
      int bit = 0;
      if( forced>=0 ) bit = forced;
      else if( MODE==2 ) bit = l.dec.Code(uint(p));
      else {
        bit = (y>>(7-bt))&1;
        if( MODE==1 ) l.enc.Code(bit, uint(p));
        else l.cost -= log2((bit ? p : 65536-p)*(1.0/65536));
      }
      l.c0 = c0*2+bit;
      nd = nd*2+bit;
    }
    if( half ) R.y = byte(l.c0);
    else for( int k = 0; k<K; k++ ) {
      const uint g = bk_h2(cr[k]->h[0], uint(l.c0));
      cr[k]->h[1] = g;
      __builtin_prefetch(&tab[k][size_t(g>>(32-tb[k]))*16]);
    }
  }

  // update jobs: contexts, matches, weight sets with the second layer, the
  // final maps
  int Jobs() const { return K+BK_MAXM+S+1+3; }
  void Job(int q) {
    const int nr = nl*B;
    Scr& z = sc[q];
    if( q<K ) { CtxJob(q, z); return; }
    q -= K;
    if( q<BK_MAXM ) {
      if( z.ac.empty() ) z.ac.assign(BK_MATN, 0);
      for( int r = 0; r<nr; r++ ) if( U[r].live ) {
        const BRec& R = U[r];
        for( int bt = 0; bt<8; bt++ ) if( R.xi[q][bt]>=0 ) z.ac[R.xi[q][bt]>>1] += 1+(uint(((R.y>>(7-bt))&1)==(R.xi[q][bt]&1))<<16);
        if( R.mh[q]!=~0u ) { uint& a = mht[q][R.mh[q]]; a = std::max(a, R.pos); }
      }
      for( int j = 0; j<BK_MATN; j++ ) if( z.ac[j] ) { uint& a = mctr[q*BK_MATN+j]; a = bk_map(a, z.ac[j]); z.ac[j] = 0; }
      return;
    }
    q -= BK_MAXM;
    if( q<=S ) {                                 // weights: the epoch's gradients, then a step a row
      const int kp = q==S ? 16 : KP;
      const uint lr = uint(q==S ? c.lr2 : c.lr);
      const int* x = q==S ? X2.p : X.p;
      int* g = grad[q].p;
      uint* cn = cnt[q].data();
      z.tl.clear();
      for( int r = 0; r<nr; r++ ) if( U[r].live ) {
        const BRec& R = U[r];
        if( r+1<nr ) for( int bt = 0; bt<8; bt++ ) {       // the next record's rows
          const char* p = (const char*)(g+size_t(U[r+1].se[q][bt])*kp);
          for( int o = 0; o<kp*4; o += 64 ) __builtin_prefetch(p+o, 1);
        }
        for( int bt = 0; bt<8; bt++ ) {
          const int id = R.se[q][bt], bit = (R.y>>(7-bt))&1;
          int e = (bit<<16)-R.se[q][8+bt];
          if( !cn[id]++ ) z.tl.push_back(id);
          if( q==S || BLearn(c, R.pos, bt, e) ) BGrad(x+(size_t(r)*8+bt)*kp, g+size_t(id)*kp, e, kp);
        }
      }
      for( int id : z.tl ) {
        const uint u = cn[id], sh = bk_isqs(u);
        BStep(g+size_t(id)*kp, w[q].p+size_t(id)*kp, bk_wrate(Tb().isq[u>>(2*sh)], sh, lr), kp);
        cn[id] = 0;
      }
      return;
    }
    q -= S+1;
    if( z.ac.empty() ) z.ac.assign(apm[q].size(), 0);
    z.tl.clear();
    for( int r = 0; r<nr; r++ ) if( U[r].live ) for( int bt = 0; bt<8; bt++ ) {
      const int e = U[r].ai[q][bt];
      if( !z.ac[e] ) z.tl.push_back(e);
      z.ac[e] += 1+(uint((U[r].y>>(7-bt))&1)<<16);
    }
    for( int e : z.tl ) { apm[q][e] = word(bk_apm(apm[q][e], z.ac[e])); z.ac[e] = 0; }
  }

  // context k: its map and runs, then the slots
  void CtxJob(int k, Scr& z) {
    const int nr = nl*B;
    uint* tp = tab[k].p;
    const BCRec* cr = &Cr(k, 0, 0);
    if( z.ac.empty() ) {
      z.ac.assign(BK_MAPN+BK_RUNN, 0);
      z.hash.assign(size_t(4)<<ilog2up(nr), 0);
      z.en.resize(size_t(nr)*2, false);
    }
    const int hb = 32-ilog2up(z.hash.size());
    const uint hm = uint(z.hash.size())-1;
    uint* ac = z.ac.data();
    int ne = 0;
    for( int r = 0; r<nr; r++ ) {
      if( r+8<nr ) { const BCRec& f = cr[r+8]; __builtin_prefetch(tp+size_t(f.ix[0]<<1>>1)*16, 1); __builtin_prefetch(tp+size_t(f.ix[1]<<1>>1)*16, 1); }
      if( !U[r].live ) continue;
      const uint y = U[r].y;
      const BCRec& R = cr[r];
      for( int hf = 0; hf<2; hf++ ) {
        const uint ix = R.ix[hf]<<1>>1, hit = R.ix[hf]>>31;
        uint p = (ix*0x9E3779B1u)>>hb;
        while( z.hash[p] && z.en[z.hash[p]-1].ix!=ix ) p = (p+1)&hm;
        if( !z.hash[p] ) { Ent& e = z.en[ne++]; z.hash[p] = word(ne); e.ix = ix; e.at = p; e.key = e.hits = 0; }
        Ent& e = z.en[z.hash[p]-1];
        // records found in the table win over new ones, then the later
        const uint key = Key(hit, r, hf, y);
        if( key>e.key ) { e.key = key; e.tag = bk_tag(R.h[hf]); }
        if( hit ) for( uint j = 3, v = 16|(hf ? y&15 : y>>4); j<4; j-- ) {
          const uint nd = v>>(j+1), a = 1+(((v>>j)&1)<<16);
          e.e[nd] = (e.hits>>nd)&1 ? e.e[nd]+a : a;
          e.hits |= 1u<<nd;
        }
      }
      for( int bt = 0; bt<8; bt++ ) {              // 0 is no run
        const uint bit = (y>>(7-bt))&1;
        ac[R.m[bt]&4095] += (R.m[bt]>>15)*(1+(bit<<16));
        ac[BK_MAPN+(R.r[bt]>>1)] += 1+(uint(bit==(R.r[bt]&1u))<<16);
      }
    }
    ac[BK_MAPN] = 0;                               // no run
    for( int j = 0; j<BK_MAPN; j++ ) if( ac[j] ) { uint& a = map[size_t(k)*BK_MAPN+j]; a = bk_map(a, ac[j]); ac[j] = 0; SetMap(k, j); }
    for( int j = 0; j<BK_RUNN; j++ ) if( ac[BK_MAPN+j] ) { uint& a = run[size_t(k)*BK_RUNN+j]; a = bk_map(a, ac[BK_MAPN+j]); ac[BK_MAPN+j] = 0; SetRun(k, j); }
    for( int j = 0; j<ne; j++ ) {
      if( j+8<ne ) __builtin_prefetch(tp+size_t(z.en[j+8].ix)*16, 1);
      const Ent& e = z.en[j];
      uint* s = tp+size_t(e.ix)*16;
      const uint y = e.key&255, hf = (e.key>>8)&1;
      z.hash[e.at] = 0;
      if( e.key>>30 ) {
        for( uint m = e.hits; m; m &= m-1 ) { const int nd = __builtin_ctz(m); s[nd] = bk_node(s[nd], e.e[nd]); }
        if( !hf ) s[0] = SlotRun(s[0], y);
      } else NewSlot(s, e.tag, hf, y);
    }
  }
  // a record's number for the slot it touches: found, the byte's place in
  // the epoch, the lane, the half; its symbol
  INLINE uint Key(uint hit, int r, int hf, uint y) const { return (hit<<30)|(1u<<29)|(uint((r%B)*nl+r/B)<<9)|(uint(hf)<<8)|y; }
  // word 0 of a slot after symbol y: check, last symbol, its run
  static INLINE uint SlotRun(uint s, uint y) {
    const uint r = s&0xFFFF;
    return (s&0xFFFF0000u)|((r&255) && (r>>8)==y ? ((r&255)<255 ? r+1 : r) : (y<<8|1));
  }
  static INLINE void NewSlot(uint* s, uint tag, uint hf, uint y) {
    s[0] = (tag<<16)|(hf ? 0 : y<<8|1);
    for( int j = 1; j<16; j++ ) s[j] = NODE_INIT;
    for( uint j = 3, v = 16|(hf ? y&15 : y>>4); j<4; j-- ) s[v>>(j+1)] = bk_node(NODE_INIT, 1+(((v>>j)&1)<<16));
  }

  // the nt threads of a Run: its barrier, the next job and the next chunk
  // of lanes
  struct Team {
    explicit Team(int k) : bar(k) {}
    SpinBarrier bar;
    alignas(64) std::atomic<int> cj{0};
    alignas(64) std::atomic<int> cl{0};
  };
  // MODE 0: the cost only, 1 encodes, 2 decodes (writing d)
  template <int MODE> void Run(byte* d, Pool& pool, int nt, uint steps = ~0u) {
    Team tm(nt);
    if( nt==1 ) Member<MODE>(d, tm, 0, steps); else pool.Run(nt, [&](int j, int) { Member<MODE>(d, tm, j, steps); });
  }
  // thread j of team tm in Run (all its threads running at once)
  template <int MODE> void Member(byte* d, Team& tm, int j, uint steps) {
    steps = std::min(steps, Len(0));
    const int nj = Jobs(), nt = tm.bar.n;
    SpinBarrier& bar = tm.bar;
    std::atomic<int>& cj = tm.cj;
    std::atomic<int>& cl = tm.cl;
    // lanes go to whichever thread is free, a chunk at a time (the
    // predictions read nothing a lane writes); the jobs likewise
    const int LC = 8, nc = (nl+LC-1)/LC;
    {
      // the tables (up to 1 GiB), each zeroed by all the threads
      for( auto& x : tab ) { const size_t a = x.n*j/nt, z = x.n*(j+1)/nt; memset(x.p+a, 0, (z-a)*sizeof(uint)); }
      bar.Wait();
      for( uint t0 = 0, eb = 0; t0<steps; t0 += eb ) {
        eb = bk_epoch(t0, uint(B));
        if( j==0 ) cj = 0;                       // no thread claims jobs until the next barrier
        for( int q; (q = cl.fetch_add(1, std::memory_order_relaxed))<nc; ) {
          const int a = q*LC, z = std::min(nl, a+LC);
          for( int b = a; b<z; b++ ) for( int u = 0; u<B; u++ ) U[size_t(b)*B+u].live = uint(u)<eb && t0+u<Len(b);
          for( uint u = 0; u<eb; u++ ) {
            const uint t = t0+u;
            NetLane* sl[LC];
            int sy[LC], lv[LC], nb = 0;
            for( int b = a; b<z; b++ ) if( t<Len(b) ) {
              lv[nb++] = b;
              L[b].c0 = 1;
              U[size_t(b)*B+u].pos = t*uint(nl)+uint(b)+1;
              Contexts(b, d, uint(b)*cs+t, t, t0);
            }
            for( int hf = 0; hf<2; hf++ ) for( int k = 0; k<nb; k++ ) {
              const uint i = uint(lv[k])*cs+t;
              Half<MODE>(lv[k], d, i, u, hf, MODE==2 ? 0 : d[i]);
            }
            for( int k = 0; k<nb; k++ ) {
              const uint i = uint(lv[k])*cs+t;
              if( MODE==2 ) d[i] = byte(L[lv[k]].c0);
              if( net ) { sl[k] = &ns[lv[k]]; sy[k] = tree.sym[d[i]]; }
            }
            if( net ) net->StepN(sl, sy, nb);
          }
        }
        bar.Wait();
        if( j==0 ) cl = 0;                       // no thread claims lanes until the next barrier
        for( int q; (q = cj.fetch_add(1, std::memory_order_relaxed))<nj; ) Job(q);
        bar.Wait();
        if( j==0 && prog ) g_prog.Add(StepBytes(n, cs, t0+eb)-StepBytes(n, cs, t0));
      }
    }
  }
  double Cost() const { double s = 0; for( auto& l : L ) s += l.cost; return s; }
};
