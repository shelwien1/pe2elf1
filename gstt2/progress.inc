// progress.inc - the progress line on stderr, as gstt's: what is being
// done, how far, the speed where it is bytes, the time so far and the time
// the step still needs.
//
// A thread of its own prints it, twice a second: the work itself only adds
// to counters, so it costs the coding loops one relaxed atomic add an epoch
// and never waits for the line.  A device's work is counted when the device
// has done it, not when it is queued: every few epochs a launch's event gets
// a callback (clSetEventCallback) that stores how far that launch takes the
// step.  Nothing waits for those events: the queue runs as it would without
// the line, and the device's speed is not touched.
//
// The line is shown when stderr is a terminal and -q is not given, from one
// second into the run.  Messages printed while it is shown go through say(),
// which takes the line away first; die() stops the thread.

#if defined(_WIN32)
#include <io.h>
static bool ErrIsTerminal() { return _isatty(_fileno(stderr))!=0; }
#else
#include <unistd.h>
static bool ErrIsTerminal() { return isatty(2)!=0; }
#endif

// h:mm:ss, or m:ss below an hour
static void FmtTime(double s, char* buf, int n) {
  if( !(s>=0) ) s = 0;
  if( s>359999 ) s = 359999;
  const int t = int(s+0.5);
  if( t>=3600 ) snprintf(buf, n, "%d:%02d:%02d", t/3600, t/60%60, t%60);
  else snprintf(buf, n, "%d:%02d", t/60, t%60);
}
static void FmtRate(double bps, char* buf, int n) {
  if( bps>=1048576 ) snprintf(buf, n, "%.1f MB/s", bps/1048576);
  else if( bps>=1024 ) snprintf(buf, n, "%.1f KB/s", bps/1024);
  else snprintf(buf, n, "%.0f B/s", bps);
}

// set in a thread whose work does not count for the line: a device's run
// beside the one that is shown (team.inc)
static thread_local bool g_quiet = false;

struct Progress {
  static constexpr double kInterval = 0.5;       // seconds between lines
  static constexpr double kDelay = 1.0;          // and before the first

  // the step's units done: by the host, and by each device's run in progress
  // (its callbacks; gen tells a finished run's late ones from the current's)
  enum { SLOTS = 16 };                           // devices at once
  std::atomic<qword> done{0}, dev[SLOTS];
  std::atomic<uint> gen[SLOTS];

  std::mutex mu;                                 // everything below, and stderr while the line is up
  std::condition_variable cv;
  std::thread th;
  bool on = false, quit = false;
  std::string seg, step;                         // "segment 2/5", "training"
  qword total = 0, per = 0;                      // units of the step; per: of an epoch (training)
  int nper = 0;
  bool bytes = false;                            // units are bytes: the speed is shown
  double t0 = 0, ts = 0, tl = 0, rate = 0;       // run start, step start, last line; units/s
  qword ul = 0;                                  // units at the last line
  int len = 0;                                   // the line on screen, 0: none
  std::function<qword()> watch;                  // how far the step is, where the counters do not say (several do the same)

  Progress() { for( int k = 0; k<SLOTS; k++ ) { dev[k] = 0; gen[k] = 0; } }
  ~Progress() { Stop(); }

  void Start(bool show, double before = 0) {       // before: the time an earlier process took
    t0 = wall()-before;
    if( !show || on ) return;
    on = true;
    th = std::thread([this] { Loop(); });
  }
  // takes the line away and ends the thread (before the closing line, or an exit)
  void Stop() {
    {
      std::lock_guard<std::mutex> g(mu);
      if( !on ) return;
      quit = true;
      Erase();
    }
    cv.notify_all();
    if( th.joinable() && th.get_id()!=std::this_thread::get_id() ) th.join();
    on = false;
  }

  // a new step of `total` units; per: units of an epoch of `nper` (training)
  void Step(const char* name, qword tot, bool is_bytes, qword pe = 0, int np = 0) {
    std::lock_guard<std::mutex> g(mu);
    step = name; total = tot; bytes = is_bytes; per = pe; nper = np;
    Reset();
  }
  void Segment(int s, int ns, int last = -1) {         // last: segments s to last at once
    std::lock_guard<std::mutex> g(mu);
    seg = ns<2 ? "" : last>s ? "segments "+std::to_string(s+1)+"-"+std::to_string(last+1)+"/"+std::to_string(ns) :
          "segment "+std::to_string(s+1)+"/"+std::to_string(ns);
  }
  void Grow(qword u) { if( g_quiet ) return; std::lock_guard<std::mutex> g(mu); total += u; }
  void Watch(std::function<qword()> f) { std::lock_guard<std::mutex> g(mu); watch = std::move(f); }
  // the step from its start again (the device failed, the host redoes it)
  void Restart() { std::lock_guard<std::mutex> g(mu); Reset(); }

  void Add(qword u) { if( !g_quiet ) done.fetch_add(u, std::memory_order_relaxed); }
  void Sub(qword u) { done.fetch_sub(u, std::memory_order_relaxed); }       // work given up
  // a device's run (slot k): its callbacks give how far it is; its end adds what it did
  uint DevGen(int k) const { return gen[k].load(std::memory_order_relaxed); }
  void DevAt(int k, uint g, qword u) {
    if( (g^DevGen(k))&0xFFFFF ) return;
    qword d = dev[k].load(std::memory_order_relaxed);
    while( u>d && !dev[k].compare_exchange_weak(d, u, std::memory_order_relaxed) ) {}
  }
  void DevEnd(int k, qword u) {
    if( g_quiet ) return;
    gen[k].fetch_add(1, std::memory_order_relaxed);
    dev[k].store(0, std::memory_order_relaxed);
    done.fetch_add(u, std::memory_order_relaxed);
  }

  // a message: the line goes first, and comes back at the next interval
  void Say(const char* fmt, va_list ap) {
    std::lock_guard<std::mutex> g(mu);
    Erase();
    vfprintf(stderr, fmt, ap);
    fflush(stderr);
  }

private:
  void Reset() {
    done.store(0, std::memory_order_relaxed);
    for( int k = 0; k<SLOTS; k++ ) { gen[k].fetch_add(1, std::memory_order_relaxed); dev[k].store(0, std::memory_order_relaxed); }
    ts = tl = wall(); ul = 0; rate = 0;
  }
  void Erase() {
    if( !len ) return;
    fprintf(stderr, "\r%*s\r", len, "");
    fflush(stderr);
    len = 0;
  }
  void Loop() {
    std::unique_lock<std::mutex> g(mu);
    while( !quit ) {
      cv.wait_for(g, std::chrono::duration<double>(kInterval));
      if( quit ) break;
      const double now = wall();
      if( now-t0<kDelay || !total ) continue;
      qword u = done.load(std::memory_order_relaxed);
      for( auto& x : dev ) u += x.load(std::memory_order_relaxed);
      if( watch ) u = watch();
      u = std::min(total, u);
      // the recent speed, not the step's average: a device's first epochs
      // are short, a trainer's first steps are slower
      if( now>tl && u>=ul ) {
        const double inst = double(u-ul)/(now-tl);
        rate = rate>0 && now-ts>kInterval*1.5 ? 0.65*rate+0.35*inst : inst;
      }
      tl = now; ul = u;
      char el[16], rem[16], rt[24], ep[32] = "";
      FmtTime(now-t0, el, sizeof(el));
      if( rate>0 ) FmtTime(double(total-u)/rate, rem, sizeof(rem));
      else snprintf(rem, sizeof(rem), "?");
      if( bytes ) { rt[0] = ' '; rt[1] = ' '; FmtRate(rate, rt+2, sizeof(rt)-2); } else rt[0] = 0;
      if( per && nper ) snprintf(ep, sizeof(ep), "  epoch %d/%d", int(std::min<qword>(u/per+1, qword(nper))), nper);
      char line[256];
      int n = snprintf(line, sizeof(line), "  %s%s%s: %5.1f%%%s%s  elapsed %s  remaining %s",
                       seg.c_str(), seg.empty() ? "" : ", ", step.c_str(), 100.0*double(u)/double(total), ep, rt, el, rem);
      n = std::min(n, int(sizeof(line))-1);
      fprintf(stderr, "\r%s%*s", line, std::max(0, len-n), "");
      fflush(stderr);
      len = std::max(len, n);
    }
  }
};
// never destroyed: a worker's die() may run while main() returns
static Progress& g_prog = *new Progress;

static void say(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  g_prog.Say(fmt, ap);
  va_end(ap);
}
