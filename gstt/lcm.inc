// lcm.inc - PLAN.md step E: adaptive models SHARED by all lanes of a segment.
//
// The lanes of a recurrent segment advance in lockstep.  At step t every lane
// codes its byte t with the network's distribution, split into the byte's 8
// binary decisions and mixed with adaptive context models (orders 0-4 and 6,
// a match model, two weight sets, two APMs).  The tables are one set for all
// lanes: a prediction at step t sees what every lane coded at steps < t, and
// the updates of step t are applied after all lanes predicted it, in lane
// order.  Integer arithmetic only, so encoder and decoder agree on any
// compiler; the prediction phase runs on all threads, lane by lane.
//
// Unlike per-chunk adaptive models this does not degrade with the lane count:
// every lane learns from all the others.

// The context set (cfg, stored with the segment) adds to the base set
// (orders 2, 3, 4, 6, the match model, 2 weight sets, 2 APMs):
//   bit 0  text: the current word, the previous and the current word, the
//          column with the previous byte, the column with the word length
//   bit 1  binary: sparse contexts (bytes 2+3, 2+4, 1+3, 4+8, 2, 3)
//   bit 2  a third mixer weight set, selected by the previous byte
//   bit 3  hashed contexts indexed per bit node rather than in 256-entry
//          slots per context (a 2^22 table held only 16K contexts), with
//          2^26 entries in all; more match models, on 8-byte contexts (the
//          first: 5) and with bit 1 on 2-byte ones; a third
//          APM, under an order-2 hash, and the APMs weighted 3/4 rather than
//          1/4 in the final probability; the mixer's rate 0.010 (0.015 with
//          bit 1) rather than 0.020, the APMs' 1/64 with bit 1
enum { LCM_MAXH = 14, LCM_MAXIN = LCM_MAXH+7, LCM_M2 = 2, LCM_CFGS = 16 };

struct LcmBit {                  // one coded bit, for the deferred update
  uint* s[LCM_MAXH+3+LCM_M2];           // counters: o0, o1, the hashed ones, match (or 0)
  int inp[LCM_MAXIN];
  int e1, e2, e3, wb1, wb2, wb3, ia1, ia2, ia3;
  byte y;
};

struct LcmLane {
  uint mptr = 0, mlen = 0, h[LCM_MAXH] = {}, mthi = 0;
  uint w0 = 0, w1 = 0, wl = 0, ls = 0;         // word hashes, word length, line start
  uint a3b = 0;                                // the order-2 APM's context
  int mtset = 0, nrec = 0, sym = 0;
  uint mptr2[LCM_M2] = {}, mlen2[LCM_M2] = {}, mthi2[LCM_M2] = {};
  int mtset2[LCM_M2] = {};
  LcmBit rec[8];
  std::vector<int> hs;
};

static INLINE uint ISqrt(qword x) {
  qword r = 0, b = qword(1)<<62;
  while( b>x ) b >>= 2;
  while( b ) {
    if( x>=r+b ) { x -= r+b; r = (r>>1)+b; } else r >>= 1;
    b >>= 2;
  }
  return uint(r);
}

struct Lcm {
  int hb = 18, cfg = 0, nh = 4, NIN = 9, w3on = 0;
  uint csize = 0, n = 0;
  std::vector<uint> t0, t1, th[LCM_MAXH], mt;
  uint mctr[64], mctr2[LCM_M2][128];
  std::vector<uint> mt2[LCM_M2];
  int nm2 = 0, m2len[LCM_M2] = {};
  std::vector<int> w1, w2, w3;                   // 16.16
  std::vector<int64_t> acc1, acc2, acc3;
  std::vector<int> cnt1, cnt2, cnt3, touched1, touched2, touched3;
  std::vector<uint> rsq;
  APM a1, a2, a3;
  int a3on = 0, arate = 7, nodehash = 0;

  void Init(uint nn, uint cs, int lanes, int config = 0) {
    n = nn; csize = cs; cfg = config;
    nh = 4+(cfg&1 ? 4 : 0)+(cfg&2 ? 6 : 0);
    w3on = (cfg>>2)&1;
    a3on = (cfg>>3)&1;
    nodehash = a3on;
    NIN = nh+5+(a3on ? (cfg&2 ? 2 : 1) : 0);     // network, o0, o1, hashed, match, bias, more matches
    // 6 slots a byte, in 64 bits: n*6 wraps uint above 715 MB
    const int hn = ilog2up(uint(std::min<qword>(qword(std::max<uint>(n, 1))*6, 1u<<30)));
    hb = std::max(16, std::min(22, hn));
    // per-node hashing fills the tables: give them 2^26 entries in all
    // (256 MB), so 2^23 each for the 8 of the text set
    if( a3on ) hb = std::max(16, std::min(26-ilog2up(uint(nh)), hn));
    t0.assign(256, CTR_INIT);
    t1.assign(65536, CTR_INIT);
    for( int k = 0; k<nh; k++ ) th[k].assign(size_t(1)<<hb, CTR_INIT);
    mt.assign(size_t(1)<<std::max(12, hb-2), 0);
    for( auto& m : mctr ) m = CTR_INIT;
    for( auto& mm : mctr2 ) for( auto& m : mm ) m = CTR_INIT;
    nm2 = 0;
    if( a3on ) {                                 // more match models, by context length
      m2len[nm2++] = 8;
      if( cfg&2 ) m2len[nm2++] = 2;             // binary: the last occurrence of the order-2 context
    }
    for( int k = 0; k<nm2; k++ ) mt2[k].assign(mt.size(), 0);
    w1.assign(256*NIN, 0); w2.assign(64*NIN, 0); w3.assign(256*NIN, 0);
    for( int i = 0; i<256; i++ ) w1[i*NIN] = w3[i*NIN] = 65536;     // the network, weight 1
    for( int i = 0; i<64; i++ ) w2[i*NIN] = 65536;
    acc1.assign(w1.size(), 0); acc2.assign(w2.size(), 0); acc3.assign(w3.size(), 0);
    cnt1.assign(256, 0); cnt2.assign(64, 0); cnt3.assign(256, 0);
    // with bit 3: a slower mixer on text, a faster APM on binary data
    const int mlr = !a3on ? 20972 : cfg&2 ? 15000 : 10000;
    arate = a3on && (cfg&2) ? 6 : 7;
    // rate 0.02/sqrt(uses of the weight set in this step), in units of
    // stretch/256 * error/4096 -> 16.16 weights, scaled by 2^24
    rsq.resize(size_t(lanes)*8+1);
    for( size_t c = 1; c<rsq.size(); c++ ) rsq[c] = uint((qword(mlr)<<16)/ISqrt(qword(c)<<32));
    a1.Init(256);
    a3.Init(a3on ? 1<<18 : 1);
    a2.Init(65536);
  }

  // the byte's context for lane L at in-lane step t, global position i
  void NewByte(LcmLane& L, const byte* d, uint i, uint t) {
    const uint m = (1u<<hb)-1;
    static const int ord[4] = {2, 3, 4, 6};
    uint cx[LCM_MAXH];
    for( int k = 0; k<4; k++ ) {
      uint x = 0;
      for( int j = 1; j<=ord[k]; j++ ) x = (x+(t>=uint(j) ? d[i-j] : 0)+1)*0x2F0F3D35u;
      cx[k] = x;
    }
    // only this lane's bytes: the decoder knows no others before them
    auto B = [&](uint j) -> uint { return t>=j ? d[i-j] : 0; };
    int k = 4;
    if( cfg&1 ) {
      if( t ) {
        const int c = d[i-1];
        const int lc = (c>='A' && c<='Z') ? c+32 : c;
        if( (lc>='a' && lc<='z') || c>=128 ) { L.w0 = (L.w0+lc+1)*0x6F4F2A45u; L.wl++; }
        else if( L.w0 ) { L.w1 = L.w0; L.w0 = 0; L.wl = 0; }
        if( c==10 ) L.ls = i;
      } else { L.w0 = L.w1 = L.wl = 0; L.ls = i; }
      const uint col = i-L.ls;
      cx[k++] = L.w0*0x9E3779B1u+1;
      cx[k++] = (L.w0+L.w1*0x2D0A4C75u)*0x9E3779B1u+2;
      cx[k++] = ((std::min<uint>(col, 255)<<8)|B(1))*0x9E3779B1u+3;
      cx[k++] = ((std::min<uint>(col, 255)<<8)|std::min<uint>(L.wl, 255)|0x80000)*0x9E3779B1u+11;
    }
    if( cfg&2 ) {
      cx[k++] = (B(2)<<8|B(3))*0x9E3779B1u+4;
      cx[k++] = (B(2)<<8|B(4)|0x10000)*0x9E3779B1u+5;
      cx[k++] = (B(1)<<8|B(3)|0x20000)*0x9E3779B1u+6;
      cx[k++] = (B(4)<<8|B(8)|0x30000)*0x9E3779B1u+7;
      cx[k++] = (B(2)|0x40000)*0x9E3779B1u+8;
      cx[k++] = (B(3)|0x50000)*0x9E3779B1u+9;
    }
    L.a3b = ((cx[0]^(cx[0]>>15))*0x2D0A4C75u)>>14;
    for( k = 0; k<nh; k++ ) {
      uint x = cx[k];
      x ^= x>>15;
      L.h[k] = nodehash ? x*(k*2+1) : ((x*(k*2+1))<<8)&m;
    }
    if( L.mlen ) {
      if( d[L.mptr]==d[i-1] ) {
        L.mlen++; L.mptr++;
        const uint in = L.mptr%csize;           // stay inside the source lane,
        if( in==0 || in>=t || L.mptr>=n ) L.mlen = 0;   // on bytes already coded
      } else L.mlen = 0;
    }
    L.mtset = 0;
    if( t>=5 ) {
      uint x = 0;
      for( int j = 1; j<=5; j++ ) x = (x+d[i-j]+1)*0x3C6EF372u;
      const uint hi = (x>>8)&uint(mt.size()-1);
      if( !L.mlen ) {
        const uint c = mt[hi];
        if( c ) {
          const uint cin = c%csize;
          uint q = 0;
          while( q<32 && q<cin && q<t && d[c-1-q]==d[i-1-q] ) q++;
          if( q>=5 ) { L.mlen = q; L.mptr = c; }
        }
      }
      L.mthi = hi; L.mtset = 1;
    }
    if( L.mlen>60 ) L.mlen = 60;
    for( int k = 0; k<nm2; k++ ) {
      const uint ML = uint(m2len[k]);
      uint& len = L.mlen2[k];
      uint& ptr = L.mptr2[k];
      if( len ) {
        if( d[ptr]==d[i-1] ) {
          len++; ptr++;
          const uint in = ptr%csize;
          if( in==0 || in>=t || ptr>=n ) len = 0;
        } else len = 0;
      }
      L.mtset2[k] = 0;
      if( t>=ML ) {
        uint x = 0;
        for( uint j = 1; j<=ML; j++ ) x = (x+d[i-j]+1)*0x2F0F3D35u;
        const uint hi = (x>>8)&uint(mt2[k].size()-1);
        if( !len ) {
          const uint c = mt2[k][hi];
          if( c ) {
            const uint cin = c%csize;
            uint q = 0;
            while( q<64 && q<cin && q<t && d[c-1-q]==d[i-1-q] ) q++;
            if( q>=ML ) { len = q; ptr = c; }
          }
        }
        L.mthi2[k] = hi; L.mtset2[k] = 1;
      }
      if( len>120 ) len = 120;
    }
  }

  // codes (dec: decodes) lane L's byte at position i; F: the network's
  // frequencies over the 256 byte values (0 outside the alphabet)
  int Code(LcmLane& L, Rangecoder& rc, const byte* d, uint i, uint t, const uint* F, int c, int dec) {
    uint64_t S[512];
    for( int k = 0; k<256; k++ ) S[256+k] = F[k];
    for( int k = 255; k>=1; k-- ) S[k] = S[2*k]+S[2*k+1];
    NewByte(L, d, i, t);
    const int c1 = t ? d[i-1] : 0;
    int c0 = 1;
    L.nrec = 0;
    for( int b = 0; b<8; b++ ) {
      const uint64_t z0 = S[2*c0], z1 = S[2*c0+1];
      if( !z0 || !z1 ) { c0 = (c0<<1)|(z1 ? 1 : 0); continue; }
      int pn = int((z1*4096+(z0+z1)/2)/(z0+z1));
      pn = std::max(1, std::min(4095, pn));
      LcmBit& R = L.rec[L.nrec++];
      R.s[0] = &t0[c0];
      R.s[1] = &t1[(c1<<8)|c0];
      if( nodehash ) for( int k = 0; k<nh; k++ ) R.s[2+k] = &th[k][((L.h[k]+uint(c0))*0x9E3779B1u)>>(32-hb)];
      else for( int k = 0; k<nh; k++ ) R.s[2+k] = &th[k][L.h[k]+c0];
      R.inp[0] = Stretch(pn);
      int cf = 0;
      for( int k = 0; k<nh+2; k++ ) {
        const uint s = *R.s[k];
        R.inp[1+k] = (k>=2 && (s&1023)==0) ? 0 : Stretch(CtrP(s));   // unseen: no vote
        if( k>=2 && k<6 ) cf += (s&1023)!=0;
      }
      const int im = nh+3;                       // the match model's input
      R.s[nh+2] = 0; R.inp[im] = 0;
      int ms = 0;
      if( L.mlen ) {
        const int pb = d[L.mptr];
        if( ((pb+256)>>(8-b))==c0 ) {
          const int eb = (pb>>(7-b))&1;
          R.s[nh+2] = &mctr[std::min<uint>(L.mlen, 31)*2+eb];
          R.inp[im] = Stretch(CtrP(*R.s[nh+2]));
          ms = L.mlen>16 ? 2 : 1;
        }
      }
      R.inp[im+1] = 256;
      for( int k = 0; k<nm2; k++ ) {
        R.s[nh+3+k] = 0;
        R.inp[im+2+k] = 0;
        if( L.mlen2[k] ) {
          const int pb = d[L.mptr2[k]];
          if( ((pb+256)>>(8-b))==c0 ) {
            const int eb = (pb>>(7-b))&1;
            R.s[nh+3+k] = &mctr2[k][std::min<uint>(L.mlen2[k]/2, 63)*2+eb];
            R.inp[im+2+k] = Stretch(CtrP(*R.s[nh+3+k]));
            if( !ms ) ms = 1;
          }
        }
      }
      R.wb1 = c0*NIN;
      R.wb2 = (ms*5+cf)*NIN;
      R.wb3 = c1*NIN;
      int64_t x1 = 0, x2 = 0, x3 = 0;
      for( int k = 0; k<NIN; k++ ) { x1 += int64_t(R.inp[k])*w1[R.wb1+k]; x2 += int64_t(R.inp[k])*w2[R.wb2+k]; }
      if( w3on ) for( int k = 0; k<NIN; k++ ) x3 += int64_t(R.inp[k])*w3[R.wb3+k];
      const int s1 = int(std::max<int64_t>(-2047, std::min<int64_t>(2047, x1>>16)));
      const int s2 = int(std::max<int64_t>(-2047, std::min<int64_t>(2047, x2>>16)));
      const int s3 = int(std::max<int64_t>(-2047, std::min<int64_t>(2047, x3>>16)));
      const int p1 = Squash(s1), p2 = Squash(s2), p3 = Squash(s3);
      const int pm = w3on ? Squash((s1+s2+s3)*21>>6) : Squash((s1+s2)>>1);
      const int q1 = ApmAt(a1, pm, c0, R.ia1), q2 = ApmAt(a2, pm, c0|(c1<<8), R.ia2);
      int p;
      if( a3on ) {
        const int q3 = ApmAt(a3, pm, int((L.a3b+uint(c0)*0x9E3779B1u)&((1u<<18)-1)), R.ia3);
        p = (2*pm+6*((q1+q2+2*q3)>>2)+4)>>3;
      } else p = (6*pm+q1+q2+4)>>3;
      p = std::max(1, std::min(4095, p));
      int y = dec ? 0 : (c>>(7-b))&1;
      y = (int)rc.rc_BProcess(uint(4096-p)<<3, y);
      R.y = byte(y);
      R.e1 = (y<<12)-p1;
      R.e2 = (y<<12)-p2;
      R.e3 = (y<<12)-p3;
      c0 = (c0<<1)|y;
    }
    return c0&255;
  }

  // The deferred updates of step t, as independent jobs: one per counter
  // table, weight set, APM, and the match tables.  Each job applies its
  // updates in lane order, then bit order, as one serial pass would: jobs
  // touch disjoint state, so they can run in any order and on any thread.
  int UpdateJobs() const { return nh+3+nm2+3+3+1; }
  void UpdateJob(std::vector<LcmLane>& lanes, int q, uint t) {
    const int nc = nh+3+nm2;                     // counters: o0, o1, hashed, match models
    if( q<nc ) {
      const uint lim = q<nh+2 ? 255 : 1023;
      for( auto& L : lanes ) for( int r = 0; r<L.nrec; r++ )
        if( uint* s = L.rec[r].s[q] ) CtrUpdate(*s, L.rec[r].y, lim);
      return;
    }
    q -= nc;
    if( q<3 ) {                                  // mixer weight set q
      if( q==2 && !w3on ) return;
      std::vector<int>& w = q==0 ? w1 : q==1 ? w2 : w3;
      std::vector<int64_t>& acc = q==0 ? acc1 : q==1 ? acc2 : acc3;
      std::vector<int>& cnt = q==0 ? cnt1 : q==1 ? cnt2 : cnt3;
      std::vector<int>& touched = q==0 ? touched1 : q==1 ? touched2 : touched3;
      for( auto& L : lanes ) for( int r = 0; r<L.nrec; r++ ) {
        const LcmBit& R = L.rec[r];
        const int wb = q==0 ? R.wb1 : q==1 ? R.wb2 : R.wb3, e = q==0 ? R.e1 : q==1 ? R.e2 : R.e3;
        if( !cnt[wb/NIN]++ ) touched.push_back(wb/NIN);
        for( int k = 0; k<NIN; k++ ) acc[wb+k] += int64_t(R.inp[k])*e;
      }
      for( int s : touched ) {
        const int64_t f = rsq[cnt[s]];
        for( int k = 0; k<NIN; k++ ) { w[s*NIN+k] += int((acc[s*NIN+k]*f)>>24); acc[s*NIN+k] = 0; }
        cnt[s] = 0;
      }
      touched.clear();
      return;
    }
    q -= 3;
    if( q<3 ) {                                  // APM q
      if( q==2 && !a3on ) return;
      APM& a = q==0 ? a1 : q==1 ? a2 : a3;
      for( auto& L : lanes ) for( int r = 0; r<L.nrec; r++ ) {
        const LcmBit& R = L.rec[r];
        ApmUpd(a, q==0 ? R.ia1 : q==1 ? R.ia2 : R.ia3, R.y, arate);
      }
      return;
    }
    for( size_t b = 0; b<lanes.size(); b++ )     // the match tables
      if( lanes[b].mtset ) mt[lanes[b].mthi] = uint(b)*csize+t;
    for( int k = 0; k<nm2; k++ ) for( size_t b = 0; b<lanes.size(); b++ )
      if( lanes[b].mtset2[k] ) mt2[k][lanes[b].mthi2[k]] = uint(b)*csize+t;
  }
};

// A spinning barrier for the threads of one Pool::Run: the lockstep loop
// meets twice per byte, too often for a condition variable.
struct SpinBarrier {
  std::atomic<int> count{0}, gen{0};
  const int n;
  explicit SpinBarrier(int k) : n(k) {}
  void Wait() {
    const int g = gen.load(std::memory_order_acquire);
    if( count.fetch_add(1, std::memory_order_acq_rel)+1==n ) {
      count.store(0, std::memory_order_relaxed);
      gen.fetch_add(1, std::memory_order_release);
      return;
    }
    for( int spin = 0; gen.load(std::memory_order_acquire)==g; spin++ ) {
      if( spin<256 ) {
#if defined(__SSE2__)
        _mm_pause();
#endif
      } else std::this_thread::yield();
    }
  }
};

// Codes (dec=0) or decodes (dec=1) a segment of n bytes in lanes of csize
// with the network and the shared models; rc[b] is lane b's coder, already
// started.  The decoder writes d.  With a device the network steps of all
// lanes run there, one launch per step; false: the device failed, and the
// caller starts again on the host.
//
// All threads run the loop over the steps.  Per step: phase A codes the
// lanes' bytes (any thread takes any lane); phase B runs the shared models'
// update jobs and, as the next step depends only on the bytes just coded,
// the network steps of the next step (or thread 0 launches the device's).
// The output does not depend on the thread count.
static bool RnnLockstep(const RnnInt& I, byte* d, uint n, uint csize, const byte* al, const byte* idx,
                        std::vector<Rangecoder>& rc, Pool& pool, int dec, int cfg = 0) {
  const int nl = (int)NChunks(n, csize), na = I.c.A;
  std::unique_ptr<Lcm> M(new Lcm);
  M->Init(n, csize, nl, cfg);
  std::vector<LcmLane> lanes(nl);
  for( auto& L : lanes ) { L.hs.resize(I.c.h); I.Start(L.hs.data()); L.sym = na; }
  std::unique_ptr<RnnClInt> dev(Ocl() ? RnnMakeIntDev(I, n, csize) : 0);
  if( Ocl() && !dev ) return false;
  std::vector<int> prev(dev ? nl : 0);
  std::vector<uint> fq(size_t(nl)*na);           // every lane's frequencies for its next byte
  auto net = [&](int b) {
    int lg[256];
    I.Step(lanes[b].hs.data(), lanes[b].sym, lg);
    RnnFreqs(lg, na, &fq[size_t(b)*na]);
  };
  auto devstep = [&](uint t) {
    for( int b = 0; b<nl; b++ ) prev[b] = lanes[b].sym;
    return dev->Step(prev.data(), t==0, fq.data());
  };
  if( dev ) { if( !devstep(0) ) return false; }
  else pool.Run(nl, [&](int b, int) { net(b); });
  const int nq = M->UpdateJobs(), nt = pool.n_threads;
  SpinBarrier bar(nt);
  std::atomic<int> ca(0), cb(0), fail(0);
  const uint steps = std::min(csize, n);           // lane 0, the longest
  pool.Run(nt, [&](int j, int) {
    uint F[256];
    for( uint t = 0; t<steps; t++ ) {
      for( int b; (b = ca.fetch_add(1))<nl; ) {
        LcmLane& L = lanes[b];
        const uint i = uint(b)*csize+t;
        if( i>=n ) {                             // an ended lane: nothing for the update
          L.nrec = 0; L.mtset = 0;
          for( int k = 0; k<M->nm2; k++ ) L.mtset2[k] = 0;
          continue;
        }
        memset(F, 0, sizeof(F));
        const uint* f = &fq[size_t(b)*na];
        for( int k = 0; k<na; k++ ) F[al[k]] = f[k];
        const int c = M->Code(L, rc[b], d, i, t, F, dec ? 0 : d[i], dec);
        if( dec ) d[i] = byte(c);
        L.sym = idx[c];
      }
      bar.Wait();
      if( j==0 ) ca = 0;
      const int nn = t+1<steps && !dev ? nl : 0;   // the host's network steps for t+1
      if( j==0 && dev && t+1<steps && !devstep(t+1) ) fail = 1;
      for( int q; (q = cb.fetch_add(1))<nq+nn; ) {
        if( q<nq ) M->UpdateJob(lanes, q, t);
        else if( size_t(q-nq)*csize+t+1<n ) net(q-nq);
      }
      bar.Wait();
      if( j==0 ) cb = 0;
      if( fail ) return;
    }
  });
  return !fail;
}
