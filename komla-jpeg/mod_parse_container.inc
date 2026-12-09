// mod: parse_container(), included by komla-jpeg.cpp inside namespace kj.

Container parse_container(Slice<u8> b) {
  if( !is_container(b) ) {
    fail("not a Komla JPEG file");
  }
  if( b[5]!=VERSION ) {
    fail("unsupported Komla JPEG version "+to_string((u32)b[5]));
  }
  if( b.size()<=6 ) fail("truncated .komla file");
  u8 mode = b[6];
  usize pos = 7;
  // usize::try_from(u64) cannot fail on 64-bit targets
  usize len = (usize)get_varint(b, pos);
  u32 crc = mod_le32(take(b, pos, 4));
  Container c;
  c.mode = mode;
  c.len = len;
  c.crc = crc;
  switch( mode ) {
  case MODE_RAW:
  case MODE_CM:
    c.payload = b.subspan(pos);
    return c;
  case MODE_JPEG: {
    u64 n = get_varint(b, pos);
    u64 cl = get_varint(b, pos);
    if( n>(u64)len ) {
      fail("corrupt .komla file");
    }
    c.blob = decode(take(b, pos, cl), (usize)n);
    n = get_varint(b, pos);
    cl = get_varint(b, pos);
    if( n>(u64)len ) {
      fail("corrupt .komla file");
    }
    if( pos>=b.size() ) fail("truncated .komla file");
    u8 kind = b[pos];
    pos += 1;
    Slice<u8> tc = take(b, pos, cl);
    c.trailer = {kind, tc, (usize)n};
    u64 sl = get_varint(b, pos);
    c.side = take(b, pos, sl);
    usize ns = (usize)get_varint(b, pos);
    if( ns==0||ns>64 ) {
      fail("corrupt stripe table");
    }
    Vec<u64> lens;
    lens.reserve(ns);
    for( usize i = 0; i<ns-1; i++ ) {
      lens.push_back(get_varint(b, pos));
    }
    for( u64 l : lens ) {
      c.stripes.push_back(take(b, pos, l));
    }
    c.stripes.push_back(b.subspan(pos));
    return c;
  }
  default:
    fail("unknown Komla JPEG mode");
  }
}
