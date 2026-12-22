// A thread, and a count one thread raises and another waits for (version
// 77: JModel's chroma planes coded in a thread of their own, each row of
// blocks after the luma rows it reads). pthreads, and on Windows its own.
// Plain data, as the rest: open() and close() in place of a constructor
// and a destructor.

namespace pjpg_fw {

// a thread running fn(arg), joined by join() (false from start(): none
// could be made, and the caller does the work itself)
struct Thread {
#ifdef _WIN32
  HANDLE h;
  void* (*fn)(void*);
  void* arg;
  static DWORD WINAPI tramp(LPVOID a) {
    Thread* t = (Thread*)a;
    t->fn(t->arg);
    return 0;
  }
  bool start(void* (*f)(void*), void* a, size_t stack) {
    fn = f, arg = a;
    h = CreateThread(nullptr, stack, tramp, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    return h != nullptr;
  }
  void join() { WaitForSingleObject(h, INFINITE), CloseHandle(h); }
#else
  pthread_t t;
  bool start(void* (*f)(void*), void* a, size_t stack) {
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, stack);
    const bool ok = !pthread_create(&t, &at, f, a);
    pthread_attr_destroy(&at);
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
