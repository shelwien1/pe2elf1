// The output's file, written while the run goes (STREAMING.md): a file
// beside OUT with bytes put at any place by any thread, given OUT's name at
// the end (OutFile). Decompressing, each segment's output goes to its place
// there (OutPlace, RunOut) and what a later part needs of it is read back;
// compressing, a segment's archive waits in pieces (Spool) until those
// before it are written (OutArc, pjpg.cpp's Pool::flush()), in memory up to
// kHold bytes of them all, past that in a second file (Hold).

// the CRC-32 (Crc32, coro.inc) of bytes in parts: the CRC register is
// linear, so that a part's share of the whole's is that of the part alone
// (from 0: part()), moved on by the bytes after it (shift(): times x^8n mod
// the polynomial, the bits reflected as the register's)
struct CrcJoin {
  Crc32 c;
  u32 x[64];  // (x^(8 2^k))
  static u32 mul(u32 a, u32 b) {
    u32 p = 0;
    for (u32 m = (u32)1 << 31; m; m >>= 1) {
      if (a & m) p ^= b;
      b = b & 1 ? b >> 1 ^ 0xEDB88320u : b >> 1;
    }
    return p;
  }
  void Init() {
    c.Init();
    x[0] = (u32)1 << 23;
    for (int k = 1; k < 64; k++) x[k] = mul(x[k - 1], x[k - 1]);
  }
  u32 shift(u32 v, u64 n) const {
    for (int k = 0; n; k++, n >>= 1)
      if (n & 1) v = mul(x[k], v);
    return v;
  }
  // the share of the n bytes at p, after more bytes after them
  u32 part(const u8* p, size_t n, u64 after) const { return shift(~c.upd(~(u32)0, p, n), after); }
  // the CRC-32 of n bytes, v their parts' shares together (by ^)
  u32 whole(u32 v, u64 n) const { return ~(v ^ shift(~(u32)0, n)); }
};
// the CRC-32 of the n bytes at p, in threads (par_for(), thr.inc)
struct CrcPar {
  const u8* p;
  size_t n;
  u32 v;
  CrcJoin j;
  static constexpr size_t kLen = (size_t)4 << 20;
  static void part(void* a, size_t i) {
    CrcPar& t = *(CrcPar*)a;
    const size_t b = i * kLen, l = Min(t.n - b, kLen);
    __atomic_fetch_xor(&t.v, t.j.part(t.p + b, l, t.n - b - l), __ATOMIC_RELAXED);
  }
};
static u32 crc_par(const u8* p, size_t n) {
  CrcPar t = {p, n, 0, {}};
  t.j.Init();
  if (n <= CrcPar::kLen) return t.j.c.upd(0, p, n);
  par_for((n + CrcPar::kLen - 1) / CrcPar::kLen, CrcPar::part, &t);
  return t.j.whole(t.v, n);
}
// and of s's bytes
struct CrcSrc {
  const PjSrc* s;
  u32 v;
  CrcJoin j;
  static void part(void* a, size_t i) {
    CrcSrc& t = *(CrcSrc*)a;
    const size_t b = i * CrcPar::kLen, l = Min(t.s->n - b, CrcPar::kLen);
    u32 v = ~(u32)0;
    t.s->each(b, l, [&](const u8* p, size_t k) { v = t.j.c.upd(v, p, k); });
    __atomic_fetch_xor(&t.v, t.j.shift(~v, t.s->n - b - l), __ATOMIC_RELAXED);
  }
};
static u32 crc_par(const PjSrc& s) {
  if (s.flat()) return crc_par(s.one(), s.n);
  CrcSrc t = {&s, 0, {}};
  t.j.Init();
  par_for((s.n + CrcPar::kLen - 1) / CrcPar::kLen, CrcSrc::part, &t);
  return t.j.whole(t.v, s.n);
}

// a file open for reading and writing at any place, by any thread
struct IoFile {
#ifdef _WIN32
  HANDLE h;
  // name made (emptied, where there); own: gone with its handle, whatever
  // ends the run
  bool make(const char* name, bool own) {
    h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE | (own ? DELETE : 0), FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                    CREATE_ALWAYS, own ? FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE : FILE_ATTRIBUTE_NORMAL, nullptr);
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
  bool read(u64 at, u8* p, size_t n) {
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
    fd = open(name, O_RDWR | O_CREAT | O_TRUNC, mode);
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
  bool read(u64 at, u8* p, size_t n) {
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

// The files made but not yet given their names, removed however the run
// ends but by a kill that cannot be caught: at exit(), and where a signal
// (Ctrl-C, a closed console) ends it
static const char* volatile tmp_name_[4];
static void tmp_rm() {
  for (int i = 0; i < 4; i++)
    if (const char* p = tmp_name_[i]) {
#ifdef _WIN32
      DeleteFileA(p);
#else
      unlink(p);
#endif
    }
}
#ifdef _WIN32
static BOOL WINAPI tmp_ctrl(DWORD) {
  tmp_rm();
  return FALSE;  // (then as without it: the process ends)
}
#else
static void tmp_sig(int s) {
  tmp_rm();
  signal(s, SIG_DFL);
  raise(s);
}
#endif
static void tmp_guard() {
  static bool on;
  if (on) return;
  on = true;
  atexit(tmp_rm);
#ifdef _WIN32
  SetConsoleCtrlHandler(tmp_ctrl, TRUE);
#else
  const int sg[3] = {SIGINT, SIGTERM, SIGHUP};
  for (int s : sg)
    if (signal(s, tmp_sig) == SIG_IGN) signal(s, SIG_IGN);  // (nohup: ignored still)
  signal(SIGXFSZ, SIG_IGN);                                 // (a file at its limit: an error, as a full disk)
#endif
}

// a write that failed ends the run at once, whichever thread's it is (the
// first's): not at the end of all the work, whose output has no place
[[noreturn]] static void out_die(const char* fn) {
  static int once;
#ifdef _WIN32
  const DWORD e = GetLastError();
#else
  const int e = errno;
#endif
  while (__atomic_exchange_n(&once, 1, __ATOMIC_ACQ_REL)) {
#ifdef _WIN32
    Sleep(1000);
#else
    sleep(1);
#endif
  }
#ifdef _WIN32
  say("pjpg: cannot write %s (error %u)\n", fn, (unsigned)e);
#else
  say("pjpg: cannot write %s: %s\n", fn, strerror(e));
#endif
  if (show_.on) show_.g.lock();  // (the progress line's thread writes no more)
  tmp_rm();
  _exit(2);
}

// The file fn, written first under a name beside it (fn.pjpg-PID), where
// bytes are put at any place while the run goes, and then renamed fn, so
// that fn is either whole or as it was (a full disk, a run stopped); on is
// false, and all its bytes written at the end in place, where fn is not a
// plain file of one name (a device, a pipe, a symbolic link, a file of
// several names: none of them a rename should replace) or the name beside
// it cannot be made
struct OutFile {
  const char* fn;
  bool on, there;
  int slot;  // (in tmp_name_)
  IoFile f;
#ifndef _WIN32
  mode_t mode;
#endif
  char tmp[4096 + 32];
  void Init() { fn = "", on = there = false, slot = -1; }
  // false where fn cannot be written (said by the caller), found out before
  // the run rather than after it
  bool make(const char* name) {
    fn = name;
#ifdef _WIN32
    bool direct = (size_t)snprintf(tmp, sizeof tmp, "%s.pjpg-%u", fn, (unsigned)GetCurrentProcessId()) >= sizeof tmp, dir = false;
    HANDLE h = CreateFileA(fn, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      BY_HANDLE_FILE_INFORMATION fi;
      there = true;
      if (GetFileType(h) != FILE_TYPE_DISK || !GetFileInformationByHandle(h, &fi))
        direct = true;
      else
        direct |= fi.nNumberOfLinks != 1 || (fi.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)),
            dir = fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
      CloseHandle(h);
    } else
      there = GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND, direct |= there;
    if (dir) return false;
#else
    bool direct = (size_t)snprintf(tmp, sizeof tmp, "%s.pjpg-%u", fn, (unsigned)getpid()) >= sizeof tmp;
    struct stat st;
    there = !lstat(fn, &st), mode = there ? st.st_mode & 07777 : 0;
    direct |= there ? !S_ISREG(st.st_mode) || st.st_nlink != 1 : errno != ENOENT;
    if (there && !stat(fn, &st) && S_ISDIR(st.st_mode)) return false;
#endif
    for (slot = 0; slot < 4 && tmp_name_[slot]; slot++) {}
    if (!direct && slot < 4) {
      tmp_guard();
      tmp_name_[slot] = tmp;
#ifdef _WIN32
      on = f.make(tmp, false);
#else
      on = f.make(tmp, false, there ? 0600 : 0666);  // (fn's own mode at the end: finish())
#endif
      if (on) return true;
      tmp_name_[slot] = nullptr;
    }
    if (there) return true;
    // (fn itself made, then, and let go again)
    if (f.make(fn, false)) {
      f.shut(), remove(fn);
      return true;
    }
    return false;
  }
  void put(u64 at, const u8* p, size_t n) {
    if (!f.write(at, p, n)) out_die(fn);
  }
  // it done: after the n bytes put, b's and t's; false where it could not
  // be written
  bool finish(u64 n, const Buf<u8>& b, const Tail& t) {
    if (!on) {
      FILE* o = n ? nullptr : fopen(fn, "wb");
      if (!o) return false;
      bool ok = !b.size() || fwrite(b.p, 1, b.size(), o) == b.size();  // (an empty Buf has no p)
      for (const Chunk& x : t.c) ok = ok && fwrite(x.p, 1, x.n, o) == x.n;
      return fclose(o) == 0 && ok;
    }
    bool ok = f.write(n, b.p, b.size());
    n += b.size();
    for (const Chunk& x : t.c) ok = ok && f.write(n, x.p, x.n), n += x.n;
    ok = ok && f.cut(n);
    if (ok) f.sparse(false);
    ok = f.shut() && ok;
#ifdef _WIN32
    ok = ok && MoveFileExA(tmp, fn, MOVEFILE_REPLACE_EXISTING);
#else
    if (ok && there) chmod(tmp, mode);  // (fn's own mode kept)
    ok = ok && !rename(tmp, fn);
#endif
    if (!ok) remove(tmp);
    on = false;
    tmp_name_[slot] = nullptr;
    return ok;
  }
};

// Decompressing: where an archive's output goes in the file. With copies
// (kLevelDup) that of the archive inside their frame: in m pieces, the one
// from r[i] of its bytes on at o[i] of the file, r[m] their length (bytes
// past it dropped: the caller finds them too many), and the CRC-32 of all
// the file taken in parts (cj; of want bytes, the shares so far v)
struct OutPlace {
  OutFile* f;
  u64 n;  // the bytes given it, by the end
  const u64 *r, *o;
  size_t m;
  const CrcJoin* cj;
  u64 want;
  u32 v;
  void Init(OutFile* file) { f = file, n = 0, r = o = nullptr, m = 0, cj = nullptr, want = 0, v = 0; }
  // the piece at is in
  size_t piece(u64 at) const {
    size_t lo = 0, hi = m;
    while (hi - lo > 1) {
      const size_t k = (lo + hi) / 2;
      if (r[k] <= at) lo = k;
      else hi = k;
    }
    return lo;
  }
  // (x: the shares of those who put, theirs alone)
  void put(u64 at, const u8* p, size_t k, u32& x) const {
    if (!r) {
      f->put(at, p, k);
      return;
    }
    if (at >= r[m]) return;
    for (size_t i = piece(at); k && i < m; i++) {
      const size_t l = (size_t)Min<u64>(k, r[i + 1] - at);
      if (!l) continue;
      const u64 a = o[i] + (at - r[i]);
      f->put(a, p, l), x ^= cj->part(p, l, want - a - l);
      at += l, p += l, k -= l;
    }
  }
  bool get(u64 at, u8* p, size_t k) const {
    if (!r) return f->f.read(at, p, k);
    if (at >= r[m]) return !k;
    for (size_t i = piece(at); k && i < m; i++) {
      const size_t l = (size_t)Min<u64>(k, r[i + 1] - at);
      if (l && !f->f.read(o[i] + (at - r[i]), p, l)) return false;
      at += l, p += l, k -= l;
    }
    return !k;
  }
};

// the n bytes at p put in t from its start on, in threads (par_for(),
// thr.inc): their CRC-32
struct PutPar {
  CrcPar c;
  OutPlace* t;
  static void part(void* a, size_t i) {
    PutPar& t = *(PutPar*)a;
    const size_t b = i * CrcPar::kLen;
    u32 x = 0;
    CrcPar::part(&t.c, i);
    t.t->put(b, t.c.p + b, Min(t.c.n - b, CrcPar::kLen), x);
    __atomic_fetch_xor(&t.t->v, x, __ATOMIC_RELAXED);
  }
};
static u32 put_par(OutPlace& t, const u8* p, size_t n) {
  PutPar a = {{p, n, 0, {}}, &t};
  a.c.j.Init();
  if (n > CrcPar::kLen) t.f->f.sparse(true);
  par_for((n + CrcPar::kLen - 1) / CrcPar::kLen, PutPar::part, &a);
  t.n += n;
  return a.c.j.whole(a.c.v, n);
}

// Compressing: the archives that wait, all together: in memory while they
// take less than kHold bytes there, past that each piece of kPiece bytes as
// it is full in a second file beside the output's, the places there of
// those written to the output taken again. (No room for it there: the
// pieces stay in memory)
const size_t kHold = (size_t)256 << 20, kPiece = (size_t)1 << 20;
struct Hold {
  const OutFile* of;
  size_t held;  // (__atomic: the bytes in memory)
  Gate g;       // (under it:)
  int st;       // (the second file: 0 not made, 1 made, 2 full, -1 none to be had)
  IoFile f;
  u64 end;
  Buf<u64> idle;  // (places free again)
  void Init(const OutFile* o) { of = o, held = 0, g.open(), st = 0, end = 0, idle.Init(); }
  void Quit() {
    if (st > 0) f.shut();
    idle.Quit(), g.close(), st = 0;
  }
  void add(size_t n) { __atomic_fetch_add(&held, n, __ATOMIC_RELAXED); }
  void sub(size_t n) { __atomic_fetch_sub(&held, n, __ATOMIC_RELAXED); }
  bool over() const { return __atomic_load_n(&held, __ATOMIC_RELAXED) > kHold; }
  // the n bytes at p (kPiece at most) in the second file at at; false: not
  bool out(const u8* p, size_t n, u64& at) {
    g.lock();
    if (!st) {
      char nm[sizeof of->tmp + 4];
      snprintf(nm, sizeof nm, "%s-2", of->tmp);
      st = f.make(nm, true) ? 1 : -1;
      if (st > 0) f.sparse(true);
    }
    const bool ok = st == 1;
    if (ok) {
      if (idle.size())
        at = idle.back(), idle.pop_back();
      else
        at = end, end += kPiece;
    }
    g.unlock();
    if (!ok) return false;
    if (f.write(at, p, n)) return true;
    g.lock();
    st = 2;  // (what is there is read still)
    g.unlock();
    return false;
  }
  void free_at(u64 at) {
    g.lock();
    idle.push_back(at);
    g.unlock();
  }
};
struct Piece {
  u8* p;  // (null: in the second file, at at)
  u64 at;
  size_t n, cap;
};
// A run's archive (or its bytes of RAW), its first six bytes apart, then v
// (the trials' choices: known at its end, PjCoro::vc_out()) and its other
// bytes, in pieces
struct Spool {
  Hold* h;
  u8 head[6];
  size_t hn;
  Buf<u8> v;
  Buf<Piece> c;
  u64 n;         // (all of them)
  size_t first;  // (the first piece's room, where the whole will be short)
  void Init(Hold* hold, size_t f) { h = hold, hn = 0, v.Init(), c.Init(), n = 0, first = Max((size_t)4096, Min(f, kPiece)); }
  void let_go(Piece& x) {
    if (x.p)
      mem_free(x.p), h->sub(x.cap), x.p = nullptr;
    else
      h->free_at(x.at);
  }
  // empty again
  void drop() {
    for (Piece& x : c) let_go(x);
    c.clear(), v.clear(), hn = 0, n = 0;
  }
  void Quit() { drop(), v.Quit(), c.Quit(); }
  // piece x to the second file (or not)
  void out(Piece& x) {
    if (x.p && h->out(x.p, x.n, x.at)) mem_free(x.p), h->sub(x.cap), x.p = nullptr;
  }
  // k bytes more; false where there is no memory for them
  bool put(const u8* p, size_t k) {
    n += k;
    while (k && hn < sizeof head) head[hn++] = *p++, k--;
    while (k) {
      if (c.empty() || c.back().n == c.back().cap) {
        if (c.size() && h->over()) out(c.back());
        Piece x;
        x.cap = c.empty() ? first : kPiece, x.at = 0, x.n = 0;
        if (!c.try_room(c.size() + 1) || !(x.p = (u8*)malloc(x.cap))) return false;
        c.push_back(x), h->add(x.cap);
      }
      Piece& x = c.back();
      const size_t l = Min(k, x.cap - x.n);
      memcpy(x.p + x.n, p, l), x.n += l, p += l, k -= l;
    }
    return true;
  }
  // no more to come: no more room than it takes; and not next to be written
  // (wait), out of memory where that is over what may be held
  void done(bool wait) {
    if (c.size() && c.back().p) {
      Piece& x = c.back();
      if (u8* q = (u8*)realloc(x.p, x.n)) x.p = q, h->sub(x.cap - x.n), x.cap = x.n;
    }
    for (size_t i = c.size(); wait && i-- && h->over();) out(c[i]);
  }
  // its bytes put in f from at on (the CRC-32 crc, where given, of them
  // after those before it), and let go
  void write(OutFile& f, u64 at, const Crc32* cr, u32* crc) {
    auto put = [&](const u8* p, size_t k) {
      if (k) f.put(at, p, k), at += k;
      if (cr) *crc = cr->upd(*crc, p, k);
    };
    put(head, hn), put(v.p, v.size());
    u8* b = nullptr;
    for (Piece& x : c) {
      if (!x.p) {
        if (!b) b = (u8*)mem_alloc(kPiece);
        if (!h->f.read(x.at, b, x.n)) out_die(f.fn);
      }
      put(x.p ? x.p : b, x.n), let_go(x);
    }
    mem_free(b);
    c.clear(), v.clear(), hn = 0, n = 0;
  }
};

// Compressing: the output's file, written from its start on, at its end so
// far; and RAW's (rf, -r), written the same way, its CRC-32 so far
struct OutArc {
  OutFile *f, *rf;
  u64 at, rat;
  u32 rcrc;
  Crc32 cr;
  Hold h;
  void Init(OutFile* file, OutFile* rfile) { f = file, rf = rfile, at = rat = 0, rcrc = 0, cr.Init(), h.Init(file); }
  void put(const u8* p, size_t n) {
    if (n) f->put(at, p, n), at += n;
  }
  // the n bytes of s from a on (short pieces, a database's pages, gathered)
  void put(const PjSrc& s, size_t a, size_t n) {
    Buf<u8> t;
    t.Init();
    for (size_t k; n; a += k, n -= k) {
      const u8* q = s.run(a, k = n);
      if (k < n && k < (size_t)1 << 16) q = s.view(a, k = Min(n, (size_t)1 << 16), t);
      put(q, k);
    }
    t.Quit();
  }
  // s stored (kStoredExtra, coro.inc) from a on, in place of all from there
  // on
  void store(const PjSrc& s, u64 a) {
    const u32 v = crc_par(s);
    const u8 b[10] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelStored, (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24)};
    at = a, put(b, 6), put(s, 0, s.n), put(b + 6, 4);
  }
};

// where a run's output goes if not to a Buf: decompressing, its place in the
// file, of the whole output from base on, lim bytes at most (what is past
// them counted alone); compressing, pieces that wait (sp)
struct RunOut {
  OutPlace* to;
  Spool* sp;
  u64 base, lim;
  u32 v;  // (the CRC's shares of its bytes)
  u64 n;  // its bytes so far
  void Init(OutPlace* t, u64 b, u64 l) { to = t, sp = nullptr, base = b, lim = l, v = 0, n = 0; }
  void Init(Spool* s) { Init(nullptr, 0, 0), sp = s; }
  // false where there is no memory for them
  bool put(const u8* p, size_t k) {
    const u64 a = n;
    n += k;
    if (sp) return sp->put(p, k);
    if (a < lim) to->put(base + a, p, (size_t)Min<u64>(k, lim - a), v);
    return true;
  }
  // (PjArgs::own_read, decompressing) the k bytes of its output from at on
  static int own_read(void* ctx, u64 at, size_t k, u8* p) {
    const RunOut& r = *(const RunOut*)ctx;
    return at + k <= Min(r.n, r.lim) && r.to->get(r.base + at, p, k) ? 0 : 1;
  }
};
