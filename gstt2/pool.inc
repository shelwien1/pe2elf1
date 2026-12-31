// pool.inc - the thread pool and the spin barrier.

// ---------------------------------------------------------------------------
// A fork-join pool: Run(n, f) calls f(job, thread) for job = 0..n-1.  Limit:
// fewer of its threads from the next Run on (or all again).
// ---------------------------------------------------------------------------
struct Pool {
  std::vector<std::thread> th;
  std::mutex mx;
  std::condition_variable cv, cv_done;
  std::function<void(int, int)> fn;
  std::atomic<int> next;
  int n_jobs, active, gen, quit, n_threads, used;

  Pool() : next(0), n_jobs(0), active(0), gen(0), quit(0), n_threads(1), used(1) {}
  ~Pool() {
    { std::unique_lock<std::mutex> l(mx); quit = 1; }
    cv.notify_all();
    for( auto& t : th ) t.join();
  }
  void Init(int n) {
    n_threads = n<1 ? 1 : n;
    for( int i = 1; i<n_threads; i++ )
      th.emplace_back([this, i] { Worker(i); });
  }
  void Limit(int n) { n_threads = std::max(1, std::min(n, int(th.size())+1)); }
  void Work(int t) {
    for( int j; (j = next.fetch_add(1))<n_jobs; )
      fn(j, t);
  }
  void Worker(int t) {
#if defined(__SSE3__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
    int seen = 0;
    for(;;) {
      {
        std::unique_lock<std::mutex> l(mx);
        cv.wait(l, [&] { return quit || gen!=seen; });
        if( quit ) return;
        seen = gen;
        if( t>=used ) continue;
      }
      Work(t);
      std::unique_lock<std::mutex> l(mx);
      if( --active==0 ) cv_done.notify_one();
    }
  }
  void Run(int n, std::function<void(int, int)> f) {
    if( n_threads==1 || n<=1 ) {
      for( int j = 0; j<n; j++ ) f(j, 0);
      return;
    }
    {
      std::unique_lock<std::mutex> l(mx);
      fn = std::move(f);
      n_jobs = n;
      next = 0;
      used = n_threads;
      active = used-1;
      gen++;
    }
    cv.notify_all();
    Work(0);
    std::unique_lock<std::mutex> l(mx);
    cv_done.wait(l, [&] { return active==0; });
  }
};

// A spinning barrier for the threads of one Pool::Run: the lockstep loop
// meets twice per byte and a training team several times per step, too often
// for a condition variable.  The threads must all be running: give Pool::Run
// no more jobs than it has threads.
// The two counters are on lines of their own: the waiting threads read gen
// while the others still arrive at count.
struct SpinBarrier {
  alignas(64) std::atomic<int> count{0};
  alignas(64) std::atomic<int> gen{0};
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
