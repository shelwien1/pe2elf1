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
struct Thread {
  void* (*fn)(void*);
  void* arg;
  bool own;
  static void run(Thread* t) {
    t->fn(t->arg);
    if (t->own) thr_give();
  }
#ifdef _WIN32
  HANDLE h;
  static DWORD WINAPI tramp(LPVOID a) {
    run((Thread*)a);
    return 0;
  }
  bool start(void* (*f)(void*), void* a, size_t stack, bool take = true) {
    if (take && !thr_take()) return false;
    fn = f, arg = a, own = take;
    h = CreateThread(nullptr, stack, tramp, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h && take) thr_give();
    return h != nullptr;
  }
  void join() { WaitForSingleObject(h, INFINITE), CloseHandle(h); }
#else
  pthread_t t;
  static void* tramp(void* a) {
    run((Thread*)a);
    return nullptr;
  }
  bool start(void* (*f)(void*), void* a, size_t stack, bool take = true) {
    if (take && !thr_take()) return false;
    fn = f, arg = a, own = take;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, stack);
    const bool ok = !pthread_create(&t, &at, tramp, this);
    pthread_attr_destroy(&at);
    if (!ok && take) thr_give();
    return ok;
  }
  void join() { pthread_join(t, nullptr); }
#endif
};

// fn(ctx, i) for each i below n, by this thread and as many of thr_free's
// as are left (15 at most), each i taken by one (in no set order: fn's
// results by i, the same whatever the threads)
struct ParFor {
  size_t n, next;
  void (*fn)(void*, size_t);
  void* ctx;
  static void* work(void* a) {
    ParFor& f = *(ParFor*)a;
    for (;;) {
      const size_t i = __atomic_fetch_add(&f.next, (size_t)1, __ATOMIC_RELAXED);
      if (i >= f.n) return nullptr;
      f.fn(f.ctx, i);
    }
  }
};
static void par_for(size_t n, void (*fn)(void*, size_t), void* ctx) {
  ParFor f = {n, 0, fn, ctx};
  Thread t[15];
  int k = 0;
  for (; k < 15 && (size_t)k + 1 < n; k++)
    if (!t[k].start(ParFor::work, &f, (size_t)1 << 20)) break;
  ParFor::work(&f);
  for (int i = 0; i < k; i++) t[i].join();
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
  void wake() { WakeAllConditionVariable(&cv); }
#else
  pthread_mutex_t m;
  pthread_cond_t cv;
  void open() { pthread_mutex_init(&m, nullptr), pthread_cond_init(&cv, nullptr), n = 0, stop = false; }
  void close() { pthread_cond_destroy(&cv), pthread_mutex_destroy(&m); }
  void lock() { pthread_mutex_lock(&m); }
  void unlock() { pthread_mutex_unlock(&m); }
  void sleep() { pthread_cond_wait(&cv, &m); }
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
