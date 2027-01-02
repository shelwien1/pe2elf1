// The output's file, written while the run goes (STREAMING.md): a file
// beside OUT with bytes put at any place by any thread, given OUT's name at
// the end (OutFile). Decompressing, each segment's output goes to its place
// there (OutPlace, RunOut) and what a later part needs of it is read back;
// compressing, a segment's archive waits in pieces (Spool) until those
// before it are written (OutArc, pjpg.cpp's Pool::flush()), in memory up to
// kHold bytes of them all, past that in a second file (Hold). To check an
// archive (-y, t), its output is compared with the input as it is made, an
// OutPlace's too.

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
// the CRC-32 of s's bytes, in threads (par_for(), thr.inc), kCrcLen of them
// at a time
const size_t kCrcLen = (size_t)4 << 20;
struct CrcSrc {
  const PjSrc* s;
  u32 v;
  CrcJoin j;
  static void part(void* a, size_t i) {
    CrcSrc& t = *(CrcSrc*)a;
    const u64 b = (u64)i * kCrcLen, l = Min(t.s->n - b, (u64)kCrcLen);
    u32 v = ~(u32)0;
    t.s->each(b, l, [&](const u8* p, size_t k) { v = t.j.c.upd(v, p, k); });
    __atomic_fetch_xor(&t.v, t.j.shift(~v, t.s->n - b - l), __ATOMIC_RELAXED);
  }
};
static u32 crc_par(const PjSrc& s) {
  CrcSrc t = {&s, 0, {}};
  t.j.Init();
  par_for((size_t)((s.n + kCrcLen - 1) / kCrcLen), CrcSrc::part, &t);
  return t.j.whole(t.v, s.n);
}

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
#ifndef _WIN32
// (a mapped input cut short by another program: its bytes past the new end
// are not to be had)
static void tmp_bus(int) {
  static const char m[] = "pjpg: the input was cut while it was read, or cannot be read\n";
  tmp_rm();
  if (write(2, m, sizeof m - 1) < 0) _exit(3);
  _exit(2);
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
  signal(SIGBUS, tmp_bus);
#endif
}

// a write that failed ends the run at once, whichever thread's it is (the
// first's): not at the end of all the work, whose output has no place; and a
// read of an input
[[noreturn]] static void io_die(const char* what, const char* fn) {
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
  say("pjpg: cannot %s %s (error %u)\n", what, fn, (unsigned)e);
#else
  say("pjpg: cannot %s %s: %s\n", what, fn, e ? strerror(e) : "it is shorter than it was");
#endif
  if (show_.on) show_.g.lock();  // (the progress line's thread writes no more)
  tmp_rm();
  _exit(2);
}

[[noreturn]] static void out_die(const char* fn) { io_die("write", fn); }
[[noreturn]] static void in_die(const char* fn) { io_die("read", fn); }

// A file of no name (gone as the run ends, whatever ends it): beside the
// file by, where one can be made there (null: not), else in the system's
// directory for such; false where in none
static bool tmp_make(IoFile& f, const char* by) {
  static u32 num;
  const unsigned k = __atomic_fetch_add(&num, 1u, __ATOMIC_RELAXED);
  char nm[4096 + 64];
#ifdef _WIN32
  const unsigned id = (unsigned)GetCurrentProcessId();
#else
  const unsigned id = (unsigned)getpid();
#endif
  if (by && (size_t)snprintf(nm, sizeof nm, "%s.pjpg-%u-%u", by, id, k) < sizeof nm && f.make(nm, true)) return true;
#ifdef _WIN32
  char d[MAX_PATH + 2];
  const DWORD n = GetTempPathA(sizeof d, d);
  return n && n < sizeof d && (size_t)snprintf(nm, sizeof nm, "%spjpg-%u-%u.tmp", d, id, k) < sizeof nm && f.make(nm, true);
#else
  // (/var/tmp before /tmp: that one in memory, on many systems)
  const char* const ds[] = {getenv("TMPDIR"), "/var/tmp", "/tmp", "/dev/shm"};
  for (const char* d : ds)
    if (d && *d && (size_t)snprintf(nm, sizeof nm, "%s/pjpg-%u-%u", d, id, k) < sizeof nm && f.make(nm, true)) return true;
#ifdef SYS_memfd_create
  if ((f.fd = (int)syscall(SYS_memfd_create, "pjpg", 0u)) >= 0) return true;
#endif
  return false;
#endif
}

// The file fn, written first under a name beside it (name_tmp()), where
// bytes are put at any place while the run goes, and then renamed fn, so
// that fn is either whole or as it was (a full disk, a run stopped). Where
// fn is not a plain file of one name (a device, a pipe, a symbolic link, a
// file of several names: none of them a rename should replace) or the name
// beside it cannot be made, first in a file of no name (tmp_make()), copied
// to fn at the end (on false)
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
  // whether files may be made beside name: not where it is a device, a
  // pipe or a directory
  static bool plain(const char* name) {
#ifdef _WIN32
    const DWORD a = GetFileAttributesA(name);
    if (a == INVALID_FILE_ATTRIBUTES) return true;
    if (a & FILE_ATTRIBUTE_DIRECTORY) return false;
    HANDLE h = CreateFileA(name, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return true;
    const bool ok = GetFileType(h) == FILE_TYPE_DISK;
    CloseHandle(h);
    return ok;
#else
    struct stat st;
    return stat(name, &st) || S_ISREG(st.st_mode);
#endif
  }
  // a file of no name alone, what for messages
  bool make_tmp(const char* what, const char* by) {
    Init(), fn = what;
    return tmp_make(f, by);
  }
  // the k-th name beside fn to be tried: fn.pjpg-PID, then fn.pjpg-PID-k (one
  // may be left of a run killed, or be another's); false: too long
  static constexpr int kTmpTry = 100;
  bool name_tmp(int k) {
#ifdef _WIN32
    const unsigned id = (unsigned)GetCurrentProcessId();
#else
    const unsigned id = (unsigned)getpid();
#endif
    const int n = k ? snprintf(tmp, sizeof tmp, "%s.pjpg-%u-%d", fn, id, k) : snprintf(tmp, sizeof tmp, "%s.pjpg-%u", fn, id);
    return (size_t)n < sizeof tmp;
  }
  // false where fn cannot be written (said by the caller), found out before
  // the run rather than after it
  bool make(const char* name) {
    fn = name;
#ifdef _WIN32
    bool direct = false, dir = false;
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
    if (dir || (there && direct && _access(fn, 2))) return false;
#else
    struct stat st;
    there = !lstat(fn, &st), mode = there ? st.st_mode & 07777 : 0;
    const bool direct = there ? !S_ISREG(st.st_mode) || st.st_nlink != 1 : errno != ENOENT;
    if (there && !stat(fn, &st) && (S_ISDIR(st.st_mode) || (direct && access(fn, W_OK)))) return false;
#endif
    tmp_guard();
    for (slot = 0; slot < 4 && tmp_name_[slot]; slot++) {}
    for (int k = 0; !direct && slot < 4 && k < kTmpTry && name_tmp(k); k++) {
#ifdef _WIN32
      on = f.make(tmp, false);
      const bool taken = !on && (GetLastError() == ERROR_FILE_EXISTS || GetLastError() == ERROR_ALREADY_EXISTS);
#else
      on = f.make(tmp, false, there ? 0600 : 0666);  // (fn's own mode at the end: finish())
      const bool taken = !on && errno == EEXIST;
#endif
      if (on) {
        tmp_name_[slot] = tmp;  // (only now: it is this run's)
        return true;
      }
      if (!taken) break;
    }
    if (!there) {  // (fn itself made, then, and let go again)
      if (!f.make(fn, false)) return false;
      f.shut(), remove(fn);
    }
    if (tmp_make(f, plain(fn) ? fn : nullptr)) return true;
    say("pjpg: no temporary file can be made for %s\n", fn);
    return false;
  }
  void put(u64 at, const u8* p, size_t n) {
    if (!f.write(at, p, n)) out_die(fn);
  }
  // it done, n bytes long; false where it could not be written
  bool finish(u64 n) {
    if (!on) {
      bool ok = true;
      FILE* o = fopen(fn, "wb");
      if (!o) ok = false;
      const size_t kLen = (size_t)1 << 20;
      u8* b = (u8*)mem_alloc(kLen);
      for (u64 at = 0; ok && at < n;) {
        const size_t k = (size_t)Min<u64>(n - at, kLen);
        ok = f.read(at, b, k) && fwrite(b, 1, k, o) == k, at += k;
      }
      mem_free(b), f.shut();
      return o && fclose(o) == 0 && ok;
    }
    bool ok = f.cut(n);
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

// Where an archive's output goes: decompressing, in the file f; to check
// one (f null), compared with cmp's bytes, bad set where one differs. With
// copies (kLevelDup) that of the archive inside their frame: in m pieces,
// the one from r[i] of its bytes on at o[i] of the whole, r[m] their length
// (bytes past it dropped: the caller finds them too many), and the CRC-32 of
// all of it taken in parts (cj; of want bytes, the shares so far v)
struct OutPlace {
  OutFile* f;
  const PjSrc* cmp;
  u32 bad;  // (__atomic)
  u64 n;    // the bytes given it, by the end
  const u64 *r, *o;
  size_t m;
  const CrcJoin* cj;
  u64 want;
  u32 v;
  void Init(OutFile* file, const PjSrc* s = nullptr) {
    f = file, cmp = s, bad = 0, n = 0, r = o = nullptr, m = 0, cj = nullptr, want = 0, v = 0;
  }
  bool ok() const { return !__atomic_load_n(&bad, __ATOMIC_RELAXED); }
  // (at places of the whole)
  void put_at(u64 at, const u8* p, size_t k) {
    if (f) {
      f->put(at, p, k);
      return;
    }
    bool same = at <= cmp->n && k <= cmp->n - at;
    if (same) cmp->each(at, k, [&](const u8* q, size_t l) { same = same && (q == p || !memcmp(q, p, l)), p += l; });
    if (!same) __atomic_store_n(&bad, 1u, __ATOMIC_RELAXED);
  }
  bool get_at(u64 at, u8* p, size_t k) const {
    if (f) return f->f.read(at, p, k);
    if (at > cmp->n || k > cmp->n - at) return false;
    cmp->each(at, k, [&](const u8* q, size_t l) { memcpy(p, q, l), p += l; });
    return true;
  }
  void sparse(bool x) {
    if (f) f->f.sparse(x);
  }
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
  void put(u64 at, const u8* p, size_t k, u32& x) {
    if (!r) {
      put_at(at, p, k);
      return;
    }
    if (at >= r[m]) return;
    for (size_t i = piece(at); k && i < m; i++) {
      const size_t l = (size_t)Min<u64>(k, r[i + 1] - at);
      if (!l) continue;
      const u64 a = o[i] + (at - r[i]);
      put_at(a, p, l), x ^= cj->part(p, l, want - a - l);
      at += l, p += l, k -= l;
    }
  }
  bool get(u64 at, u8* p, size_t k) const {
    if (!r) return get_at(at, p, k);
    if (at >= r[m]) return !k;
    for (size_t i = piece(at); k && i < m; i++) {
      const size_t l = (size_t)Min<u64>(k, r[i + 1] - at);
      if (l && !get_at(o[i] + (at - r[i]), p, l)) return false;
      at += l, p += l, k -= l;
    }
    return !k;
  }
};

// s's bytes put in t from its start on, in threads (par_for(), thr.inc):
// their CRC-32
struct PutPar {
  CrcSrc c;
  OutPlace* t;
  static void part(void* a, size_t i) {
    PutPar& t = *(PutPar*)a;
    const u64 b = (u64)i * kCrcLen, n = t.c.s->n;
    u64 at = b;
    u32 x = 0, v = ~(u32)0;
    t.c.s->each(b, Min(n - b, (u64)kCrcLen), [&](const u8* p, size_t k) { v = t.c.j.c.upd(v, p, k), t.t->put(at, p, k, x), at += k; });
    __atomic_fetch_xor(&t.c.v, t.c.j.shift(~v, n - at), __ATOMIC_RELAXED);
    __atomic_fetch_xor(&t.t->v, x, __ATOMIC_RELAXED);
  }
};
static u32 put_par(OutPlace& t, const PjSrc& s) {
  PutPar a = {{&s, 0, {}}, &t};
  a.c.j.Init();
  if (s.n > kCrcLen) t.sparse(true);
  par_for((size_t)((s.n + kCrcLen - 1) / kCrcLen), PutPar::part, &a);
  t.n += s.n;
  return a.c.j.whole(a.c.v, s.n);
}

// bytes put in an OutPlace one after another, from its start on, a megabyte
// at a time (pj_sql_back(), ogg_back()): their CRC-32
struct OutSeq {
  OutPlace* to;
  u64 at;  // (those before b's)
  Buf<u8> b;
  Crc32 c;
  u32 crc;
  static constexpr size_t kLen = (size_t)1 << 20;
  void Init(OutPlace& t) { to = &t, at = 0, b.Init(), b.reserve(kLen), c.Init(), crc = 0; }
  void Quit() { b.Quit(); }
  u64 size() const { return at + b.size(); }
  void flush() {
    u32 x = 0;
    if (b.size()) crc = c.upd(crc, b.p, b.size()), to->put(at, b.p, b.size(), x), at += b.size(), b.clear();
    to->n = at;
  }
  void put(const u8* p, size_t k) {
    while (k) {
      const size_t l = Min(k, kLen - b.size());
      b.append(p, l), p += l, k -= l;
      if (b.size() == kLen) flush();
    }
  }
  // (never written out while a piece of s is at hand: to compare it may read
  // the windows s's bytes are in)
  void put(const PjSrc& s, u64 a, u64 k) {
    while (k) {
      const size_t l = (size_t)Min<u64>(k, kLen - b.size());
      s.each(a, l, [&](const u8* p, size_t m) { b.append(p, m); });
      a += l, k -= l;
      if (b.size() == kLen) flush();
    }
  }
};

// Compressing: the archives that wait, all together: in memory while they
// take less than kHold bytes there, past that each piece of kPiece bytes as
// it is full in a second file beside the output's, the places there of
// those written to the output taken again. (No room for it there: the
// pieces stay in memory)
const size_t kHold = (size_t)256 << 20, kPiece = (size_t)1 << 20;
struct Hold {
  const char* by;  // (beside this file; null: in the system's directory)
  size_t held;  // (__atomic: the bytes in memory)
  Gate g;       // (under it:)
  int st;       // (the second file: 0 not made, 1 made, 2 full, -1 none to be had)
  IoFile f;
  u64 end;
  Buf<u64> idle;  // (places free again)
  void Init(const char* o) { by = o, held = 0, g.open(), st = 0, end = 0, idle.Init(); }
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
      st = tmp_make(f, by) ? 1 : -1;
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
// A run's archive (or its bytes of RAW), in pieces; once its turn has come to
// be written (turn(ta), asked as a piece is full, calls place()), the full
// ones at their places in the output's file
struct Spool {
  Hold* h;
  Buf<Piece> c;
  u64 n;         // (all of them)
  size_t first;  // (the first piece's room, where the whole will be short)
  void (*turn)(void* a);
  void* ta;
  OutFile* f;  // (null: not yet; from its byte at on:)
  u64 at;
  size_t np;  // (the first np pieces, nb bytes, are there)
  u64 nb;
  const Crc32* cr;  // (place()'s)
  u32 crc;          // (up to those pieces' end)
  void Init(Hold* hold, size_t room, void (*t)(void*) = nullptr, void* a = nullptr) {
    h = hold, c.Init(), n = 0, first = Max((size_t)4096, Min(room, kPiece));
    turn = t, ta = a, f = nullptr, np = 0, nb = 0;
  }
  void let_go(Piece& x) {
    if (x.p)
      mem_free(x.p), h->sub(x.cap), x.p = nullptr;
    else
      h->free_at(x.at);
  }
  // empty again
  void drop() {
    for (size_t i = np; i < c.size(); i++) let_go(c[i]);
    c.clear(), n = 0, f = nullptr, np = 0, nb = 0;
  }
  void Quit() { drop(), c.Quit(); }
  // its place in the file o, from a on (the CRC-32 v, where cr is given, of
  // the bytes before it)
  void place(OutFile* o, u64 a, const Crc32* c32, u32 v) {
    f = o, at = a, cr = c32, crc = v;
  }
  // the pieces there are to their places, and let go
  void settle() {
    u8* b = nullptr;
    for (; np < c.size(); np++) {
      Piece& x = c[np];
      if (!x.p) {
        if (!b) b = (u8*)mem_alloc(kPiece);
        if (!h->f.read(x.at, b, x.n)) in_die("a temporary file");
      }
      const u8* const p = x.p ? x.p : b;
      f->put(at + nb, p, x.n), nb += x.n;
      if (cr) crc = cr->upd(crc, p, x.n);
      let_go(x);
    }
    mem_free(b);
  }
  // piece x to the second file (or not)
  void out(Piece& x) {
    if (x.p && h->out(x.p, x.n, x.at)) mem_free(x.p), h->sub(x.cap), x.p = nullptr;
  }
  // k bytes more; false where there is no memory for them
  bool put(const u8* p, size_t k) {
    n += k;
    while (k) {
      if (c.empty() || c.back().n == c.back().cap) {
        if (c.size()) {
          if (!f && turn) turn(ta);
          if (f) settle();
          else if (h->over()) out(c.back());
        }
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
    if (c.size() > np && c.back().p) {
      Piece& x = c.back();
      if (u8* q = (u8*)realloc(x.p, x.n)) x.p = q, h->sub(x.cap - x.n), x.cap = x.n;
    }
    for (size_t i = c.size(); wait && i-- > np && h->over();) out(c[i]);
  }
  // its bytes in o from a on (the CRC-32 v, where c32 is given, of them after
  // those before it), and let go
  void write(OutFile& o, u64 a, const Crc32* c32, u32* v) {
    if (!f) place(&o, a, c32, c32 ? *v : 0);
    settle();
    if (c32) *v = crc;
    drop();
  }
  // (to check it) the k bytes at a of them into to
  bool get(u64 a, size_t k, u8* to) const {
    if (a < nb && k) {  // (those at their places)
      const size_t m = (size_t)Min<u64>(k, nb - a);
      if (!f->f.read(at + a, to, m)) return false;
      to += m, k -= m, a += m;
    }
    // (all pieces but the first and the last kPiece long)
    size_t i = 0;
    if (c.size() && k && a >= c[0].n) a -= c[0].n, i = 1 + (size_t)(a / kPiece), a %= kPiece;
    for (; k && i < c.size(); i++) {
      const Piece& x = c[i];
      const size_t m = a < x.n ? Min(k, x.n - (size_t)a) : 0;
      if (x.p) memcpy(to, x.p + a, m);
      else if (m && !h->f.read(x.at + a, to, m)) return false;
      to += m, k -= m, a = 0;
    }
    return !k;
  }
};

// Compressing: the output's file, written from its start on, at its end so
// far (null: t's, its length alone counted); and RAW's (rf, -r), written the
// same way, its CRC-32 so far
struct OutArc {
  OutFile *f, *rf;
  u64 at, rat;
  u32 rcrc;
  Crc32 cr;
  Hold h;
  void Init(OutFile* file, OutFile* rfile, const char* by) { f = file, rf = rfile, at = rat = 0, rcrc = 0, cr.Init(), h.Init(by); }
  void put(const u8* p, size_t n) {
    if (n && f) f->put(at, p, n);
    at += n;
  }
  // the n bytes of s from a on (short pieces, a database's pages, gathered)
  void put(const PjSrc& s, u64 a, u64 n) {
    if (!f) {
      at += n;
      return;
    }
    Buf<u8> t;
    t.Init();
    for (u64 k; n; a += k, n -= k) {
      const u8* q = s.run(a, k = n);
      if (k < n && k < ((u64)1 << 16)) q = s.view(a, (size_t)(k = Min(n, (u64)1 << 16)), t);
      put(q, (size_t)k);
    }
    t.Quit();
  }
  // s stored (kStoredExtra, coro.inc) from a on, in place of all from there
  // on
  void store(const PjSrc& s, u64 a) {
    const u32 v = f ? crc_par(s) : 0;
    const u8 b[10] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelStored, (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24)};
    at = a, put(b, 6), put(s, 0, s.n), put(b + 6, 4);
  }
};

// where a run's output goes: decompressing, its place in the whole output,
// from base on, lim bytes at most (what is past them counted alone);
// compressing, pieces that wait (sp)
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
