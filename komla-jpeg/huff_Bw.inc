// huff: struct Bw, included by komla-jpeg.cpp inside namespace kj.

/// Bit writer with JPEG byte stuffing. Pending bits sit at the top of `c` (fewer than 8 between
/// calls); every `put` stores all 8 bytes of `c` at the end of the output and keeps the
/// complete ones, so no branch depends on how many bits have accumulated.
struct Bw {
  Vec<u8>* out = nullptr;
  u64 c = 0;
  u32 n = 0;

  // Rust's `out.reserve(4096)` reserves room for 4096 more elements (C++: total capacity).
  static Bw new_(Vec<u8>& out) {
    out.reserve(out.size()+4096);
    return Bw{&out, 0, 0};
  }

  /// Makes room for at least `bytes` more output.
  KJ_INLINE void room(usize bytes) {
    if( out->capacity()-out->size()<bytes+SLACK ) {
      // Rust: self.out.reserve(bytes + SLACK + self.out.len() / 2) (additional elements)
      out->reserve(out->size()+(bytes+SLACK+out->size()/2));
    }
  }

  /// Appends `len` (1 to 32) bits `v` (< 2^len); needs `room` for 8 bytes.
  KJ_INLINE void put(u32 v, u32 len) {
    // debug_assert!((1..=32).contains(&len) && self.n < 8 && (v as u64) >> len == 0);
    n += len;
    c |= (u64)v<<(64-n);
    usize nb = (usize)(n>>3);
    usize len0 = out->size();
    // debug_assert!(self.out.capacity() - len0 >= 8);
    KJ_BOUND(out->capacity()-len0>=8);
    // Rust writes the 8 bytes into the spare capacity and then sets the length to len0 + nb.
    Arr<u8, 8> be;
    for( usize i = 0; i<8; i++ ) {
      be[i] = (u8)(c>>(56-8*i));
    }
    memcpy(out->data()+len0, be.data(), 8);
    // flags bytes that are 0xFF (and possibly bytes above one), only in the kept bytes
    u64 x = ~c;
    u64 ff = (x-(u64)0x0101'0101'0101'0101)&~x&(u64)0x8080'8080'8080'8080&BW_TOP[nb];
    if( ff==0 ) {
      out->set_len(len0+nb);
    } else {
      for( usize i = 0; i<nb; i++ ) {
        u8 b = be[i];
        out->push_back(b);
        if( b==0xFF ) {
          out->push_back(0);
        }
      }
    }
    c <<= 8*nb;
    n &= 7;
  }

  KJ_INLINE void sym(const Codes& t, usize s) {
    u32 e = t._0[s&255];
    if( (e&0xFF)==0 ) {
      fail("symbol missing from Huffman table");
    }
    put(e>>8, e&0xFF);
  }

  /// A symbol followed by `n` value bits (`v` < 2^n).
  KJ_INLINE void sym_bits(const Codes& t, usize s, u32 v, u32 n) {
    u32 e = t._0[s&255];
    if( (e&0xFF)==0 ) {
      fail("symbol missing from Huffman table");
    }
    put(((e>>8)<<n)|v, (e&0xFF)+n);
  }

  u32 pad_len() const {
    return ((u32)8-n)%8;
  }

  /// Pads to a byte boundary with `pad` (`pad_len` bits).
  void flush(u32 pad) {
    u32 n = pad_len();
    if( n>0 ) {
      room(8);
      put(pad, n);
    }
  }
};
