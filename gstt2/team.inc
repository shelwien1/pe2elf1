// team.inc - compression by several devices, or by devices and the host: a
// list in -d.
//
// How fast a device is, is only known by trying: the same kernels make an
// RTX 3090 30 times as fast as a host, and an HD 7950 10 times as slow.  So
// nothing here waits for a device that another one, or the host, can do
// without, and a list of devices takes no longer than the best of them alone.
// Each device has a thread of its own, which opens it and does what is
// posted; the main thread does the host's part.
//
// The bank gives the same numbers everywhere, so its work is divided:
//   the search   a call's candidates, so that all are through at the same
//                time, by what earlier calls took: a time for the call, which
//                is most of a GPU's (its launches), and one for each
//                candidate.  Who is through takes what nobody has begun, then
//                does again what another one still works on; the first to end a
//                part stops the other (BankTask)
//   the pass     one run: all do it, but for those known to be slow.  So is a
//                call of the search while the time of one of them is not known
// A device that is out of the search builds the trainer's kernels meanwhile.
//
// A network's numbers depend on who trains it (the sums' order), so it has one
// trainer from its first window to the last (TrainShare).  In the first batch all of them train all networks,
// each its own copies.  When two have been timed, for half a second each,
// every network goes to one of them: all to the fastest, or, if the batch is
// done earlier that way, some to each.  The others drop it, and nothing of
// what is kept was in vain.  Later batches are divided by these speeds from
// the start.  Which trainer a network gets depends on the clock, and so may
// the archive's size by a few hundred bytes in a million; any gstt2 decodes
// it.
//
// A CPU's device also helps the host with the networks that the host trains:
// a network alone, or those that are left when it has done its own.  The host
// stays the trainer, and the device does the windows of some of a step's lane
// groups (TrainAide).  A GPU does not: its launches take as long for one
// group as for all.
//
// Who trains: the host if -1 is in the list, and all devices.  Who runs the
// bank: the devices that can (GPUs), and the host if -1 or a CPU's device is
// in the list; without either, it does what no device could.

// the networks of a batch among the host (side 0) and the devices
struct TrainShare : std::enable_shared_from_this<TrainShare> {
  struct Side {
    std::string name;
    bool groups = true;                          // its time goes with the lane groups (a CPU), or with the launches (a GPU)
    double known = 0;                            // its speed by earlier batches (0: none): lane groups a second (the
                                                 // host: and thread), or launches a second
    double now = 0, t1 = 0, u1 = 0, tm = 0;      // by this one: measured since t1, for the time tm
    double tl = 0, w = 0;                        // the last look; the threads' time since t1
    bool failed = false;                         // it could not train what it had
    int slots = 1;                               // a device's networks at once
    std::vector<char> has;                       // the networks that it trains, or is to
    std::unique_ptr<std::atomic<long>[]> it;     // their steps done
    std::vector<std::unique_ptr<NetTrainer>> T;  // a device's own trainers (the host has the originals)
    std::vector<std::string> log;
    double Speed() const { return tm>=0.5 ? now : known; }
  };
  const std::vector<NetTrainer*> Ts;
  const int N, threads, verbose;
  std::deque<Side> side;
  std::vector<int> at0;                          // the networks of the host's queue
  std::vector<int> win;                          // who trained it (-1: nobody yet)
  // a device's results, apart from its trainers: it may fail with the rest of
  // its launches' networks, and start them all again
  struct Kept { std::unique_ptr<NetTrainer> T; std::string log; };
  std::vector<Kept> kept;
  std::mutex mx;
  std::condition_variable cv;
  bool open = true;
  int in = 0, coming = 0;                        // devices that use the segments' data; that are not through
  double looked = 0;
  // CPU devices help the host with a network's steps: where the host finds a
  // network's aide; whether it has or had one, and is through
  std::vector<std::atomic<TrainAide*>> aide;
  std::vector<std::shared_ptr<NetClAide>> aides;
  std::vector<char> aided, over;
  std::atomic<bool> helped{false};
  double alone = 0;                              // the host's speed before that (0: not known)

  TrainShare(const std::vector<NetTrainer*>& t, int nd, int th, int v) : Ts(t), N(int(t.size())), threads(th), verbose(v), side(nd+1), win(t.size(), -1), kept(t.size()), aide(t.size()), aided(t.size(), 0), over(t.size(), 0) {
    for( auto& a : aide ) a = nullptr;
    for( Side& s : side ) {
      s.has.assign(N, 0); s.T.resize(N); s.log.resize(N);
      s.it.reset(new std::atomic<long>[N]);
      for( int k = 0; k<N; k++ ) s.it[k] = 0;
    }
  }
  long Steps(int k) const { return long(Ts[k]->o.epochs)*Ts[k]->nw*Ts[k]->ns; }
  // how far the batch is, for the progress line: each network by the one that leads
  qword Done() const {
    qword u = 0;
    for( int k = 0; k<N; k++ ) { long m = 0; for( const Side& s : side ) m = std::max(m, s.it[k].load(std::memory_order_relaxed)); u += qword(m); }
    return u;
  }
  bool Has(int s, int k) const { return open && side[s].has[k] && win[k]<0; }

  // two networks can share a device's launches
  bool Alike(int a, int b) const { return Ts[a]->nb==Ts[b]->nb && Ts[a]->o.epochs==Ts[b]->o.epochs; }
  // the time from now that side s needs for the networks a: the host's
  // threads take the groups of all of them; a CPU's device has as much work;
  // a GPU has rounds of up to `slots` that are alike (as Round makes them),
  // and a launch may take as long for one as for all
  double Time(int s, const std::vector<int>& a) const {
    const Side& x = side[s];
    std::vector<double> r;
    double sum = 0, most = 0;
    int par = 0;
    for( int k : a ) {
      const double l = double(Steps(k)-x.it[k].load(std::memory_order_relaxed));
      const int nb = Ts[k]->nb;
      r.push_back(l);
      sum += l*nb; most = std::max(most, l*nb/std::min(nb, threads)); par += nb;
    }
    if( r.empty() ) return 0;
    if( !s ) return std::max(sum/std::min(par, threads), most)/x.Speed();
    if( x.groups ) return sum/x.Speed();
    std::vector<int> o(a.size());
    for( size_t k = 0; k<o.size(); k++ ) o[k] = int(k);
    std::sort(o.begin(), o.end(), [&](int p, int q) { return r[p]>r[q]; });
    double t = 0;
    while( !o.empty() ) {
      const int f = a[o[0]];
      int n = 0;
      t += r[o[0]];
      o.erase(std::remove_if(o.begin(), o.end(), [&](int k) { return n<x.slots && Alike(a[k], f) && ++n; }), o.end());
    }
    return t/x.Speed();
  }
  double Span(const std::vector<int>& m, const std::vector<int>& who) const {
    double t = 0;
    for( int s : m ) {
      std::vector<int> a;
      for( int k = 0; k<N; k++ ) if( who[k]==s ) a.push_back(k);
      t = std::max(t, Time(s, a));
    }
    return t;
  }
  // the networks that several of known speed have: each to one of them
  void Decide() {
    std::vector<int> m;
    for( int s = 0; s<int(side.size()); s++ ) {
      bool any = false;
      for( int k = 0; k<N; k++ ) any |= Has(s, k);
      if( any && side[s].Speed()>0 ) m.push_back(s);
    }
    bool two = false;
    for( int k = 0; k<N; k++ ) { int c = 0; for( int s : m ) c += Has(s, k); two |= c>1; }
    if( !two ) return;
    // all that it has to each of them alone
    std::vector<int> best;
    double tb = 1e300, t2 = 1e300, sure = 1e300;
    for( int s : m ) {
      std::vector<int> who(N, -1);
      for( int k = 0; k<N; k++ ) for( int x : m ) if( Has(x, k) && (who[k]<0 || x==s) ) who[k] = x;
      const double t = Span(m, who);
      if( t<tb ) { t2 = tb; tb = t; best = who; } else t2 = std::min(t2, t);
      if( !side[s].known ) sure = std::min(sure, side[s].tm);
    }
    if( t2<tb*1.1 && sure<2 ) return;            // (about the same: a longer look)
    // and one after another from the one that ends last to where it helps most
    std::vector<int> who = best;
    double t = tb;
    for( ;; ) {
      double z = t;
      int bk = -1, bs = -1;
      for( int k = 0; k<N; k++ ) if( who[k]>=0 ) for( int s : m ) if( s!=who[k] && Has(s, k) ) {
        const int o = who[k];
        who[k] = s;
        const double y = Span(m, who);
        who[k] = o;
        if( y<z*0.999 ) { z = y; bk = k; bs = s; }
      }
      if( bk<0 ) break;
      who[bk] = bs; t = z;
    }
    if( t<tb*0.9 ) { best = who; tb = t; }
    for( int s : m ) for( int k = 0; k<N; k++ ) if( best[k]!=s ) side[s].has[k] = 0;
    if( verbose ) {
      std::string l;
      for( int s : m ) {
        int c = 0;
        for( int k = 0; k<N; k++ ) c += best[k]==s;
        char b[200];
        snprintf(b, sizeof(b), "%s%s (%.0f %s/s) %d", l.empty() ? "" : ", ", side[s].name.c_str(), side[s].Speed()*(s ? 1 : threads), side[s].groups ? "lane groups" : "steps", c);
        l += b;
      }
      say("  %d network(s): %s; %.1fs to go\n", N, l.c_str(), tb);
    }
  }
  // side s has done u units at the time t, on `par` threads
  void Measure(int s, double u, double par, double t) {
    Side& x = side[s];
    if( !x.t1 ) { if( u>0 ) { x.t1 = x.tl = t; x.u1 = u; } }
    else if( x.tm<5 && t>x.tl ) { x.w += par*(t-x.tl); x.tl = t; x.tm = t-x.t1; x.now = std::max(1e-9, (u-x.u1)/x.w); }
  }
  // the host before a step of the network j of its queue; false: it is another's
  bool HostAt(int j, long it) {
    const int k = at0[j];
    side[0].it[k].store(it, std::memory_order_relaxed);
    const double t = wall();
    std::lock_guard<std::mutex> l(mx);
    if( t-looked>0.05 ) {
      looked = t;
      double u = 0;
      int par = 0;
      for( int i = 0; i<N; i++ ) { u += double(side[0].it[i].load(std::memory_order_relaxed))*Ts[i]->nb; if( Has(0, i) ) par += Ts[i]->nb; }
      Measure(0, u, std::max(1, std::min(par, threads)), t);
      Decide();
    }
    return Has(0, k);
  }
  void Won(int s, int j) {
    const int k = s ? j : at0[j];
    std::lock_guard<std::mutex> l(mx);
    side[s].it[k].store(Steps(k), std::memory_order_relaxed);
    if( win[k]<0 ) {
      win[k] = s;
      if( s ) { kept[k].T.reset(new NetTrainer(*side[s].T[k])); kept[k].log = side[s].log[k]; }
    }
    cv.notify_all();
  }
  // the host's queue is through with its network j (or a device trained it)
  void Through(int j) {
    const int k = at0[j];
    std::lock_guard<std::mutex> l(mx);
    over[k] = 1;
    if( TrainAide* a = aide[k].exchange(nullptr) ) a->Quit();
  }
  // (under mx) a device begins to help: the host's speed is not its own any more
  void Help() {
    if( !helped && side[0].tm>=0.5 ) alone = side[0].now;
    helped = true;
  }
  // the host's network for another aide: the one with the most left; -1: none
  int Helps() {
    std::lock_guard<std::mutex> l(mx);
    int b = -1;
    long most = 0;
    for( int k = 0; k<N; k++ ) if( Has(0, k) && !aided[k] && !over[k] ) {
      const long l = Steps(k)-side[0].it[k].load(std::memory_order_relaxed);
      if( l>most ) { most = l; b = k; }
    }
    if( b>=0 ) aided[b] = 1;
    return b;
  }
  // a device is through with a round; the networks that it still had are not
  // trained: it failed.  Who else has them goes on; if nobody has, the host
  // trains them in the end (Team::Train)
  void After(int s, const std::vector<int>& v) {
    std::lock_guard<std::mutex> l(mx);
    for( int k : v ) if( Has(s, k) ) { side[s].has[k] = 0; side[s].failed = true; }
  }
  // a device's next networks: of those that it has and has not begun the
  // longest one, and others for the same launches
  std::vector<int> Round(int s, std::vector<char>& begun, int want) {
    std::lock_guard<std::mutex> l(mx);
    std::vector<int> v, w;
    for( int k = 0; k<N; k++ ) if( Has(s, k) && !begun[k] ) w.push_back(k);
    std::stable_sort(w.begin(), w.end(), [&](int a, int b) { return Steps(a)>Steps(b); });
    std::vector<NetTrainer*> t;
    for( int k : w ) {
      const NetTrainer& a = *Ts[w[0]];
      if( !Alike(k, w[0]) ) continue;
      side[s].slots = std::max(1, NetClSlots(a.o.h, a.nb*16, want));
      if( int(v.size())>=side[s].slots ) break;
      t.push_back(Ts[k]);
      if( !NetClFits(t) ) { t.pop_back(); continue; }
      v.push_back(k); begun[k] = 1;
    }
    return v;
  }
};
// a device's training loop in it (net_cl.inc)
struct ShareWatch : TrainWatch {
  TrainShare& S;
  const int s;
  std::vector<int> v;                            // the slots' networks
  bool first = true, inside = false;
  ShareWatch(TrainShare& x, int side) : S(x), s(side) {}
  bool Enter() override {
    std::lock_guard<std::mutex> l(S.mx);
    bool any = false;
    for( int k : v ) any |= S.Has(s, k);
    if( !any ) return false;
    S.in++;
    return inside = true;
  }
  void Exit() override {
    if( !inside ) return;
    inside = first = false;
    std::lock_guard<std::mutex> l(S.mx);
    S.in--;
    S.cv.notify_all();
  }
  void Tick(long launches, long steps) override {
    std::lock_guard<std::mutex> l(S.mx);
    if( first ) S.Measure(s, S.side[s].groups ? double(steps)*S.Ts[v[0]]->nb : double(launches), 1, wall());
    S.Decide();
  }
  bool At(int k, long it) override {
    S.side[s].it[v[k]].store(it, std::memory_order_relaxed);
    std::lock_guard<std::mutex> l(S.mx);
    return S.Has(s, v[k]);
  }
  void Won(int k) override { S.Won(s, v[k]); }
};

// while an aide copies the segment's data
struct AideWatch : TrainWatch {
  TrainShare& S;
  bool inside = false;
  explicit AideWatch(TrainShare& x) : S(x) {}
  bool Enter() override { std::lock_guard<std::mutex> l(S.mx); if( !S.open ) return false; S.in++; return inside = true; }
  void Exit() override {
    if( !inside ) return;
    inside = false;
    std::lock_guard<std::mutex> l(S.mx);
    S.in--;
    S.cv.notify_all();
  }
  void Tick(long, long) override {}
  bool At(int, long) override { return true; }
  void Won(int) override {}
};

// a call for the bank: configurations of the same lanes to cost, or one pass
// with its record.  A device that is late with it has what it needs of it
struct BankTask {
  struct Part { int a = 0, b = 0, owner = 0; bool done = false; uint on = 0; std::atomic<bool> stop{false}; };
  std::vector<BankCfg> c;
  std::vector<byte> d;                           // the segment's bytes (for devices)
  Tree tr;
  uint n = 0, steps = 0;
  qword id = 0;                                  // the search's (g_srch)
  int seg = 0;
  bool pass = false, race = false, loud = false; // race: one part, for all; loud: the devices' work shows on the progress line
  std::deque<Part> part;
  std::vector<double> z;
  std::vector<word> rec;                         // the pass's record, of the device that won
  int won = -1;                                  // the side that ended the pass
  std::mutex mx;
  std::condition_variable cv;
  int left = 0, helpers = 0;                     // parts not done; devices that may still take one

  double Units(const Part& p) const {
    double u = 0;
    for( int k = p.a; k<p.b; k++ ) u += SpeedUnits(c[k].ctx.size());
    return u*double(StepBytes(n, c[0].csize, std::min(steps, std::min(c[0].csize, n))));
  }
  // the next part for side s: its own, one that nobody has begun, one that
  // another works on.  own: only the first
  Part* Next(int s, bool own) {
    std::lock_guard<std::mutex> l(mx);
    Part *a = 0, *b = 0;
    for( Part& p : part ) if( !p.done && !p.on && p.owner==s ) { a = &p; break; }
    if( !a && !own ) for( Part& p : part ) if( !p.done && !p.on ) { a = &p; break; }
    if( !a && !own ) for( Part& p : part ) if( !p.done && !(p.on>>s&1) && (race || !(p.on&(p.on-1))) && (!b || p.b-p.a>b->b-b->a) ) b = &p;
    if( !a ) a = b;
    if( a ) a->on |= 1u<<s;
    return a;
  }
  // side s is through with p; true: it was the first
  bool End(int s, Part& p, bool ok, const double* x) {
    std::lock_guard<std::mutex> l(mx);
    p.on &= ~(1u<<s);
    const bool first = ok && !p.done;
    if( first ) { p.done = true; p.stop = true; left--; won = s; std::copy(x, x+(p.b-p.a), z.begin()+p.a); }
    cv.notify_all();
    return first;
  }
};

struct Team {
  enum { OPENS, LIVE, DEAD };
  // the time of one of them for u units of the bank's work, in the search (a
  // line through what the calls took, relative errors, the last ones count
  // most) and in the pass (in proportion)
  struct Speed {
    struct { double w = 0, u = 0, t = 0, uu = 0, ut = 0; int early = 0; } s[2];
    bool Known(int k) const { return s[k].w>0; }
    double Time(int k, double u) const {
      const auto& x = s[k];
      const double mu = x.u/x.w, mt = x.t/x.w, var = x.uu/x.w-mu*mu, prop = mt/mu;
      double p = prop;
      if( !k ) p = var<mu*mu*0.01 ? prop/2 : std::min(prop, std::max(prop/10, (x.ut/x.w-mu*mt)/var));
      return std::max(1e-6, mt+p*(u-mu));
    }
    // u units took the time t; not all: it was stopped so early that this
    // says no more than that they take longer (b: the best one's, or 0); and
    // the first time not even that: it may have been a driver that compiles at
    // the first launch
    void Timed(int k, double u, double t, bool all, double b) {
      auto& x = s[k];
      if( !all && (!x.early++ || t<=std::max(b, Known(k) ? Time(k, u) : 0)) ) return;
      const double w = 1/(u*u);
      for( double* y : {&x.w, &x.u, &x.t, &x.uu, &x.ut} ) *y *= 0.7;
      x.w += w; x.u += w*u; x.t += w*t; x.uu += w*u*u; x.ut += w*u*t;
    }
  };
  struct Dev {
    int n = 0, side = 0;
    OclDev D;
    std::atomic<int> state{OPENS}, waiting{0};   // waiting: work that it has not begun
    bool busy = false, warm = false;
    bool aids = false;                           // it can help the host with a network: a CPU's (set before LIVE)
    std::mutex mx;
    std::condition_variable cv;
    std::deque<std::function<void()>> q;
    Speed bank;                                  // under Team::mx
    double net = 0;                              // the trainer's speed (TrainShare::Side)
    std::atomic<long> costed{0}, passes{0}, nets{0}, helps{0};
  };
  std::vector<std::unique_ptr<Dev>> dev;
  const bool host, trains;                       // the host runs the bank beside the devices; it trains
  const int verbose, threads;
  std::mutex mx;
  Speed bank;                                    // the host's
  double net = 0;
  long costed = 0, passes = 0, nets = 0;
  NetOpt no;                                     // the networks to come
  int slots = 0, segs = 0;

  Team(const std::vector<int>& d, bool h, bool t, int v, int th) : host(h), trains(t), verbose(v), threads(th) {
    g_working = true;
    for( int n : d ) {
      dev.emplace_back(new Dev);
      Dev* e = dev.back().get();
      e->n = n; e->side = int(dev.size()); e->D.slot = int(dev.size())-1;
      std::thread([this, e] { Loop(*e); }).detach();
    }
  }
  std::string List() const {
    std::string s = trains ? "-1" : "";
    for( auto& e : dev ) s += (s.empty() ? "" : ",")+std::to_string(e->n);
    return s;
  }
  static bool Bank(const Dev& e) { return e.state==LIVE && BankCl::Width(e.D)>0; }

  // a device's thread, to the end of the process
  void Loop(Dev& e) {
#if defined(__SSE3__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
    g_aide = g_quiet = true;
    const bool ok = e.D.Open(e.n, verbose)!=0;
    if( ok && verbose ) say("opencl device %d: %s\n", e.n, e.D.name.c_str());
    if( ok ) g_ocl = &e.D;
    e.aids = ok && NetClAides();
#if GSTT_OPENCL
    if( ok && e.D.type&CL_DEVICE_TYPE_GPU ) Urgent();
#endif
    e.state = ok ? LIVE : DEAD;
    std::unique_lock<std::mutex> l(e.mx);
    for( ;; ) {
      e.cv.wait(l, [&] { return !e.q.empty(); });
      std::function<void()> f = std::move(e.q.front());
      e.q.pop_front();
      e.busy = true;
      l.unlock();
      f();
      f = nullptr;
      l.lock();
      e.busy = false;
    }
  }
  static void Post(Dev& e, std::function<void()> f) {
    { std::lock_guard<std::mutex> l(e.mx); e.q.push_back(std::move(f)); }
    e.cv.notify_one();
  }
  // the devices that are idle, for the report at the end
  void End() {
    for( auto& e : dev ) {
      std::lock_guard<std::mutex> l(e->mx);
      if( e->state==LIVE && !e->busy && e->q.empty() ) g_used.push_back(&e->D);
    }
  }
  void Report(FILE* f) const {
    if( host || costed || passes || nets ) fprintf(f, "  the host: %ld of the search's candidates, %ld bank pass(es), %ld network(s)\n", costed, passes, nets);
    for( auto& e : dev ) fprintf(f, "  device %d: %ld of the search's candidates, %ld bank pass(es), %ld network(s)%s%s\n", e->n, long(e->costed), long(e->passes), long(e->nets), e->helps ? (", "+std::to_string(long(e->helps))+" together with the host").c_str() : "", e->state==DEAD ? "; it did not open" : "");
  }

  // the trainer's kernels ahead of the training, by a device that has nothing
  // else to do
  void Ahead(const NetOpt& o, int want, int ns) {
    no = o; slots = want; segs = ns;
    for( auto& p : dev ) { Dev* e = p.get(); Post(*e, [this, e] { if( e->state==LIVE && !BankCl::Width(e->D) ) NetClWarm(no, slots, segs); }); }
  }
  void Warm(Dev& e) {
    if( e.warm || e.state!=LIVE ) return;
    e.warm = true;
    Post(e, [this] { NetClWarm(no, slots, segs); });
  }

  // the time of a part begun at t0, from what was done of it if it was
  // stopped (all: false if that was next to nothing)
  static double Whole(double t0, bool& all) {
    const double t = wall();
    if( all || !(g_went.part>=0.02) ) return t-t0;
    all = true;
    return t-t0+(t-g_went.t)*(1/g_went.part-1);
  }
  // a device's share of a call
  void DevBank(Dev& e, BankTask& t) {
    e.waiting--;
    if( g_seg!=t.seg ) NewSegment(t.seg);
    g_srch = t.id;
    g_quiet = !t.loud;
    const int k = t.pass;
    while( BankTask::Part* p = Bank(e) && !g_nodev ? t.Next(e.side, false) : 0 ) {
      std::vector<double> z;
      std::vector<word> r;
      const std::vector<BankCfg> c(t.c.begin()+p->a, t.c.begin()+p->b);
      const double t0 = wall(), b0 = e.D.build_s;
      bool ok;
      g_stop = &p->stop;
      g_went = {};
      if( t.pass ) {
        r.assign(size_t(t.n)*8, 0);
        z.assign(1, 0);
        ok = DevCost(c[0], t.d.data(), t.n, t.tr, t.steps, z[0], r.data());
      } else ok = DevCostAll(c, t.d.data(), t.n, t.tr, t.steps, z)==c.size();
      g_stop = 0;
      bool all = ok;
      const double el = Whole(t0, all)-(e.D.build_s-b0);
      const bool stopped = p->stop;
      {
        std::lock_guard<std::mutex> l(mx);
        if( ok || stopped ) e.bank.Timed(k, t.Units(*p), el, all, Best(k, t.Units(*p)));
        else e.bank = Speed();                   // (it failed: no share of a call before it has done one)
      }
      if( ok && t.pass ) { std::lock_guard<std::mutex> l(t.mx); if( !p->done ) t.rec.swap(r); }
      const int m = p->b-p->a;
      if( t.End(e.side, *p, ok, z.data()) ) { if( t.pass ) e.passes++; else e.costed += m; }
      if( !ok && !stopped ) break;               // (it cannot, or it failed)
    }
    g_quiet = true;
    std::lock_guard<std::mutex> l(t.mx);
    t.helpers--;
    t.cv.notify_all();
  }
  // the time of the best one for u units (0: none is known)
  double Best(int k, double u) const {
    double b = host && bank.Known(k) ? bank.Time(k, u) : 0;
    for( auto& e : dev ) if( e->bank.Known(k) && (!b || e->bank.Time(k, u)<b) ) b = e->bank.Time(k, u);
    return b;
  }
  // a call: run(p, stop, z): the host's part of it, false: stopped
  template <class F> void Run(const std::shared_ptr<BankTask>& t, const byte* d, F run) {
    const int k = t->pass, m = int(t->c.size()), S = int(dev.size())+1;
    if( !m ) return;
    t->z.assign(m, 0);
    t->seg = g_seg;
    // who takes part, and the times that count (known, or else as the best's)
    std::vector<double> sum(m+1, 0);             // the units before a candidate
    for( int i = 0; i<m; i++ ) { BankTask::Part p; p.a = i; p.b = i+1; sum[i+1] = sum[i]+t->Units(p); }
    std::vector<char> in(S, 0), ask(S, 0);
    std::vector<Speed> sp(S);
    bool late = false;                           // the host is known to be slow
    double hold = 0;
    std::vector<int> cnt(S, 0);
    {
      std::lock_guard<std::mutex> l(mx);
      const double best = Best(k, sum[m]);
      // (of a pass that it has not run yet: by the search)
      const double b0 = Best(0, sum[m]);
      auto slow = [&](const Speed& v) { return v.Known(k) ? v.Time(k, sum[m])>best*1.5 : v.Known(0) && v.Time(0, sum[m])>b0*3; };
      sp[0] = bank; in[0] = host; late = slow(bank);
      for( auto& e : dev ) {
        if( g_nodev || e->state==DEAD || (e->state==LIVE && !BankCl::Width(e->D)) ) continue;
        const bool x = slow(e->bank);
        // (one that has not begun an earlier call is not asked again)
        if( e->waiting || (x && m==1) ) { if( x ) Warm(*e); continue; }
        ask[e->side] = !x;
        in[e->side] = e->state==LIVE; sp[e->side] = e->bank;
      }
      t->race = m==1;
      for( int s = 0; s<S; s++ ) t->race |= in[s] && !sp[s].Known(k);
      auto time = [&](int s, double u) { return sp[s].Known(k) ? sp[s].Time(k, u) : 1e9; };
      // the candidates in their order, to each as many as it ends by the time z
      auto fill = [&](double z) {
        int a = 0;
        for( int s = 0; s<S; s++ ) {
          const int a0 = a;
          if( in[s] ) while( a<m && time(s, sum[a+1]-sum[a0])<=z ) a++;
          cnt[s] = a-a0;
        }
        return a==m;
      };
      double lo = 0, hi = 0;
      for( int s = 0; s<S; s++ ) if( in[s] ) { const double x = time(s, sum[m]); if( !hi || x<hi ) hi = x; }
      if( t->race ) {
        int o = 0;
        if( !host || late ) for( int s = 1; s<S; s++ ) if( in[s] && (!o || (sp[s].Known(k) && time(s, sum[m])<time(o, sum[m]))) ) o = s;
        cnt[o] = m;
      }
      else if( hi ) {
        hi *= 1+1e-9;
        for( int i = 0; i<30; i++ ) { const double z = (lo+hi)/2; if( fill(z) ) hi = z; else lo = z; }
        if( !fill(hi) ) { cnt.assign(S, 0); cnt[0] = m; }
      } else cnt[0] = m;
      // the host keeps out of what a device is known to do much earlier
      if( late ) hold = 0.05+2*(t->race ? best : hi);
    }
    int a = 0;
    for( int s = 0; s<S; s++ ) if( cnt[s] ) {
      t->part.emplace_back();
      BankTask::Part& p = t->part.back();
      p.a = a; p.b = a += cnt[s]; p.owner = s;
      t->left++;
    }
    const qword at = g_prog.done;
    bool copied = false;
    for( auto& e : dev ) {
      if( !cnt[e->side] && !ask[e->side] ) { std::lock_guard<std::mutex> l(mx); if( e->bank.Known(k) && !e->waiting ) Warm(*e); continue; }
      if( !copied ) { t->d.assign(d, d+t->n); t->loud = !host; copied = true; }
      { std::lock_guard<std::mutex> l(t->mx); t->helpers++; }
      e->waiting++;
      Dev* x = e.get();
      Post(*x, [this, x, t] { DevBank(*x, *t); });
    }
    if( hold ) hold += wall();
    for( ;; ) {
      const double now = wall();
      bool may;
      {
        std::unique_lock<std::mutex> l(t->mx);
        if( !t->left ) break;
        may = !t->helpers || (host && now>=hold);
      }
      BankTask::Part* p = t->Next(0, !may);
      if( !p ) {
        std::unique_lock<std::mutex> l(t->mx);
        if( t->left ) t->cv.wait_for(l, std::chrono::milliseconds(50));
        continue;
      }
      std::vector<double> z;
      g_went = {};
      g_went.t = now;
      const bool ok = run(*p, z);
      bool all = ok;
      const double el = Whole(now, all);
      {
        std::lock_guard<std::mutex> l(mx);
        bank.Timed(k, t->Units(*p), el, all, Best(k, t->Units(*p)));
      }
      if( t->End(0, *p, ok, z.data()) ) { if( t->pass ) passes++; else costed += p->b-p->a; }
    }
    qword all = 0;
    for( const BankCfg& c : t->c ) all += StepBytes(t->n, c.csize, std::min(t->steps, std::min(c.csize, t->n)));
    g_prog.done = at+all;
  }
  std::vector<double> Costs(const std::vector<BankCfg>& c, const byte* d, uint n, const Tree& tr, Pool& pool, uint steps, std::unique_ptr<::Bank>& B) {
    std::shared_ptr<BankTask> t(new BankTask);
    t->c = c; t->tr = tr; t->n = n; t->steps = steps; t->id = g_srch;
    Run(t, d, [&](BankTask::Part& p, std::vector<double>& z) {
      if( !B ) B.reset(new ::Bank(n, c[p.a], tr, pool));
      B->stop = &p.stop;
      z = B->Costs(d, &c[p.a], p.b-p.a, steps);
      B->stop = 0;
      g_went.part = B->went;
      return !z.empty();
    });
    return t->z;
  }
  // the whole pass with its record; dev: a device's
  double Pass(const BankCfg& c, const byte* d, uint n, const Tree& tr, Pool& pool, std::vector<word>& r, bool& dev) {
    std::shared_ptr<BankTask> t(new BankTask);
    t->c.assign(1, c); t->tr = tr; t->n = n; t->steps = ~0u; t->pass = true;
    Run(t, d, [&](BankTask::Part& p, std::vector<double>& z) {
      r.assign(size_t(n)*8, 0);
      ::Bank b(n, c, tr, pool);
      b.stop = &p.stop;
      z = b.Costs(d, &c, 1, ~0u, r.data());
      g_went.part = b.went;
      return !z.empty();
    });
    std::lock_guard<std::mutex> l(t->mx);
    dev = t->won>0;
    if( dev ) r.swap(t->rec);
    return t->z[0];
  }
  void SearchEnd() { for( auto& e : dev ) if( Bank(*e) ) Post(*e, [] { if( g_bankcl ) g_bankcl->SrchEnd(); }); }

  static bool Aids(const Dev& e) { return e.state==LIVE && e.aids; }
  // a device's share of a batch
  void DevTrain(Dev& e, TrainShare& S, int seg) {
    if( g_seg!=seg ) NewSegment(seg);
    ShareWatch w(S, e.side);
    std::vector<char> begun(S.N, 0);
    while( e.state==LIVE && NetClOn() ) {
      w.v = S.Round(e.side, begun, slots);
      if( w.v.empty() ) break;
      std::vector<NetTrainer*> v;
      for( int k : w.v ) v.push_back(S.side[e.side].T[k].get());
      NetClTrainBatch(v, &w);
      S.After(e.side, w.v);
    }
    // a CPU's device: then the host's networks, together with it
    for( int k = -1, last = -1; trains && Aids(e) && ClReopen(DEV_TRAIN) && NetClOn() && (k>=0 || (k = S.Helps())>=0); ) {
      std::shared_ptr<NetClAide> a(new NetClAide);
      AideWatch x(S);
      bool ok = a->Setup(S.side[e.side].T[k].get(), &x, &S.aide[k]);
      if( ok ) {
        {
          std::lock_guard<std::mutex> l(S.mx);
          if( S.over[k] || !S.open ) ok = false;
          else { S.Help(); S.aides.push_back(a); S.aide[k].store(a.get(), std::memory_order_release); }
        }
        if( !ok ) { a->C.reset(); k = -1; continue; }
        ok = a->Serve();
        if( k!=last ) e.helps++;                 // (not again for one that it goes on with)
        last = k;
      }
      a->C.reset();                              // (its buffers; the host may still read the rest)
      if( ok ) k = -1;
      else if( NetClOn() ) break;                // (not a failure: it cannot)
      else g_fails[DEV_TRAIN]++;                 // opened again, it goes on with the same one
    }
    std::lock_guard<std::mutex> l(S.mx);
    S.coming--;
    S.cv.notify_all();
  }
  // trains a batch; run(networks, share): the host's queue
  template <class F> void Train(const std::vector<NetTrainer*>& Ts, double t0, F run) {
    (void)t0;
    std::shared_ptr<TrainShare> S(new TrainShare(Ts, int(dev.size()), threads, verbose));
    std::vector<NetTrainer::Weights> w0;
    for( NetTrainer* T : Ts ) { w0.push_back(T->Latent()); T->by.clear(); T->on_device = false; }
    S->side[0].name = "the host"; S->side[0].known = net;
    if( trains ) S->side[0].has.assign(S->N, 1);
    for( auto& e : dev ) {
      TrainShare::Side& s = S->side[e->side];
      s.name = "device "+std::to_string(e->n); s.known = e->net; s.groups = Aids(*e);
      // (a CPU's device and the host train a network alone together)
      if( e->state!=DEAD && !(trains && S->N==1 && Aids(*e)) ) s.has.assign(S->N, 1);
      s.slots = std::max(1, slots);
    }
    std::vector<NetTrainer*> h;
    {
      std::lock_guard<std::mutex> l(S->mx);
      S->Decide();
      for( auto& e : dev ) {
        TrainShare::Side& s = S->side[e->side];
        const bool help = trains && Aids(*e);
        if( !help && !std::count(s.has.begin(), s.has.end(), 1) ) continue;
        for( int k = 0; k<S->N; k++ ) if( help || s.has[k] ) { s.T[k].reset(new NetTrainer(*Ts[k])); s.T[k]->log = &s.log[k]; }
        S->coming++;
        Dev* x = e.get();
        const int seg = g_seg;
        Post(*x, [this, x, S, seg] { DevTrain(*x, *S, seg); });
      }
      for( int k = 0; k<S->N; k++ ) if( S->side[0].has[k] ) { h.push_back(Ts[k]); S->at0.push_back(k); }
    }
    g_prog.Watch([S] { return S->Done(); });
    if( !h.empty() ) run(h, S.get());
    {
      std::unique_lock<std::mutex> l(S->mx);
      S->cv.wait(l, [&] { return !S->coming || !std::count(S->win.begin(), S->win.end(), -1); });
      S->open = false;
      S->cv.wait(l, [&] { return !S->in; });
    }
    g_prog.Watch(nullptr);
    std::vector<NetTrainer*> rest;
    for( int k = 0; k<S->N; k++ ) {
      const int s = S->win[k];
      if( s<0 ) { Ts[k]->Reset(w0[k]); rest.push_back(Ts[k]); continue; }
      if( s ) {
        Ts[k]->Take(*S->kept[k].T);
        Ts[k]->on_device = true;
        const std::string& x = S->kept[k].log;
        if( Ts[k]->log ) *Ts[k]->log += x;
        else if( !x.empty() ) say("%s", x.c_str());
        dev[s-1]->nets++;
      } else nets++;
      Ts[k]->by = S->side[s].name;
    }
    {
      std::lock_guard<std::mutex> l(S->mx);
      if( !S->helped && S->side[0].tm>=0.5 ) net = S->side[0].now;
      if( S->helped && S->alone>0 ) net = S->alone;
      // (one that failed has to show its speed again, and so has one that
      // was not open yet, and is timed by something else from now on)
      for( auto& e : dev ) {
        const TrainShare::Side& s = S->side[e->side];
        if( s.failed || s.groups!=Aids(*e) ) e->net = 0;
        else if( s.tm>=0.5 ) e->net = s.now;
      }
    }
    if( rest.empty() ) return;
    say("gstt2: opencl: training on the host instead\n");
    g_prog.Restart();
    nets += long(rest.size());
    run(rest, nullptr);
  }
};
static Team* g_team = 0;                         // (left to the end of the process)
