// mod: get_side(), included by komla-jpeg.cpp inside namespace kj.

// A scan's side info written by `put_side`, with `ncps` encoder states of `ncomp` components.
Tuple<Side, u64, Vec<SeqState> > get_side(Slice<u8> b, usize& pos, usize limit, usize ncps, usize ncomp) {
  Side s{};
  u64 scan_len = get_varint(b, pos);
  if( scan_len>(u64)limit ) {
    fail("corrupt .komla file");
  }
  u64 n = get_varint(b, pos);
  {
    Slice<u8> t = take(b, pos, n);
    s.pads = Vec<u8>(t.begin(), t.end());
  }
  n = get_varint(b, pos);
  if( n>(u64)limit ) {
    fail("corrupt .komla file");
  }
  {
    Slice<u8> t = take(b, pos, n);
    s.garbage = Vec<u8>(t.begin(), t.end());
  }
  n = get_varint(b, pos);
  if( n>(u64)limit ) {
    fail("corrupt .komla file");
  }
  u64 last = 0;
  for( u64 i = 0; i<n; i++ ) {
    last += get_varint(b, pos);
    if( last>(u64)Lim<u32>::max() ) fail("corrupt .komla file");
    s.eob_flips.push_back((u32)last);
  }
  Vec<SeqState> cps;
  cps.reserve(ncps);
  u64 at = 0;
  for( usize i = 0; i<ncps; i++ ) {
    at += get_varint(b, pos);
    if( at>scan_len ) {
      fail("corrupt .komla file");
    }
    u64 nb = get_varint(b, pos);
    SeqState cp{};
    cp.bytes = at;
    cp.nbits = (u32)(nb&7);
    cp.bits = (u32)((nb>>3)&0x7F);
    cp.pred = {0, 0, 0, 0};
    for( usize j = 0; j<cp.pred.size()&&j<ncomp; j++ ) {
      cp.pred[j] = unzigzag(get_varint(b, pos));
    }
    cps.push_back(cp);
  }
  return {move(s), scan_len, move(cps)};
}
