// huff: struct Choices, included by komla-jpeg.cpp inside namespace kj.

/// Source of the encoder's free choices: while compressing it replays the choices found in the
/// original scan (fed stretch by stretch as the scan is decoded) and writes down the `Side` that
/// reproduces them; while decompressing it reads the `Side`.
struct Choices {
  Option<Rec> rec;
  Side side;
  usize pad_i = 0;
  u32 eob_i = 0;
  usize flip_i = 0;

  static Choices record() {
    Choices ch;
    ch.rec = Rec{};
    ch.side = Side{};
    ch.pad_i = 0;
    ch.eob_i = 0;
    ch.flip_i = 0;
    return ch;
  }

  static Choices replay(Side side) {
    Choices ch;
    ch.rec = None;
    ch.side = move(side);
    ch.pad_i = 0;
    ch.eob_i = 0;
    ch.flip_i = 0;
    return ch;
  }

  /// Recording: adds the choices of the next stretch of the original scan, taken from `s`.
  void feed(ScanSide& s) {
    if( rec ) {
      Rec& r = *rec;
      // r.pads.append(&mut s.pads)
      r.pads.insert(r.pads.end(), s.pads.begin(), s.pads.end());
      s.pads.clear();
      r.not_ones = r.not_ones|s.pads_not_ones;
      usize used = min<usize>((usize)sat_sub<u32>(eob_i, r.eob_base), r.eob_end.size());
      r.eob_end.erase(r.eob_end.begin(), r.eob_end.begin()+(isize)used);
      r.eob_base += (u32)used;
      // r.eob_end.append(&mut s.eob_end)
      r.eob_end.insert(r.eob_end.end(), s.eob_end.begin(), s.eob_end.end());
      s.eob_end.clear();
      if( !s.garbage.empty() ) {
        side.garbage = exchange(s.garbage, Vec<u8>{});
      }
    }
  }

  /// Recording: the side info that reproduces the scan.
  Side into_side() {
    if( rec ) {
      Rec r = move(*rec);
      rec.reset();
      if( r.not_ones ) {
        side.pads = move(r.pads);
      }
    }
    return move(side);
  }

  u32 pad(u32 n) {
    u32 ones = ((u32)1<<n)-1;
    u32 v;
    if( rec ) {
      const Rec& r = *rec;
      v = (u32)(pad_i<r.pads.size() ? r.pads[pad_i] : (u8)0xFF)&ones;
    } else if( side.pads.empty() ) {
      v = ones;
    } else {
      v = (u32)(pad_i<side.pads.size() ? side.pads[pad_i] : (u8)0xFF)&ones;
    }
    pad_i += 1;
    return v;
  }

  /// At an end-of-band event where the run may continue: does it end here?
  bool eob_end(bool libjpeg) {
    u32 i = eob_i;
    if( rec ) {
      const Rec& r = *rec;
      // i.checked_sub(r.eob_base).and_then(|k| r.eob_end.get(k as usize)).copied().unwrap_or(true)
      bool v = true;
      if( i>=r.eob_base ) {
        u32 k = i-r.eob_base;
        if( (usize)k<r.eob_end.size() ) {
          v = r.eob_end[(usize)k];
        }
      }
      if( v!=libjpeg ) {
        side.eob_flips.push_back(i);
      }
      return v;
    } else {
      bool flip = flip_i<side.eob_flips.size()&&side.eob_flips[flip_i]==i;
      flip_i += (usize)flip;
      return (bool)(libjpeg^flip);
    }
  }
};
