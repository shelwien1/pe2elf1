// bytecm: Lite::code_byte, included in the body of struct Lite (bytecm_Lite.inc).

template <class C> u8 code_byte(C& coder, u32 byte) {
  const Tables& t = *this->t;
  const Vec<u8>& h = this->hist;
  usize n = h.size();
  u32 v = 0;
  usize o = 0;
  for( usize k = 0; k<LITE_ORDERS.size(); k++ ) {
    usize ord = LITE_ORDERS[k];
    while( o<ord ) {
      o += 1;
      v = hash2(v+(u32)o, n>=o ? (u32)h[n-o] : 0);
    }
    this->hashes[k] = ord==0 ? 0 : hash2(v, (u32)ord*0x9E37);
  }
  this->m.next(h);
  Option<u32> expected = this->m.expected(h);
  u32 node = 1;
  for( usize i = 0; i<8; i++ ) {
    if( i==0||i==4 ) {
      u32 nib = i==0 ? 0 : (16|(node&15));
      for( usize k = 0; k<NLITE; k++ ) {
        this->tabs[k].set(k==0 ? nib : hash2(this->hashes[k], nib));
      }
    }
    usize slot = i<4 ? (usize)node
                             : (((usize)1<<(i-4))|((usize)node&(((usize)1<<(i-4))-1)));
    for( usize k = 0; k<NLITE; k++ ) {
      this->x[k] = t.stretch(this->tabs[k].p(slot));
    }
    auto [xm, mctx] = this->m.input(expected, i, node);
    this->x[NLITE] = xm;
    this->x[NLITE+1] = 256;
    i32 d = this->mix.mix(this->x, mctx*8+i, t);
    u32 p = clamp_p((t.squash(d)+this->apm.pp(d, (usize)node))>>1);
    u32 bit = coder.code((byte>>(7-i))&1, p);
    for( usize k = 0; k<NLITE; k++ ) {
      this->tabs[k].update(slot, bit, t.recip);
    }
    this->mix.update(this->x, bit);
    this->apm.update(bit);
    node = (node<<1)|bit;
  }
  u8 b = (u8)(node&255);
  if( expected.has_value()&&*expected!=(u32)b ) {
    this->m.len = 0;
  }
  this->hist.push_back(b);
  return b;
}
