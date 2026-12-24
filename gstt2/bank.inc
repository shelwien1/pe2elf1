// bank.inc - the lockstep model bank: context mixing for lanes in parallel.
//
// A segment is cut into lanes (64) that advance together, one byte a step.
// A step has two phases:
//   predict  every lane codes its byte with the models as step t-1 left them:
//            read-only on everything shared, so lanes run in any order;
//   update   one job per model table applies the lanes' bytes in lane order;
//            jobs share no state, so they run in any order too.
// The result therefore does not depend on the threads, the vector width or
// the device.  All arithmetic is integer.
//
// Models: per context a 64-byte slot for each half of the byte, holding the
// 15 nodes of its bit tree, a check and the last symbol seen with its run
// length.  A node is a probability, a use count and its last two bits; an
// adaptive map per context turns it into the probability mixed (so a count
// of 1 or 2 means what it has meant in this file).  Contexts are data: the
// encoder picks them from kPool, and the segment stores their numbers.  Some
// are private to a lane ("P"): the lane's own recent statistics.

enum { BK_MAXC = 32, BK_MAXM = 3, BK_SETS = 6 };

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

struct BTok { char t; int a, b; uint m; };

static std::vector<BTok> ParseCtx(const char* s) {
  std::vector<BTok> v;
  while( *s ) {
    BTok k = {*s++, 0, 0, 255};
    auto num = [&]() { int sg = 1, x = 0; if( *s=='-' ) { sg = -1; s++; } while( *s>='0' && *s<='9' ) x = x*10+*s++-'0'; return sg*x; };
    if( (*s>='0' && *s<='9') || *s=='-' ) k.a = num();
    if( *s==',' ) { s++; k.b = num(); }
    if( *s==':' ) { s++; char* e; k.m = uint(strtoul(s, &e, 16)); s = e; }
    v.push_back(k);
    if( *s=='+' ) s++;
  }
  return v;
}

// ---------------------------------------------------------------------------
// The bank
// ---------------------------------------------------------------------------
struct BankCfg {
  std::vector<byte> ctx;         // kPool numbers; the second to the sixth select a weight set
  uint R = 0;                    // record length (0: none)
  int lr = 10;                   // the first layer's rate, 1/1000
  int lr2 = 3;                   // the second layer's
  int tb = 18;                   // log2 of a table's slots, at most
  uint csize = 0;                // lane length
};

// log2 of the slots of context k's table: no more than its values can use
static int TabBits(const BankCfg& c, int k, int lanes) {
  int b = 5;                     // the first half's values and the slots' own spread
  for( auto& q : ParseCtx(kPool[c.ctx[k]]) )
    b += q.t=='o' ? 8*q.a : q.t=='b' || q.t=='r' ? __builtin_popcount(q.m) : q.t=='P' ? ilog2up(lanes)
         : q.t=='c' ? 8 : q.t=='l' ? 4 : q.t=='p' ? ilog2up(c.R+1) : q.t=='i' ? 16 : 32;
  return std::min(c.tb, b);
}
// the coder's limit on all the tables of a segment; the decoder refuses more
static const qword BK_MAXTAB = qword(1)<<30;
static qword TableBytes(const BankCfg& c, int lanes) {
  qword b = 0;
  for( size_t k = 0; k<c.ctx.size(); k++ ) b += qword(64)<<TabBits(c, int(k), lanes);
  return b;
}

// a node: p:20 | count:10, at most 255 | last two bits:2
static const uint NODE_INIT = 1u<<31;
static INLINE uint NodeUpd(uint v, int bit) {
  const uint n = (v>>2)&1023;
  int p = int(v>>12);
  p += int(((long long)((bit ? (1<<20)-1 : 0)-p)*int(Tb().rate[n]))>>16);
  return (uint(p)<<12)|((n<255 ? n+1 : n)<<2)|((v<<1)&2)|uint(bit);
}
// the nodes on the way to nibble v of a slot
static INLINE void SlotUpd(uint* s, int v) {
  for( int i = 3, nd = 1; i>=0; i-- ) { const int bit = (v>>i)&1; s[nd] = NodeUpd(s[nd], bit); nd = nd*2+bit; }
}
static INLINE uint MapUpd(uint v, int bit) {      // p:22 | count:10
  const uint n = v&1023;
  int p = int(v>>10);
  p += int(((long long)((bit ? (1<<22)-1 : 0)-p)*int(Tb().rate[n]))>>16);
  return (uint(p)<<10)|(n<1023 ? n+1 : n);
}

// what context k's update job reads of a lane, in one line: the job runs on
// any core, and the lane's own core has just written it
struct alignas(64) BCRec {
  uint h, h2;                    // the slots of the two halves
  short m[8], r[8];              // by bit: the map entry used, the run entry *2 + the
                                 // expected bit (-1: none)
  byte y, live;
};

struct BLane {
  uint w0, w1, w2, wl, ls;       // the current word's hash, the two before it, its length; the line's start
  uint mptr[BK_MAXM], mlen[BK_MAXM], mh[BK_MAXM];
  word i1[256];
  std::vector<word> i2;
  const uint* sp[BK_MAXC];       // the slots of the half being coded
  word run[BK_MAXC];             // the first slot's last symbol, and its run
  int c0;                        // the byte so far, with a leading 1
  int live;                      // the lane has a byte at this step
  // what the update jobs read, by table and then by bit, so that a job reads
  // a line or two of each lane, freshly written by another core
  BCRec cr[BK_MAXC];
  int se[BK_SETS+1][16];         // per weight set, the second layer last: the row used, then its probability
  short xi[BK_MAXM][8];          // match entries used, *2 + the expected bit
  int ai[3][8];                  // APM entries
  Encoder enc;
  Decoder dec;
  double cost;
};

struct Bank {
  const BankCfg& c;
  const uint n, cs;
  const int nl, K;
  const int KP;                  // the mixer's inputs (map and run, matches, the bias), padded
  const int S;                   // weight sets of the first layer
  int need_i2 = 0;
  std::vector<std::vector<BTok>> tk;
  std::vector<AVec<uint>> tab;
  std::vector<int> tb;
  std::vector<uint> map, run, mctr, mht[BK_MAXM];
  AVec<int> w[BK_SETS+1], X, X2; // the weights, w[S] the second layer's; the layers' inputs
  std::vector<int> cnt[BK_SETS+1];
  std::vector<uint> apm[3];
  std::vector<BLane> L;
  const Tree& tree;              // the alphabet's bit tree: which bits are coded
  const NetInt* net;             // the network, or none
  std::vector<NetLane> ns;       // its lane states
  short* dump = 0;               // cost mode: the bank's st of every coded bit
  enum { MHB = 18 };

  Bank(const BankCfg& cfg, uint nn, const Tree& tr, const NetInt* nt = 0) : c(cfg), n(nn), cs(cfg.csize), nl(int(NChunks(nn, cfg.csize))), K(int(cfg.ctx.size())),
      KP((2*K+BK_MAXM+1+15)&~15), S(cfg.R ? 6 : 5), tree(tr), net(nt) {
    for( int k = 0; k<K; k++ ) {
      tk.push_back(ParseCtx(kPool[c.ctx[k]]));
      for( auto& q : tk.back() ) if( q.t=='i' && q.a==2 ) need_i2 = 1;
      tb.push_back(TabBits(c, k, nl));
    }
    tab.resize(K);
    for( int k = 0; k<K; k++ ) tab[k].resize(size_t(16)<<tb[k], false);   // zeroed by Run's threads
    map.resize(size_t(K)*2560);
    for( int k = 0; k<K; k++ ) for( int j = 0; j<2560; j++ ) map[k*2560+j] = uint(Tb().sq[ST_FLIM+(j%40)*4096/40+51-2048])<<16;
    run.assign(size_t(K)*512, 5u<<29);           // 0.625
    mctr.assign(BK_MAXM*34*8, 3u<<30);           // 0.75
    for( auto& m : mht ) m.assign(size_t(1)<<MHB, 0);
    // weight sets, selected by: the partial byte; order 1; the confidence of
    // contexts 2-6; order 2; the lane; the byte a record back
    const int sn[BK_SETS] = {256, 2048, 1024, 2048, nl*8, 2048};
    for( int s = 0; s<S; s++ ) {
      w[s].resize(size_t(sn[s])*KP);
      for( int q = 0; q<sn[s]; q++ ) for( int k = 0; k<2*K+BK_MAXM; k++ ) w[s][size_t(q)*KP+k] = int((5ll<<27)/(2*K));
      cnt[s].assign(sn[s], 0);
    }
    w[S].resize(256*16);                         // the second layer, by the partial byte
    for( int q = 0; q<256; q++ ) for( int s = 0; s<S; s++ ) w[S][q*16+s] = (1<<28)/S;
    cnt[S].assign(256, 0);
    X.resize(size_t(nl)*8*KP);
    X2.resize(size_t(nl)*8*16);
    const int an[3] = {256, 65536, 65536};
    for( int a = 0; a<3; a++ ) { apm[a].resize(size_t(an[a])*33); for( size_t i = 0; i<apm[a].size(); i++ ) apm[a][i] = Tb().sq[ST_FLIM+Clip((int(i%33)-16)*128, ST_LIM)]; }
    L.resize(nl);                                // all zeros
    if( need_i2 ) for( auto& l : L ) l.i2.assign(65536, 0);
    if( net ) { ns.resize(nl); for( auto& z : ns ) net->Start(z); }
  }

  static INLINE uint Mix(uint h, uint v) { h = (h^v)*0x9E3779B1u; return h^(h>>15); }
  // the bytes of lane b (no uint overflow for any n)
  uint Len(int b) const { return std::min(cs, n-uint(b)*cs); }

  // the contexts of lane b's byte at step t (position i)
  void Contexts(int b, const byte* d, uint i, uint t) {
    BLane& l = L[b];
    auto B = [&](uint j) -> uint { return t>=j ? d[i-j] : 0; };
    if( t ) {
      const uint ch = d[i-1], lc = ch>='A' && ch<='Z' ? ch+32 : ch;
      if( (lc>='a' && lc<='z') || ch>=128 ) { l.w0 = (l.w0+lc+1)*0x6F4F2A45u; l.wl++; }
      else { if( l.w0 ) { l.w2 = l.w1; l.w1 = l.w0; } l.w0 = l.wl = 0; }
      if( ch==10 ) l.ls = t;
      if( t>1 ) l.i1[B(2)] = word((l.i1[B(2)]<<8)|ch);
      if( need_i2 && t>2 ) { word& a = l.i2[(B(3)<<8)|B(2)]; a = word((a<<8)|ch); }
    }
    for( int k = 0; k<K; k++ ) {
      uint h = 0x2F0F3D35u*uint(k+1);
      for( auto& q : tk[k] ) switch( q.t ) {
        case 'o': for( int j = 1; j<=q.a; j++ ) h = Mix(h, B(j)+1); break;
        case 'b': h = Mix(h, (B(q.a)&q.m)+1); break;
        case 'r': h = Mix(h, c.R ? (B(uint(q.a*int(c.R)+q.b))&q.m)+1 : 0); break;
        case 'w': h = Mix(h, l.w0); break;
        case 'W': h = Mix(h, l.w1); break;
        case 'V': h = Mix(h, l.w2); break;
        case 'c': h = Mix(h, std::min<uint>(t-l.ls, 255)); break;
        case 'l': h = Mix(h, std::min<uint>(l.wl, 15)); break;
        case 'p': h = Mix(h, c.R ? i%c.R : 0); break;
        case 'i': h = Mix(h, q.a==1 ? l.i1[B(1)] : l.i2[(B(2)<<8)|B(1)]); break;
        case 'P': h = Mix(h, uint(b)+1000); break;
      }
      h *= 0x2D0A4C75u;
      h ^= h>>13;
      l.cr[k].h = h;
      __builtin_prefetch(&tab[k][size_t(h>>(32-tb[k]))*16]);
    }
    ApmPrefetch(int(B(1)), int(B(2)), 1);
    WPrefetch(b, int(B(1)), int(B(2)), c.R ? int(B(c.R)) : 0, 0);
    static const uint ML[BK_MAXM] = {3, 5, 10};
    for( int m = 0; m<BK_MAXM; m++ ) {
      uint& len = l.mlen[m];
      uint& ptr = l.mptr[m];
      if( len ) {
        if( d[ptr]==d[i-1] ) {
          len++; ptr++;
          const uint in = ptr%cs;                // on bytes of its lane already coded
          if( in==0 || in>=t || ptr>=n ) len = 0;
        } else len = 0;
      }
      l.mh[m] = ~0u;
      if( t>=ML[m] ) {
        uint x = 0;
        for( uint j = 1; j<=ML[m]; j++ ) x = (x+d[i-j]+1)*0x3C6EF372u;
        x = ((x^(x>>15))*0x9E3779B1u)>>(32-MHB);
        l.mh[m] = x;
        if( !len ) {
          const uint q = mht[m][x];
          if( q ) {
            const uint qi = q%cs;
            uint z = 0;
            while( z<32 && z<qi && z<t && d[q-1-z]==d[i-1-z] ) z++;
            if( z>=ML[m] ) { len = z; ptr = q; }
          }
        }
      }
      if( len>400 ) len = 400;
    }
  }

  static const uint* Zero() { ALIGN(64) static const uint z[16] = {}; return z; }
  INLINE const uint* Find(int k, uint h) const {
    const uint tag = (h&0xFFFF) ? (h&0xFFFF) : 1;
    const uint ix = h>>(32-tb[k]);
    const uint* s = &tab[k].p[size_t(ix)*16];
    if( (s[0]>>16)==tag ) return s;
    s = &tab[k].p[size_t(ix^1)*16];
    return (s[0]>>16)==tag ? s : 0;
  }
  INLINE uint* Get(int k, uint h) {              // the same, or a new slot over the less used one
    if( const uint* s = Find(k, h) ) return const_cast<uint*>(s);
    const uint tag = (h&0xFFFF) ? (h&0xFFFF) : 1, ix = h>>(32-tb[k]);
    uint* s = &tab[k].p[size_t(ix)*16];
    uint* q = &tab[k].p[size_t(ix^1)*16];
    auto use = [](const uint* a) { return a[0] ? (a[1]>>2)&1023 : 0; };
    if( use(q)<use(s) ) s = q;
    s[0] = tag<<16;
    for( int j = 1; j<16; j++ ) s[j] = NODE_INIT;
    return s;
  }

  static INLINE int StP(uint p32) { return Tb().st[p32>>20]; }

  // the mixer's rows for one half of lane b's byte that its bits do not
  // choose (order 1, order 2, the lane, the record), a half ahead
  INLINE void WPrefetch(int b, int c1, int c2, int rc, int half) const {
    const int rows[4] = {c1, c2, b, rc}, sets[4] = {1, 3, 4, 5};
    for( int j = 0; j<4; j++ ) {
      const int s = sets[j];
      if( s>=S ) continue;
      const char* p = (const char*)&w[s][size_t(rows[j]*8+half*4)*KP];
      for( size_t o = 0; o<size_t(KP)*16; o += 64 ) __builtin_prefetch(p+o);
    }
  }
  // the rows of APMs 1 and 2 that node c0 of a byte after c2, c1 will read:
  // APM 2 is hashed over 8.6 MB, a cache miss per bit without this
  INLINE void ApmPrefetch(int c1, int c2, int c0) const {
    const uint* r1 = &apm[1][(uint(c1<<8)|uint(c0))*33];
    const uint* r2 = &apm[2][((uint(c1<<8|c2)*0x9E3779B1u+uint(c0)*0x2F0F3D35u)>>16)*33];
    __builtin_prefetch(r1); __builtin_prefetch(r1+16); __builtin_prefetch(r1+32);
    __builtin_prefetch(r2); __builtin_prefetch(r2+16); __builtin_prefetch(r2+32);
  }

  // codes four bits of lane b; half 0 or 1.  bits: the byte (encoding)
  template <int MODE> void Half(int b, const byte* d, uint i, uint t, int half, int y) {
    BLane& l = L[b];
    const BTabs& T = Tb();
    for( int k = 0; k<K; k++ ) {
      const uint* s = Find(k, half ? l.cr[k].h2 : l.cr[k].h);
      l.sp[k] = s ? s : Zero();
      if( !half ) l.run[k] = word(l.sp[k][0]);
    }
    const int c1 = t ? d[i-1] : 0, c2 = t>1 ? d[i-2] : 0, rc = c.R && t>=c.R ? d[i-c.R] : 0;
    int nd = 1;
    for( int bt = half*4; bt<half*4+4; bt++ ) {
      const int c0 = l.c0;
      // a bit forced by the alphabet is not coded, but the models still
      // learn from it: they predict the coded bits better (book1: -0.6%)
      const int forced = tree.id[c0]<0 ? (MODE==2 ? std::max(0, int(tree.force[c0])) : (y>>(7-bt))&1) : -1;
      int* x = &X[(size_t(b)*8+bt)*KP];
      int cf = 0;
      for( int k = 0; k<K; k++ ) {
        const uint v = l.sp[k][nd], nn = (v>>2)&1023;
        int a = 0, r = 0;
        l.cr[k].m[bt] = -1;
        if( nn ) {
          const int m = ((v&3)*16+T.nq[nn])*40+T.pq[v>>20];
          l.cr[k].m[bt] = short(m);
          a = StP(map[k*2560+m]);
        }
        if( k>=1 && k<6 ) cf = cf*4+(nn==0 ? 0 : nn<3 ? 1 : nn<8 ? 2 : 3);
        x[2*k] = int(uint(a)<<16);
        l.cr[k].r[bt] = -1;
        const uint ru = l.run[k];
        if( ru&255 ) {
          const int sy = int(ru>>8);
          if( ((sy|256)>>(8-bt))==c0 ) {
            const int eb = (sy>>(7-bt))&1, q = int(std::min<uint>(ru&255, 63))*8+bt;
            l.cr[k].r[bt] = short(q*2+eb);
            r = StP(run[k*512+q]);
            if( !eb ) r = -r;
          }
        }
        x[2*k+1] = int(uint(r)<<16);
      }
      for( int m = 0; m<BK_MAXM; m++ ) {
        int r = 0;
        l.xi[m][bt] = -1;
        if( l.mlen[m] ) {
          const int sy = d[l.mptr[m]];
          if( ((sy|256)>>(8-bt))==c0 ) {
            const int eb = (sy>>(7-bt))&1, lb = T.mlq[l.mlen[m]], q = (m*34+lb)*8+bt;
            l.xi[m][bt] = short(q*2+eb);
            r = StP(mctr[q]);
            if( !eb ) r = -r;
          }
        }
        x[2*K+m] = int(uint(r)<<16);
      }
      x[2*K+BK_MAXM] = 77<<16;
      const int sel[BK_SETS] = {c0, c1*8+bt, cf, c2*8+bt, b*8+bt, rc*8+bt};
      int* x2 = &X2[(size_t(b)*8+bt)*16];
      for( int s = 0; s<S; s++ ) {
        l.se[s][bt] = sel[s];
        const int o = Clip(BDot(x, &w[s][size_t(sel[s])*KP], KP)>>12, ST_LIM);
        x2[s] = int(uint(o)<<16);
        l.se[s][8+bt] = T.sq[ST_FLIM+o];
      }
      x2[S] = 77<<16;
      const int o = Clip(BDot(x2, &w[S][size_t(c0)*16], 16)>>12, ST_FLIM);
      const int pm = T.sq[ST_FLIM+o];
      l.se[S][bt] = c0;
      l.se[S][8+bt] = pm;
      // three adaptive maps of the final probability
      const int oc = Clip(o, ST_LIM)+2048, j = oc>>7, fr = oc&127;
      const uint ah[3] = {uint(c0), uint(c1<<8|c0), (uint(c1<<8|c2)*0x9E3779B1u+uint(c0)*0x2F0F3D35u)>>16};
      int q = 0;
      for( int a = 0; a<3; a++ ) {
        const uint id = ah[a]*33+uint(j);
        q += int((apm[a][id]*uint(128-fr)+apm[a][id+1]*uint(fr))>>7);
        l.ai[a][bt] = int(id+(fr>>6));
      }
      int p = (pm*2+q)/5;
      p = std::min(65535-3, std::max(4, p));
      if( forced<0 && (net || dump) ) {
        const int sb = T.st[p>>4];
        if( dump ) dump[size_t(i)*8+bt] = short(sb);
        if( net ) p = T.sq[ST_FLIM+NetInt::Final(sb, ns[b].g, net->Node(ns[b], tree.id[c0]))];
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
      if( bt<7 ) ApmPrefetch(c1, c2, l.c0);    // the next bit's rows, a bit ahead
      nd = nd*2+bit;
    }
    if( half ) for( int k = 0; k<K; k++ ) { l.cr[k].y = byte(l.c0); l.cr[k].live = 1; }
    else {
      for( int k = 0; k<K; k++ ) {
        uint g = (l.cr[k].h+uint(l.c0))*0x9E3779B1u;
        g ^= g>>15;
        g *= 0x2D0A4C75u;
        g ^= g>>13;
        l.cr[k].h2 = g;
        __builtin_prefetch(&tab[k][size_t(g>>(32-tb[k]))*16]);
      }
      WPrefetch(b, c1, c2, rc, 1);
    }
  }

  // update jobs: contexts, matches, weight sets, the second layer, the APMs
  int Jobs() const { return K+BK_MAXM+S+1+3; }
  void Job(int q, uint t) {
    const BTabs& T = Tb();
    if( q<K ) {
      const int k = q;
      uint* mp = &map[size_t(k)*2560];
      uint* rn = &run[size_t(k)*512];
      // the slots of every lane, for writing, before the first update: the
      // lanes read them on other cores
      for( auto& l : L ) {
        const BCRec& c = l.cr[k];
        if( !c.live ) continue;
        __builtin_prefetch(&tab[k].p[size_t(c.h>>(32-tb[k]))*16], 1);
        __builtin_prefetch(&tab[k].p[size_t(c.h2>>(32-tb[k]))*16], 1);
        for( int bt = 0; bt<8; bt++ ) {               // and the map entries
          if( c.m[bt]>=0 ) __builtin_prefetch(&mp[c.m[bt]], 1);
          if( c.r[bt]>=0 ) __builtin_prefetch(&rn[c.r[bt]>>1], 1);
        }
      }
      for( auto& l : L ) {
        const BCRec& c = l.cr[k];
        if( !c.live ) continue;
        const int y = c.y;
        uint* s = Get(k, c.h);
        SlotUpd(s, y>>4);
        const uint r = s[0]&0xFFFF;
        s[0] = (s[0]&0xFFFF0000u)|((r&255) && int(r>>8)==y ? (r&255)<255 ? r+1 : r : uint(y<<8|1));
        SlotUpd(Get(k, c.h2), y&15);
        for( int bt = 0; bt<8; bt++ ) {
          const int bit = (y>>(7-bt))&1;
          if( c.m[bt]>=0 ) { uint& m = mp[c.m[bt]]; m = MapUpd(m, bit); }
          if( c.r[bt]>=0 ) { uint& m = rn[c.r[bt]>>1]; m = MapUpd(m, bit==(c.r[bt]&1)); }
        }
      }
      return;
    }
    q -= K;
    if( q<BK_MAXM ) {
      for( int b = 0; b<nl; b++ ) {
        BLane& l = L[b];
        if( !l.live ) continue;
        for( int bt = 0; bt<8; bt++ ) if( l.xi[q][bt]>=0 ) { uint& m = mctr[l.xi[q][bt]>>1]; m = MapUpd(m, ((l.c0>>(7-bt))&1)==(l.xi[q][bt]&1)); }
        if( l.mh[q]!=~0u ) mht[q][l.mh[q]] = uint(b)*cs+t;
      }
      return;
    }
    q -= BK_MAXM;
    if( q<=S ) {                                 // weights: the step's errors, over sqrt(uses in the step)
      const int kp = q==S ? 16 : KP, lr = q==S ? c.lr2 : c.lr;
      const int* x = q==S ? X2.p : X.p;
      int* wq = w[q].p;
      int* cn = cnt[q].data();
      for( auto& l : L ) if( l.live ) for( int bt = 0; bt<8; bt++ ) cn[l.se[q][bt]]++;
      for( int b = 0; b<nl; b++ ) {
        const BLane& l = L[b];
        if( !l.live ) continue;
        if( b+1<nl && L[b+1].live ) for( int bt = 0; bt<8; bt++ ) {   // the next lane's rows, for writing
          const char* p = (const char*)(wq+size_t(L[b+1].se[q][bt])*kp);
          for( int o = 0; o<kp*4; o += 64 ) __builtin_prefetch(p+o, 1);
        }
        for( int bt = 0; bt<8; bt++ ) {
          const int id = l.se[q][bt], bit = (l.c0>>(7-bt))&1;
          const int e = (bit<<16)-l.se[q][8+bt];                     // 1/65536
          // lr*e*x in 1/2^28 is lr*e*16*x; BTrain divides by 4
          const int er = Clip(int(((long long)e*int(T.isq[cn[id]])*lr*8/125+32768)>>16), 32767);
          BTrain(x+(size_t(b)*8+bt)*kp, wq+size_t(id)*kp, er, kp);
        }
      }
      for( auto& l : L ) if( l.live ) for( int bt = 0; bt<8; bt++ ) cn[l.se[q][bt]] = 0;
      return;
    }
    q -= S+1;
    for( auto& l : L ) if( l.live ) for( int bt = 0; bt<8; bt++ ) __builtin_prefetch(&apm[q][l.ai[q][bt]], 1);
    for( auto& l : L ) if( l.live ) for( int bt = 0; bt<8; bt++ ) {
      uint& a = apm[q][l.ai[q][bt]];
      a = uint(int(a)+((((l.c0>>(7-bt))&1 ? 65535 : 0)-int(a))>>6));
    }
  }

  // MODE 0: the cost only, 1 encodes, 2 decodes (writing d)
  template <int MODE> void Run(byte* d, Pool& pool, int nt, uint steps = ~0u) {
    steps = std::min(steps, Len(0));
    const int nj = Jobs();
    SpinBarrier bar(nt);
    alignas(64) std::atomic<int> cj(0);          // the next job, and the next chunk of lanes
    alignas(64) std::atomic<int> cl(0);
    // lanes go to whichever thread is free, a chunk at a time (the
    // predictions read nothing a lane writes); the jobs likewise
    const int LC = nt==1 ? nl : 4, nc = (nl+LC-1)/LC;
    auto loop = [&](int j, int) {
      // the tables (up to 1 GiB), each zeroed by all the threads
      for( auto& x : tab ) { const size_t a = x.n*j/nt, z = x.n*(j+1)/nt; memset(x.p+a, 0, (z-a)*sizeof(uint)); }
      bar.Wait();
      for( uint t = 0; t<steps; t++ ) {
        if( j==0 ) cj = 0;                       // no thread claims jobs until the next barrier
        for( int q; (q = cl.fetch_add(1, std::memory_order_relaxed))<nc; ) {
          const int a = q*LC, z = std::min(nl, a+LC);
          for( int b = a; b<z; b++ ) {
            L[b].live = t<Len(b);
            if( L[b].live ) { L[b].c0 = 1; Contexts(b, d, uint(b)*cs+t, t); }
            else for( int k = 0; k<K; k++ ) L[b].cr[k].live = 0;
          }
          for( int b = a; b<z; b++ ) if( L[b].live ) {
            const uint i = uint(b)*cs+t;
            Half<MODE>(b, d, i, t, 0, MODE==2 ? 0 : d[i]);
          }
          int nb = 0;
          NetLane* sl[BK_MAXLANES];
          int sy[BK_MAXLANES];
          for( int b = a; b<z; b++ ) if( L[b].live ) {
            const uint i = uint(b)*cs+t;
            Half<MODE>(b, d, i, t, 1, MODE==2 ? 0 : d[i]);
            if( MODE==2 ) d[i] = byte(L[b].c0);
            if( net ) { sl[nb] = &ns[b]; sy[nb++] = tree.sym[d[i]]; }
          }
          if( net ) net->StepN(sl, sy, nb);
        }
        bar.Wait();
        if( j==0 ) cl = 0;                       // no thread claims lanes until the next barrier
        // the jobs, heaviest (the contexts) first: each job's updates are in
        // lane order, so the result is the same
        for( int q; (q = cj.fetch_add(1, std::memory_order_relaxed))<nj; ) Job(q, t);
        bar.Wait();
      }
    };
    if( nt==1 ) loop(0, 0); else pool.Run(nt, loop);
  }
  double Cost() const { double s = 0; for( auto& l : L ) s += l.cost; return s; }
};
