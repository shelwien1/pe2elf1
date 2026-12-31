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

constexpr int BK_MAXC = 32, BK_MAXM = 3, BK_LMB = 12, BK_SETS = 5, BK_MAXB = 16, BK_MHB = 18, BK_MAPN = 2560, BK_RUNN = 512, BK_MATN = 36*8;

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
  bool wide = true;              // BRule's; false: an older archive, without the flag
};

// What keeps the sums of an epoch in their integers.  An entry of a context's
// map, or a row of the third weight set, may be used for every bit of an
// epoch: the map's counts have 32 bits each.  A gradient is less than 2^19 as
// it is, so a row's may be 4096<<s of them, each shifted by s more.  Weights
// stay within +-4.0, where the sums of the products fit 32 bits with up to 30
// contexts too (trained on text or code they are below 1.6).  Not wide:
// everything wraps around, as in the archives without the flag
struct BRule {
  bool wide;
  int s1 = 0, s2 = 0;            // the shifts: s2 the third weight set's, s1 all others'
  int lim = 0;                   // the weights' limit, 0: none
  BRule(const BankCfg& c, uint lanes) : wide(c.wide) {
    if( !wide ) return;
    const uint n = lanes*uint(c.B);
    while( (4096u<<s1)<n ) s1++;
    while( (4096u<<s2)<n*8 ) s2++;
    lim = (1<<30)-1;
  }
  int Shift(int s) const { return s==2 ? s2 : s1; }
};

// a use and its one share 32 bits in the counters by the bit's place, which
// have at most one use a byte of the epoch
static_assert(BK_MAXLANES*BK_MAXB<65536, "the packed counts need more than 16 bits");

// whether the bit bt of the byte at pos (t*lanes+lane+1), one with a small
// error, is the one in 2^gn that the first layer learns from
static INLINE bool BSample(int gn, uint pos, uint bt) { return !((pos*0x9E3779B1u+bt*0x85EBCA6Bu)>>(32-gn)); }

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
// the mixer's inputs: each context's map and run, the matches, the bias; padded.
// In pairs: K of the contexts', the first two matches', the bias (77) and
// the lane's match
static int MixInputs(int K) { return (2*K+BK_MAXM+1+15)&~15; }

static const uint NODE_INIT = 1u<<31;
static const uint BK_ML[BK_MAXM] = {4, 8, 4};    // the bytes a match starts from
// Matches 0 and 1 look up tables of all lanes' bytes before the epoch
// (BK_MHB bits, by the last 4 and 8 bytes); match 2, the lane's, a table of
// its own bytes (BK_LMB bits a lane, by the last 4), updated at every byte

// ---------------------------------------------------------------------------
// What the bytes alone decide: the lanes' fields and their matches
// ---------------------------------------------------------------------------
struct BLane {
  uint F[F_N];                   // the fields
  uint ls;                       // the line's start
  uint mlen[BK_MAXM], mt[BK_MAXM], mb[BK_MAXM];   // a match: its length, the step and the lane's start it points to
  uint cand[BK_MAXM];            // where one may start, once the next byte agrees
  uint i20;                      // BFront::After of two zeros
  word i1[256];
};

struct BFront {
  const uint n, cs, R;
  const int nl;
  std::vector<BLane> L;
  bool i2 = false;               // some context uses i2
  int i2b = 0;                   // log2 of a lane's part of
  AVec<uint> i2t;                // a hash table by lane: two bytes<<16 | the two that followed them last
  std::vector<uint> mctr, mht[2], lmt;   // the matches' counters; the tables of all lanes; the lanes' own (lane<<BK_LMB | hash: the step)

  BFront(uint nn, uint csize, uint rec) : n(nn), cs(csize), R(rec), nl(int(NChunks(nn, csize))) {}
  // the bytes of lane b (no uint overflow for any n)
  uint Len(int b) const { return std::min(cs, n-uint(b)*cs); }
  static INLINE int StP(uint p32) { return Tb().st[p32>>20]; }

  void Start(bool need_i2, uint steps) {
    L.assign(nl, BLane());
    for( int b = 0; b<nl; b++ ) L[b].F[F_LANE] = uint(b)+1;
    i2 = need_i2;
    if( i2 ) {                                   // at most half full, or a direct table
      i2b = std::min(16, ilog2up(qword(steps)*2));
      const size_t k = size_t(nl)<<i2b;
      if( i2t.n<k ) i2t.resize(k, false);
      memset(i2t.p, 0, k*sizeof(uint));
    }
    mctr.assign(BK_MAXM*BK_MATN, 3u<<30);        // 0.75
    for( auto& m : mht ) m.assign(size_t(1)<<BK_MHB, 0);
    lmt.assign(size_t(nl)<<BK_LMB, 0);
  }
  INLINE uint& After(int b, uint key) {
    if( !key ) return L[b].i20;
    uint* t = &i2t[size_t(b)<<i2b];
    const uint m = (1u<<i2b)-1;
    uint p = i2b==16 ? key : (key*0x9E3779B1u)>>(32-i2b);
    while( t[p] && (t[p]>>16)!=key ) p = (p+1)&m;
    return t[p];
  }

  // lane b's fields for its byte at step t (position i)
  INLINE void Fields(int b, const byte* d, uint i, uint t) {
    BLane& l = L[b];
    uint* F = l.F;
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
      if( i2 ) {
        if( t>2 ) { const uint k = (F[F_B1]>>8)&0xFFFF; uint& a = After(b, k); a = k<<16|((a<<8|ch)&0xFFFF); }
        F[F_I] |= After(b, F[F_B1]&0xFFFF)<<16;
      }
    }
    if( R ) {
      auto By = [&](uint j) -> uint { return t>=j ? d[i-j] : 0; };
      F[F_R] = By(R)|(By(R-1)<<8)|(By(R+1)<<16)|(By(2*R)<<24);
      F[F_RP] = By(3*R)|((i%R)<<8);
    }
  }
  // its matches, in an epoch from t0: they point at bytes the lane knows,
  // any lane's before the epoch, its own before t.  h: where the match
  // tables of all lanes get this byte (~0: none; the lane's own table gets
  // it here)
  INLINE void Match(int b, const byte* d, uint i, uint t, uint t0, uint* h) {
    BLane& l = L[b];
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
      h[m] = ~0u;
      l.cand[m] = 0;
      if( t>=BK_ML[m] ) {
        uint x = bk_mix(uint(m), l.F[F_B1]);
        if( BK_ML[m]==8 ) x = bk_mix(x, l.F[F_B5]);
        if( m==2 ) {
          uint& p = lmt[(size_t(b)<<BK_LMB)+(bk_mhash(x)>>(32-BK_LMB))];
          if( !len && p ) l.cand[m] = p*uint(nl)+uint(b)+1;
          p = t;
          continue;
        }
        x = bk_mhash(x)>>(32-BK_MHB);
        h[m] = x;
        if( !len ) l.cand[m] = mht[m][x];
      }
    }
  }
};

// ---------------------------------------------------------------------------
// A context's models: the slots, its map and its runs
// ---------------------------------------------------------------------------
struct BModel {
  BCtx x;
  int tb = 0;                    // log2 of the slots
  AVec<uint> tab;
  uint map[BK_MAPN], run[BK_RUNN];
  short ms[BK_MAPN+2*BK_RUNN];   // the st of the map's and of the run's entries, a run's by the expected bit

  // the initial models; bank_cl.inc's bk_init has the same
  void Init(int pool, int bits) {
    x = ParseCtx(pool);
    tb = bits;
    if( tab.n<size_t(16)<<tb ) tab.resize(size_t(16)<<tb, false);
    memset(tab.p, 0, size_t(64)<<tb);
    memset(ms, 0, sizeof(ms));                   // no use, no run: 0
    for( int j = 0; j<BK_MAPN; j++ ) { map[j] = uint(Tb().sq[ST_FLIM+int(j%40)*4096/40+51-2048])<<16; if( (j/40)%16 ) SetMap(j); }
    for( int j = 0; j<BK_RUNN; j++ ) { run[j] = 5u<<29; if( j>=8 ) SetRun(j); }     // 0.625
  }
  static bool UsesI2(int pool) { const BCtx c = ParseCtx(pool); for( int j = 0; j<3; j++ ) if( c.f[j]==F_I && c.m[j]>>16 ) return true; return false; }
  void SetMap(int j) { ms[j] = short(BFront::StP(map[j])); }
  void SetRun(int j) { const int v = BFront::StP(run[j]); ms[BK_MAPN+j*2] = short(-v); ms[BK_MAPN+j*2+1] = short(v); }

  // the slot of hash h: found (at: |1<<31), or the less used of its two
  // places, to be replaced
  static INLINE uint Uses(const uint* s) { return s[0] ? (s[1]>>2)&1023 : 0; }
  INLINE const uint* Find(uint h, uint& at) const {
    ALIGN(64) static const uint zero[16] = {};
    const uint tag = bk_tag(h), ix = h>>(32-tb);
    const uint* t = tab.p;
    const uint* s = t+size_t(ix)*16;
    if( (s[0]>>16)==tag ) { at = ix|1u<<31; return s; }
    const uint* q = t+size_t(ix^1)*16;
    if( (q[0]>>16)==tag ) { at = (ix^1)|1u<<31; return q; }
    at = Uses(q)<Uses(s) ? ix^1 : ix;
    return zero;
  }
  // the map and the runs learn from their uses, ac
  void Learn(qword* ac, bool wide) {
    ac[BK_MAPN] = 0;                             // no run
    auto bk_map = [wide](uint v, qword a) {
      uint n = uint(a), e = uint(a>>32);
      if( !wide ) { e = n+(e<<16); n = e&0xFFFF; e >>= 16; }
      return ::bk_map(v, n, e);
    };
    for( int j = 0; j<BK_MAPN; j++ ) if( ac[j] ) { map[j] = bk_map(map[j], ac[j]); ac[j] = 0; SetMap(j); }
    for( int j = 0; j<BK_RUNN; j++ ) if( ac[BK_MAPN+j] ) { run[j] = bk_map(run[j], ac[BK_MAPN+j]); ac[BK_MAPN+j] = 0; SetRun(j); }
  }
};

// The slots an epoch touched, each with its uses, found by a hash; every
// slot then learns once.  One that no record found is new: it goes to the
// record of the highest key.
struct SlotSum {
  struct Ent { uint ix, key, tag, use; };        // the slot; its last use (a found one before a new one); its uses
  std::vector<uint> hash, uses;                  // a use: the one before<<4 | its four bits
  std::vector<Ent> en;
  int sh = 0;
  uint ne = 0, nu = 0;

  void Start(size_t most) {
    const int b = ilog2up(most)+1;
    sh = 32-b;
    hash.assign(size_t(1)<<b, 0);
    if( en.size()<most ) { en.resize(most); uses.resize(most+1); }
    ne = nu = 0;
  }
  // at: the slot | 1<<31 if found; key: the byte's place, the half<<8 | the
  // symbol; h: the hash; v: the four bits
  INLINE void Add(uint at, uint key, uint h, uint v) {
    const uint ix = at<<1>>1, m = uint(hash.size())-1;
    uint p = (ix*0x9E3779B1u)>>sh;
    while( hash[p] && en[hash[p]-1].ix!=ix ) p = (p+1)&m;
    if( !hash[p] ) { en[ne] = {ix, 0, 0, 0}; hash[p] = ++ne; }
    Ent& e = en[hash[p]-1];
    key |= (at>>31)<<30;
    if( key>e.key ) { e.key = key; e.tag = bk_tag(h); }
    if( at>>31 ) { uses[++nu] = e.use<<4|v; e.use = nu; }
  }
  void Apply(uint* t) {
    for( uint j = 0; j<ne; j++ ) {
      if( j+8<ne ) __builtin_prefetch(t+size_t(en[j+8].ix)*16, 1);
      const Ent& e = en[j];
      uint* s = t+size_t(e.ix)*16;
      const uint y = e.key&255, hf = (e.key>>8)&1;
      if( !e.use ) {                             // new
        s[0] = (e.tag<<16)|(hf ? 0 : y<<8|1);
        for( int k = 1; k<16; k++ ) s[k] = NODE_INIT;
        for( uint k = 4, v = 16|(hf ? y&15 : y>>4); k>0; k-- ) s[v>>k] = bk_node(NODE_INIT, 1+(((v>>(k-1))&1)<<16));
        continue;
      }
      if( uses[e.use]>>4==0 ) for( uint k = 4, v = 16|(uses[e.use]&15); k>0; k-- ) s[v>>k] = bk_node(s[v>>k], 1+(((v>>(k-1))&1)<<16));
      else {
        uint a[16] = {};
        for( uint u = e.use; u; u = uses[u]>>4 ) for( uint k = 4, v = 16|(uses[u]&15); k>0; k-- ) a[v>>k] += 1+(((v>>(k-1))&1)<<16);
        for( int k = 1; k<16; k++ ) if( a[k] ) s[k] = bk_node(s[k], a[k]);
      }
      if( !hf ) {                                // the last symbol and its run
        const uint r = s[0]&0xFFFF;
        s[0] = (s[0]&0xFFFF0000u)|((r&255) && (r>>8)==y ? ((r&255)<255 ? r+1 : r) : (y<<8|1));
      }
    }
  }
};

// ---------------------------------------------------------------------------
// The bank
// ---------------------------------------------------------------------------
// What a context reads and learns depends on the data alone: not on the
// contexts beside it, not on the mixer.  So the encoder's search runs its
// configurations together, and a context they share runs once.  An epoch,
// with a barrier after each phase and the jobs of a phase to whichever
// thread is free:
//   the bytes known (the search, the encoder's pass)
//     the lanes' fields and matches                       by lanes
//     the slots of the epoch's bytes, the mixer's inputs  by context and lanes
//     the contexts learn                                  by context and slots
//     the mixers: costs, gradients                        by configuration and lanes
//     their steps, if a mixer's lanes were several jobs   by configuration and rows
//   decoding
//     all of a byte, a few lanes together                 by lanes
//     contexts and mixer learn                            by context and slots, by rows
struct Bank : BFront {
  const Tree& tree;              // the alphabet's bit tree: which bits are coded
  Pool& pool;
  const int B, S;                // an epoch's bytes; weight sets of the first layer
  bool prog = true;              // counts its bytes on the progress line
  const std::atomic<bool>* stop = 0;   // set: Decode and Costs end at the next epoch
  double went = 0;                     // the part of Costs' steps that were done then
  std::atomic<qword>* at = 0;          // where to tell how many bytes are done
  qword did = 0;
  bool halt = false;
  enum { ACN = BK_MAPN+BK_RUNN, APR = 33 };

  // weight sets, selected by: the partial byte; order 1; the confidence of
  // contexts 2-6; order 2; the byte a record back.  Their rows, one set
  // after another
  static int SetRows(int s) { return s==0 ? 256 : s==2 ? 1024 : 2048; }
  static uint Off(int s) { static const uint o[BK_SETS+1] = {0, 256, 2304, 3328, 5376, 7424}; return o[s]; }

  // a context in use and the epoch's records
  struct Ctx : BModel {
    int pool, bits;
    AVec<uint> h[2], ix[2];      // by record: the halves' hashes, their slots
    AVec<int> in;                // by record and bit: the mixer's inputs, the map's | the run's<<16
    AVec<qword> cl;              // by record: the confidence, a byte per bit
    AVec<qword> ac;              // the uses of the map's and the run's entries, the ones<<32, by job or thread
  };
  std::unique_ptr<Ctx> cx[BK_POOL];
  std::vector<Ctx*> use;

  // the epoch: its first step, its bytes, its records (lane*eb+byte: all
  // lanes but the last have the same length)
  uint t0 = 0, eb = 0, last = 0; // last: the last lane's bytes in it
  size_t nr = 0;
  AVec<uint> F[F_N];             // by record: the fields
  AVec<byte> Y;                  // the bytes
  AVec<uint> mh[BK_MAXM];        // where the match tables get it
  AVec<short> xi[BK_MAXM];       // by bit: the match entry used*2 + the expected bit
  AVec<int> mx, mx2;             // by bit: the pairs of the matches' inputs (0 and 1; the bias and 2)
  AVec<int> coded;               // by byte and bit: ~0 if the bit is coded
  uint C0[512], H[3][256];       // uses of a partial byte, of order 1, of order 2 and of the byte a record back

  // a configuration: its mixer.  A weight is 32 bits, of which the products
  // use the top half: v has those
  struct Cand {
    const BankCfg* c;
    int K, ng;                   // contexts; groups of 16 inputs: two a context, the matches, the bias
    int ci[BK_MAXC];             // its contexts, by place in use
    AVec<int> w;                 // the weights, rows of ng*16
    std::vector<u64> rv;         // by row of the first layer: RMSProp's V (bk_rv)
    AVec<short> v;
    ALIGN(64) int w2[256][16];   // the second layer, by the partial byte
    ALIGN(64) short v2[256][8];
    AVec<word> apm[3];           // the final maps
    AVec<uint> ev[3];            // their entries used in the epoch*2 + the bit, if several jobs share it
    std::vector<qword> pm;       // by lane: the product of its bits' probabilities, normalized to 64 bits,
    std::vector<uint> ps;        // and minus its exponent: the cost in bits
  };
  std::vector<std::unique_ptr<Cand>> cand;
  int m = 0;                     // configurations of this run
  int parts = 1, chunks = 1;     // jobs of lanes per configuration and per context
  int cuts = 1;                  // jobs a context or a mixer learns in
  word* dump = 0;                // the first configuration's p of every coded bit

  // a mixer's gradients in the epoch, of one job or thread; zeros between
  struct Sum {
    AVec<int> g;
    ALIGN(64) int g2[256][16];
    uint cf[1024];               // uses of the confidence's rows
    Sum() { memset(g2, 0, sizeof(g2)); memset(cf, 0, sizeof(cf)); }
  };
  std::vector<std::unique_ptr<Sum>> sum;
  struct Thr { SlotSum su; AVec<uint> ev[3], ac; std::vector<uint> tl; };
  std::vector<std::unique_ptr<Thr>> thr;

  // decoding
  byte* out = 0;
  const NetInt* net = 0;         // the network, or none
  std::vector<NetLane> ns;       // its lane states
  std::vector<Decoder> dec;

  Bank(uint nn, const BankCfg& c, const Tree& tr, Pool& p) : BFront(nn, c.csize, c.R), tree(tr), pool(p), B(c.B), S(c.R ? 5 : 4) {
    const size_t r = size_t(nl)*B;
    for( auto& f : F ) f.resize(r);
    for( int i = 0; i<BK_MAXM; i++ ) { mh[i].resize(r); xi[i].resize(r*8); }
    Y.resize(r); mx.resize(r*8); mx2.resize(r*8);
    for( int t = 0; t<pool.n_threads; t++ ) thr.emplace_back(new Thr);
    coded.resize(256*8);
    for( int y = 0; y<256; y++ ) for( int bt = 0; bt<8; bt++ ) coded[y*8+bt] = tree.id[(256|y)>>(8-bt)]>=0 ? ~0 : 0;
  }

  uint Live(int b) const { return b<nl-1 ? eb : last; }
  int Lane(int q, int of) const { return int(qword(nl)*q/of); }

  // --- the bytes known: lanes a..z-1 ---
  void Lanes(const byte* d, int a, int z) {
    for( int b = a; b<z; b++ ) for( uint u = 0, e = Live(b); u<e; u++ ) {
      const size_t r = size_t(b)*eb+u;
      const uint t = t0+u, i = uint(b)*cs+t, y = d[i];
      Fields(b, d, i, t);
      const BLane& l = L[b];
      for( int f = 0; f<F_N; f++ ) F[f][r] = l.F[f];
      uint h[BK_MAXM];
      Match(b, d, i, t, t0, h);
      Y[r] = byte(y);
      int* x = &mx[r*8];
      for( int bt = 0; bt<8; bt++ ) x[bt] = MatchIn(l, d, r, bt, (256|y)>>(8-bt), mx2[r*8+bt]);
      for( int k = 0; k<BK_MAXM; k++ ) mh[k][r] = h[k];
    }
  }
  // the matches' inputs for a bit, c0 the partial byte: pair 0 and 1; x2 the
  // bias and 2
  INLINE int MatchIn(const BLane& l, const byte* d, size_t r, int bt, uint c0, int& x2) {
    uint x = 0;
    x2 = 77;
    for( int q = 0; q<BK_MAXM; q++ ) {
      short& e = xi[q][r*8+bt];
      e = -1;
      if( !l.mlen[q] ) continue;
      const uint sy = d[l.mb[q]+l.mt[q]];
      if( (sy|256)>>(8-bt)!=c0 ) continue;
      const uint eb1 = (sy>>(7-bt))&1, j = bk_mlq(l.mlen[q])*8+uint(bt);
      e = short(j*2+eb1);
      const int v = StP(mctr[size_t(q)*BK_MATN+j]);
      if( q<2 ) x |= uint(word(eb1 ? v : -v))<<(16*q);
      else x2 |= int(uint(word(eb1 ? v : -v))<<16);
    }
    return int(x);
  }
  void Counts() {
    memset(C0, 0, sizeof(C0));
    memset(H, 0, sizeof(H));
    for( size_t r = 0; r<nr; r++ ) {
      const uint f = F[F_B1][r];
      C0[256+Y[r]]++; H[0][f&255]++; H[1][(f>>8)&255]++; H[2][F[F_R][r]&255]++;
    }
    for( int k = 255; k>0; k-- ) C0[k] = C0[2*k]+C0[2*k+1];
  }

  // a node's part of the mixer's input: its map's entry e and the run's g
  static INLINE uint MapAt(const BTabs& T, uint node) { return uint(T.nq[node&1023])+T.pq[node>>20]; }
  static INLINE int In(const short* ms, uint e, uint g) { return int(uint(word(ms[e&4095]))|uint(word(ms[BK_MAPN+g]))<<16); }
  // their uses with the bit: the entry's top bit says whether the node had any
  static INLINE void Use(qword* ac, uint e, uint g, uint bit) {
    ac[e&4095] += (e>>15)*(1+(qword(bit)<<32));
    ac[BK_MAPN+(g>>1)] += 1+(qword(bit==(g&1))<<32);
  }

  // the bytes known: context x, the lanes of job q of chunks
  void Look(Ctx& x, int q) {
    const size_t a = std::min(nr, size_t(Lane(q, chunks))*eb), z = std::min(nr, size_t(Lane(q+1, chunks))*eb);
    const BTabs& T = Tb();
    const uint *f0 = F[x.x.f[0]].p, *f1 = F[x.x.f[1]].p, *f2 = F[x.x.f[2]].p;
    const uint m0 = x.x.m[0], m1 = x.x.m[1], m2 = x.x.m[2], sd = x.x.seed;
    uint *h0 = x.h[0].p, *h1 = x.h[1].p;
    for( size_t r = a; r<z; r++ ) {
      const uint h = bk_fin(bk_mix(bk_mix(bk_mix(sd, f0[r]&m0), f1[r]&m1), f2[r]&m2));
      h0[r] = h;
      h1[r] = bk_h2(h, 16u|uint(Y[r]>>4));
    }
    qword* ac = &x.ac[size_t(q)*ACN];
    const int sh = 32-x.tb;
    for( size_t r = a; r<z; r++ ) {
      if( r+12<z ) for( uint h : {h0[r+12]>>sh, h1[r+12]>>sh} ) { __builtin_prefetch(x.tab.p+size_t(h)*16); __builtin_prefetch(x.tab.p+size_t(h^1)*16); }
      int* o = &x.in[r*8];
      byte* c = (byte*)&x.cl[r];
      const uint y = Y[r];
      uint ru = 0;
      for( uint hf = 0; hf<2; hf++, o += 4, c += 4 ) {
        const uint* s = x.Find(x.h[hf][r], x.ix[hf][r]);
        if( !hf ) ru = s[0]&0xFFFF;
        const uint v = 16|(hf ? y&15 : y>>4);    // the bits after a leading 1
        const uint sy = ru>>8, rn = std::min<uint>(ru&255, 63), w = 16|(hf ? sy&15 : sy>>4);
        // the run's symbol is expected as long as the bits have been its
        const bool on = rn && (!hf || (sy>>4)==(y>>4));
        for( uint k = 0; k<4; k++ ) {
          const uint nd = v>>(4-k), e = MapAt(T, s[nd]);
          const uint g = on && nd==(w>>(4-k)) ? (rn*8+hf*4+k)*2+((w>>(3-k))&1) : 0;
          o[k] = In(x.ms, e, g);
          c[k] = byte((e>>12)&3);
          Use(ac, e, g, (v>>(3-k))&1);
        }
      }
    }
  }

  // --- learning ---
  void LearnMaps(Ctx& x, int jobs) {
    qword* ac = x.ac.p;
    for( int q = 1; q<jobs; q++ ) { qword* p = ac+size_t(q)*ACN; for( int k = 0; k<ACN; k++ ) { ac[k] += p[k]; p[k] = 0; } }
    x.Learn(ac, cand[0]->c->wide);
  }
  // the slots of cut q of kc, by number
  void LearnSlots(Ctx& x, int q, int kc, SlotSum& su) {
    su.Start(nr*2);
    const uint *i0 = x.ix[0].p, *i1 = x.ix[1].p;
    const uint a = uint((qword(q)<<x.tb)/uint(kc)), z = uint((qword(q+1)<<x.tb)/uint(kc))-a;
    size_t r = 0;
    for( int b = 0; b<nl; b++ ) for( uint u = 0, e = Live(b); u<e; u++, r++ ) {
      const uint at = 1u<<29|(u*uint(nl)+uint(b))<<9, y = Y[r];
      if( kc==1 || (i0[r]<<1>>1)-a<z ) su.Add(i0[r], at|y, x.h[0][r], y>>4);
      if( kc==1 || (i1[r]<<1>>1)-a<z ) su.Add(i1[r], at|256|y, x.h[1][r], y&15);
    }
    su.Apply(x.tab.p);
  }
  void LearnMatch(int q) {
    uint ac[BK_MATN] = {};
    size_t r = 0;
    for( int b = 0; b<nl; b++ ) for( uint u = 0, e = Live(b); u<e; u++, r++ ) {
      const short* x = &xi[q][r*8];
      const uint y = Y[r];
      for( int bt = 0; bt<8; bt++ ) if( x[bt]>=0 ) ac[x[bt]>>1] += 1+(uint(int((y>>(7-bt))&1)==(x[bt]&1))<<16);
      if( mh[q][r]!=~0u ) { uint& p = mht[q][mh[q][r]]; p = std::max(p, (t0+u)*uint(nl)+uint(b)+1); }
    }
    for( int j = 0; j<BK_MATN; j++ ) if( ac[j] ) { uint& p = mctr[size_t(q)*BK_MATN+j]; p = bk_map(p, ac[j]&0xFFFF, ac[j]>>16); }
  }
  // the final map a learns from its uses in the epoch, cut q of kc by row
  void LearnApm(Cand& C, int a, int q, int kc, const uint* ev, Thr& A) {
    if( !A.ac.n ) A.ac.resize(size_t(65536)*APR);
    uint* ac = A.ac.p;
    const size_t ne = nr*8;
    if( A.tl.size()<ne+1 ) A.tl.resize(ne+1);
    uint* tl = A.tl.data();
    size_t nt = 0;
    const uint nz = a ? 65536*APR : 256*APR, lo = uint(qword(nz)*q/kc), z = uint(qword(nz)*(q+1)/kc)-lo;
    for( size_t k = 0; k<ne; k++ ) {
      if( k+24<ne ) __builtin_prefetch(ac+(ev[k+24]>>1), 1);
      const uint e = ev[k]>>1;
      if( kc>1 && e-lo>=z ) continue;
      const uint v = ac[e];
      tl[nt] = e; nt += !v;
      ac[e] = v+1+((ev[k]&1)<<16);
    }
    word* p = C.apm[a].p;
    for( size_t k = 0; k<nt; k++ ) {
      if( k+16<nt ) { __builtin_prefetch(p+tl[k+16], 1); __builtin_prefetch(ac+tl[k+16], 1); }
      const uint e = tl[k];
      p[e] = word(bk_apm(p[e], ac[e])); ac[e] = 0;
    }
  }
  // the weights of rows a..z-1 step by the na sums' gradients; after the
  // sets' rows the second layer's
  void Step(Cand& C, const std::unique_ptr<Sum>* A, int na, uint a, uint z) {
    const int W = C.ng*16;
    const BRule br(*C.c, uint(nl));
    auto rate = [](uint u, int lr) { const uint sh = bk_isqs(u); return bk_wrate(Tb().isq[u>>(2*sh)], sh, uint(lr)); };
    for( uint k = a; k<z; k++ ) {
      uint u = 0;
      if( k>=Off(S) ) {
        const uint q = k-Off(S);
        if( !(u = C0[q]) ) continue;
        for( int i = 1; i<na; i++ ) Move(A[i]->g2[q], A[0]->g2[q], 16);
        BStep(A[0]->g2[q], C.w2[q], rate(u, C.c->lr2), 16, br.s1, br.lim);
        for( int s = 0; s<8; s++ ) C.v2[q][s] = short(C.w2[q][s]>>16);
        continue;
      }
      if( k<Off(1) ) u = C0[k];
      else if( k<Off(2) ) u = H[0][(k-Off(1))>>3];
      else if( k>=Off(3) ) u = H[1+((k-Off(3))>>11)][((k-Off(3))&2047)>>3];
      else for( int i = 0; i<na; i++ ) { uint& f = A[i]->cf[k-Off(2)]; u += f; f = 0; }
      if( !u ) continue;
      const size_t o = size_t(k)*W;
      int* g = A[0]->g.p+o;
      for( int i = 1; i<na; i++ ) Move(A[i]->g.p+o, g, W);
      const int s = k>=Off(2) && k<Off(3) ? br.s2 : br.s1;
      u64 sq = 0;
      for( int i = 0; i<W; i++ ) sq += bk_rsq(g[i], s);
      u64& v = C.rv[k];
      v = bk_rv(v, sq, s, uint(2*C.K+4));
      const uint sh = bk_rsh(v);
      BStep(g, C.w.p+o, bk_rrate(Tb().isq[bk_risq(v, sh)], sh, uint(C.c->lr)), W, s, br.lim);
      Tops(C.w.p+o, C.v.p+o, W);
    }
  }
  static INLINE void Move(int* a, int* b, int k) { for( int i = 0; i<k; i++ ) { b[i] = int(uint(b[i])+uint(a[i])); a[i] = 0; } }

  // --- the mixer ---
  // where input k's weight is: the order in which 16-bit inputs unpack
  static int WAt(int k) {
#if defined(__AVX2__)
    const int i = k&15;
    return (k&~15)+(i&4)*2+(i&8)/2+(i&3);
#else
    return k;
#endif
  }
#if defined(__AVX2__)
  static INLINE void Tops(const int* w, short* v, int k) {
    for( int i = 0; i<k; i += 16 ) _mm256_store_si256((__m256i*)(v+i), _mm256_packs_epi32(_mm256_srai_epi32(_mm256_load_si256((const __m256i*)(w+i)), 16), _mm256_srai_epi32(_mm256_load_si256((const __m256i*)(w+i+8)), 16)));
  }
  // the inputs of a byte's 8 bits, from the contexts' streams sp (at, or 0
  // where sm is 0), and the confidence's rows
  template <int NG> static INLINE void Inputs(const int* const* sp, const size_t* sm, size_t at, const qword* const* cl, size_t r, int (*X)[NG*8], word* cf) {
    for( int g = 0; g<NG; g++ ) {
      __m256i a[8], c[8];
      for( int k = 0; k<8; k++ ) a[k] = _mm256_loadu_si256((const __m256i*)(sp[g*8+k]+(at&sm[g*8+k])));
      for( int k = 0; k<4; k++ ) { c[2*k] = _mm256_unpacklo_epi32(a[2*k], a[2*k+1]); c[2*k+1] = _mm256_unpackhi_epi32(a[2*k], a[2*k+1]); }
      for( int k = 0; k<2; k++ ) {
        a[4*k] = _mm256_unpacklo_epi64(c[4*k], c[4*k+2]); a[4*k+1] = _mm256_unpackhi_epi64(c[4*k], c[4*k+2]);
        a[4*k+2] = _mm256_unpacklo_epi64(c[4*k+1], c[4*k+3]); a[4*k+3] = _mm256_unpackhi_epi64(c[4*k+1], c[4*k+3]);
      }
      for( int k = 0; k<4; k++ ) {
        _mm256_store_si256((__m256i*)&X[k][g*8], _mm256_permute2x128_si256(a[k], a[k+4], 0x20));
        _mm256_store_si256((__m256i*)&X[k+4][g*8], _mm256_permute2x128_si256(a[k], a[k+4], 0x31));
      }
    }
    __m128i f = _mm_setzero_si128();
    for( int k = 0; k<5; k++ ) f = _mm_or_si128(_mm_slli_epi16(f, 2), _mm_cvtepu8_epi16(_mm_loadl_epi64((const __m128i*)(cl[k]+r))));
    _mm_store_si128((__m128i*)cf, f);
  }
  static INLINE __m128i Half(__m256i v) { return _mm_add_epi32(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1)); }
  static INLINE int Total(__m128i s) { s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4E)); return _mm_cvtsi128_si32(_mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1))); }
  // the sets' outputs o, the bias after them; returns the second layer's as
  // four sums to add up
  template <int NG, int SS> static INLINE __m128i Dots(const int* x, const short* V, const uint* row, const short* v2, int* o) {
    const __m256i* X = (const __m256i*)x;
    __m256i a[SS];
    for( int s = 0; s<SS; s++ ) {
      const __m256i* v = (const __m256i*)(V+size_t(row[s])*(NG*16));
      a[s] = _mm256_madd_epi16(_mm256_load_si256(X), _mm256_load_si256(v));
      for( int g = 1; g<NG; g++ ) a[s] = _mm256_add_epi32(a[s], _mm256_madd_epi16(_mm256_load_si256(X+g), _mm256_load_si256(v+g)));
    }
    __m128i q = Half(_mm256_hadd_epi32(_mm256_hadd_epi32(a[0], a[1]), _mm256_hadd_epi32(a[2], a[3])));
    q = _mm_max_epi32(_mm_min_epi32(_mm_srai_epi32(q, 12), _mm_set1_epi32(ST_LIM)), _mm_set1_epi32(-ST_LIM));
    const __m128i e = SS==5 ? _mm_setr_epi32(Clip(Total(Half(a[SS-1]))>>12, ST_LIM), 77, 0, 0) : _mm_setr_epi32(77, 0, 0, 0);
    _mm_store_si128((__m128i*)o, q);
    _mm_store_si128((__m128i*)(o+4), e);
    return _mm_madd_epi16(_mm_packs_epi32(q, e), _mm_load_si128((const __m128i*)v2));
  }
  // both layers' gradients, input times error, for a bit: one is it<<16, e2
  // the second layer's error.  Of the bits with an error under lim (gt)
  // this one stands for 2^gn, or is left out (gn -1).  tail: the last group
  // has only its first four inputs
  template <int NG, int SS> static INLINE void Grads(const int* x, int* G, const uint* row, int* g2, const int* o, int one, int e2, int lim, int gn, bool tail, const BRule& br) {
    const word* sq = Tb().sq+ST_FLIM;
    const __m256i z = _mm256_setzero_si256();
    const __m256i x2 = _mm256_slli_epi32(_mm256_load_si256((const __m256i*)o), 16), q2 = _mm256_set1_epi32(int(uint(e2>>1)<<16));
    _mm256_store_si256((__m256i*)g2, _mm256_add_epi32(_mm256_load_si256((const __m256i*)g2), _mm256_srav_epi32(_mm256_add_epi32(_mm256_madd_epi16(x2, q2), _mm256_set1_epi32(64<<br.s1)), _mm256_set1_epi32(7+br.s1))));
    __m256i e = _mm256_sub_epi32(_mm256_set1_epi32(one), _mm256_setr_epi32(sq[o[0]], sq[o[1]], sq[o[2]], sq[o[3]], SS==5 ? sq[o[4]] : one, one, one, one));
    const __m256i sm = _mm256_cmpgt_epi32(_mm256_set1_epi32(lim), _mm256_abs_epi32(e));
    e = gn<0 ? _mm256_andnot_si256(sm, e) : _mm256_blendv_epi8(e, _mm256_sll_epi32(e, _mm_cvtsi32_si128(gn)), sm);
    if( _mm256_testz_si256(e, e) ) return;
    ALIGN(32) int q[8];
    _mm256_store_si256((__m256i*)q, _mm256_slli_epi32(_mm256_srai_epi32(e, 1), 16));
    __m256i xw[2*NG];
    for( int g = 0; g<NG; g++ ) {
      const __m256i v = _mm256_load_si256((const __m256i*)x+g);
      xw[2*g] = _mm256_unpacklo_epi16(z, v); xw[2*g+1] = _mm256_unpackhi_epi16(z, v);
    }
    for( int s = 0; s<SS; s++ ) {
      __m256i* p = (__m256i*)(G+size_t(row[s])*(NG*16));
      const __m256i qs = _mm256_set1_epi32(q[s]), r = _mm256_set1_epi32(64<<br.Shift(s)), c = _mm256_set1_epi32(7+br.Shift(s));
      for( int k = 0; k<2*NG-(tail ? 1 : 0); k++ )
        _mm256_store_si256(p+k, _mm256_add_epi32(_mm256_load_si256(p+k), _mm256_srav_epi32(_mm256_add_epi32(_mm256_madd_epi16(xw[k], qs), r), c)));
    }
  }
#else
  static INLINE void Tops(const int* w, short* v, int k) { for( int i = 0; i<k; i++ ) v[i] = short(w[i]>>16); }
  template <int NG> static INLINE void Inputs(const int* const* sp, const size_t* sm, size_t at, const qword* const* cl, size_t r, int (*X)[NG*8], word* cf) {
    for( int k = 0; k<NG*8; k++ ) for( int bt = 0; bt<8; bt++ ) X[bt][k] = sp[k][(at&sm[k])+bt];
    for( int bt = 0; bt<8; bt++ ) { uint f = 0; for( int k = 0; k<5; k++ ) f = f*4+((const byte*)(cl[k]+r))[bt]; cf[bt] = word(f); }
  }
  static INLINE int Total(int s) { return s; }
  static INLINE int Inp(const int* x, int k) { return short(uint(x[k>>1])>>(16*(k&1))); }
  template <int NG, int SS> static INLINE int Dots(const int* x, const short* V, const uint* row, const short* v2, int* o) {
    for( int k = 0; k<8; k++ ) o[k] = 0;
    for( int s = 0; s<SS; s++ ) {
      const short* v = V+size_t(row[s])*(NG*16);
      uint a = 0;
      for( int k = 0; k<NG*16; k++ ) a += uint(Inp(x, k)*v[k]);
      o[s] = Clip(int(a)>>12, ST_LIM);
    }
    o[SS] = 77;
    uint a = 0;
    for( int k = 0; k<8; k++ ) a += uint(o[k]*v2[k]);
    return int(a);
  }
  template <int NG, int SS> static INLINE void Grads(const int* x, int* G, const uint* row, int* g2, const int* o, int one, int e2, int lim, int gn, bool, const BRule& br) {
    for( int k = 0; k<8; k++ ) g2[k] = int(uint(g2[k])+uint(bk_grad(o[k], e2, br.s1)));
    for( int s = 0; s<SS; s++ ) {
      int e = one-int(Tb().sq[ST_FLIM+o[s]]);
      if( abs(e)<lim ) { if( gn<0 ) continue; e *= 1<<gn; }
      int* g = G+size_t(row[s])*(NG*16);
      for( int k = 0; k<NG*16; k++ ) g[k] = int(uint(g[k])+uint(bk_grad(Inp(x, k), e, br.Shift(s))));
    }
  }
#endif

  // a job of configuration C: the inputs, sums and places the kernels use.
  // NG groups of inputs, SS sets
  template <int NG, int SS> struct Mixer {
    const Cand& C;
    Sum& A;
    const word* ap[3];
    uint* ev[3];
    const int lim, gn;
    const bool tail;
    const BRule br;
    struct Bit { uint row[SS]; ALIGN(32) int o[8]; int o2; uint c0, id[3]; };

    Mixer(const Cand& c, Sum& a, uint* const* e, int nl) : C(c), A(a), lim(c.c->gt ? 128<<c.c->gt : 0), gn(c.c->gn), tail(((c.K+1)&7)<2), br(*c.c, uint(nl)) {
      for( int k = 0; k<3; k++ ) { ap[k] = c.apm[k].p; ev[k] = e[k]; }
    }
    // the bank's p of a bit
    INLINE uint P(Bit& q, const int* x, uint bt, uint c0, uint c1, uint c2, uint cf, uint rc) const {
      const uint row[5] = {c0, Off(1)+c1*8+bt, Off(2)+cf, Off(3)+c2*8+bt, Off(4)+rc*8+bt};
      for( int s = 0; s<SS; s++ ) q.row[s] = row[s];
      q.c0 = c0;
      q.o2 = Clip(Total(Dots<NG, SS>(x, C.v.p, q.row, C.v2[c0], q.o))>>12, ST_FLIM);
      const uint oc = uint(Clip(q.o2, ST_LIM)+2048), j = oc>>7, f = oc&127;
      const uint ah[3] = {c0, c1<<8|c0, bk_ah2(c1<<8|c2, c0)};
      uint z = 0;                                // three adaptive maps of the final probability
      for( int a = 0; a<3; a++ ) {
        const uint id = ah[a]*APR+j;
        const word* p = ap[a]+id;
        z += (p[0]*(128-f)+p[1]*f)>>7;
        q.id[a] = id+(f>>6);
      }
      return std::min(65535u-3, std::max(4u, (uint(Tb().sq[ST_FLIM+q.o2])*2+z)/5));
    }
    // and what it learns; at: the record*8+bt; pos as BSample's
    INLINE void Learn(const Bit& q, const int* x, uint bt, uint bit, uint cf, size_t at, uint pos) {
      A.cf[cf]++;
      for( int a = 0; a<3; a++ ) ev[a][at] = q.id[a]*2+bit;
      const int one = int(bit<<16);
      Grads<NG, SS>(x, A.g.p, q.row, A.g2[q.c0], q.o, one, one-int(Tb().sq[ST_FLIM+q.o2]), lim, gn && BSample(gn, pos, bt) ? gn : -1, tail, br);
    }
    // P and Learn for the 8 bits of a known byte y; cd: which are coded, ~0
    // or 0.  (A bit forced by the alphabet is not coded, but the models still
    // learn from it: they predict the coded bits better, book1: -0.6%)
    INLINE void Byte(const int (*X)[NG*8], const word* cf, uint y, uint c1, uint c2, uint rc, size_t at, uint pos, const int* cd, qword& pm, uint& ps, word* dp) {
#if defined(__AVX2__)
      const uint ro[5] = {0, Off(1)+c1*8, Off(2), Off(3)+c2*8, Off(4)+rc*8};
      uint row[8][SS];
      ALIGN(32) int o[8][8], e2[8];
      __m128i t[8];
      for( uint bt = 0; bt<8; bt++ ) {
        const uint c0 = (256|y)>>(8-bt);
        row[bt][0] = c0; row[bt][1] = ro[1]+bt; row[bt][2] = ro[2]+cf[bt]; row[bt][3] = ro[3]+bt;
        if( SS==5 ) row[bt][SS-1] = ro[4]+bt;
        t[bt] = Dots<NG, SS>(X[bt], C.v.p, row[bt], C.v2[c0], o[bt]);
      }
      auto pair = [&](int k) { return _mm256_inserti128_si256(_mm256_castsi128_si256(t[k]), t[k+4], 1); };
      const word* sq = Tb().sq+ST_FLIM;
      __m256i v = _mm256_hadd_epi32(_mm256_hadd_epi32(pair(0), pair(1)), _mm256_hadd_epi32(pair(2), pair(3)));
      v = _mm256_max_epi32(_mm256_min_epi32(_mm256_srai_epi32(v, 12), _mm256_set1_epi32(ST_FLIM)), _mm256_set1_epi32(-ST_FLIM));
      const __m256i one = _mm256_set1_epi32(1), pq = _mm256_and_si256(_mm256_i32gather_epi32((const int*)sq, v, 2), _mm256_set1_epi32(65535));
      const __m256i oc = _mm256_add_epi32(_mm256_max_epi32(_mm256_min_epi32(v, _mm256_set1_epi32(ST_LIM)), _mm256_set1_epi32(-ST_LIM)), _mm256_set1_epi32(2048));
      const __m256i j = _mm256_srli_epi32(oc, 7), f = _mm256_and_si256(oc, _mm256_set1_epi32(127));
      const __m256i bit = _mm256_and_si256(_mm256_srlv_epi32(_mm256_set1_epi32(int(y)), _mm256_setr_epi32(7, 6, 5, 4, 3, 2, 1, 0)), one);
      const __m256i c0 = _mm256_srlv_epi32(_mm256_set1_epi32(int(256|y)), _mm256_setr_epi32(8, 7, 6, 5, 4, 3, 2, 1));
      const __m256i ah[3] = {c0, _mm256_or_si256(c0, _mm256_set1_epi32(int(c1<<8))),
        _mm256_srli_epi32(_mm256_add_epi32(_mm256_mullo_epi32(c0, _mm256_set1_epi32(0x2F0F3D35)), _mm256_set1_epi32(int((c1<<8|c2)*0x9E3779B1u))), 16)};       // bk_ah2
      // p[0]*(128-f)+p[1]*f, with 32768 taken off the p's to fit their signed products
      const __m256i wf = _mm256_or_si256(_mm256_sub_epi32(_mm256_set1_epi32(128), f), _mm256_slli_epi32(f, 16)), top = _mm256_set1_epi32(int(0x80008000u));
      const __m256i up = _mm256_add_epi32(_mm256_slli_epi32(_mm256_srli_epi32(f, 6), 1), bit);
      __m256i s = _mm256_slli_epi32(pq, 1);
      for( int k = 0; k<3; k++ ) {
        const __m256i id = _mm256_add_epi32(_mm256_add_epi32(_mm256_slli_epi32(ah[k], 5), ah[k]), j);
        const __m256i p = _mm256_xor_si256(_mm256_i32gather_epi32((const int*)ap[k], id, 2), top);
        s = _mm256_add_epi32(s, _mm256_srli_epi32(_mm256_add_epi32(_mm256_madd_epi16(p, wf), _mm256_set1_epi32(1<<22)), 7));
        _mm256_storeu_si256((__m256i*)(ev[k]+at), _mm256_add_epi32(_mm256_slli_epi32(id, 1), up));
      }
      // s/5: a quarter on top keeps the product's rounding from a multiple of 5
      s = _mm256_cvttps_epi32(_mm256_mul_ps(_mm256_add_ps(_mm256_cvtepi32_ps(s), _mm256_set1_ps(0.25f)), _mm256_set1_ps(0.2f)));
      s = _mm256_min_epi32(_mm256_max_epi32(s, _mm256_set1_epi32(4)), _mm256_set1_epi32(65535-3));
      const __m256i cm = _mm256_load_si256((const __m256i*)cd), hit = _mm256_cmpeq_epi32(bit, one);
      if( dp ) {
        const __m256i w = _mm256_and_si256(s, cm);
        _mm_storeu_si128((__m128i*)dp, _mm_packus_epi32(_mm256_castsi256_si128(w), _mm256_extracti128_si256(w, 1)));
      }
      // the bits' probabilities; 1/2 for one not coded, and that bit taken off
      __m256i q = _mm256_blendv_epi8(_mm256_sub_epi32(_mm256_set1_epi32(65536), s), s, hit);
      q = _mm256_blendv_epi8(_mm256_set1_epi32(32768), q, cm);
      ALIGN(32) qword m[4];
      _mm256_store_si256((__m256i*)m, _mm256_mul_epu32(q, _mm256_srli_epi64(q, 32)));
      Cost(pm, ps, m[0], m[1]);
      Cost(pm, ps, m[2], m[3]);
      ps -= 8-uint(__builtin_popcount(uint(_mm256_movemask_ps(_mm256_castsi256_ps(cm)))));
      _mm256_store_si256((__m256i*)e2, _mm256_sub_epi32(_mm256_slli_epi32(bit, 16), pq));
      for( uint bt = 0; bt<8; bt++ ) {
        A.cf[cf[bt]]++;
        Grads<NG, SS>(X[bt], A.g.p, row[bt], A.g2[(256|y)>>(8-bt)], o[bt], int(((y>>(7-bt))&1)<<16), e2[bt], lim, gn && BSample(gn, pos, bt) ? gn : -1, tail, br);
      }
#else
      qword m[4] = {1, 1, 1, 1};
      for( uint bt = 0; bt<8; bt++ ) {
        const uint c0 = (256|y)>>(8-bt), bit = (y>>(7-bt))&1;
        Bit q;
        const uint p = P(q, X[bt], bt, c0, c1, c2, cf[bt], rc);
        if( dp && cd[bt] ) dp[bt] = word(p);
        m[bt/2] *= !cd[bt] ? 32768 : bit ? p : 65536-p;
        ps -= !cd[bt];
        Learn(q, X[bt], bt, bit, cf[bt], at+bt, pos);
      }
      Cost(pm, ps, m[0], m[1]);
      Cost(pm, ps, m[2], m[3]);
#endif
    }
  };
  template <class F> void Dispatch(const Cand& C, F f) {
    auto g = [&](auto ng) { if( S==4 ) f(ng, std::integral_constant<int, 4>()); else f(ng, std::integral_constant<int, 5>()); };
    switch( C.ng ) {
      case 1: g(std::integral_constant<int, 1>()); break;
      case 2: g(std::integral_constant<int, 2>()); break;
      case 3: g(std::integral_constant<int, 3>()); break;
      case 4: g(std::integral_constant<int, 4>()); break;
      default: g(std::integral_constant<int, 5>());
    }
  }

  // pm times the four probabilities (1/65536) that a and b are products of;
  // the shift that normalizes it adds to the cost
  static INLINE void Cost(qword& pm, uint& ps, qword a, qword b) {
    const unsigned __int128 v = (unsigned __int128)pm*(a*b);
    const uint z = uint(__builtin_clzll(qword(v>>64)));      // over 2^7: a probability is at least 4/65536
    pm = qword((v<<z)>>64);
    ps += z;
  }
  // --- the bytes known: configuration C, lanes a..z-1 ---
  template <int NG, int SS> void Mix(Cand& C, int a, int z, Sum& A, uint* const* ev) {
    Mixer<NG, SS> M(C, A, ev, nl);
    const int K = C.K;
    ALIGN(32) static const int zero[8] = {};
    const int* sp[NG*8];
    size_t sm[NG*8];
    for( int k = 0; k<NG*8; k++ ) { sp[k] = k<K ? use[C.ci[k]]->in.p : k==K ? mx.p : k==K+1 ? mx2.p : zero; sm[k] = k<=K+1 ? ~size_t(0) : 0; }
    const qword* cl[5];
    for( int k = 0; k<5; k++ ) cl[k] = use[C.ci[k+1]]->cl.p;
    const uint *f1 = F[F_B1].p, *fr = F[F_R].p;
    word* const dp = &C==cand[0].get() ? dump : 0;
    for( int b = a; b<z; b++ ) {
      qword pm = C.pm[b];
      uint ps = 0;
      for( uint u = 0, ue = Live(b); u<ue; u++ ) {
        const size_t r = size_t(b)*eb+u;
        const uint y = Y[r], c1 = f1[r]&255, c2 = (f1[r]>>8)&255, rc = fr[r]&255, pos = (t0+u)*uint(nl)+uint(b)+1;
        ALIGN(32) int X[8][NG*8];
        ALIGN(16) word cf[8];
        Inputs<NG>(sp, sm, r*8, cl, r, X, cf);
        if( r+2<nr ) {                           // the final maps' rows, a byte's misses
          const uint y2 = 256|Y[r+2], b1 = f1[r+2]&255, b2 = (f1[r+2]>>8)&255;
          for( uint bt = 0; bt<8; bt++ ) {
            const uint c0 = y2>>(8-bt);
            const char *p = (const char*)(M.ap[1]+size_t(b1<<8|c0)*APR), *q = (const char*)(M.ap[2]+size_t(bk_ah2(b1<<8|b2, c0))*APR);
            __builtin_prefetch(p); __builtin_prefetch(p+64); __builtin_prefetch(q); __builtin_prefetch(q+64);
          }
        }
        M.Byte(X, cf, y, c1, c2, rc, r*8, pos, &coded[y*8], pm, ps, dp ? dp+(size_t(b)*cs+t0+u)*8 : 0);
      }
      C.pm[b] = pm; C.ps[b] += ps;
    }
  }
  void MixJob(int j, int q, int me) {
    Cand& C = *cand[j];
    Thr& A = *thr[me];
    const int si = parts==1 ? me : j*parts+q;
    uint* ev[3];
    for( int k = 0; k<3; k++ ) {
      if( parts==1 && A.ev[k].n<nr*8 ) A.ev[k].resize(size_t(nl)*B*8, false);
      ev[k] = parts==1 ? A.ev[k].p : C.ev[k].p;
    }
    Zeros(*sum[si], C);
    Dispatch(C, [&](auto ng, auto ss) { Mix<ng(), ss()>(C, Lane(q, parts), Lane(q+1, parts), *sum[si], ev); });
    if( parts>1 ) return;
    Step(C, &sum[si], 1, 0, Off(S)+256);
    for( int k = 0; k<3; k++ ) LearnApm(C, k, 0, 1, ev[k], A);
  }
  void Zeros(Sum& s, const Cand& C) { const size_t k = size_t(Off(BK_SETS))*C.ng*16; if( s.g.n<k ) s.g.resize(k); }

  // --- decoding: lanes a..z-1, at most LC, of thread me ---
  enum { LC = 8 };
  template <int NG, int SS> void Dec(Cand& C, int a, int z, int me, uint* const* ev) {
    Mixer<NG, SS> M(C, *sum[me], ev, nl);
    const BTabs& T = Tb();
    const int K = C.K;
    struct One {                                 // a lane's byte
      int b;
      size_t r;
      uint i, c0, c1, c2, rc, cf, pos;
      const uint* s[BK_MAXC];                    // the slots of the half
      uint ru[BK_MAXC], w[BK_MAXC], re[BK_MAXC]; // the last symbol and its run; its four bits after a leading 1, 0: not expected; the run's entries
      word e[BK_MAXC], g[BK_MAXC];               // the entries used
      typename Mixer<NG, SS>::Bit q;
      ALIGN(32) int X[NG*8];
    };
    One o[LC];
    for( One& x : o ) memset(x.X, 0, sizeof(x.X));
    qword* ac[BK_MAXC];
    for( int k = 0; k<K; k++ ) ac[k] = &use[k]->ac[size_t(me)*ACN];
    for( uint u = 0; u<eb; u++ ) {
      const uint t = t0+u;
      int nb = 0;
      for( int b = a; b<z; b++ ) if( u<Live(b) ) {
        One& x = o[nb++];
        x.b = b; x.r = size_t(b)*eb+u; x.i = uint(b)*cs+t; x.c0 = 1; x.pos = t*uint(nl)+uint(b)+1;
        Fields(b, out, x.i, t);
        uint h[BK_MAXM];
        Match(b, out, x.i, t, t0, h);
        for( int k = 0; k<BK_MAXM; k++ ) mh[k][x.r] = h[k];
        const uint* f = L[b].F;
        F[F_B1][x.r] = f[F_B1]; F[F_R][x.r] = f[F_R];
        x.c1 = f[F_B1]&255; x.c2 = (f[F_B1]>>8)&255; x.rc = f[F_R]&255;
        for( int k = 0; k<K; k++ ) {
          Ctx& c = *use[k];
          const BCtx& q = c.x;
          const uint hh = bk_fin(bk_mix(bk_mix(bk_mix(q.seed, f[q.f[0]]&q.m[0]), f[q.f[1]]&q.m[1]), f[q.f[2]]&q.m[2]));
          c.h[0][x.r] = hh;
          __builtin_prefetch(c.tab.p+size_t(hh>>(32-c.tb))*16);
        }
      }
      for( uint hf = 0; hf<2; hf++ ) {
        for( int j = 0; j<nb; j++ ) {
          One& x = o[j];
          for( int k = 0; k<K; k++ ) {
            Ctx& c = *use[k];
            x.s[k] = c.Find(c.h[hf][x.r], c.ix[hf][x.r]);
            if( !hf ) x.ru[k] = x.s[k][0]&0xFFFF;
            const uint sy = x.ru[k]>>8, rn = std::min<uint>(x.ru[k]&255, 63);
            x.w[k] = rn && (!hf || (sy>>4)==(x.c0&15)) ? 16|(hf ? sy&15 : sy>>4) : 0;
            x.re[k] = (rn*8+hf*4)*2;
          }
        }
        for( uint h = 0; h<4; h++ ) {
          const uint bt = hf*4+h;
          for( int j = 0; j<nb; j++ ) {
            One& x = o[j];
            const uint nd = hf ? (x.c0&((1u<<h)-1))|1u<<h : x.c0;
            uint cf = 0;
            for( int k = 0; k<K; k++ ) {
              const uint e = MapAt(T, x.s[k][nd]), g = (x.w[k]>>(4-h))==nd ? x.re[k]+h*2+((x.w[k]>>(3-h))&1) : 0;
              x.e[k] = word(e); x.g[k] = word(g);
              x.X[k] = In(use[k]->ms, e, g);
              if( k>0 && k<6 ) cf = cf*4+((e>>12)&3);
            }
            x.cf = cf;
            x.X[K] = MatchIn(L[x.b], out, x.r, int(bt), x.c0, x.X[K+1]);
          }
          for( int j = 0; j<nb; j++ ) {
            One& x = o[j];
            uint p = M.P(x.q, x.X, bt, x.c0, x.c1, x.c2, x.cf, x.rc), bit;
            const int id = tree.id[x.c0];
            if( id<0 ) bit = uint(std::max(0, int(tree.force[x.c0])));
            else {
              if( net ) p = T.sq[ST_FLIM+NetInt::Final(T.st[p>>4], ns[x.b].g, net->Node(ns[x.b], id))];
              bit = uint(dec[x.b].Code(p));
            }
            M.Learn(x.q, x.X, bt, bit, x.cf, x.r*8+bt, x.pos);
            for( int k = 0; k<K; k++ ) Use(ac[k], x.e[k], x.g[k], bit);
            x.c0 = x.c0*2+bit;
          }
        }
        if( !hf ) for( int j = 0; j<nb; j++ ) for( int k = 0; k<K; k++ ) {
          Ctx& c = *use[k];
          const uint g = bk_h2(c.h[0][o[j].r], o[j].c0);
          c.h[1][o[j].r] = g;
          __builtin_prefetch(c.tab.p+size_t(g>>(32-c.tb))*16);
        }
      }
      NetLane* sl[LC];
      int sy[LC];
      for( int j = 0; j<nb; j++ ) {
        const byte y = byte(o[j].c0);
        out[o[j].i] = Y[o[j].r] = y;
        if( net ) { sl[j] = &ns[o[j].b]; sy[j] = tree.sym[y]; }
      }
      if( net ) net->StepN(sl, sy, nb);
    }
  }

  // --- a run ---
  void Init(Ctx& x, int jobs) {
    x.Init(x.pool, x.bits);
    const size_t r = size_t(nl)*B;
    for( int h = 0; h<2; h++ ) { if( x.h[h].n<r ) x.h[h].resize(r); if( x.ix[h].n<r ) x.ix[h].resize(r); }
    if( !out && x.in.n<r*8 ) { x.in.resize(r*8); x.cl.resize(r); }
    if( x.ac.n<size_t(jobs)*ACN ) x.ac.resize(size_t(jobs)*ACN);     // zeros again after every epoch
  }
  void Init(Cand& C, bool shared) {
    const int W = C.ng*16, rows = int(Off(S));
    if( C.w.n<size_t(rows)*W ) { C.w.resize(size_t(rows)*W, false); C.v.resize(size_t(rows)*W, false); }
    ALIGN(64) int row[80] = {};
    // (the contexts', the matches'; not the bias)
    for( int k = 0; k<2*C.K+BK_MAXM+1; k++ ) if( k!=2*C.K+2 ) row[WAt(k)] = int((5ll<<27)/(2*C.K));
    for( int q = 0; q<rows; q++ ) { memcpy(C.w.p+size_t(q)*W, row, W*sizeof(int)); Tops(row, C.v.p+size_t(q)*W, W); }
    memset(C.w2, 0, sizeof(C.w2)); memset(C.v2, 0, sizeof(C.v2));
    for( int q = 0; q<256; q++ ) for( int s = 0; s<S; s++ ) { C.w2[q][s] = (1<<28)/S; C.v2[q][s] = short(((1<<28)/S)>>16); }
    word r[APR];
    for( int j = 0; j<APR; j++ ) r[j] = Tb().sq[ST_FLIM+Clip((j-16)*128, ST_LIM)];
    for( int a = 0; a<3; a++ ) {
      const int an = a ? 65536 : 256;
      if( !C.apm[a].n ) C.apm[a].resize(size_t(an)*APR, false);
      for( int i = 0; i<an; i++ ) memcpy(&C.apm[a][size_t(i)*APR], r, sizeof(r));
      if( shared && C.ev[a].n<size_t(nl)*B*8 ) C.ev[a].resize(size_t(nl)*B*8, false);
    }
    C.rv.assign(size_t(rows), 0);
    C.pm.assign(nl, qword(1)<<63); C.ps.assign(nl, 0);
  }
  // the configurations of a run and the contexts among them
  void Take(const BankCfg* c, int nc, uint steps) {
    m = nc;
    use.clear();
    bool need = false;
    while( int(cand.size())<m ) cand.emplace_back(new Cand);
    for( int j = 0; j<m; j++ ) {
      Cand& C = *cand[j];
      C.c = c+j;
      C.K = int(c[j].ctx.size()); C.ng = (C.K+2+7)/8;
      if( c[j].csize!=cs || c[j].R!=R || c[j].B!=B || c[j].tb!=c[0].tb ) die("internal: a run of unlike configurations");
      for( int k = 0; k<C.K; k++ ) {
        const int x = c[j].ctx[k];
        if( !cx[x] ) cx[x].reset(new Ctx);
        size_t u = 0;
        while( u<use.size() && use[u]!=cx[x].get() ) u++;
        if( u==use.size() ) { use.push_back(cx[x].get()); cx[x]->pool = x; cx[x]->bits = TabBits(c[j], k, nl); need = need || BModel::UsesI2(x); }
        C.ci[k] = int(u);
      }
    }
    Start(need, steps);
  }
  // the threads of a run: each calls the same phases in the same order
  struct Team { SpinBarrier bar; std::atomic<int> next[3]; explicit Team(int k) : bar(k) { for( auto& x : next ) x = 0; } };
  struct Hand {
    Team& T;
    const int me;
    int f = 0;
    template <class J> void Phase(int k, J job) {
      if( me==0 ) T.next[(f+1)%3] = 0;           // no thread is there before the barrier
      for( int q; (q = T.next[f].fetch_add(1, std::memory_order_relaxed))<k; ) job(q);
      T.bar.Wait();
      f = (f+1)%3;
    }
    template <class J> void Alone(J job) { if( me==0 ) job(); T.bar.Wait(); }
  };
  void Epoch(uint t) {
    t0 = t; eb = std::min(bk_epoch(t, uint(B)), cs-t);
    const uint ll = Len(nl-1);
    last = ll>t ? std::min(eb, ll-t) : 0;
    nr = size_t(nl-1)*eb+last;
  }
  // of k jobs' worth, how many each to keep the threads busy to the end
  int Split(int k, int per) const { const int P = pool.n_threads; return P==1 ? 1 : std::max(1, std::min(P, (per*P+k-1)/k)); }
  // job q of the shared learning: contexts, matches; false: not one of them
  int LearnJobs() const { return int(use.size())*(1+cuts)+BK_MAXM; }
  void LearnJob(int q, int ac_jobs, int me) {
    const int U = int(use.size());
    if( q<U*cuts ) LearnSlots(*use[q/cuts], q%cuts, cuts, thr[me]->su);
    else if( (q -= U*cuts)<BK_MAXM ) LearnMatch(q);
    else LearnMaps(*use[q-BK_MAXM], ac_jobs);
  }
  // of a mixer whose epoch was several jobs
  int StepJobs() const { return cuts*4; }
  void StepJob(Cand& C, const std::unique_ptr<Sum>* A, int na, int q, int me) {
    const uint rows = Off(S)+256;
    if( q<cuts ) Step(C, A, na, uint(qword(rows)*q/cuts), uint(qword(rows)*(q+1)/cuts));
    else LearnApm(C, q/cuts-1, q%cuts, cuts, C.ev[q/cuts-1].p, *thr[me]);
  }
  void Sums(int k) { while( int(sum.size())<k ) sum.emplace_back(new Sum); }
  void Done(uint steps) {
    const qword u = (StepBytes(n, cs, std::min(steps, t0+eb))-StepBytes(n, cs, t0))*qword(m);
    did += u;
    if( prog ) g_prog.Add(u);
    if( at ) at->store(did, std::memory_order_relaxed);
  }

  // the costs in bytes of nc configurations over the first steps of every
  // lane of d; dp: the first one's p of every coded bit.  None: *stop ended it
  std::vector<double> Costs(const byte* d, const BankCfg* c, int nc, uint steps, word* dp = 0) {
    const int P = pool.n_threads;
    steps = std::min(steps, Len(0));
    out = 0; dump = dp; did = 0; halt = false;
    Take(c, nc, steps);
    const int U = int(use.size()), lj = std::min(nl, P>1 ? 4*P : 1);
    parts = std::min(nl, Split(m, 2));
    chunks = std::min(nl, Split(U, 4));
    cuts = std::min(8, Split(U, 2));
    Sums(parts==1 ? P : m*parts);
    Team T(P);
    pool.Run(P, [&](int me, int) {
      Hand H{T, me};
      H.Phase(U+m, [&](int q) { if( q<U ) Init(*use[q], chunks); else Init(*cand[q-U], parts>1); });
      for( uint t = 0; t<steps; t += bk_epoch(t, uint(B)) ) {
        H.Alone([&] { Epoch(t); halt = stop && stop->load(std::memory_order_relaxed); if( halt ) went = double(t)/steps; });
        if( halt ) break;
        H.Phase(lj, [&](int q) { Lanes(d, Lane(q, lj), Lane(q+1, lj)); });
        // a context that is one job learns at once, its slots still in the
        // cache: the mixers read only what Look took from them
        H.Phase(U*chunks+1, [&](int q) {
          if( q==0 ) { Counts(); return; }
          Ctx& x = *use[(q-1)/chunks];
          Look(x, (q-1)%chunks);
          if( chunks==1 ) { LearnMaps(x, 1); LearnSlots(x, 0, 1, thr[me]->su); }
        });
        const int lj1 = chunks==1 ? BK_MAXM : LearnJobs(), mj = m*parts;
        H.Phase(lj1+mj, [&](int q) {
          if( q>=lj1 ) MixJob((q-lj1)/parts, (q-lj1)%parts, me);
          else if( chunks==1 ) LearnMatch(q);
          else LearnJob(q, chunks, me);
        });
        if( parts>1 ) H.Phase(m*StepJobs(), [&](int q) { const int j = q/StepJobs(); StepJob(*cand[j], &sum[size_t(j)*parts], parts, q%StepJobs(), me); });
        if( me==0 ) Done(steps);
      }
    });
    if( halt ) { if( prog ) g_prog.Sub(did); return {}; }
    std::vector<double> z(m);
    for( int j = 0; j<m; j++ ) {
      const Cand& C = *cand[j];
      for( int b = 0; b<nl; b++ ) z[j] += double(C.ps[b])-log2(double(C.pm[b])*(1.0/9223372036854775808.0));
      z[j] /= 8;
    }
    return z;
  }

  // decodes the lanes' streams (one after another, of these lengths) to o;
  // false: *stop ended it
  bool Decode(byte* o, const BankCfg& c, const NetInt* nt, const byte* code, const std::vector<uint>& len) {
    const int P = pool.n_threads;
    out = o; net = nt; did = 0; halt = false;
    Take(&c, 1, cs);
    dec.resize(nl);
    for( int b = 0; b<nl; b++ ) { dec[b].Start(code, code+len[b]); code += len[b]; }
    if( net ) { ns.resize(nl); for( auto& z : ns ) net->Start(z); }
    const int U = int(use.size()), lj = (nl+LC-1)/LC;
    cuts = std::min(8, Split(U, 2));
    Sums(P);
    Cand& C = *cand[0];
    Team T(P);
    pool.Run(P, [&](int me, int) {
      Hand H{T, me};
      H.Phase(U+1+P, [&](int q) { if( q<U ) Init(*use[q], P); else if( q==U ) Init(C, true); else Zeros(*sum[q-U-1], C); });
      uint* const ev[3] = {C.ev[0].p, C.ev[1].p, C.ev[2].p};
      for( uint t = 0; t<cs; t += bk_epoch(t, uint(B)) ) {
        H.Alone([&] { Epoch(t); halt = stop && stop->load(std::memory_order_relaxed); });
        if( halt ) break;
        H.Phase(lj, [&](int q) { Dispatch(C, [&](auto ng, auto ss) { Dec<ng(), ss()>(C, q*LC, std::min(nl, q*LC+LC), me, ev); }); });
        H.Alone([&] { Counts(); });
        H.Phase(LearnJobs()+StepJobs(), [&](int q) { if( q<LearnJobs() ) LearnJob(q, P, me); else StepJob(C, &sum[0], P, q-LearnJobs(), me); });
        if( me==0 ) Done(cs);
      }
    });
    if( halt && prog ) g_prog.Sub(did);
    return !halt;
  }
};
