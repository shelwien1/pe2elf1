// format: struct SideCoder, included by komla-jpeg.cpp inside namespace kj.

/// Source of the choices that coefficients do not determine. While compressing it replays the
/// recorded `ScanSide` and codes each choice; while decompressing it decodes them.
template <class C>
struct SideCoder {
  C* coder = nullptr;
  const ScanSide* rec = nullptr;
  /// bit counts per context (Krichevsky-Trofimov estimate), shared by all scans of a file
  Arr<Arr<u32, 2>, 8>* counts = nullptr;
  usize pad_i = 0;
  usize eob_i = 0;
  /// upper bound for decoded byte counts (the size of the original file)
  usize limit = Lim<usize>::max();

  static SideCoder new_(C& coder, const ScanSide* rec, Arr<Arr<u32, 2>, 8>& counts) {
    SideCoder sc;
    sc.coder = &coder;
    sc.rec = rec;
    sc.counts = &counts;
    sc.pad_i = 0;
    sc.eob_i = 0;
    sc.limit = Lim<usize>::max();
    return sc;
  }

  u32 bit(usize ctx, u32 bit) {
    u32 n0 = (*counts)[ctx][0];
    u32 n1 = (*counts)[ctx][1];
    u32 p = (u32)clamp<u64>(((2*(u64)n1+1)<<16)/(2*((u64)n0+(u64)n1)+2), 1, 65535);
    u32 b = coder->code(bit, p);
    u32& c = (*counts)[ctx][(usize)b];
    c = c==Lim<u32>::max() ? c : c+1;          // saturating_add(1)
    return b;
  }

  u32 pad(u32 n) {
    u32 ones = ((u32)1<<n)-1;
    u32 v = rec==nullptr ? 0u : ((u32)(pad_i<rec->pads.size() ? rec->pads[pad_i] : (u8)0xFF)&ones);
    pad_i += 1;
    if( n==0 ) {
      return 0;
    }
    if( bit(S_PAD, (u32)(v==ones))!=0 ) {
      return ones;
    } else {
      return coder->code_raw(v, n);
    }
  }

  /// Whether an end-of-band run ends at a point where the encoder was free to continue it.
  bool eob_end(bool libjpeg_flushes) {
    bool v = rec==nullptr ? false : (eob_i<rec->eob_end.size() ? (bool)rec->eob_end[eob_i] : true);
    return bit(S_EOB+(usize)libjpeg_flushes, (u32)v)!=0;
  }

  Vec<u8> garbage() {
    Slice<u8> g = rec==nullptr ? Slice<u8>{} : Slice<u8>(rec->garbage);
    if( bit(S_GARBAGE, (u32) !g.empty())==0 ) {
      return Vec<u8>{};
    }
    usize n = (usize)coder->code_raw((u32)g.size(), 32);
    if( n>limit ) {
      fail("corrupt side information");
    }
    Vec<u8> out;
    out.reserve(n);
    for( usize i = 0; i<n; i++ ) {
      out.push_back((u8)coder->code_raw(i<g.size() ? (u32)g[i] : 0u, 8));
    }
    return out;
  }
};
