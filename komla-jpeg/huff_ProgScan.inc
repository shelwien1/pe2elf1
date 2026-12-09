// huff: struct ProgScan, included by komla-jpeg.cpp inside namespace kj.

/// Incremental encoder of a progressive scan, fed the coefficients of consecutive MCU rows.
/// It writes into its own buffer (`finish` returns it), so all scans of a file can be fed
/// stripe by stripe.
struct ProgScan {
  Vec<u8> out;
  u64 c = 0;
  u32 n = 0;
  Vec<Option<Codes> > dcs;
  Vec<Option<Codes> > acs;
  /// interleaved DC scan: (scan component, component, h, v) of every block of an MCU
  Vec<Tuple<usize, usize, usize, usize> > units;
  Arr<i32, 4> pred{};
  usize rst = 0;
  /// MCUs (interleaved) or blocks encoded so far
  usize m = 0;
  Prog st;
  Vec<u8> br;
  /// AC scan: the last block fed so far, waiting for the next one (its successor decides
  /// whether an end-of-band run may continue)
  Option<Arr<i16, 64> > pending;   // Option<Box<[i16; 64]>>
  Choices* ch = nullptr;

  static ProgScan new_(const Scan& s, const Frame& f, Choices& ch, Vec<u8> out) {
    ProgScan r;
    r.out = move(out);
    r.c = 0;
    r.n = 0;
    r.dcs.reserve(s.dc.size());
    for( const Option<Huff>& h : s.dc ) {
      r.dcs.push_back(h ? Option<Codes>(Codes::new_(*h)) : Option<Codes>(None));
    }
    r.acs.reserve(s.ac.size());
    for( const Option<Huff>& h : s.ac ) {
      r.acs.push_back(h ? Option<Codes>(Codes::new_(*h)) : Option<Codes>(None));
    }
    r.units = mcu_units(s, f);
    r.pred = {0, 0, 0, 0};
    r.rst = 0;
    r.m = 0;
    r.st = Prog{0, Vec<u8>{}};
    r.br = Vec<u8>{};
    r.pending = None;
    r.ch = &ch;
    return r;
  }

  /// AC scan: writes the pending end-of-band run.
  void end_eobrun(Bw& w) {
    w.room(512+st.be.size()/2);
    if( !acs[0] ) {
      fail("missing Huffman table");
    }
    emit_eobrun(w, *acs[0], st);
  }

  void restart(Bw& w, const Scan& s, usize m) {
    if( s.ri>0&&m>0&&m%s.ri==0 ) {
      if( s.ss>0 ) {
        end_eobrun(w);
      }
      put_restart(w, *ch, rst);
      pred = {0, 0, 0, 0};
    }
  }

  /// AC scan: block `m` with its successor `next` (None at the end of the scan).
  void ac_block(Bw& w, const Scan& s, usize count, usize m, const Arr<i16, 64>& blk, const Arr<i16, 64>* next) {
    restart(w, s, m);
    usize interval_end = min<usize>(s.ri>0 ? (m/s.ri+1)*s.ri : count, count);
    bool free = m+1<interval_end&&(next!=nullptr&&pure(*next, s));
    if( !acs[0] ) {
      fail("missing Huffman table");
    }
    const Codes& ac = *acs[0];
    if( s.ah==0 ) {
      encode_ac_first(w, s, ac, blk, st, free, *ch);
    } else {
      encode_ac_refine(w, s, ac, blk, st, free, *ch, br);
    }
    this->m = m+1;
  }

  /// Encodes what the scan codes in frame MCU rows `my0..my1` (`last`: these are the last
  /// rows); `blk(c, bx, by)` returns a block of component c (absolute block coordinates).
  template <class F>
  void rows(const Frame& f, const Scan& s, usize my0, usize my1, bool last, F&& blk) {
    Vec<u8> out = exchange(this->out, Vec<u8>{});
    Bw w{&out, this->c, this->n};
    // Rust computes `res` and stores c, n and out back before returning it, Ok or Err (C++:
    // after an error, no caller uses the scan again, so they are stored on success only).
    rows_into(w, f, s, my0, my1, last, blk);
    this->c = w.c;
    this->n = w.n;
    this->out = move(out);
  }

  #include "huff_ProgScan_rows_into.inc"

  /// The complete bytes written so far (pending bits stay in the encoder); the caller may
  /// move them out and clear the vector.
  Vec<u8>& bytes() {
    return out;
  }

  Choices& choices() {
    return *ch;
  }

  /// Ends the scan and returns its bytes.
  Vec<u8> finish(const Scan& s) {
    Vec<u8> out = exchange(this->out, Vec<u8>{});
    Bw w{&out, this->c, this->n};
    if( s.ss>0 ) {
      if( Option<Arr<i16, 64> > p = pending.take() ) {
        usize count = Lim<usize>::max();
        ac_block(w, s, count, this->m, *p, nullptr);
      }
      end_eobrun(w);
    }
    put_end(w, *ch);
    return out;
  }
};
