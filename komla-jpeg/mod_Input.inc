// mod: struct Input, included by komla-jpeg.cpp inside namespace kj.

// Random-access input of a .komla file (C++: the trait with its two impls, `SliceInput` and
// `Sub`, as one type: a byte slice, or a byte range of another input).
struct Input {
  Slice<u8> b;
  const Input* inner = nullptr;
  u64 off = 0;
  u64 len = 0;

  u64 size() const {
    return inner!=nullptr ? len : (u64)b.size();
  }

  // Fills `buf` from position `pos`.
  void read_at(u64 pos, SliceMut<u8> buf) const {
    if( inner!=nullptr ) {
      // impl Input for Sub: pos.checked_add(buf.len() as u64).is_none_or(|e| e > self.len)
      u64 e = pos+(u64)buf.size();
      if( e<pos||e>len ) {
        fail("truncated .komla file");
      }
      inner->read_at(off+pos, buf);
      return;
    }
    // impl Input for &[u8]; usize::try_from(u64) cannot fail on 64-bit targets
    usize p = (usize)pos;
    usize e = p+buf.size();
    if( e<p||e>b.size() ) fail("truncated .komla file");
    copy(b.begin()+p, b.begin()+e, buf.begin());
  }
};
