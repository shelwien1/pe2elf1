// huff: struct SeqScan, included by komla-jpeg.cpp inside namespace kj.

/// Incremental encoder of a sequential (baseline or extended) scan, fed MCU rows in order.
struct SeqScan {
  Bw w;
  Vec<Codes> dcs;
  Vec<Codes> acs;
  /// interleaved scan: (scan component, component, h, v) of every block of an MCU
  Vec<Tuple<usize, usize, usize, usize> > units;
  Arr<i32, 4> pred{};
  usize rst = 0;
  /// MCUs encoded so far
  usize m = 0;
  Choices* ch = nullptr;

  static SeqScan new_(const Scan& s, const Frame& f, Choices& ch, Vec<u8>& out) {
    auto codes = [](const Vec<Option<Huff> >& v) -> Vec<Codes> {
                   Vec<Codes> r;
                   r.reserve(v.size());
                   for( const Option<Huff>& h : v ) {
                     if( !h ) {
                       fail("missing Huffman table");
                     }
                     r.push_back(Codes::new_(*h));
                   }
                   return r;
                 };
    SeqScan r;
    r.w = Bw::new_(out);
    r.dcs = codes(s.dc);
    r.acs = codes(s.ac);
    r.units = mcu_units(s, f);
    r.pred = {0, 0, 0, 0};
    r.rst = 0;
    r.m = 0;
    r.ch = &ch;
    return r;
  }

  KJ_INLINE void restart(usize ri) {
    if( ri>0&&m>0&&m%ri==0 ) {
      put_restart(w, *ch, rst);
      pred = {0, 0, 0, 0};
    }
  }

  /// Encodes the MCUs of frame MCU rows `my0..my1`; `blk(c, bx, by)` returns a block of
  /// component c (absolute block coordinates).
  // (Rust: rows_impl compiled for BMI2 where the CPU has it; here for the build target)
  template <class F>
  KJ_FLATTEN KJ_NOINLINE void rows(const Frame& f, const Scan& s, usize my0, usize my1, F&& blk) {
    rows_impl(f, s, my0, my1, blk);
  }

  template <class F>
  KJ_INLINE void rows_impl(const Frame& f, const Scan& s, usize my0, usize my1, F&& blk) {
    if( !units.empty() ) {
      for( usize my = my0; my<my1; my++ ) {
        for( usize mx = 0; mx<f.mcux; mx++ ) {
          restart(s.ri);
          for( const auto& [j, ci, h, v] : units ) {
            const Comp& c = f.comps[ci];
            encode_seq(w, dcs[j], acs[j], blk(ci, mx*c.h+h, my*c.v+v), pred[j]);
          }
          m += 1;
        }
      }
    } else {
      usize ci = s.comps[0];
      const Comp& c = f.comps[ci];
      usize by0 = min<usize>(my0*c.v, c.bh);
      usize by1 = min<usize>(my1*c.v, c.bh);
      for( usize by = by0; by<by1; by++ ) {
        for( usize bx = 0; bx<c.bw; bx++ ) {
          restart(s.ri);
          encode_seq(w, dcs[0], acs[0], blk(ci, bx, by), pred[0]);
          m += 1;
        }
      }
    }
  }

  /// The complete bytes written so far (pending bits stay in the encoder); the caller may
  /// move them out and clear the vector.
  Vec<u8>& bytes() {
    return *w.out;
  }

  Choices& choices() {
    return *ch;
  }

  /// The state after the rows fed so far; `moved` bytes were taken out of the output.
  SeqState state(u64 moved) const {
    return SeqState{moved+(u64)w.out->size(), w.n, w.n==0 ? (u32)0 : (u32)(w.c>>(64-w.n)), pred};
  }

  /// Final padding and the bytes after it.
  void finish() {
    put_end(w, *ch);
  }
};
