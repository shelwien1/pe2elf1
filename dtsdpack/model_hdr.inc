// model_hdr.inc -- the model's fields (model.inc): the frame's and the subframes' headers (the hdr
// family), each value against the stream's last ones; the bytes kept as bytes and the bits after
// the subframes (raw); the container's chunks. (ac3pack's, with one history: a core stream has one
// kind of frame.)

template <int f_DEC, class LV>
struct ModelHdr {
  static constexpr int ENC = f_DEC == 0;
  static constexpr int PEND_MAX = 4096;
  Coder<f_DEC>* c;  // the run's coder (which the families have too)
  M_FAM(hdr)
  M_FAM(raw)
  Hist hist;
  // the frame's hdr values, kept as it ends: the field, its place, 1 + the value
  struct Pend {
    U8 fld, occ;
    S32 v;
  };
  Pend pend[PEND_MAX];
  int npend;
  U8 occ[F_N];  // each field's places so far in the frame
  int st, nch;  // the frame's: whether the field before kept its last value, how many changed
  int lastkind, lastkind2;  // the chunks before's kinds (1 + the kind, 0 none)
  // the core's code books: whether FFmpeg's encoder's rule has made them (core_books()), and the
  // last frame's (with its ADJs)
  int sel_ff;
  U8 sel_last[NCH][10], adj_last[NCH][10], bh_last[NCH];
  int rawprev, rawprev2;    // the raw bytes before
  U8 tq[MAX_FRAME];         // (code_tail()'s bytes)
  S64 rawat;                // the bytes of the chunk kept as bytes coded so far

  void cat(int k) {
    c->cat = k;
#ifdef DTSD_FSTAT
    if (k == CAT_RAW) c->fid = F_N;
#endif
  }  // what is coded next counts as category k (the statistics': -s)
  // x, checked: a value decompressed outside [lo, hi] is damaged data (the coder's error set: the
  // walk fails the frame), lo then
  INLINE S64 checked(S64 x, S64 lo, S64 hi) {
    if (UNLIKELY(x < lo || x > hi)) {
      c->err = 1;
      return lo;
    }
    return x;
  }
  // family f's contexts from its variables D, selected: what its bit()s code with
  template <class F, class V>
  static INLINE void sel(F& f, const V& D) {
    tcx X;
    f.make(D, X);
    f.select(X);
  }

  // as the run starts (the history is zeroed pages: none)
  void hdr_start(void) {
    sel_ff = 0;
    for (int ch = 0; ch < NCH; ch++)
      for (int a = 0; a < 10; a++) sel_last[ch][a] = (U8)QB_GROUP[a], adj_last[ch][a] = 0, bh_last[ch] = 6;
    npend = 0;
    memset(occ, 0, sizeof occ);
    st = nch = 0;
    lastkind = lastkind2 = 0;
    rawprev = rawprev2 = 0;
    rawat = 0;
  }
  // a frame starts
  void unit_reset(void) {
    memset(occ, 0, sizeof occ);
    st = nch = 0;
  }
  // the unit's state after a value: whether it kept its last one (A, 1 + it; 0 none)
  INLINE int kept(S32 A, S64 v) {
    const int k = !A ? 0 : v == A - 1 ? 1 : 2;
    st = k;
    nch += k == 2;
    return k;
  }

  // A value base + d, d by family f, its contexts X selected: d's magnitude by the cascade (code()),
  // then its sign by the family's last node, where both base - |d| and base + |d| lie in lo..hi and
  // neither is ruled out (ruled(x), the values its decisions before have ruled out). Since format
  // 175: before it by the family's sign counters, under a context such as the field or the subband
  // alone, and where only one side could be the value too (in no-WAV streams the sign of an ABITS'
  // change goes much by the channel's last ABITS and the energy's move, which those didn't see)
  template <class F, class R>
  static INLINE S64 code_diff(F& f, const tcx& X, S64 d, S64 base, S64 lo, S64 hi, const R& ruled) {
    const S64 m = f.code(X, d < 0 ? -d : d);
    if (!m) return 0;
    const bool cn = base - m >= lo && !ruled(base - m), cp = base + m <= hi && !ruled(base + m);
    if (cn != cp) return cp ? m : -m;
    return f.bit(F::ND - 1, ENC && d < 0) ? -m : m;
  }
  // A value v of family f's (hdr's or sid's: their first nodes are the same), its contexts X
  // selected: a flag where bit1, else whether it is c1 - 1, whether c2 - 1 (1 + those values, 0
  // none), else its difference from base (code_diff()), in lo..hi
  template <class F>
  INLINE S64 code_val(F& f, const tcx& X, int bit1, S64 v, S32 c1, S32 c2, S64 base, S64 lo, S64 hi) {
    if (bit1) return f.bit(HN_BIT, ENC && v);
    if (c1 && f.bit(HN_SAME, ENC && v == c1 - 1)) return c1 - 1;
    if (c2 && c2 != c1 && f.bit(HN_SAME2, ENC && v == c2 - 1)) return c2 - 1;
    const S64 ex = c1 && c2 && c2 != c1 ? c2 - 1 : lo - 1;  // (base is c1 - 1 where there is one)
    return checked(base + code_diff(f, X, ENC ? v - base : 0, base, lo, hi, [ex](S64 x) { return x == ex; }), lo, hi);
  }

  // The hdr family's value of field fld (a flag where bit1, else in 0..hi), its last values A and
  // A2 (1 + them, 0 none), at place pos
  S64 hdr_code(int fld, int bit1, S64 v, S32 A, S32 A2, int pos, S64 hi) {
    M_hdr_v D;
    tcx X;
    D.fld = fld;
    D.lv = vvar(A, kVal);
    D.l2 = !A2 ? 0 : A2 == A ? 1 : 2;
    D.pos = imin(pos, 31);
    D.st = st;
    D.nch = imin(nch, 3);
    f_hdr.make(D, X);
    f_hdr.select(X);
    v = code_val(f_hdr, X, bit1, v, A, A2, A ? A - 1 : 0, 0, hi);
    kept(A, v);
    return v;
  }
  // a field of the hdr family (local number fld) at place o, in 0..hi (a flag where hi is 1):
  // against the last two values there, kept as the frame ends
  S64 hdr_hist(int fld, int o, S64 hi, S64 v) {
    // (as a stream starts, tc_touch: the last two values there touched as written before they are read)
    if (UNLIKELY(tc_touch)) { CM_TOUCH(&hist.h1[fld][o]); CM_TOUCH(&hist.h2[fld][o]); }
    v = hdr_code(fld, hi == 1, v, hist.h1[fld][o], hist.h2[fld][o], o, hi);
    if (npend < PEND_MAX) pend[npend++] = Pend{(U8)fld, (U8)o, (S32)(v + 1)};
    return v;
  }
  // a field of the frame's or a subframe's header (fid), in 0..hi, at its next place in the frame
  S64 hdr_field(int fid, S64 hi, S64 v) {
    const int o = imin(occ[fid], HOCC - 1);
    if (occ[fid] < UINT8_MAX) occ[fid]++;
    return hdr_hist(fnums.hdr[fid], o, hi, v);
  }
  // the same, most likely pred (0 up): against it and the last frame's value there
  S64 hdr_pred(int fid, S64 hi, S64 v, int pred) {
    const int o = imin(occ[fid], HOCC - 1);
    if (occ[fid] < UINT8_MAX) occ[fid]++;
    const int fld = fnums.hdr[fid];
    if (UNLIKELY(tc_touch)) { CM_TOUCH(&hist.h1[fld][o]); CM_TOUCH(&hist.h2[fld][o]); }
    v = hdr_code(fld, hi == 1, v, pred + 1, hist.h1[fld][o], o, hi);
    if (npend < PEND_MAX) pend[npend++] = Pend{(U8)fld, (U8)o, (S32)(v + 1)};
    return v;
  }
  // the frame's hdr values into the history, as it ends
  void hdr_commit(void) {
    for (int i = 0; i < npend; i++) {
      const Pend& p = pend[i];
      hist.h2[p.fld][p.occ] = hist.h1[p.fld][p.occ];
      hist.h1[p.fld][p.occ] = p.v;
    }
    npend = 0;
  }

  // n raw bytes at p, of the kind code (RC_*): a bit at a time by its place in the byte's binary
  // tree (nodes 1-255), after the bytes before, by its place (at0 + its own, or from the end where
  // back), and the byte of the last field of the kind at its place (cl[i + clof], ncl of them; cl
  // none: none)
  void raw_bytes(pU8 p, size_t n, int code, pcU8 cl, long clof, long ncl, int back, S64 at0 = 0, int kb0 = BYTE_BITS) {
    M_raw_v D;
    D.code = code;
    for (size_t i = 0; i < n; i++) {
      const long j = (long)i + clof;
      const int kb = i ? BYTE_BITS : kb0;  // (the first byte's bits: its high ones 0, not coded)
      int x = 1 << (BYTE_BITS - kb);
      D.c1 = rawprev;
      D.c2 = rawprev2;
      D.at = tc_qlog(back ? (S64)(n - 1 - i) : at0 + (S64)i);
      D.cl = cl && j >= 0 && j < ncl ? 1 + cl[j] : 0;
      sel(f_raw, D);
      for (int k = kb - 1; k >= 0; k--) x = x * 2 + f_raw.bit(x, ENC && ((p[i] >> k) & 1));
      p[i] = (U8)(x - BYTE_VALUES);
      rawprev2 = rawprev;
      rawprev = p[i];
    }
  }

  // The bits after the subframes (nbits at p, the last byte's unused bits 0), or (kind 1) those
  // before the extension, or (2-4) XXCH's other bits (its headers' after their fields, its channel
  // set's after its subframes): as the bytes they end in (their last bit a byte's last: the frame's
  // bytes, which their patterns go by, as the encoder's words before the extension's sync word and
  // its fill to a 32-bit boundary do), a flag whether they are all 0, else how many of those bytes
  // are not (from the first that isn't), how many of those end them as 0s, and the bytes between,
  // against the last ones' of the kind at the same places from the end (with auxiliary data, a0
  // its sync word's byte: from it)
  // a tail of the kind (nbits, its bytes q, nb of them, to TC_B) the cache's first, the last dropped
  void tail_cache_add(int kind, int nbits, const U8* q, int nb) {
    for (int j = Hist::TC_K - 1; j > 0; j--) hist.tcn[kind][j] = hist.tcn[kind][j - 1], memcpy(hist.tcb[kind][j], hist.tcb[kind][j - 1], Hist::TC_B);
    hist.tcn[kind][0] = nbits;
    memset(hist.tcb[kind][0], 0, Hist::TC_B);
    memcpy(hist.tcb[kind][0], q, (size_t)nb);
  }
  // The last 8 frames coded as records, as their bytes (frame_bytes(), as each is coded): an encoder
  // that leaves the bits before the extension's sync word as an earlier frame had them at the same
  // place (`ES 6.1 16bit.dts`'s: of a ring of 8 buffers, mostly the frame 8 before) makes them
  // those of a frame before (code_tail())
  U8 pfb[8][MAX_FRAME];
  S32 pfn[8];
  U32 pfk;
  U8 tcand[16][32];
  U8 tst[32];  // (code_tail()'s: the bits after the subframes as the frame 8 before leaves them)
  void frame_bytes(const U8* b, int n) {
    const int i = (int)(pfk & 7);
    memcpy(pfb[i], b, (size_t)n);
    pfn[i] = n;
    pfk++;
  }
  // bit i of a tail as code_tail() has them (nbits, ending with its last byte's last bit)
  static INLINE int tail_bit(const U8* q, int nbits, int i) {
    const int k = 8 * ((nbits + 7) / 8) - nbits + i;
    return (q[k >> 3] >> (7 - (k & 7))) & 1;
  }
  // the same's bits from i0 to i1 (less) made 0
  static void tail_zero(U8* q, int nbits, int i0, int i1) {
    const int s = 8 * ((nbits + 7) / 8) - nbits;
    for (int i = i0; i < i1; i++) q[(s + i) >> 3] &= (U8) ~(1 << (7 - ((s + i) & 7)));
  }
  // a tail of n bits from the one at c (nc bits): its r-th run of 0s (from its first bit) longer by
  // n - nc (shorter where that is negative, to 1 at least), into out (as code_tail() has them);
  // false where it has no such run, or it would take more bytes than the cache keeps
  static bool tail_resized(const U8* c, int nc, int r, int n, U8* out) {
    const int dn = n - nc, nbo = (n + 7) / 8;
    if (n <= 0 || nbo > Hist::TC_B) return false;
    int at = -1, len = 0;
    for (int i = 0, k = 0; i < nc;) {
      if (tail_bit(c, nc, i)) {
        i++;
        continue;
      }
      int j = i;
      while (j < nc && !tail_bit(c, nc, j)) j++;
      if (k++ == r) {
        at = i, len = j - i;
        break;
      }
      i = j;
    }
    if (at < 0 || len + dn < 1) return false;
    memset(out, 0, (size_t)nbo);
    const int so = 8 * nbo - n;
    for (int i = 0; i < nc; i++) {
      if (i >= at && i < at + len) continue;
      const int k = so + (i < at ? i : i + dn);
      out[k >> 3] |= (U8)(tail_bit(c, nc, i) << (7 - (k & 7)));
    }
    return true;
  }
  U8 trs[Hist::TC_B];  // (code_tail()'s: a cached tail resized)
  // the nbits bits of b at bit pos, as code_tail() has them (ending with c's last byte)
  static void bits_at(const U8* b, S64 pos, int nbits, U8* c) {
    const int nb = (nbits + 7) / 8, sh = 8 * nb - nbits;
    memset(c, 0, (size_t)nb);
    for (int j = 0; j < nbits; j++) {
      const S64 at = pos + j;
      const int k = sh + j;
      c[k >> 3] |= (U8)(((b[at >> 3] >> (7 - (at & 7))) & 1) << (7 - (k & 7)));
    }
  }
  // the nbits bits at p, the frame's from bit bitpos, of the kind (0 after the subframes, 1 before
  // the extension's sync word, 2-4 XXCH's: hdr's places by it)
  void code_tail(pU8 p, int nbits, int kind, int a0, S64 bitpos) {
    const int nb = (nbits + 7) / 8, zf = NHFRAME + (kind ? HX_GAPZ : HX_TAILZ), nf = NHFRAME + (kind ? HX_GAPNZ : HX_TAILNZ);
    // (the bits after the subframes as the encoders' ring of 8 frame buffers leaves them, where there
    // is a frame 8 before: its bits at their place to the next 32-bit boundary, then 0s (the words to
    // the frame's end written as 0); all 0s where the last frame's subframes ran past that boundary.
    // So every tail of `open bitrate.dts`, `3-1.dts` and `master_audio_7.1_24bit.dts` but their
    // first 8 frames'. rs: 0 the last frame's ran past it, 1 the frame 8 before's bits there are 0s,
    // 2 they aren't (tst); -1 no frame 8 before, or auxiliary data)
    const S64 ptp = hist.tailpos;
    if (!kind) hist.tailpos = bitpos + 1;
    int rs = -1;
    if (!kind && a0 < 0 && pfk >= 8 && nbits > 0 && nbits <= 8 * (int)sizeof tst) {
      const int i8 = (int)((pfk - 8) & 7);
      const S64 wb = (bitpos + 31) & ~(S64)31, we = wb < bitpos + nbits ? wb : bitpos + nbits;
      if (we <= (S64)pfn[i8] * 8) {
        const int n8 = (nbits + 7) / 8;
        if (ptp > wb + 1) {
          rs = 0;
          memset(tst, 0, (size_t)n8);
        } else {
          bits_at(pfb[i8], bitpos, nbits, tst);
          tail_zero(tst, nbits, (int)(we - bitpos), nbits);
          int any = 0;
          for (int j = 0; j < n8; j++) any |= tst[j];
          rs = any ? 2 : 1;
        }
      }
    }
    // (the hdr fields' place: each kind its own; the bits after the subframes' and those before the
    // extension's, by their bits to the next 32-bit boundary: their fills' odds go by them)
    // (and those after the subframes by rs, from 64; without it, by whether the last ones ended in
    // more than 31 0s: `open bitrate.dts`'s, 1s then 0s, the 1s by the last ones' 0s, its core 5.3%
    // smaller)
    const int o = kind > 1 ? kind - 1
                  : kind  ? 4 + ((nbits & 31) >> 1)
                  : rs >= 0 ? 64 + ((nbits & 31) >> 1) + 16 * rs
                            : ((nbits & 31) >> 1) + (hist.tailz - 1 > 31 ? 16 : 0);
    struct TailZ {  // (the bits' trailing 0s into the history, as they end: z where known, else from q)
      Hist& h;
      const U8* q;
      int nbits, nb, z;
      bool on;
      ~TailZ() {
        if (!on) return;
        if (z < 0) {
          z = 0;
          int j = nb - 1;
          while (j >= 0 && !q[j]) z += 8, j--;
          for (U8 c = j >= 0 ? q[j] : 1; !(c & 1); c >>= 1) z++;
        }
        h.tailz = 1 + (z < nbits ? z : nbits);
      }
    } tzs = {hist, tq, nbits, (nbits + 7) / 8, -1, !kind};
    const int sh = 8 * nb - nbits, k0 = BYTE_BITS - sh;  // (the first byte's bits)
    U8* const last = hist.tail[kind];
    S32& lastn = hist.tailn[kind];
    U8* const q = tq;
    int nz = 0;
    if (!nb) return;
    if (ENC) {  // (the bits shifted to end with a byte)
      for (int i = 0; i < nb; i++) q[i] = (U8)(((i ? p[i - 1] << 8 : 0) | p[i]) >> sh);
      int i = 0;
      while (i < nb && !q[i]) i++;
      nz = nb - i;
    }
    if (hdr_hist(zf, o, 1, nz == 0)) {
      if (!ENC) memset(p, 0, (size_t)nb);
      tzs.z = nbits;
      return;
    }
    const int cache = nb <= Hist::TC_B;
    // (the bits after the subframes as rs says, a flag, a field of its own)
    if (rs == 2 && hdr_hist(fnums.tailst, 0, 1, ENC && !memcmp(tst, q, (size_t)nb))) {
      if (!ENC) memcpy(q, tst, (size_t)nb);
      int k = 0;
      while (k < nb && !q[k]) k++;
      nz = nb - k;
      for (int j = 0; j < nz; j++) last[j] = q[k + j];  // (the state the bytes' coding leaves)
      lastn = nz;
      if (cache) tail_cache_add(kind, nbits, q, nb);
      hist.tailsync = a0 >= nb - nz ? a0 - (nb - nz) : -1;
      if (!ENC)
        for (int j = 0; j < nb; j++) p[j] = (U8)((q[j] << sh) | (j + 1 < nb && sh ? q[j + 1] >> (8 - sh) : 0));
      return;
    }
    // (the bytes before the extension's sync word as a frame before had them at their place, the bits
    // before those 0: those to the next 16-bit boundary (`ES 6.1 16bit.dts`'s and `96-24.dts`'s, from
    // the frame 8 before, but for their first 8 frames'), or those of the core's last byte; frames 8,
    // then 1 to 7 back, a flag each, at the zero flag's places from 64 and from 48, where they aren't
    // 0 or one before)
    if (kind == 1 && nb <= 32) {
      static const S8 BK[8] = {8, 1, 2, 3, 4, 5, 6, 7};
      const int z16 = (int)(((bitpos + 15) & ~(S64)15) - bitpos);
      int nc = 0;
      for (int t = 0; t < 16; t++) {
        const int b = BK[t >> 1], i = (int)((pfk - b) & 7);
        if ((U32)b > pfk || bitpos + nbits > (S64)pfn[i] * 8) continue;
        U8* const c = tcand[nc];
        bits_at(pfb[i], bitpos, nbits, c);
        if (!(t & 1)) tail_zero(c, nbits, 0, z16 < nbits ? z16 : nbits);
        else if (nbits & 7) c[0] = 0;  // (the bits before its bytes, the rest of the core's last byte: 0)
        int skip = 1;
        for (int j = 0; j < nb && skip; j++) skip = !c[j];
        for (int u = 0; u < nc && !skip; u++) skip = !memcmp(tcand[u], c, (size_t)nb);
        if (skip) continue;
        nc++;
        if (!hdr_hist(zf, (t & 1 ? 48 : 64) + b, 1, ENC && !memcmp(c, q, (size_t)nb))) continue;
        if (!ENC) memcpy(q, c, (size_t)nb);
        int k = 0;
        while (k < nb && !q[k]) k++;
        nz = nb - k;
        memcpy(last, q + nb - nz, (size_t)nz);  // (the state the bytes' coding leaves)
        lastn = nz;
        if (cache) tail_cache_add(kind, nbits, q, nb);
        if (!ENC)
          for (int j = 0; j < nb; j++) p[j] = (U8)((q[j] << sh) | (j + 1 < nb && sh ? q[j + 1] >> (8 - sh) : 0));
        return;
      }
    }
    // (a tail of 8 bytes or more the same as one of the last ones of its kind and size, the last
    // first: which, a flag for each, at the zero flag's places from 32; the auxiliary data's, its
    // count, a fill to its 32-bit boundary and the same bytes, makes a few, one by the fill's size)
    for (int k = 0; cache && nb >= 8 && k < Hist::TC_K; k++) {
      if (hist.tcn[kind][k] != nbits) continue;
      U8* const cb = hist.tcb[kind][k];
      if (!hdr_hist(zf, 32 + imin(k, 15), 1, ENC && !memcmp(cb, q, (size_t)nb))) continue;
      if (!ENC) memcpy(q, cb, (size_t)nb);
      for (int j = k; j > 0; j--) hist.tcn[kind][j] = hist.tcn[kind][j - 1], memcpy(hist.tcb[kind][j], hist.tcb[kind][j - 1], Hist::TC_B);
      hist.tcn[kind][0] = nbits, memcpy(hist.tcb[kind][0], q, (size_t)nb);
      int i = 0;
      while (i < nb && !q[i]) i++;
      nz = nb - i;
      memcpy(last, q + nb - nz, (size_t)nz);  // (the state the bytes' coding leaves)
      lastn = nz;
      if (!kind) hist.tailsync = a0 >= nb - nz ? a0 - (nb - nz) : -1;
      if (!ENC)
        for (int j = 0; j < nb; j++) p[j] = (U8)((q[j] << sh) | (j + 1 < nb && sh ? q[j + 1] >> (8 - sh) : 0));
      return;
    }
    // (the bits after the subframes, one of the last 2 tails but for one of its first 4 runs of 0s,
    // longer or shorter by their sizes' difference: a mark, 0s as many as the subframes leave and
    // the same word at the frame's end, as the 7-frame `xll` samples have them; a flag each where
    // it makes one, a field of their own)
    bool tried = false;  // (on a stream's first 4 such tails, then while it has made an eighth of them)
    for (int k = 0; !kind && cache && nb >= 8 && k < 2 && (hist.trn < 4 || 8 * hist.trh >= hist.trn); k++) {
      const int nc = hist.tcn[kind][k];
      if (nc == nbits || nc < 64) continue;
      for (int rr = 0; rr < 4; rr++) {
        if (!tail_resized(hist.tcb[kind][k], nc, rr, nbits, trs)) continue;
        tried = true;
        if (!hdr_hist(fnums.tailrs, 8 * k + rr, 1, ENC && !memcmp(trs, q, (size_t)nb))) continue;
        if (!ENC) memcpy(q, trs, (size_t)nb);
        hist.trn++, hist.trh++;
        tail_cache_add(kind, nbits, q, nb);
        int i = 0;
        while (i < nb && !q[i]) i++;
        nz = nb - i;
        memcpy(last, q + nb - nz, (size_t)nz);  // (the state the bytes' coding leaves)
        lastn = nz;
        hist.tailsync = a0 >= nb - nz ? a0 - (nb - nz) : -1;
        if (!ENC)
          for (int j = 0; j < nb; j++) p[j] = (U8)((q[j] << sh) | (j + 1 < nb && sh ? q[j + 1] >> (8 - sh) : 0));
        return;
      }
    }
    hist.trn += tried;
    nz = (int)checked(hdr_hist(nf, o, 0xFFFF, nz), 1, nb);
    int tz = 0;  // (and how many of those end it as 0s: a 32-bit word of them, the fill's)
    if (ENC)
      while (tz < nz - 1 && !q[nb - 1 - tz]) tz++;
    tz = (int)checked(hdr_hist(NHFRAME + (kind ? HX_GAPTZ : HX_TAILTZ), o, 0xFFFF, tz), 0, nz - 1);
    if (!ENC) memset(q, 0, (size_t)nb);
    // (against the last's at the same places from the end; an aux tail's from its sync word, where
    // the last had one: a0, its byte here)
    S32& ls = hist.tailsync;
    const long clof = !kind && a0 >= 0 && ls >= 0 ? (long)ls + (nb - nz) - a0 : (long)lastn - nz;
    raw_bytes(q + nb - nz, (size_t)(nz - tz), kind ? RC_GAP : RC_TAIL, last, clof, lastn, 1, 0, nz == nb ? k0 : BYTE_BITS);
    memcpy(last, q + nb - nz, (size_t)nz);
    lastn = nz;
    if (!kind) ls = a0 >= nb - nz ? a0 - (nb - nz) : -1;
    if (cache) tail_cache_add(kind, nbits, q, nb);
    if (!ENC)  // (back as they were, from the first byte)
      for (int i = 0; i < nb; i++) p[i] = (U8)((q[i] << sh) | (i + 1 < nb && sh ? q[i + 1] >> (8 - sh) : 0));
  }

  // n bits of v (the highest first), each as likely as not
  U32 flat(int n, U32 v) {
    U32 r = 0;
    for (int i = n - 1; i >= 0; i--) r |= (U32)c->code_bit(CO_ONE / 2, ENC && ((v >> i) & 1)) << i;
    return r;
  }
  // (since format 249) A WAV file's header (wavh_is(): its values v; d: made at p), its bits each
  // as likely as not (a stream has one): the channels 2 by a flag (else 16 bits), the bits 16 by a
  // flag (else 16 bits), the rate 44100 by a flag, else 48000 by a flag (else 32 bits), the data
  // chunk's length by its bits' count (6 bits), the place of its last 1 (5 bits) and the bits
  // between those two 1s (the data a multiple of the frames' blocks, 2048 or 4096 bytes in a
  // DTS-WAV: 20-24 bits, not 32), the RIFF chunk's the data's and 36 by a flag (else 32 bits)
  void code_wavh(U8* p, const U32* v) {
    cat(CAT_RAW);
    const U32 nch = flat(1, ENC && v[0] == 2) ? 2 : flat(16, ENC ? v[0] : 0);
    const U32 bits = flat(1, ENC && v[2] == 16) ? 16 : flat(16, ENC ? v[2] : 0);
    const U32 rate = flat(1, ENC && v[1] == 44100) ? 44100 : flat(1, ENC && v[1] == 48000) ? 48000 : flat(32, ENC ? v[1] : 0);
    const U32 d = ENC ? v[3] : 0;
    const int l = (int)checked(flat(6, d ? 32 - __builtin_clz(d) : 0), 0, 32);
    U32 ds = l ? 1u << (l - 1) : 0;
    if (l > 1) {
      const int t = (int)checked(flat(5, d ? __builtin_ctz(d) : 0), 0, l - 1);
      if (t < l - 1) {
        const int nb = l - t - 2;
        ds |= 1u << t | (nb ? flat(nb, (d >> (t + 1)) & ((1u << nb) - 1)) << (t + 1) : 0);
      }
    }
    const U32 rs = flat(1, ENC && v[4] == ds + 36) ? ds + 36 : flat(32, ENC ? v[4] : 0);
    if (!ENC) wavh_make(p, nch, rate, bits, ds, rs);
  }

  // the container: a chunk's kind (CK_*), the length of one kept as bytes, its bytes
  // (since format 249 a WAV file's header, CK_WAVH, a kind only where no chunk has come before, and
  // the kinds after it as the stream's first: other streams' kinds as they were)
  int code_kind(int k) {
    cat(CAT_RAW);
    k = (int)hdr_code(NHFRAME + HX_KIND, 0, k, lastkind, lastkind2, 0, lastkind ? CK_BAD : CK_N - 1);
    if (k == CK_WAVH) return k;
    lastkind2 = lastkind;
    lastkind = k + 1;
    return k;
  }
  size_t code_raw_len(size_t n) {
    cat(CAT_RAW);
    rawat = 0;
    return (size_t)hdr_code(NHFRAME + HX_RAWLEN, 0, (S64)n, 0, 0, 0, kRawLenMax);
  }
  // n bytes at p of a chunk of the kind k (CK_RAW, CK_BAD), which may come a piece at a time (at:
  // the bytes before in the chunk)
  void code_raw_bytes(pU8 p, size_t n, int k) {
    cat(CAT_RAW);
    raw_bytes(p, n, k == CK_BAD ? RC_BAD : RC_CHUNK, nullptr, 0, 0, 0, rawat);
    rawat += (S64)n;
  }
};
