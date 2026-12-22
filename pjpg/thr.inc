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
// the work itself)
struct Thread {
  void* (*fn)(void*);
  void* arg;
  static void run(Thread* t) {
    t->fn(t->arg);
    thr_give();
  }
#ifdef _WIN32
  HANDLE h;
  static DWORD WINAPI tramp(LPVOID a) {
    run((Thread*)a);
    return 0;
  }
  bool start(void* (*f)(void*), void* a, size_t stack) {
    if (!thr_take()) return false;
    fn = f, arg = a;
    h = CreateThread(nullptr, stack, tramp, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h) thr_give();
    return h != nullptr;
  }
  void join() { WaitForSingleObject(h, INFINITE), CloseHandle(h); }
#else
  pthread_t t;
  static void* tramp(void* a) {
    run((Thread*)a);
    return nullptr;
  }
  bool start(void* (*f)(void*), void* a, size_t stack) {
    if (!thr_take()) return false;
    fn = f, arg = a;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, stack);
    const bool ok = !pthread_create(&t, &at, tramp, this);
    pthread_attr_destroy(&at);
    if (!ok) thr_give();
    return ok;
  }
  void join() { pthread_join(t, nullptr); }
#endif
};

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
};

}  // namespace pjpg_fw
