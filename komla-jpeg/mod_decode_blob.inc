// mod: decode_blob(), included by komla-jpeg.cpp inside namespace kj.

// Inverse of `encode_blob` for a blob of `n` bytes in a container nested `depth` deep.
Vec<u8> decode_blob(Slice<u8> c, usize n, u32 depth) {
  Option<u8> kind = c.empty() ? Option<u8>() : Option<u8>(c[0]);
  if( kind!=Option<u8>(BLOB_PICTURES)&&kind!=Option<u8>(BLOB_LITE) ) {
    return decode_bytes(c, n);
  }
  usize pos = 1;
  u64 count = get_varint(c, pos);
  if( count>(u64)c.size() ) {
    fail("corrupt .komla file");
  }
  // (gap, len, coded picture or earlier index): Result<&[u8], u64>
  Vec<Tuple<u64, u64, Result<Slice<u8>, u64> > > pics;
  u64 left = (u64)n;
  for( u64 it = 0; it<count; it++ ) {
    u64 gap = get_varint(c, pos);
    u64 len = get_varint(c, pos);
    u64 cl = get_varint(c, pos);
    // left.checked_sub(len)
    if( left<len ) fail("corrupt .komla file");
    left = left-len;
    Result<Slice<u8>, u64> pic;
    if( cl==0 ) {
      pic.err = get_varint(c, pos);
    } else {
      pic.is_ok = true;
      pic.ok = take(c, pos, cl);
    }
    pics.push_back({gap, len, pic});
  }
  Vec<u8> rest;
  if( kind==Option<u8>(BLOB_LITE) ) {
    rest = decode_lite(c.subspan(pos), (usize)left);
  } else {
    rest = decode_bytes(c.subspan(pos), (usize)left);
  }
  Vec<u8> out;
  out.reserve(n);
  usize at = 0;
  // where each picture went
  Vec<Pair<usize, u64> > done;
  done.reserve(pics.size());
  for( const auto& [gap, len, pic] : pics ) {
    // usize::try_from(gap).ok().filter(|&g| g <= rest.len() - at)
    if( gap>(u64)(rest.size()-at) ) fail("corrupt .komla file");
    usize g = (usize)gap;
    out.insert(out.end(), rest.begin()+at, rest.begin()+at+g);
    at += g;
    usize start = out.size();
    if( pic.is_ok ) {
      SliceInput pin(pic.ok);
      Sink sk(out);
      auto [m, crc_] = restore(pin, (u64)start, sk, depth+1);
      (void)crc_;
      if( m!=len ) {
        fail(damaged());
      }
    } else {
      u64 j = pic.err;
      // usize::try_from(j).ok().and_then(|j| done.get(j)).filter(|d| d.1 == len)
      if( j>=(u64)done.size()||done[(usize)j].second!=len ) fail("corrupt .komla file");
      usize s = done[(usize)j].first;
      u64 m = done[(usize)j].second;
      // out.extend_from_within(s..s + m as usize)
      usize old = out.size();
      out.resize(old+(usize)m);
      copy(out.begin()+s, out.begin()+s+(usize)m, out.begin()+old);
    }
    done.push_back({start, len});
  }
  out.insert(out.end(), rest.begin()+at, rest.end());
  return out;
}
