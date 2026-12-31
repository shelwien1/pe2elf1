// Files read and written at any place, by any thread (IoFile), and, in a
// 32-bit build, the windows a large input is read through (PjWin): its
// address space is too small to have such a file mapped or in memory
// whole. (Included by pjpg.inc, inside namespace pj, before coro.inc.)

// (windows: 1 builds the code for them, for inputs of more than kWinFrom
// bytes, kWinLen bytes each. A 64-bit build, which maps its inputs, may be
// made with them all the same, for tests: -DPJPG_WIN=1)
#ifndef PJPG_WIN
#define PJPG_WIN (UINTPTR_MAX <= 0xFFFFFFFFu)
#endif
#ifndef PJPG_WINFROM
#define PJPG_WINFROM ((u64)128 << 20)
#endif
#ifndef PJPG_WINLEN
#define PJPG_WINLEN ((size_t)256 << 10)
#endif
// (inputs of fewer bytes than this are read into memory, larger ones mapped
// or read through windows)
#ifndef PJPG_MAPMIN
#define PJPG_MAPMIN ((u64)16 << 20)
#endif

// a file open for reading and writing at any place, by any thread
struct IoFile {
#ifdef _WIN32
  HANDLE h;
  // name made (emptied, where there); own: one that was not there, gone with
  // its handle, whatever ends the run
  bool make(const char* name, bool own) {
    h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE | (own ? DELETE : 0), FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                    own ? CREATE_NEW : CREATE_ALWAYS, own ? FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE : FILE_ATTRIBUTE_NORMAL, nullptr);
    return h != INVALID_HANDLE_VALUE;
  }
  // (a handle not opened for overlapped I/O takes the place all the same,
  // and one call at a time)
  bool write(u64 at, const u8* p, size_t n) {
    while (n) {
      OVERLAPPED o;
      memset(&o, 0, sizeof o), o.Offset = (DWORD)at, o.OffsetHigh = (DWORD)(at >> 32);
      DWORD k = 0;
      if (!WriteFile(h, p, (DWORD)Min(n, (size_t)1 << 26), &k, &o) || !k) return false;
      at += k, p += k, n -= k;
    }
    return true;
  }
  bool read(u64 at, u8* p, size_t n) const {
    while (n) {
      OVERLAPPED o;
      memset(&o, 0, sizeof o), o.Offset = (DWORD)at, o.OffsetHigh = (DWORD)(at >> 32);
      DWORD k = 0;
      if (!ReadFile(h, p, (DWORD)Min(n, (size_t)1 << 26), &k, &o) || !k) return false;
      at += k, p += k, n -= k;
    }
    return true;
  }
  // n bytes long from here on
  bool cut(u64 n) {
    LARGE_INTEGER a;
    a.QuadPart = (LONGLONG)n;
    return SetFilePointerEx(h, a, nullptr, FILE_BEGIN) && SetEndOfFile(h);
  }
  bool shut() { return CloseHandle(h) != 0; }
  // its unwritten parts kept as such, not filled with zeros as a place far
  // after them is written (NTFS fills them at once); or no more so
  void sparse(bool on) {
    FILE_SET_SPARSE_BUFFER b;
    b.SetSparse = on;
    DWORD k = 0;
    DeviceIoControl(h, FSCTL_SET_SPARSE, &b, sizeof b, nullptr, 0, &k, nullptr);
  }
#else
  int fd;
  // (mode: a new file's, less the umask's bits)
  bool make(const char* name, bool own, mode_t mode = 0666) {
    fd = own ? open(name, O_RDWR | O_CREAT | O_EXCL, 0600) : open(name, O_RDWR | O_CREAT | O_TRUNC, mode);
    if (fd >= 0 && own) unlink(name);
    return fd >= 0;
  }
  bool write(u64 at, const u8* p, size_t n) {
    while (n) {
      const ssize_t k = pwrite(fd, p, Min(n, (size_t)1 << 26), (off_t)at);
      if (k < 0 && errno == EINTR) continue;
      if (k <= 0) return false;
      at += (u64)k, p += k, n -= (size_t)k;
    }
    return true;
  }
  bool read(u64 at, u8* p, size_t n) const {
    while (n) {
      const ssize_t k = pread(fd, p, Min(n, (size_t)1 << 26), (off_t)at);
      if (k < 0 && errno == EINTR) continue;
      if (k <= 0) return false;
      at += (u64)k, p += k, n -= (size_t)k;
    }
    return true;
  }
  bool cut(u64 n) { return !ftruncate(fd, (off_t)n); }
  bool shut() { return !close(fd); }
  void sparse(bool) {}
#endif
};
// An input's file of n bytes, read at places in it: name for messages, id
// its own among all of the run's
struct PjFile {
  IoFile f;
  u64 n;
  u32 id;
  const char* name;
};
// it cannot be read there: the run ends (outf.inc)
[[noreturn]] static void in_die(const char* name);
[[maybe_unused]] static void pj_read(const PjFile& f, u64 at, u8* p, size_t n) {
  if (at > f.n || n > f.n - at || !f.f.read(at, p, n)) in_die(f.name);
}
#if PJPG_WIN
// a thread's windows: kWinLen bytes each at a multiple of that in a file,
// the N used last. One's bytes stay till N - 1 others have been read by the
// thread (gen: changed as another is read into its place)
struct PjWin {
  u32 id, gen;
  u64 at, used;
  size_t n;
  u8* b;
};
struct PjWins {
  static constexpr int N = 8;
  PjWin w[N];
  u64 tick;
};
static thread_local PjWins* wins_ = nullptr;
static void win_quit() {
  if (!wins_) return;
  for (PjWin& w : wins_->w) mem_free(w.b);
  mem_free(wins_), wins_ = nullptr;
}
static const PjWin& pj_win(const PjFile& f, u64 at) {
  if (!wins_) wins_ = (PjWins*)mem_alloc(sizeof(PjWins)), memset((void*)wins_, 0, sizeof(PjWins)), thr_end_ = win_quit;
  PjWins& s = *wins_;
  PjWin* o = s.w;
  for (PjWin& w : s.w) {
    if (w.n && w.id == f.id && at - w.at < w.n) {
      w.used = ++s.tick;
      return w;
    }
    if (w.used < o->used) o = &w;
  }
  if (!o->b) o->b = (u8*)mem_alloc(PJPG_WINLEN);
  o->gen++, o->id = f.id, o->at = at / PJPG_WINLEN * PJPG_WINLEN, o->used = ++s.tick;
  o->n = 0;
  const size_t n = (size_t)Min<u64>(PJPG_WINLEN, f.n - o->at);
  pj_read(f, o->at, o->b, n);
  o->n = n;
  return *o;
}
#endif
