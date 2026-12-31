// A thread, and a count one thread raises and another waits for (version
// 77: JModel's chroma planes coded in a thread of their own, each row of
// blocks after the luma rows it reads). pthreads, and on Windows its own.
// Plain data, as the rest: open() and close() in place of a constructor
// and a destructor.

namespace pjpg_fw {

// the threads that may run beside the main one (-t N: N - 1): a segment's
// (pjpg.cpp's pool_run()), a split part's chroma's and -b's second half's
// (JModel) each take one where one is left, and give it back as it ends
// (Thread::start()); with none left, the thread that would start it does
// the work itself (the archive the same: -t 1 runs none)
static int thr_free = 0;
static bool thr_take() {
  int v = __atomic_load_n(&thr_free, __ATOMIC_RELAXED);
  while (v > 0)
    if (__atomic_compare_exchange_n(&thr_free, &v, v - 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return true;
  return false;
}
static void thr_give() { __atomic_fetch_add(&thr_free, 1, __ATOMIC_ACQ_REL); }

// a thread running fn(arg), joined by join(), if one of thr_free's is left
// (false from start(): none, or none could be made, and the caller does
// the work itself); with own false, one made beside them (one waiting in
// pjpg.cpp's Pool::seg_read() leaves its place to it)
static thread_local void (*thr_end_)() = nullptr;  // (what a thread has to let go as it ends: io.inc)
struct Thread {
  void* (*fn)(void*);
  void* arg;
  bool own;
  static void run(Thread* t) {
    t->fn(t->arg);
    if (thr_end_) thr_end_(), thr_end_ = nullptr;
    if (t->own) thr_give();
  }
#ifdef _WIN32
  HANDLE h;
  static DWORD WINAPI tramp(LPVOID a) {
    run((Thread*)a);
    return 0;
  }
  bool start(void* (*f)(void*), void* a, size_t stack, bool take = true, bool given = false) {
    if (take && !thr_take()) return false;
    fn = f, arg = a, own = take || given;
    h = CreateThread(nullptr, stack, tramp, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h && own) thr_give();
    return h != nullptr;
  }
  void join() { WaitForSingleObject(h, INFINITE), CloseHandle(h); }
#else
  pthread_t t;
  static void* tramp(void* a) {
    run((Thread*)a);
    return nullptr;
  }
  bool start(void* (*f)(void*), void* a, size_t stack, bool take = true, bool given = false) {
    if (take && !thr_take()) return false;
    fn = f, arg = a, own = take || given;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, stack);
    const bool ok = !pthread_create(&t, &at, tramp, this);
    pthread_attr_destroy(&at);
    if (!ok && own) thr_give();
    return ok;
  }
  void join() { pthread_join(t, nullptr); }
#endif
};

// fn(ctx, i) for each i below n, by this thread and as many of thr_free's
// as are left (15 at most), each i taken by one (in no set order: fn's
// results by i, the same whatever the threads). An error in one (memory
// that ran short: fn raises no other) ends them all, and is then raised
// here, once the threads are joined
struct ParFor {
  size_t n, next;
  void (*fn)(void*, size_t);
  void* ctx;
  int err;        // (the first error's: 1 taken, __atomic)
  char why[256];  // (and what it was)
  static void* work(void* a) {
    ParFor& f = *(ParFor*)a;
    // (this thread's traps put aside: err_fatal() goes to the outermost)
    ErrTrap* const up = err_hold();
    ErrTrap t;
    if (!setjmp(t.jb)) {
      err_push(t);
      for (;;) {
        const size_t i = __atomic_fetch_add(&f.next, (size_t)1, __ATOMIC_RELAXED);
        if (i >= f.n || __atomic_load_n(&f.err, __ATOMIC_RELAXED)) break;
        f.fn(f.ctx, i);
      }
      err_pop(t);
    } else if (!__atomic_exchange_n(&f.err, 1, __ATOMIC_ACQ_REL))
      memcpy(f.why, t.why, sizeof f.why);
    err_resume(up);
    return nullptr;
  }
};
static void par_for(size_t n, void (*fn)(void*, size_t), void* ctx) {
  ParFor f = {n, 0, fn, ctx, 0, {}};
  Thread t[15];
  int k = 0;
  for (; k < 15 && (size_t)k + 1 < n; k++)
    if (!t[k].start(ParFor::work, &f, (size_t)1 << 20)) break;
  ParFor::work(&f);
  for (int i = 0; i < k; i++) t[i].join();
  if (f.err) err_fatal(f.why);
}

// a count that only grows (raise()), and a stop: wait(n) returns once the
// count is n or more (true), or the stop is set (false)
struct Gate {
#ifdef _WIN32
  CRITICAL_SECTION m;
  CONDITION_VARIABLE cv;
  void open() { InitializeCriticalSection(&m), InitializeConditionVariable(&cv), n = 0, stop = false; }
  void close() { DeleteCriticalSection(&m); }
  void lock() { EnterCriticalSection(&m); }
  void unlock() { LeaveCriticalSection(&m); }
  void sleep() { SleepConditionVariableCS(&cv, &m, INFINITE); }
  void sleep_ms(int ms) { SleepConditionVariableCS(&cv, &m, (DWORD)ms); }
  void wake() { WakeAllConditionVariable(&cv); }
#else
  pthread_mutex_t m;
  pthread_cond_t cv;
  void open() { pthread_mutex_init(&m, nullptr), pthread_cond_init(&cv, nullptr), n = 0, stop = false; }
  void close() { pthread_cond_destroy(&cv), pthread_mutex_destroy(&m); }
  void lock() { pthread_mutex_lock(&m); }
  void unlock() { pthread_mutex_unlock(&m); }
  void sleep() { pthread_cond_wait(&cv, &m); }
  // (at most ms milliseconds, or until a wake())
  void sleep_ms(int ms) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += ms / 1000, t.tv_nsec += (long)(ms % 1000) * 1000000;
    if (t.tv_nsec >= 1000000000) t.tv_sec++, t.tv_nsec -= 1000000000;
    pthread_cond_timedwait(&cv, &m, &t);
  }
  void wake() { pthread_cond_broadcast(&cv); }
#endif
  int64_t n;
  bool stop;
  void raise(int64_t v) {
    lock();
    if (v > n) n = v;
    wake();
    unlock();
  }
  void halt() {
    lock();
    stop = true;
    wake();
    unlock();
  }
  bool wait(int64_t v) {
    lock();
    while (n < v && !stop) sleep();
    const bool ok = n >= v;
    unlock();
    return ok;
  }
  // the count now (where it may have grown since: at least this)
  int64_t now() {
    lock();
    const int64_t v = n;
    unlock();
    return v;
  }
};

// A run's progress, for pjpg.cpp's progress line: in the units of the
// run's input compressing, of its archive decompressing, those before the
// part being coded done (base), and of the part's span those its blocks
// coded say (bd of bt: of its first image, or a lossless image's samples).
// The run's thread sets base, span and bt (inside seq's odd values), the
// threads coding the part's planes add to bd, once a row of blocks; another
// thread reads it (done()). And the line's ratio: the archive's bytes ca of
// the input's (decompressing, the output's) first un, where both are known,
// between parts, and compressing the part's so far: cd bytes of the archive
// for ud of the ut bits (a guess, JModel::pg_guess()) that its first image's
// blocks take in the span's bytes (sizes()). All by __atomic, no lock:
// nothing the coding waits for
struct alignas(8) PjProg {
  // (aligned to 8 by their type: a 32-bit build's uint64_t alone is to 4,
  // its atomics then calls to a library not linked)
  typedef uint64_t A8 __attribute__((aligned(8)));
  A8 seq, base, span, bt, bd, ca, un, ut, cd, ud;
  void Init() { seq = base = span = bt = bd = ca = un = ut = cd = ud = 0; }
  static uint64_t get(const A8& x) { return __atomic_load_n(&x, __ATOMIC_RELAXED); }
  static void set(A8& x, uint64_t v) { __atomic_store_n(&x, v, __ATOMIC_RELAXED); }
  uint64_t begin() {
    const uint64_t q = get(seq);
    set(seq, q + 1);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    return q;
  }
  void end(uint64_t q) { __atomic_store_n(&seq, q + 2, __ATOMIC_RELEASE); }
  void put(uint64_t b, uint64_t s, uint64_t t) { set(base, b), set(span, s), set(bt, t), set(bd, 0); }
  void put2(uint64_t a, uint64_t u) { set(ca, a), set(un, u), set(ut, 0), set(cd, 0), set(ud, 0); }
  // (the run's thread) all before b done, no part begun: the archive's
  // first a bytes, the input's (or output's) first u
  void at(uint64_t b, uint64_t a, uint64_t u) {
    const uint64_t q = begin();
    put(b, 0, 0), put2(a, u), end(q);
  }
  // (decompressing) all before b done, inside a part
  void move(uint64_t b) {
    const uint64_t q = begin();
    put(b, 0, 0), end(q);
  }
  // (compressing) the part being coded from b on, of s units, the archive's
  // bytes before it a
  void part(uint64_t b, uint64_t s, uint64_t a) {
    const uint64_t q = begin();
    put(b, s, 0), put2(a, b), end(q);
  }
  // the part's first image yet to come
  bool first() const { return !get(bt); }
  // it is: of t blocks (or samples), g bits guessed (decompressing 0)
  void image(uint64_t t, uint64_t g) {
    const uint64_t q = begin();
    set(bt, t), set(bd, 0), set(ut, g), set(cd, 0), set(ud, 0), end(q);
  }
  // the part from b on of s units after all (its first image's as before)
  void widen(uint64_t b, uint64_t s) {
    const uint64_t q = begin();
    set(base, b), set(span, s), end(q);
  }
  // (any thread coding the part) k more of its blocks coded; compressing,
  // in c bytes of the archive, g of the bits guessed
  void add(uint64_t k) { __atomic_fetch_add(&bd, k, __ATOMIC_RELAXED); }
  void add(uint64_t k, uint64_t c, uint64_t g) {
    add(k);
    __atomic_fetch_add(&cd, c, __ATOMIC_RELAXED), __atomic_fetch_add(&ud, g, __ATOMIC_RELAXED);
  }
  // (another thread) the bytes of the archive, and of the input (or
  // output), whose ratio is known so far, added to a and u (as done(), a
  // value made while they changed tried again; none after 64)
  void sizes(uint64_t& a, uint64_t& u) const {
    for (int k = 0; k < 64; k++) {
      const uint64_t q = __atomic_load_n(&seq, __ATOMIC_ACQUIRE);
      uint64_t c = get(ca), n = get(un);
      const uint64_t s = get(span), t = get(ut), d = get(ud), e = get(cd);
      __atomic_thread_fence(__ATOMIC_ACQUIRE);
      if ((q & 1) || get(seq) != q) continue;
      if (s && t) {
        const uint64_t f = ((d < t ? d : t) << 16) / t;  // (ut below 2^48, span too)
        c += e, n += (s >> 16) * f + ((s & 65535) * f >> 16);
      }
      a += c, u += n;
      return;
    }
  }
  // (another thread) the units done: base and span's share, bd of bt (a
  // value made while the run's thread changed them tried again, a few times)
  uint64_t done() const {
    uint64_t b = 0, s = 0, t = 0, d = 0;
    for (int k = 0; k < 64; k++) {
      const uint64_t q = __atomic_load_n(&seq, __ATOMIC_ACQUIRE);
      b = __atomic_load_n(&base, __ATOMIC_RELAXED), s = __atomic_load_n(&span, __ATOMIC_RELAXED);
      t = __atomic_load_n(&bt, __ATOMIC_RELAXED), d = __atomic_load_n(&bd, __ATOMIC_RELAXED);
      __atomic_thread_fence(__ATOMIC_ACQUIRE);
      if (!(q & 1) && __atomic_load_n(&seq, __ATOMIC_RELAXED) == q) break;
      t = 0;
    }
    if (!t || !s) return b;
    const uint64_t f = (d < t ? d : t) * 4096 / t;  // (bt below 2^52: no overflow)
    return b + (s >> 12) * f + ((s & 4095) * f >> 12);
  }
};

// A ring of records one thread writes and another reads in the order
// written (JModel: a plane's decisions, compressing, handed to the thread
// that codes them). A record is 8-byte aligned, at most a quarter of the
// ring, and never wraps: where one would not fit before the ring's end, a
// pad (a record of kind 0 to the end) goes first. The writer's put() its
// room (waiting for it), the record written there, then made the reader's
// by give() (or give_some(): once an eighth of the ring is written; each
// wakes the reader); the reader's take() the next record (waiting for
// one), what it took before freed (done(): once it waits, or has taken an
// eighth of the ring; each wakes the writer). A halt (either side's error)
// stops both waits: put() and take() null.
struct Ring {
  Gate fill, room;  // fill.n: the bytes given; room.n: the bytes freed
  uint8_t* buf;
  int64_t cap;            // a power of 2
  int64_t wr, given, seen;  // the writer's: the bytes written, given, last known freed
  int64_t rd, freed, left;  // the reader's: the bytes taken, freed, last known given
  void open(uint8_t* b, int64_t c) {
    fill.open(), room.open();
    buf = b, cap = c, wr = given = seen = rd = freed = left = 0;
  }
  void close() { fill.close(), room.close(); }
  void halt() { fill.halt(), room.halt(); }
  // the writer's: room for a record of n bytes (8 | n), its first 4 bytes
  // its length, its fifth its kind (not 0); null after a halt
  uint8_t* put(uint32_t n) {
    int64_t off = wr & (cap - 1);
    const int64_t pad = off + n > cap ? cap - off : 0;
    if (wr + pad + n - seen > cap) {
      give();
      // (a quarter of the ring free at least, so that a wait is rare)
      if (!room.wait(wr + pad + n - cap + cap / 4)) return nullptr;
      seen = room.now();
    }
    if (pad) {
      const uint32_t m = (uint32_t)pad;  // (below a quarter of the ring)
      memcpy(buf + off, &m, 4), buf[off + 4] = 0;
      wr += pad, off = 0;
    }
    uint8_t* p = buf + off;
    memcpy(p, &n, 4);
    wr += n;
    return p;
  }
  // what was written the reader's: now, or once an eighth of the ring
  void give() { fill.raise(given = wr); }
  void give_some() {
    if (wr - given >= cap / 8) give();
  }
  // the reader's: the next record (pads skipped; what it took before, done
  // with, freed now and then), null after a halt
  const uint8_t* take() {
    for (;;) {
      if (rd == left) {
        done();
        if (!fill.wait(rd + 1)) return nullptr;
        left = fill.now();
      } else if (rd - freed >= cap / 8)
        done();
      const uint8_t* p = buf + (rd & (cap - 1));
      uint32_t n;
      memcpy(&n, p, 4);
      rd += n;
      if (p[4]) return p;
    }
  }
  void done() { room.raise(freed = rd); }
};

}  // namespace pjpg_fw
