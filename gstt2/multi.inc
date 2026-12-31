// multi.inc - the segments of an archive decoded by several backends at once:
// OpenCL devices, and the host with its pool of threads.
//
// The segments do not depend on each other, so a backend that is free takes
// one that waits.  A thread of its own serves each backend: a device's queues
// its launches, moves its data and waits for it, the host's is one of its
// pool.  The host's decoding keeps all of its threads in step, several times
// an epoch: one that loses its processor stops them all, and a device whose
// thread does not run stands still between two segments.  So the pool is
// smaller than the machine (HostThreads), by a thread for each device and,
// with 8 left or more and several segments, one for the output (joining,
// checksums, writing), which is the main thread's work here.
//
// A device is opened in its own thread, while the others decode: a driver
// takes up to half a second for that, as long as the host for a small
// archive.  And the archive's end does not wait for a device that opens,
// builds its kernels or still runs what another one has ended: its thread is
// left (Schedule::Stop), and the process ends without closing it.
//
// The backends may be very unlike (an RTX 3090 decodes 30 MB/s, a CPU 2 or
// 3), and a segment cannot be divided.  One that takes any segment as soon as
// it is free would often be the last to end, with all others waiting for it.
// So a backend takes a segment only if the archive is done earlier for it,
// by what the others are expected to need for all that waits (Pick), and a
// slow one plans which segments fill the time it has (Plan).  What a segment
// takes is known from the first one's progress on (Look), not before: a model
// (Backend::Model) knows how much work a segment is, but a GPU may need 60
// times the time that it says (an HD 7950: 6 s instead of 0.1).  Until then
// nobody counts on that backend: the host takes the smallest segments from
// the archive's end, and what the backend decodes itself, when nothing waits.
// When nothing waits that is worth taking, a backend decodes again what
// another one is expected to end later than that (Twin), and the first to
// end stops the other: a wrong estimate costs little.  Fast backends take
// segments from the archive's start, as the output wants them, slow ones
// from its end.
//
// A backend may decode several segments in one run (Backend::Joins): a GPU
// that has too little to do with one.  It takes the one that Pick gives it and
// others that wait.

struct DecJob {
  int si = 0, mode = 0;                          // the segment, its mode with the flags
  std::vector<Piece> runs;
  uint n = 0;
  const byte* raw = 0;                           // its bytes as they are, or
  int fill = -1;                                 // its only symbol, or:
  BankCfg c;
  Tree tr;
  const byte* mp = 0;                            // its model's bytes, until they are read into net
  const byte* me = 0;
  std::unique_ptr<NetInt> net;
  const byte* code = 0;
  std::vector<uint> len;
  // under the schedule's lock
  enum { WAIT, RUNS, DONE };
  int state = WAIT, fails = 0;                   // fails: of devices that decoded it
  uint bad = 0, on = 0;                          // the backends that cannot decode it, and that do (bits)
  int held = -1;                                 // the slow backend that means to
  std::atomic<bool> stop{false};
  std::vector<byte> d;                           // the result
  void Again() { state = WAIT; fails = 0; bad = on = 0; held = -1; stop = false; std::vector<byte>().swap(d); }
};

struct Backend {
  enum { OPENS, LIVE, AWAY, DEAD };              // not ready yet; at work; it failed and is opened again; given up
  enum { RAN, STOPPED, REFUSED, FAILED };
  std::string name;
  bool dev = false;
  bool spare = false;                            // only for what no other can do
  int state = LIVE;
  // the time a segment takes, against Model's, with a network and without
  double scale[2] = {1, 1};
  bool known[2] = {};
  double guess = 0;                              // and as the first one's progress has it (0: nothing known)
  DecJob* job = 0;                               // what it decodes (of several the first), since when, the time expected
  qword all = 0;                                 // the bytes of all that it decodes
  double t0 = 0, est = 0, model = 0;             // (model: the time as Model has it)
  std::atomic<double> began{0};                  // when the run's kernels were there: it counts from then on
  std::atomic<qword> at{0};                      // how many bytes of it are done, if known
  double other = 0;                              // the last run's time that the next will not take (the kernels' builds)
  int segs = 0, lost = 0;                        // decoded; decoded in vain, whole or in part
  size_t bytes = 0;
  double busy = 0, core = 0;                     // the time with a segment; of it, the decoding alone
  double ran = 0;                                // that of the run in work (its own thread's)
  virtual ~Backend() {}
  virtual bool Begin() { return true; }          // in its thread, before all else; false: it takes no part
  virtual bool Can(const DecJob&) const { return true; }
  virtual double Model(const DecJob&) const = 0; // seconds
  virtual int Run(const DecJob& j, byte* d, const std::atomic<bool>& stop) = 0;
  typedef std::vector<DecJob*> Jobs;
  virtual size_t Most(const DecJob&) const { return 1; }                      // how many segments like this one a run at most
  virtual bool Joins(const Jobs&, const DecJob&) const { return false; }      // whether a run of those can have this one too
  virtual int RunAll(const Jobs& v, std::vector<byte>* d) { return Run(*v[0], d[0].data(), v[0]->stop); }
  virtual bool Reopen() { return false; }
  virtual void Beside(int devs, size_t jobs) { (void)devs; (void)jobs; }      // before a run, under the lock: the devices at work
  bool Proven() const { return known[0] || known[1] || guess>0; }
  double Cost(const DecJob& j) const { const int k = j.net!=0; return Model(j)*(known[k] ? scale[k] : known[!k] ? scale[!k] : guess>0 ? guess : 1); }
  double Since() const { const double b = began.load(std::memory_order_relaxed); return b>t0 ? b : t0; }
  // what the run's progress says of the speed, from a twentieth on
  void Look(double now) {
    const double a = double(at.load(std::memory_order_relaxed));
    if( job && !known[0] && !known[1] && a*20>all && model>0 ) guess = std::max(1e-3, (now-Since())*all/a/model);
  }
  void Timed(const Jobs& v, double t) {
    const int k = v[0]->net!=0;
    double m = 0;
    for( const DecJob* j : v ) m += Model(*j);
    const double x = std::max(1e-3, t/std::max(1e-9, m));
    scale[k] = known[k] ? (scale[k]+x)/2 : x;
    known[k] = true;
  }
  // the time it still needs: by its progress, or by the estimate; past that,
  // as long again as it is late.  Nothing known: no end in sight
  double Left(double now) const {
    const double el = now-Since(), a = double(at.load(std::memory_order_relaxed));
    return a*20>all ? el*(all-a)/a : Proven() ? fabs(est-el) : 1e9;
  }
};

// a segment's work a byte, against 8 contexts' (as the search counts it)
static double DecUnits(const DecJob& j) { const int K = int(j.c.ctx.size()); return (K+MixInputs(K)/4.0)/16; }

// the host's threads beside so many devices, of T, for so many segments
static int HostThreads(int T, int devs, size_t jobs) {
  if( !devs ) return T;
  const int k = T-devs;
  return std::max(1, k>=8 && jobs>1 ? k-1 : k);
}

struct HostBackend : Backend {
  Pool& pool;
  const int T;                                   // -t
  HostBackend(Pool& p, int t) : pool(p), T(t) { Beside(0, 1); }
  void Beside(int devs, size_t jobs) override {
    pool.Limit(HostThreads(T, devs, jobs));
    name = "the host ("+std::to_string(pool.n_threads)+(pool.n_threads>1 ? " threads)" : " thread)");
  }
  bool Begin() override {
#if defined(__SSE3__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
    return true;
  }
  // (a 12900KF's 16 threads: 2.6 MB/s, others' up to twice that by thread)
  double Model(const DecJob& j) const override { return j.n*DecUnits(j)*(j.net ? 1.3 : 1)/(200e3*pool.n_threads); }
  int Run(const DecJob& j, byte* d, const std::atomic<bool>& stop) override {
    const double t = wall();
    Bank b(j.n, j.c, j.tr, pool);
    b.stop = &stop; b.at = &at;
    const bool r = b.Decode(d, j.c, j.net.get(), j.code, j.len);
    ran += wall()-t;
    return r ? RAN : STOPPED;
  }
};

#if GSTT_OPENCL
#if defined(_WIN32)
extern "C" {
__declspec(dllimport) void* __stdcall GetCurrentThread();
__declspec(dllimport) int __stdcall SetThreadPriority(void*, int);
}
#else
#include <sys/resource.h>
#endif
// the calling thread goes before those that compute (a GPU's: it does little,
// but the GPU waits for it).  Without the right to it, nothing changes
static void Urgent() {
#if defined(_WIN32)
  SetThreadPriority(GetCurrentThread(), 1);      // THREAD_PRIORITY_ABOVE_NORMAL
#elif defined(__linux__)
  if( setpriority(PRIO_PROCESS, 0, -5) ) {}      // (Linux: of this thread)
#endif
}

struct DevBackend : Backend {
  OclDev D;
  const int index, verbose;
  std::unique_ptr<BankCl> bank;
  std::unique_ptr<ManyCl> many;
  bool shared = false;                           // the device has the host's memory
  DevBackend(int n, int slot, int v) : index(n), verbose(v) {
    dev = true;
    state = OPENS;
    name = "device "+std::to_string(n);
    D.slot = slot;
  }
  // opens the device, unless it is a CPU's: the host decodes instead
  bool Begin() override {
    if( !BankCl::Runs(index) ) { if( verbose ) say("opencl device %d: a CPU, the host's own code decodes instead\n", index); return false; }
    // (after a failure, in a new process: it may still need a while)
    for( int k = 0; k<3 && g_re.total && !D.Open(index, verbose); k++ ) { D.Close(); std::this_thread::sleep_for(std::chrono::seconds(1<<k)); }
    if( !D.ok && !D.Open(index, verbose) ) return false;
    if( verbose ) say("opencl device %d: %s\n", index, D.name.c_str());
    cl_uint u = 0;
    shared = p_clGetDeviceInfo(D.dev, 0x1035 /* CL_DEVICE_HOST_UNIFIED_MEMORY */, sizeof(u), &u, 0)==CL_SUCCESS && u;
    if( D.type&CL_DEVICE_TYPE_GPU ) Urgent();
    return true;
  }
  // what BankCl::Run would refuse at once
  bool Can(const DecJob& j) const override { return BankCl::Width(D) && (getenv("GSTT2_CL_W") || NChunks(j.n, j.c.csize)>=32); }
  // an RTX 3090 (82 units): 14 us for a byte of all lanes, and 49 MB/s
  double Model(const DecJob& j) const override {
    const double cu = std::max(1u, D.cu), w = j.n*DecUnits(j)*(j.net ? 1.35 : 1);
    if( !(D.type&CL_DEVICE_TYPE_GPU) ) return w/(40e3*cu);
    if( shared ) return w/(20e3*cu);
    return j.c.csize*14e-6+w*0.0204e-6*82/cu;
  }
  int Run(const DecJob& j, byte* d, const std::atomic<bool>& stop) override {
    const double b0 = D.build_s;
    if( !bank ) bank.reset(new BankCl(D));
    bank->stop = &stop; bank->done = &at; bank->began = &began;
    const bool r = bank->Run(2, j.c, d, j.n, j.tr, j.net.get(), ~0u, j.code, j.len, 0, 0, 0);
    bank->stop = 0; bank->done = 0; bank->began = 0;
    other += D.build_s-b0;
    if( r ) ran += bank->run_s;
    return r ? RAN : !D.ok ? FAILED : stop ? STOPPED : REFUSED;
  }
  // several at once (many_cl.inc)
  bool Many(const DecJob& j) const { return ManyCl::Can(D, j.c, j.n, j.net.get()); }
  size_t Most(const DecJob& j) const override { return Many(j) ? ManyCl::Segs(D, j.net!=nullptr) : 1; }
  bool Joins(const Jobs& v, const DecJob& j) const override {
    if( !Many(j) || !(ManyCl::ShapeOf(j.c, j.net.get())==ManyCl::ShapeOf(v[0]->c, v[0]->net.get())) ) return false;
    qword s = ManyCl::Bytes(j.c, j.n);
    for( const DecJob* x : v ) s += ManyCl::Bytes(x->c, x->n);
    return s<=ManyCl::Room(D);
  }
  int RunAll(const Jobs& v, std::vector<byte>* d) override {
    const double b0 = D.build_s;
    other = 0;
    if( Many(*v[0]) ) {
      bank.reset();                              // (its buffers)
      if( !many ) many.reset(new ManyCl(D));
      std::vector<ManyCl::Job> js;
      many->stop.clear(); many->done = &at; many->began = &began;
      for( size_t k = 0; k<v.size(); k++ ) { js.push_back({&v[k]->c, d[k].data(), v[k]->n, &v[k]->tr, v[k]->net.get(), v[k]->code, &v[k]->len}); many->stop.push_back(&v[k]->stop); }
      const bool r = many->Run(js);
      other = D.build_s-b0;
      if( r ) ran += many->run_s;
      if( r || !D.ok ) return r ? RAN : FAILED;
      if( many->Stopped() ) return STOPPED;
    }
    many.reset();
    int r = RAN;
    for( size_t k = 0; k<v.size() && r==RAN; k++ ) r = Run(*v[k], d[k].data(), v[k]->stop);
    return r;
  }
  bool Reopen() override { bank.reset(); many.reset(); return D.Reopen()!=0; }      // (its kernels and buffers: the old context's)
};
#endif

struct Schedule {
  std::vector<Backend*> be;
  std::vector<DecJob*> jobs;                     // in the archive's order
  std::recursive_mutex& omx;                     // the output's (Relaunch removes it)
  std::mutex mx;
  std::condition_variable cv, cv_out, cv_end;
  std::deque<DecJob*> out;                       // decoded, for Next
  std::vector<std::thread> th;
  bool quit = false;
  int ended = 0;                                 // threads that are through
  double first = 0, last = 0;                    // from the first segment's start to the last one's end

  Schedule(const std::vector<Backend*>& b, const std::vector<DecJob*>& j, std::recursive_mutex& o) : be(b), jobs(j), omx(o) {}
  ~Schedule() { Stop(true); }
  void Start() {
    if( jobs.empty() ) return;
    g_working = true;
    for( size_t k = 0; k<be.size(); k++ ) th.emplace_back([this, k] {
      Work(int(k));
      std::lock_guard<std::mutex> l(mx);
      ended++;
      cv_end.notify_all();
    });
  }
  // the end of the threads; wait: of all, else of those that are through at
  // once.  False: others go on (the process has to end before what they use,
  // this included: Leave)
  bool Stop(bool wait) {
    {
      std::unique_lock<std::mutex> l(mx);
      quit = true;
      for( DecJob* j : jobs ) if( j->on ) j->stop = true;
      cv.notify_all();
      if( !wait && !cv_end.wait_for(l, std::chrono::milliseconds(5), [&] { return ended==int(th.size()); }) ) {
        for( auto& t : th ) t.detach();
        th.clear();
        return false;
      }
    }
    for( auto& t : th ) t.join();
    th.clear();
    g_working = false;
    return true;
  }
  // a decoded segment, when there is one
  DecJob* Next() {
    std::unique_lock<std::mutex> l(mx);
    cv_out.wait(l, [&] { return !out.empty(); });
    DecJob* j = out.front();
    out.pop_front();
    return j;
  }

  // when backends that are free at v's first and would need its second for
  // all of some work have done it together, were it divisible at will
  static double Fluid(std::vector<std::pair<double, double>>& v) {
    std::sort(v.begin(), v.end());
    double t = 1e300, s = 0, r = 0;
    for( auto& x : v ) {
      if( x.second<1e-9 ) return 0;              // (no work is left)
      if( t<=x.first ) break;
      s += 1/x.second; r += x.first/x.second; t = (1+r)/s;
    }
    return t;
  }
  bool Waits(const DecJob& j, uint bit) const { return j.state==DecJob::WAIT && !(j.bad&bit); }

  // the segment that backend m decodes next, or none (yet)
  DecJob* Pick(int m) {
    Backend& b = *be[m];
    const uint bit = 1u<<m;
    uint others = 0;
    for( size_t k = 0; k<be.size(); k++ ) if( int(k)!=m && !be[k]->spare && be[k]->state!=Backend::DEAD ) others |= 1u<<k;
    // what no other can do, before the rest
    for( DecJob* j : jobs ) if( Waits(*j, bit) && (j->bad&others)==others ) return j;
    if( b.spare ) return 0;
    const double now = wall();
    for( Backend* x : be ) x->Look(now);
    std::vector<Way> w;                          // what it can take: not what a slow one holds, if there is more
    double mine = 0;
    for( int all = 0; all<2 && w.empty(); all++ )
      for( DecJob* j : jobs ) if( Waits(*j, bit) && (all || j->held<0 || j->held==m) ) w.push_back({j, b.Cost(*j), 0, 0});
    if( w.empty() ) return Twin(m, now);
    // the others' time for all that waits, from when each is free
    std::vector<std::pair<double, double>> o, v;
    std::vector<int> id;
    double least = 1e300, rate = 0;
    int peers = 0;
    bool blind = false;                          // there are some of which nothing is known
    for( DecJob* j : jobs ) if( Waits(*j, bit) ) mine += b.Cost(*j);
    for( size_t k = 0; k<be.size(); k++ ) if( others>>k&1 ) {
      if( !be[k]->Proven() ) { blind = true; continue; }
      double c = 0;
      for( DecJob* j : jobs ) if( j->state==DecJob::WAIT && !((j->bad>>k|j->bad>>m)&1) ) c += be[k]->Cost(*j);
      if( c<=0 ) continue;                       // (it can do none of them)
      peers += c<2*mine;
      // two that are free must not leave a segment to each other: the slower
      // one, or of two alike the later one, does not count for the other
      if( be[k]->state==Backend::LIVE && !be[k]->job && (c>mine || (c==mine && int(k)>m)) ) continue;
      o.push_back({be[k]->state==Backend::AWAY ? 5 : be[k]->job ? be[k]->Left(now) : 0, c});
      id.push_back(int(k));
      least = std::min(least, c); rate += 1/c;
    }
    if( blind && o.empty() && !b.dev ) {
      DecJob* j = 0;
      for( const Way& x : w ) if( !j || x.j->n<=j->n ) j = x.j;
      return j;
    }
    v = o;
    const double none = Fluid(v);
    if( mine>2*least ) {
      for( Way& x : w ) for( size_t i = 0; i<o.size(); i++ ) if( !(x.j->bad>>id[i]&1) ) x.gain += be[id[i]]->Cost(*x.j)/o[i].second/rate/o.size();
      DecJob* j = Plan(m, w, none);
      return j ? j : None(m, now);
    }
    double best = 1e300, most = 0;
    for( Way& x : w ) {
      v = o;
      for( size_t i = 0; i<v.size(); i++ ) if( !(x.j->bad>>id[i]&1) ) v[i].second -= be[id[i]]->Cost(*x.j);
      v.push_back({x.c, mine-x.c});
      x.end = std::max(x.c, Fluid(v));
      best = std::min(best, x.end);
    }
    if( best>=none*0.99 ) return None(m, now);
    // of those about as good the first; near the end, with others as fast,
    // the largest
    const double lim = best*1.02+0.001;
    DecJob* j = 0;
    const bool tail = peers && w.size()<=size_t(3*(peers+1));
    for( const Way& x : w ) if( x.end<=lim && (!j || (tail && x.c>most*1.05)) ) { j = x.j; most = x.c; }
    return j;
  }
  struct Way { DecJob* j; double c, end, gain; };          // a segment, this backend's time for it, the end if it takes it, what the others save
  // a slow backend's choice, where the others need the time none for all of
  // the work: of the last 64 segments of w those that it does in the time
  // that the others then need for the rest, as near to that as it goes.  It
  // starts with the largest and holds the others
  DecJob* Plan(int m, const std::vector<Way>& w, double none) {
    constexpr int N = 1000;                      // steps of the time none
    const int nw = int(std::min<size_t>(w.size(), 64));
    std::vector<float> save(N+1, -1.f);          // by the time taken, the most that the others save
    std::vector<std::vector<char>> took(nw, std::vector<char>(N+1, 0));
    save[0] = 0;
    auto at = [&](int i) -> const Way& { return w[w.size()-1-i]; };
    auto len = [&](int i) { return std::max(1, int(std::min(double(N+1), at(i).c*1.03/none*N+0.5))); };     // (3%: the estimates' error)
    for( int i = 0; i<nw; i++ )
      for( int l = len(i), t = N; t>=l; t-- ) {
        const float x = save[t-l]<0 ? -1.f : save[t-l]+float(at(i).gain);
        if( x>save[t]+1e-6f ) { save[t] = x; took[i][t] = 1; }
      }
    int t = 0;
    double best = none*0.99;
    for( int k = 1; k<=N; k++ ) if( save[k]>=0 ) { const double e = std::max(none*k/N, none-save[k]); if( e<best-1e-9 ) { best = e; t = k; } }
    for( const Way& x : w ) if( x.j->held==m ) x.j->held = -1;
    DecJob* j = 0;
    double most = 0;
    for( int i = nw; i-- && t; ) if( took[i][t] ) {
      const Way& x = at(i);
      x.j->held = m;
      if( x.c>most ) { most = x.c; j = x.j; }
      t -= len(i);
    }
    return j;
  }
  // nothing that waits is worth it for backend m: a twin; but if all rest, the
  // first segment goes to the one that decodes it fastest
  DecJob* None(int m, double now) {
    if( DecJob* j = Twin(m, now) ) return j;
    for( Backend* x : be ) if( x->job && !x->spare ) return 0;
    for( DecJob* j : jobs ) if( Waits(*j, 1u<<m) ) {
      const double c = be[m]->Cost(*j);
      for( size_t k = 0; k<be.size(); k++ )
        if( int(k)!=m && !be[k]->spare && be[k]->state==Backend::LIVE && !(j->bad>>k&1) ) {
          const double x = be[k]->Cost(*j);
          if( x<c || (x==c && int(k)<m) ) return 0;
        }
      return j;
    }
    return 0;
  }
  // a segment that others decode (alone or with more in one run), if this
  // backend ends it earlier than all of them: a fast device may open last
  DecJob* Twin(int m, double now) {
    DecJob* t = 0;
    double most = 0;
    for( DecJob* j : jobs ) {
      if( j->state!=DecJob::RUNS || ((j->bad|j->on)>>m&1) || !j->on ) continue;
      double left = 1e300;
      for( size_t k = 0; k<be.size(); k++ ) if( j->on>>k&1 ) left = std::min(left, be[k]->Left(now));
      const double gain = left-(be[m]->Cost(*j)*1.1+0.005);
      if( gain>most ) { most = gain; t = j; }
    }
    return t;
  }

  // the segment j, which waits, and those that backend b (its bit) decodes
  // with it: of the ones that wait, in runs of about the same number (none if
  // another backend is faster: j is what it has the time for)
  std::vector<DecJob*> With(const Backend& b, DecJob* j, uint bit) {
    std::vector<DecJob*> v(1, j), w;
    const size_t most = b.Most(*j);
    if( most<2 ) return v;
    for( Backend* x : be ) if( x!=&b && !x->spare && x->state==Backend::LIVE && x->Proven() && b.Proven() && x->Cost(*j)<b.Cost(*j) ) return v;
    for( DecJob* x : jobs ) if( x!=j && Waits(*x, bit) && x->held<0 && b.Joins(v, *x) ) w.push_back(x);
    const size_t n = w.size()+1, k = (n+most-1)/most, each = (n+k-1)/k;
    for( DecJob* x : w ) if( v.size()<each && b.Joins(v, *x) ) v.push_back(x);
    return v;
  }

  void Work(int m) {
    Backend& b = *be[m];
    const uint bit = 1u<<m;
    const bool in = b.Begin();
    std::unique_lock<std::mutex> l(mx);
    b.state = in ? Backend::LIVE : Backend::DEAD;
    for( DecJob* j : jobs ) if( !in || !b.Can(*j) || (b.dev && j->fails>=2) ) j->bad |= bit;
    cv.notify_all();
    if( !in ) {
      for( Backend* x : be ) if( !x->spare && x->state!=Backend::DEAD ) return;
      if( !quit ) say("gstt2: running on the host\n");
      return;
    }
    // (a device that is a CPU's leaves at once, and its thread to the host)
    if( !b.dev ) cv.wait_for(l, std::chrono::milliseconds(20), [&] { for( Backend* x : be ) if( x->state==Backend::OPENS ) return quit; return true; });
    while( !quit ) {
      DecJob* j = Pick(m);
      // (what others need changes with time: look again)
      if( !j ) { cv.wait_for(l, std::chrono::milliseconds(b.spare ? 200 : 5)); continue; }
      const std::vector<DecJob*> v = j->state==DecJob::WAIT ? With(b, j, bit) : std::vector<DecJob*>(1, j);
      int nd = 0;
      for( Backend* x : be ) nd += x->dev && x->state!=Backend::DEAD;
      b.Beside(nd, jobs.size());                 // (its Model counts the threads)
      b.t0 = wall(); b.est = 0; b.model = 0; b.all = 0; b.at = 0; b.began = 0; b.other = 0; b.ran = 0; b.job = j;
      for( DecJob* x : v ) { x->state = DecJob::RUNS; x->on |= bit; b.est += b.Cost(*x); b.model += b.Model(*x); b.all += x->n; }
      if( !first ) first = b.t0;
      l.unlock();
      std::vector<std::vector<byte>> d(v.size());
      for( size_t k = 0; k<v.size(); k++ ) d[k].resize(v[k]->n);
      const int r = b.RunAll(v, d.data());
      l.lock();
      const double now = wall();
      b.job = 0; b.busy += now-b.t0; b.core += b.ran;
      if( r==Backend::RAN ) b.Timed(v, now-b.t0-b.other);
      for( size_t i = 0; i<v.size(); i++ ) {
        DecJob* const x = v[i];
        x->on &= ~bit;
        if( r==Backend::RAN && x->state!=DecJob::DONE ) {
          x->state = DecJob::DONE;
          x->stop = true;                        // a twin ends
          x->d.swap(d[i]);
          b.segs++; b.bytes += x->n;
          last = now;
          out.push_back(x);
          cv_out.notify_one();
        } else {
          if( r==Backend::RAN || r==Backend::STOPPED ) b.lost++;
          if( r==Backend::REFUSED ) x->bad |= bit;
          if( r==Backend::FAILED && ++x->fails>=2 ) for( size_t k = 0; k<be.size(); k++ ) if( be[k]->dev ) x->bad |= 1u<<k;
          if( x->state!=DecJob::DONE && !x->on ) x->state = DecJob::WAIT;
        }
      }
      cv.notify_all();
      if( r==Backend::FAILED ) Away(l, m, *j);
    }
  }
  bool Pause(std::unique_lock<std::mutex>& l, double s) { return !cv.wait_for(l, std::chrono::duration<double>(s), [&] { return quit; }); }
  bool Back(std::unique_lock<std::mutex>& l, Backend& b, double since) {
    l.unlock();
    const bool r = b.Reopen();
    l.lock();
    if( !r ) return false;
    say("gstt2: opencl: %s is open again after %.1f s\n", b.name.c_str(), wall()-since);
    b.state = Backend::LIVE;
    cv.notify_all();
    return true;
  }
  // after a device's failure (a kernel's fault, a reset by the driver): it is
  // opened again after pauses of 1, 2 and 4 s, while the others go on.  If it
  // does not open and there are no others, another process starts over
  // (relaunch.inc); if none can, or there are, it is tried again now and then
  void Away(std::unique_lock<std::mutex>& l, int m, const DecJob& j) {
    Backend& b = *be[m];
    const double t = wall();
    b.state = Backend::AWAY;
    for( int k = 0; k<3; k++ ) if( !Pause(l, 1<<k) || Back(l, b, t) ) return;
    bool alone = true;
    for( Backend* x : be ) if( x!=&b && !x->spare && x->state!=Backend::DEAD ) alone = false;
    if( alone ) {
      const int f = j.fails, si = j.si;
      l.unlock();
      {
        std::lock_guard<std::recursive_mutex> g(omx);
        g_seg = si; g_fails[DEV_BANK] = f;
        Relaunch();
      }
      l.lock();
    }
    say("gstt2: opencl: %s stays off, %s\n", b.name.c_str(), alone ? "the host goes on" : "the others go on");
    b.state = Backend::DEAD;
    cv.notify_all();
    for( double s = 10; Pause(l, s); s *= 2 ) if( Back(l, b, t) ) return;
  }
};
