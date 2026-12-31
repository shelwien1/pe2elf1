// The byte streams a compression or a decompression runs between: those of
// the coroutine the codec is (the origin codec's rcio.inc, without its
// video). The model derives from the range coder (with its statistics,
// fam.inc's tc_rc), the coder from RcIo here (RC_IO_BASE of rc.inc), and RcIo
// from CoroIo and that from Lib3's Coroutine, whose buffer protocol they
// follow: the input comes in the buffers addinp() gives, a 0-length one with
// f_quit set at its end, and yield 1 asks for the next; the output goes into
// the buffer addout() gave, yield 2 handing it over full. The coder's bytes
// go the same way: coding, into the output buffer; decoding, from the input
// buffer -- and past its end the decoder gets 0xFF, which is what the coder's
// flush leaves off; a few of those end every stream, many more mean the
// stream was cut short.

namespace pjpg_fw {

// Where bytes come from: a coroutine's input (CoroIo), or a file. read()
// gives up to n bytes, fewer only at the end of the input (0 there).
// (Plain function pointers: a coroutine is plain data.)
struct ByteSource {
  size_t (*fn)(void* ctx, uint8_t* p, size_t n);  // (none: no bytes)
  void* ctx;
  size_t read(uint8_t* p, size_t n) const { return fn ? fn(ctx, p, n) : 0; }
};

// What a codec's coroutine yields with: the buffer protocol's kYieldIn (it
// needs its next input), kYieldOut (its output buffer is full), kYieldEnd
// (the end) and kYieldFail (an error, said in its note); and what it tells
// its driver, which shows what it will of it (a codec says nothing on its
// own): kYieldNote, a message (its note), kYieldStats, its statistics are
// ready to be read (at the end), and kYieldTick, a point at which the
// driver may show the progress (each file). (the origin codec's numbers: 4 is
// MTwrap's, 5 its video.)
enum : uint { kYieldEnd = 0, kYieldIn = 1, kYieldOut = 2, kYieldFail = 3, kYieldNote = 6, kYieldStats = 7, kYieldTick = 8 };

// A coroutine's input and output as runs of bytes. Plain data, which
// io_init() sets up as do_process() starts: MTwrap's workers (mt.inc) are
// never constructed. A yield copies the coroutine's stack out into
// Coroutine::stk (STKPAD bytes), so one that would need more fails the run
// instead (before_yield()).
struct CoroIo : Coroutine {
  bool eof;              // the input has ended
  uint64_t n_in, n_out;  // the bytes read and written
  size_t n_put;  // put()'s, read by another thread for the progress line (JModel::pg_row(); it may wrap)
  size_t depth;          // the stack a yield copied out, at most
  // what it tells its driver (above): the files so far (each kYieldTick),
  // a message (kYieldNote, kYieldFail: a line of text, with its '\n')
  uint64_t files;
  char note[512];
  uint past;  // the bytes read past the end (RcIo::get())
  // (version 77) a stream in memory, not the coroutine's (JModel's luma and
  // chroma streams): coding, into mem_b, which grows as it fills; decoding,
  // from the bytes given (inpptr to inpend), their end the input's
  bool memio;
  uint8_t* mem_b;
  size_t mem_n;  // (mem_b's room)
  // (compressing) the bytes a plane's coding thread writes past the
  // coroutine's output buffer, which it cannot yield to have written
  // (spill_on(): JModel::pp_start()): into a buffer in memory (sp_b, of
  // room sp_n), which grows as it fills, the full buffer's place kept
  // (sp_beg, sp_end), until spill_off() writes them out
  bool spill;
  uint8_t* sp_b;
  size_t sp_n;
  byte *sp_beg, *sp_end;

  void io_init() {
    eof = false;
    n_in = n_out = 0, n_put = 0;
    depth = 0;
    files = 0;
    note[0] = 0;
    past = 0;
    memio = false, mem_b = nullptr, mem_n = 0;
    spill = false, sp_b = nullptr, sp_n = 0, sp_beg = sp_end = nullptr;
  }
  // in memory: coding, into a buffer of its own; decoding, from the n bytes
  // at p (which stay the caller's)
  void mem_open(const uint8_t* p, size_t n) {
    if (memio && mem_b) mem_free(mem_b);
    io_init();
    memio = true;
    inpptr = inpbeg = inpend = nullptr, outptr = outbeg = outend = nullptr;
    if (p) inpptr = inpbeg = (byte*)p, inpend = (byte*)p + n;
  }
  // coding in memory: the bytes written, and the buffer given up (the
  // caller's to mem_free())
  size_t mem_len() const { return mem_b ? (size_t)(outptr - mem_b) : 0; }
  uint8_t* mem_take() {
    uint8_t* b = mem_b;
    mem_b = nullptr, mem_n = 0, outptr = outbeg = outend = nullptr;
    return b;
  }
  void spill_on() { spill = true, sp_b = nullptr, sp_n = 0; }
  NOINLINE void spill_grow() {
    if (!sp_b) sp_beg = outbeg, sp_end = outend;
    const size_t k = sp_b ? (size_t)(outptr - sp_b) : 0, n = sp_n ? 2 * sp_n : (size_t)1 << 16;
    sp_b = (uint8_t*)mem_realloc(sp_b, n);
    sp_n = n;
    outbeg = sp_b, outptr = sp_b + k, outend = sp_b + n;
  }
  // (the coroutine's again) the bytes spilt written out; drop: dropped
  // (after an error: the output is not to be used)
  void spill_off(bool drop) {
    spill = false;
    uint8_t* b = sp_b;
    if (!b) return;
    const size_t k = (size_t)(outptr - b);
    sp_b = nullptr;
    outbeg = sp_beg, outptr = outend = sp_end;
    n_out -= k;
    if (!drop) write(b, k);
    mem_free(b);
  }
  NOINLINE void mem_grow() {
    const size_t k = mem_len(), n = mem_n ? 2 * mem_n : (size_t)1 << 16;
    mem_b = (uint8_t*)mem_realloc(mem_b, n);
    mem_n = n;
    outbeg = mem_b, outptr = mem_b + k, outend = mem_b + n;
  }

  // a yield of code to the driver, which tells it something (above): the
  // coroutine's traps put aside while it waits
  NOINLINE void tell(uint code) {
    before_yield();
    ErrTrap* t = err_hold();
    yield(static_cast<Coroutine*>(this), code);
    err_resume(t);
  }
  // the note, a line made of fmt (a '\n' after it): the error the run will
  // end with (kYieldFail), or (tell_note()) a message told now
  void vnote(const char* fmt, va_list ap) {
    vsnprintf(note, sizeof note - 1, fmt, ap);
    size_t n = strlen(note);
    if (!n || note[n - 1] != '\n') note[n] = '\n', note[n + 1] = 0;
  }
  void set_note(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vnote(fmt, ap);
    va_end(ap);
  }
  void tell_note(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vnote(fmt, ap);
    va_end(ap);
    tell(kYieldNote);
  }

  // up to n bytes of the input, fewer only at its end (yield 1 for more)
  size_t read(uint8_t* p, size_t n) {
    size_t k = 0;
    while (k < n) {
      if (inpptr >= inpend && !next_input()) break;
      size_t l = Min(n - k, (size_t)(inpend - inpptr));
      memcpy(p + k, inpptr, l);
      inpptr += l;
      k += l;
    }
    n_in += k;
    return k;
  }

  // all n bytes into the output (yield 2 with each full buffer)
  void write(const uint8_t* p, size_t n) {
    while (n) {
      if (outptr >= outend) next_output();
      size_t l = Min(n, (size_t)(outend - outptr));
      memcpy(outptr, p, l);
      outptr += l;
      p += l;
      n -= l;
      n_out += l;
    }
  }

  // the next input buffer (false: the input has ended), the next output
  // buffer: a yield for either (wait()), the coroutine's traps not jumped
  // to while it waits
  NOINLINE void wait(bool in) {
    before_yield();
    ErrTrap* t = err_hold();
    if (in)
      chkinp();
    else
      chkout();
    err_resume(t);
  }
  bool next_input() {
    if (eof) return false;
    if (memio) return !(eof = true);
    wait(true);
    if (inpptr >= inpend) eof = true;  // a 0-length input: the end
    return !eof;
  }
  void next_output() {
    if (memio)
      mem_grow();
    else if (spill)
      spill_grow();
    else
      wait(false);
  }

  // the stack a yield is about to copy out, against Coroutine::stk's room
  void before_yield() {
    char here;
    size_t d = (size_t)((const char*)stkptrH - &here);
    if (d > depth) depth = d;
    if (d + 4096 > (size_t)STKPAD) err_raise("internal: the coroutine's stack (%zu bytes) is too deep to yield", d);
  }

  static size_t read_cb(void* c, uint8_t* p, size_t n) { return ((CoroIo*)c)->read(p, n); }
  // the input as a ByteSource
  ByteSource source() {
    ByteSource s;
    s.fn = read_cb;
    s.ctx = this;
    return s;
  }
};

// and the range coder's bytes, one at a time (decoding, every byte the
// coder wrote and no more: rc.inc's flush)
template <class RC>
struct RcIo : CoroIo {
  INLINE void put(uint8_t c) {
    if (UNLIKELY(outptr >= outend)) next_output();
    *outptr++ = c;
    n_out++;
    __atomic_store_n(&n_put, n_put + 1, __ATOMIC_RELAXED);
  }
  INLINE uint8_t get() {
    if (UNLIKELY(inpptr >= inpend) && !next_input()) return past_end();
    n_in++;
    return *inpptr++;
  }
  // past the end: the 0xFF bytes the coder's flush left off (rc.inc), at
  // most 8 (LOWBYTES)
  NOINLINE uint8_t past_end() {
    if (++past > 8) err_raise("the compressed stream is cut short");
    return 0xFF;
  }
  // whether the input has ended (decoding, after the last value: nothing
  // may come after it)
  bool input_done() {
    while (inpptr >= inpend)
      if (!next_input()) return true;
    return false;
  }
};

}  // namespace pjpg_fw

#define RC_IO_BASE pjpg_fw::RcIo
