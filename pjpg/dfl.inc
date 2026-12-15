// dfl.inc -- deflate streams (RFC 1951; archive version 60): inflate, and
// deflate as zlib 1.3's deflate() writes a raw stream (windowBits 15, the
// default strategy, the input given whole and finished, Z_FINISH) at level
// 1 to 9 and memory level 1 to 9, byte for byte. A stream that zlib wrote
// (Python's, Java's, .NET's zip files; of photographs, Info-ZIP's zip and
// GNU gzip at -6 and -9 often too, whose deflate is the older one zlib's grew
// from) is its bytes and those two numbers. (Included by pjpg.inc, inside
// namespace pj, before coro.inc.)

// ---- inflate

// a canonical Huffman code of up to 288 symbols: the counts of each length,
// the symbols by length, and the next 10 bits' symbol << 4 | length (0 for a
// longer code)
struct InfCode {
  u16 cnt[16], sym[288], fast[1 << 10];
};

// the code of lengths len[0, n): whether it is complete (as zlib writes its
// codes: two symbols at least, every code used)
static bool inf_build(InfCode& h, const u8* len, int n) {
  memset(h.cnt, 0, sizeof h.cnt);
  for (int s = 0; s < n; s++) h.cnt[len[s]]++;
  int left = 1;
  for (int l = 1; l < 16; l++) {
    left = 2 * left - h.cnt[l];
    if (left < 0) return false;
  }
  if (left) return false;
  u16 offs[16], next[16];
  offs[1] = 0;
  for (int l = 1; l < 15; l++) offs[l + 1] = (u16)(offs[l] + h.cnt[l]);
  for (int s = 0; s < n; s++)
    if (len[s]) h.sym[offs[len[s]]++] = (u16)s;
  u32 code = 0;
  next[0] = 0;
  for (int l = 1; l < 16; l++) code = (code + (l > 1 ? h.cnt[l - 1] : 0)) << 1, next[l] = (u16)code;
  memset(h.fast, 0, sizeof h.fast);
  for (int s = 0; s < n; s++) {
    const int l = len[s];
    if (!l || l > 10) continue;
    u32 c = next[l]++, r = 0;
    for (int k = 0; k < l; k++) r = r << 1 | (c >> k & 1);
    for (u32 j = r; j < (1u << 10); j += 1u << l) h.fast[j] = (u16)(s << 4 | l);
  }
  return true;
}

// the input's bits, least significant first
struct InfBits {
  const u8* p;
  sz n, i;  // the bytes, their number, the next one taken (past n: zero)
  u64 b;
  int k;  // the bits taken and not used, their number
  void need(int m) {
    while (k < m) b |= (u64)(i < n ? p[i] : 0) << k, i++, k += 8;
  }
  u32 bits(int m) {
    need(m);
    const u32 v = (u32)(b & (((u64)1 << m) - 1));
    b >>= m, k -= m;
    return v;
  }
  bool past() const { return 8 * (u64)i - (u64)k > 8 * (u64)n; }  // (bits used past the input's end)
  int decode(const InfCode& h) {
    need(15);
    const u32 v = (u32)(b & 0x7FFF);
    const u16 f = h.fast[v & 1023];
    if (f) {
      b >>= f & 15, k -= f & 15;
      return f >> 4;
    }
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
      code |= (int)(v >> (l - 1) & 1);
      const int c = h.cnt[l];
      if (code - c < first) {
        b >>= l, k -= l;
        return h.sym[index + (code - first)];
      }
      index += c, first = (first + c) << 1, code <<= 1;
    }
    return -1;
  }
};

constexpr u16 kInfLBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr u8 kInfLExt[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr u16 kInfDBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr u8 kInfDExt[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr u8 kDflOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

// the raw deflate stream at p (of n bytes there), its bytes appended to out
// (lim of them at most): its length in bytes; 0 if it is none (or more than
// lim bytes, or codes that zlib does not write: incomplete ones), with more
// set if it runs past p[n) (more of the input may make it one). fb: the
// symbols (literals and matches) of its first block that is neither stored
// nor its last, 0 if none (zlib ends a block but the last when it has
// 2^(memory level + 6) - 1 symbols). keep: the bytes made kept in out where
// it fails (the compressor's look for the next image, at its first MB)
static sz pj_inflate(const u8* p, sz n, Buf<u8>& out, sz lim, bool& more, u32* fb = nullptr, bool keep = false) {
  more = false;
  if (fb) *fb = 0;
  const sz o0 = out.size();
  InfBits r = {p, n, 0, 0, 0};
  InfCode lc, dc;
  u8 len[320];
  // (a failure past the input's end is for want of input)
#define INF_FAIL()            \
  do {                        \
    more = r.past();          \
    if (!keep) out.resize(o0); \
    return 0;                 \
  } while (0)
  for (;;) {
    const u32 last = r.bits(1), type = r.bits(2);
    if (r.past()) INF_FAIL();
    if (type == 0) {
      r.bits(r.k & 7);
      const u32 l = r.bits(16), nl = r.bits(16);
      if (r.past() || l != (~nl & 0xFFFF)) INF_FAIL();
      if (out.size() - o0 + l > lim) INF_FAIL();
      u32 m = l;
      for (; m && r.k; m--) out.push_back((u8)r.bits(8));
      if (r.i + m > n) {
        more = true;
        if (!keep) out.resize(o0);
        return 0;
      }
      const sz o = out.size();
      out.resize(o + m);
      memcpy(out.data() + o, p + r.i, m);
      r.i += m;
    } else if (type == 1 || type == 2) {
      if (type == 1) {
        for (int s = 0; s < 288; s++) len[s] = s < 144 ? 8 : s < 256 ? 9 : s < 280 ? 7 : 8;
        inf_build(lc, len, 288);
        for (int s = 0; s < 32; s++) len[s] = 5;
        inf_build(dc, len, 32);
      } else {
        const int nlen = (int)r.bits(5) + 257, ndist = (int)r.bits(5) + 1, ncode = (int)r.bits(4) + 4;
        if (nlen > 286 || ndist > 30) INF_FAIL();
        u8 cl[19] = {};
        for (int j = 0; j < ncode; j++) cl[kDflOrder[j]] = (u8)r.bits(3);
        if (r.past() || !inf_build(lc, cl, 19)) INF_FAIL();
        for (int j = 0; j < nlen + ndist;) {
          const int s = r.decode(lc);
          if (s < 0 || r.past()) INF_FAIL();
          if (s < 16) {
            len[j++] = (u8)s;
            continue;
          }
          int v = 0, c;
          if (s == 16) {
            if (!j) INF_FAIL();
            v = len[j - 1], c = 3 + (int)r.bits(2);
          } else if (s == 17)
            c = 3 + (int)r.bits(3);
          else
            c = 11 + (int)r.bits(7);
          if (j + c > nlen + ndist) INF_FAIL();
          while (c--) len[j++] = (u8)v;
        }
        if (!len[256] || !inf_build(lc, len, nlen) || !inf_build(dc, len + nlen, ndist)) INF_FAIL();
      }
      u32 ns = 0;
      for (;; ns++) {
        int s = r.decode(lc);
        if (s < 0 || r.past()) INF_FAIL();
        if (s < 256) {
          if (out.size() - o0 >= lim) INF_FAIL();
          out.push_back((u8)s);
          continue;
        }
        if (s == 256) break;
        s -= 257;
        if (s >= 29) INF_FAIL();
        const u32 l = kInfLBase[s] + r.bits(kInfLExt[s]);
        const int d = r.decode(dc);
        if (d < 0 || d >= 30) INF_FAIL();
        const u32 dist = kInfDBase[d] + r.bits(kInfDExt[d]);
        if (r.past() || dist > out.size() - o0 || out.size() - o0 + l > lim) INF_FAIL();
        const sz o = out.size();
        out.resize(o + l);
        u8* q = out.data() + o;
        for (u32 j = 0; j < l; j++) q[j] = q[(sz)j - dist];
      }
      if (fb && !*fb && !last) *fb = ns;
    } else
      INF_FAIL();
    if (last) break;
  }
#undef INF_FAIL
  const sz used = (sz)((8 * (u64)r.i - (u64)r.k + 7) / 8);
  if (used > n) {
    more = true;
    out.resize(o0);
    return 0;
  }
  return used;
}

// ---- deflate, as zlib 1.3's deflate.c and trees.c

constexpr int kDflLCodes = 286, kDflDCodes = 30, kDflBlCodes = 19, kDflHeap = 2 * kDflLCodes + 1;
constexpr int kDflMinMatch = 3, kDflMaxMatch = 258, kDflMinLook = kDflMaxMatch + kDflMinMatch + 1, kDflTooFar = 4096;
constexpr u8 kDflXL[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr u8 kDflXD[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr u8 kDflXB[19] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 3, 7};
// zlib's configuration_table: good, lazy (levels 1 to 3: the longest match
// whose strings are inserted), nice, chain
constexpr u16 kDflCfg[10][4] = {{0, 0, 0, 0}, {4, 4, 8, 4}, {4, 5, 16, 8}, {4, 6, 32, 32}, {4, 4, 16, 16}, {8, 16, 32, 32}, {8, 16, 128, 128}, {8, 32, 128, 256}, {32, 128, 258, 1024}, {32, 258, 258, 4096}};

struct DflNode {
  u16 fc, dl;  // zlib's ct_data: the frequency, then the code; the father, then the length
};

// trees.c's static tables (tr_static_init())
struct DflTab {
  u8 lcode[256], dcode[512];
  u16 lbase[29], dbase[30];
  u16 sll[288], sdl[30];  // the static trees' lengths
  DflNode sl[288], sd[30];  // the static trees: codes and lengths
  static constexpr u32 rev(u32 c, int l) {
    u32 r = 0;
    for (int k = 0; k < l; k++) r = r << 1 | (c >> k & 1);
    return r;
  }
  constexpr DflTab() : lcode(), dcode(), lbase(), dbase(), sll(), sdl(), sl(), sd() {
    int length = 0, code = 0;
    for (code = 0; code < 28; code++) {
      lbase[code] = (u16)length;
      for (int n = 0; n < (1 << kDflXL[code]); n++) lcode[length++] = (u8)code;
    }
    lcode[length - 1] = (u8)code;
    int dist = 0;
    for (code = 0; code < 16; code++) {
      dbase[code] = (u16)dist;
      for (int n = 0; n < (1 << kDflXD[code]); n++) dcode[dist++] = (u8)code;
    }
    dist >>= 7;
    for (; code < kDflDCodes; code++) {
      dbase[code] = (u16)(dist << 7);
      for (int n = 0; n < (1 << (kDflXD[code] - 7)); n++) dcode[256 + dist++] = (u8)code;
    }
    u16 cnt[16] = {}, next[16] = {};
    for (int n = 0; n < 288; n++) sll[n] = n < 144 ? 8 : n < 256 ? 9 : n < 280 ? 7 : 8, cnt[sll[n]]++;
    u32 c = 0;
    for (int b = 1; b < 16; b++) c = (c + cnt[b - 1]) << 1, next[b] = (u16)c;
    for (int n = 0; n < 288; n++) sl[n].fc = (u16)rev(next[sll[n]]++, sll[n]), sl[n].dl = sll[n];
    for (int n = 0; n < kDflDCodes; n++) sdl[n] = 5, sd[n].fc = (u16)rev((u32)n, 5), sd[n].dl = 5;
  }
};
inline constexpr DflTab kDflTab{};

// zlib's deflate_state, for one run (dfl_run())
struct Dfl {
  int level;
  u32 w_size, w_mask, window_size, hash_size, hash_mask, hash_shift;
  u32 good, lazy, nice, chain;
  u8* window;
  u16 *prev, *head;
  u32 ins_h, strstart, match_start, lookahead, prev_length, match_length, prev_match, insert;
  int match_available;
  i64 block_start;
  const u8* in;
  sz in_n, in_i;
  DflNode ltree[kDflHeap], dtree[2 * kDflDCodes + 1], btree[2 * kDflBlCodes + 1];
  int lmax, dmax, bmax;
  u16 bl_count[16];
  int heap[kDflHeap], heap_len, heap_max;
  u8 depth[kDflHeap];
  u8* sym;
  u32 sym_next, sym_end;
  u64 opt_len, static_len;
  u64 bi_buf;
  int bi_valid;
  Buf<u8>* out;   // the bytes, if not null
  const u8* exp;  // compared with exp[0, exp_n) as they are written, if not null
  sz exp_n, o_n;
  bool bad;  // (one differs)

  void put_byte(u32 c) {
    if (out) out->push_back((u8)c);
    if (exp && (o_n >= exp_n || exp[o_n] != (u8)c)) bad = true;
    o_n++;
  }
  void send_bits(u32 v, int l) {
    bi_buf |= (u64)v << bi_valid, bi_valid += l;
    while (bi_valid >= 8) put_byte((u32)(bi_buf & 255)), bi_buf >>= 8, bi_valid -= 8;
  }
  void windup() {
    if (bi_valid > 0) put_byte((u32)(bi_buf & 255));
    bi_buf = 0, bi_valid = 0;
  }
  static u32 d_code(u32 d) { return d < 256 ? kDflTab.dcode[d] : kDflTab.dcode[256 + (d >> 7)]; }

  void init_block() {
    for (int n = 0; n < kDflLCodes; n++) ltree[n].fc = 0;
    for (int n = 0; n < kDflDCodes; n++) dtree[n].fc = 0;
    for (int n = 0; n < kDflBlCodes; n++) btree[n].fc = 0;
    ltree[256].fc = 1;
    opt_len = static_len = 0;
    sym_next = 0;
  }
  bool tally_lit(u32 c) {
    sym[sym_next++] = 0, sym[sym_next++] = 0, sym[sym_next++] = (u8)c;
    ltree[c].fc++;
    return sym_next == sym_end;
  }
  bool tally_dist(u32 dist, u32 len) {
    sym[sym_next++] = (u8)dist, sym[sym_next++] = (u8)(dist >> 8), sym[sym_next++] = (u8)len;
    dist--;
    ltree[kDflTab.lcode[len] + 257].fc++;
    dtree[d_code(dist)].fc++;
    return sym_next == sym_end;
  }

  static bool smaller(const DflNode* t, int n, int m, const u8* depth) { return t[n].fc < t[m].fc || (t[n].fc == t[m].fc && depth[n] <= depth[m]); }
  void pqdownheap(const DflNode* t, int k) {
    const int v = heap[k];
    int j = k << 1;
    while (j <= heap_len) {
      if (j < heap_len && smaller(t, heap[j + 1], heap[j], depth)) j++;
      if (smaller(t, v, heap[j], depth)) break;
      heap[k] = heap[j], k = j;
      j <<= 1;
    }
    heap[k] = v;
  }
  // tree's lengths (gen_bitlen()): stl the static tree's lengths (null for
  // the bit lengths' tree), xb its extra bits from base on
  void gen_bitlen(DflNode* t, int max_code, const u16* stl, const u8* xb, int base, int max_length) {
    int overflow = 0, h;
    for (int b = 0; b <= 15; b++) bl_count[b] = 0;
    t[heap[heap_max]].dl = 0;
    for (h = heap_max + 1; h < kDflHeap; h++) {
      const int n = heap[h];
      int bits = t[t[n].dl].dl + 1;
      if (bits > max_length) bits = max_length, overflow++;
      t[n].dl = (u16)bits;
      if (n > max_code) continue;
      bl_count[bits]++;
      int xbits = 0;
      if (n >= base) xbits = xb[n - base];
      const u32 f = t[n].fc;
      opt_len += (u64)f * (u32)(bits + xbits);
      if (stl) static_len += (u64)f * (u32)(stl[n] + xbits);
    }
    if (!overflow) return;
    do {
      int bits = max_length - 1;
      while (!bl_count[bits]) bits--;
      bl_count[bits]--;
      bl_count[bits + 1] += 2;
      bl_count[max_length]--;
      overflow -= 2;
    } while (overflow > 0);
    for (int bits = max_length; bits; bits--) {
      int n = bl_count[bits];
      while (n) {
        const int m = heap[--h];
        if (m > max_code) continue;
        if ((u32)t[m].dl != (u32)bits) {
          opt_len += ((u64)bits - t[m].dl) * t[m].fc;
          t[m].dl = (u16)bits;
        }
        n--;
      }
    }
  }
  void gen_codes(DflNode* t, int max_code) {
    u16 next[16];
    u32 code = 0;
    for (int b = 1; b <= 15; b++) code = (code + bl_count[b - 1]) << 1, next[b] = (u16)code;
    for (int n = 0; n <= max_code; n++) {
      const int l = t[n].dl;
      if (l) t[n].fc = (u16)DflTab::rev(next[l]++, l);
    }
  }
  void build_tree(DflNode* t, int elems, const u16* stl, const u8* xb, int base, int max_length, int& max_out) {
    int max_code = -1, node;
    heap_len = 0, heap_max = kDflHeap;
    for (int n = 0; n < elems; n++) {
      if (t[n].fc)
        heap[++heap_len] = max_code = n, depth[n] = 0;
      else
        t[n].dl = 0;
    }
    while (heap_len < 2) {
      node = heap[++heap_len] = max_code < 2 ? ++max_code : 0;
      t[node].fc = 1;
      depth[node] = 0;
      opt_len--;
      if (stl) static_len -= stl[node];
    }
    max_out = max_code;
    for (int n = heap_len / 2; n >= 1; n--) pqdownheap(t, n);
    node = elems;
    do {
      const int n = heap[1];
      heap[1] = heap[heap_len--];
      pqdownheap(t, 1);
      const int m = heap[1];
      heap[--heap_max] = n;
      heap[--heap_max] = m;
      t[node].fc = (u16)(t[n].fc + t[m].fc);
      depth[node] = (u8)((depth[n] >= depth[m] ? depth[n] : depth[m]) + 1);
      t[n].dl = t[m].dl = (u16)node;
      heap[1] = node++;
      pqdownheap(t, 1);
    } while (heap_len >= 2);
    heap[--heap_max] = heap[1];
    gen_bitlen(t, max_code, stl, xb, base, max_length);
    gen_codes(t, max_code);
  }
  void scan_tree(DflNode* t, int max_code) {
    int prevlen = -1, nextlen = t[0].dl, count = 0, max_count = 7, min_count = 4;
    if (!nextlen) max_count = 138, min_count = 3;
    t[max_code + 1].dl = 0xFFFF;
    for (int n = 0; n <= max_code; n++) {
      const int curlen = nextlen;
      nextlen = t[n + 1].dl;
      if (++count < max_count && curlen == nextlen) continue;
      if (count < min_count)
        btree[curlen].fc = (u16)(btree[curlen].fc + count);
      else if (curlen) {
        if (curlen != prevlen) btree[curlen].fc++;
        btree[16].fc++;
      } else if (count <= 10)
        btree[17].fc++;
      else
        btree[18].fc++;
      count = 0, prevlen = curlen;
      if (!nextlen)
        max_count = 138, min_count = 3;
      else if (curlen == nextlen)
        max_count = 6, min_count = 3;
      else
        max_count = 7, min_count = 4;
    }
  }
  void send_code(int c, const DflNode* t) { send_bits(t[c].fc, t[c].dl); }
  void send_tree(const DflNode* t, int max_code) {
    int prevlen = -1, nextlen = t[0].dl, count = 0, max_count = 7, min_count = 4;
    if (!nextlen) max_count = 138, min_count = 3;
    for (int n = 0; n <= max_code; n++) {
      const int curlen = nextlen;
      nextlen = t[n + 1].dl;
      if (++count < max_count && curlen == nextlen) continue;
      if (count < min_count) {
        do send_code(curlen, btree);
        while (--count);
      } else if (curlen) {
        if (curlen != prevlen) send_code(curlen, btree), count--;
        send_code(16, btree), send_bits((u32)(count - 3), 2);
      } else if (count <= 10)
        send_code(17, btree), send_bits((u32)(count - 3), 3);
      else
        send_code(18, btree), send_bits((u32)(count - 11), 7);
      count = 0, prevlen = curlen;
      if (!nextlen)
        max_count = 138, min_count = 3;
      else if (curlen == nextlen)
        max_count = 6, min_count = 3;
      else
        max_count = 7, min_count = 4;
    }
  }
  int build_bl_tree() {
    scan_tree(ltree, lmax);
    scan_tree(dtree, dmax);
    build_tree(btree, kDflBlCodes, nullptr, kDflXB, 0, 7, bmax);
    int mb;
    for (mb = kDflBlCodes - 1; mb >= 3; mb--)
      if (btree[kDflOrder[mb]].dl) break;
    opt_len += 3 * ((u64)mb + 1) + 5 + 5 + 4;
    return mb;
  }
  void compress_block(const DflNode* lt, const DflNode* dt) {
    for (u32 sx = 0; sx < sym_next;) {
      u32 dist = sym[sx++];
      dist += (u32)sym[sx++] << 8;
      int lc = sym[sx++];
      if (!dist)
        send_code(lc, lt);
      else {
        u32 c = kDflTab.lcode[lc];
        send_code((int)c + 257, lt);
        int extra = kDflXL[c];
        if (extra) lc -= kDflTab.lbase[c], send_bits((u32)lc, extra);
        dist--;
        c = d_code(dist);
        send_code((int)c, dt);
        extra = kDflXD[c];
        if (extra) dist -= kDflTab.dbase[c], send_bits(dist, extra);
      }
    }
    send_code(256, lt);
  }
  void stored_block(const u8* buf, u64 n, bool last) {
    send_bits(last ? 1 : 0, 3);
    windup();
    put_byte((u32)(n & 255)), put_byte((u32)(n >> 8 & 255));
    put_byte((u32)(~n & 255)), put_byte((u32)(~n >> 8 & 255));
    for (u64 j = 0; j < n; j++) put_byte(buf[j]);
  }
  void tr_flush_block(const u8* buf, u64 stored_len, bool last) {
    build_tree(ltree, kDflLCodes, kDflTab.sll, kDflXL, 257, 15, lmax);
    build_tree(dtree, kDflDCodes, kDflTab.sdl, kDflXD, 0, 15, dmax);
    const int mb = build_bl_tree();
    u64 opt_lenb = (opt_len + 3 + 7) >> 3, static_lenb = (static_len + 3 + 7) >> 3;
    if (static_lenb <= opt_lenb) opt_lenb = static_lenb;
    if (stored_len + 4 <= opt_lenb && buf)
      stored_block(buf, stored_len, last);
    else if (static_lenb == opt_lenb) {
      send_bits(2 + (last ? 1 : 0), 3);
      compress_block(kDflTab.sl, kDflTab.sd);
    } else {
      send_bits(4 + (last ? 1 : 0), 3);
      send_bits((u32)(lmax + 1 - 257), 5);
      send_bits((u32)dmax, 5);
      send_bits((u32)(mb + 1 - 4), 4);
      for (int rank = 0; rank <= mb; rank++) send_bits(btree[kDflOrder[rank]].dl, 3);
      send_tree(ltree, lmax);
      send_tree(dtree, dmax);
      compress_block(ltree, dtree);
    }
    init_block();
    if (last) windup();
  }
  void flush_block(bool last) {
    tr_flush_block(block_start >= 0 ? window + block_start : nullptr, (u64)((i64)strstart - block_start), last);
    block_start = strstart;
  }

  void update_hash(u32& h, u32 c) const { h = ((h << hash_shift) ^ c) & hash_mask; }
  u32 insert_string(u32 str) {
    update_hash(ins_h, window[str + kDflMinMatch - 1]);
    const u32 m = prev[str & w_mask] = head[ins_h];
    head[ins_h] = (u16)str;
    return m;
  }
  u32 max_dist() const { return w_size - kDflMinLook; }
  void slide_hash() {
    for (u32 n = 0; n < hash_size; n++) head[n] = (u16)(head[n] >= w_size ? head[n] - w_size : 0);
    for (u32 n = 0; n < w_size; n++) prev[n] = (u16)(prev[n] >= w_size ? prev[n] - w_size : 0);
  }
  void fill_window() {
    do {
      u32 more = window_size - lookahead - strstart;
      if (strstart >= w_size + max_dist()) {
        memcpy(window, window + w_size, w_size - more);
        match_start -= w_size;
        strstart -= w_size;
        block_start -= (i64)w_size;
        if (insert > strstart) insert = strstart;
        slide_hash();
        more += w_size;
      }
      if (in_i == in_n) break;
      const u32 n = (u32)Min((sz)more, in_n - in_i);
      memcpy(window + strstart + lookahead, in + in_i, n);
      in_i += n;
      lookahead += n;
      if (lookahead + insert >= (u32)kDflMinMatch) {
        u32 str = strstart - insert;
        ins_h = window[str];
        update_hash(ins_h, window[str + 1]);
        while (insert) {
          update_hash(ins_h, window[str + kDflMinMatch - 1]);
          prev[str & w_mask] = head[ins_h];
          head[ins_h] = (u16)str;
          str++, insert--;
          if (lookahead + insert < (u32)kDflMinMatch) break;
        }
      }
    } while (lookahead < (u32)kDflMinLook && in_i != in_n);
  }
  u32 longest_match(u32 cur) {
    u32 chain_length = chain;
    const u8* w = window;
    const u32 scan0 = strstart;
    int best_len = (int)prev_length, nice_match = (int)nice;
    const u32 limit = strstart > max_dist() ? strstart - max_dist() : 0;
    const u32 strend = strstart + kDflMaxMatch;
    u8 scan_end1 = w[scan0 + best_len - 1], scan_end = w[scan0 + best_len];
    if (prev_length >= good) chain_length >>= 2;
    if ((u32)nice_match > lookahead) nice_match = (int)lookahead;
    do {
      u32 match = cur;
      if (w[match + best_len] != scan_end || w[match + best_len - 1] != scan_end1 || w[match] != w[scan0] || w[++match] != w[scan0 + 1]) continue;
      u32 scan = scan0 + 2;
      match++;
      do {
      } while (w[++scan] == w[++match] && w[++scan] == w[++match] && w[++scan] == w[++match] && w[++scan] == w[++match] && w[++scan] == w[++match] && w[++scan] == w[++match] && w[++scan] == w[++match] && w[++scan] == w[++match] && scan < strend);
      const int len = kDflMaxMatch - (int)(strend - scan);
      if (len > best_len) {
        match_start = cur;
        best_len = len;
        if (len >= nice_match) break;
        scan_end1 = w[scan0 + best_len - 1], scan_end = w[scan0 + best_len];
      }
    } while ((cur = prev[cur & w_mask]) > limit && --chain_length != 0);
    if ((u32)best_len <= lookahead) return (u32)best_len;
    return lookahead;
  }
  // deflate_fast() and deflate_slow(), finishing: false if a block differs
  // from exp
  bool deflate_fast() {
    for (;;) {
      if (lookahead < (u32)kDflMinLook) {
        fill_window();
        if (!lookahead) break;
      }
      u32 hash_head = 0;
      bool bflush;
      if (lookahead >= (u32)kDflMinMatch) hash_head = insert_string(strstart);
      if (hash_head && strstart - hash_head <= max_dist()) match_length = longest_match(hash_head);
      if (match_length >= (u32)kDflMinMatch) {
        bflush = tally_dist(strstart - match_start, match_length - kDflMinMatch);
        lookahead -= match_length;
        if (match_length <= lazy && lookahead >= (u32)kDflMinMatch) {
          match_length--;
          do {
            strstart++;
            insert_string(strstart);
          } while (--match_length);
          strstart++;
        } else {
          strstart += match_length;
          match_length = 0;
          ins_h = window[strstart];
          update_hash(ins_h, window[strstart + 1]);
        }
      } else {
        bflush = tally_lit(window[strstart]);
        lookahead--, strstart++;
      }
      if (bflush) {
        flush_block(false);
        if (bad) return false;
      }
    }
    insert = strstart < kDflMinMatch - 1 ? strstart : kDflMinMatch - 1;
    flush_block(true);
    return !bad;
  }
  bool deflate_slow() {
    for (;;) {
      if (lookahead < (u32)kDflMinLook) {
        fill_window();
        if (!lookahead) break;
      }
      u32 hash_head = 0;
      if (lookahead >= (u32)kDflMinMatch) hash_head = insert_string(strstart);
      prev_length = match_length, prev_match = match_start;
      match_length = kDflMinMatch - 1;
      if (hash_head && prev_length < lazy && strstart - hash_head <= max_dist()) {
        match_length = longest_match(hash_head);
        if (match_length <= 5 && match_length == (u32)kDflMinMatch && strstart - match_start > (u32)kDflTooFar) match_length = kDflMinMatch - 1;
      }
      if (prev_length >= (u32)kDflMinMatch && match_length <= prev_length) {
        const u32 max_insert = strstart + lookahead - kDflMinMatch;
        const bool bflush = tally_dist(strstart - 1 - prev_match, prev_length - kDflMinMatch);
        lookahead -= prev_length - 1;
        prev_length -= 2;
        do {
          if (++strstart <= max_insert) insert_string(strstart);
        } while (--prev_length);
        match_available = 0;
        match_length = kDflMinMatch - 1;
        strstart++;
        if (bflush) {
          flush_block(false);
          if (bad) return false;
        }
      } else if (match_available) {
        if (tally_lit(window[strstart - 1])) {
          flush_block(false);
          if (bad) return false;
        }
        strstart++, lookahead--;
      } else
        match_available = 1, strstart++, lookahead--;
    }
    if (match_available) tally_lit(window[strstart - 1]), match_available = 0;
    insert = strstart < kDflMinMatch - 1 ? strstart : kDflMinMatch - 1;
    flush_block(true);
    return !bad;
  }
};

// p[0, n) deflated as zlib's deflate() does it at level lv (1 to 9), memory
// level ml (1 to 9), raw, windowBits 15: its bytes appended to out (if not
// null), or compared with exp[0, exp_n) (if not null): whether they are
// those bytes, all of them (the comparison stops at the first block that
// differs)
static bool dfl_run(const u8* p, sz n, int lv, int ml, Buf<u8>* out, const u8* exp, sz exp_n) {
  Dfl* s = (Dfl*)mem_alloc(sizeof(Dfl));
  memset(s, 0, sizeof(Dfl));
  const u32 wbits = 15, hbits = (u32)ml + 7, lit_bufsize = 1u << (ml + 6);
  s->level = lv;
  s->w_size = 1u << wbits, s->w_mask = s->w_size - 1, s->window_size = 2 * s->w_size;
  s->hash_size = 1u << hbits, s->hash_mask = s->hash_size - 1, s->hash_shift = (hbits + kDflMinMatch - 1) / kDflMinMatch;
  // (the window with room past its end for longest_match()'s reads: zero)
  s->window = (u8*)mem_alloc(s->window_size + 2 * kDflMaxMatch);
  memset(s->window, 0, s->window_size + 2 * kDflMaxMatch);
  s->prev = (u16*)mem_alloc(s->w_size * sizeof(u16));
  memset(s->prev, 0, s->w_size * sizeof(u16));
  s->head = (u16*)mem_alloc(s->hash_size * sizeof(u16));
  memset(s->head, 0, s->hash_size * sizeof(u16));
  s->sym = (u8*)mem_alloc((sz)lit_bufsize * 3);
  s->sym_end = (lit_bufsize - 1) * 3;
  s->good = kDflCfg[lv][0], s->lazy = kDflCfg[lv][1], s->nice = kDflCfg[lv][2], s->chain = kDflCfg[lv][3];
  s->match_length = s->prev_length = kDflMinMatch - 1;
  s->in = p, s->in_n = n;
  s->out = out, s->exp = exp, s->exp_n = exp_n;
  s->init_block();
  const bool ok = (lv <= 3 ? s->deflate_fast() : s->deflate_slow()) && (!exp || s->o_n == exp_n);
  mem_free(s->window), mem_free(s->prev), mem_free(s->head), mem_free(s->sym), mem_free(s);
  return ok;
}
