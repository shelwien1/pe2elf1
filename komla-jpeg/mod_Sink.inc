// mod: struct Sink, included by komla-jpeg.cpp inside namespace kj.

// Where restored bytes go, by position in the original file (C++: the trait with its one impl,
// for Vec<u8>).
struct Sink {
  Vec<u8>& v;
  explicit Sink(Vec<u8>& v_) : v(v_) {
  }

  void put(u64 pos, Slice<u8> data) {
    usize p = (usize)pos;
    if( v.size()<p+data.size() ) {
      v.resize(p+data.size(), 0);
    }
    // self[p..p + data.len()]: the end wraps (no overflow checks) and the slice index panics
    if( p+data.size()<p ) panic("range start index out of range for slice");
    copy(data.begin(), data.end(), v.begin()+p);
  }
};
