// mod: parse_fast(), included by komla-jpeg.cpp inside namespace kj.

FastContainer parse_fast(const Input& inp, u64 len, u64 pos, u32 depth) {
  Rd r{&inp, pos};
  u64 n = r.varint();
  u64 cl = r.varint();
  if( n>len ) {
    fail("corrupt .komla file");
  }
  Vec<u8> blob;
  {
    Vec<u8> cb = r.bytes(cl);
    blob = decode_blob(cb, (usize)n, depth);
  }
  u64 tl = r.varint();
  if( tl>len ) {
    fail("corrupt .komla file");
  }
  u8 kind = r.byte();
  cl = r.varint();
  u64 tpos = r.skip(cl);
  u64 sl = r.varint();
  if( sl>len+1024 ) {
    fail("corrupt .komla file");
  }
  Vec<u8> side = r.bytes(sl);
  usize ns = (usize)r.varint();
  if( ns==0||ns>256 ) {
    fail("corrupt stripe table");
  }
  Vec<Pair<u64, u64> > lens;
  lens.reserve(ns);
  for( usize i = 0; i<ns; i++ ) {
    // (r.varint()?, r.varint()?): left to right
    u64 a = r.varint();
    u64 b = r.varint();
    lens.push_back({a, b});
  }
  Vec<Tuple<u64, u64, u64> > stripes;
  stripes.reserve(ns);
  for( const auto& [a, b] : lens ) {
    // a.checked_add(b)
    u64 ab = a+b;
    if( ab<a ) fail("corrupt stripe table");
    u64 p = r.skip(ab);
    stripes.push_back({p, a, b});
  }
  FastContainer c;
  c.blob = move(blob);
  c.trailer = {kind, tpos, cl, tl};
  c.side = move(side);
  c.stripes = move(stripes);
  return c;
}
