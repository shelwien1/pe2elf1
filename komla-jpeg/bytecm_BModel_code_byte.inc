// bytecm: BModel::code_byte, included in the body of struct BModel (bytecm_BModel.inc).

template <class C> u8 code_byte(C& coder, u32 byte) {
  this->start_byte();
  const Tables& t = *this->t;
  usize c1 = this->hist.empty() ? 0 : (usize)this->hist.back();
  Option<u32> expected = this->m.expected(this->hist);
  u32 node = 1;
  for( usize i = 0; i<8; i++ ) {
    if( i==0||i==4 ) {
      u32 nib = i==0 ? 0 : (16|(node&15));
      this->set_nibble(nib);
    }
    usize slot = i<4 ? (usize)node
                             : (((usize)1<<(i-4))|((usize)node&(((usize)1<<(i-4))-1)));
    for( usize k = 0; k<NORD; k++ ) {
      this->x[k] = t.stretch(this->tabs[k].p(slot));
    }
    auto [xm, mctx] = this->m.input(expected, i, node);
    this->x[NORD] = xm;
    this->x[NORD+1] = 256;
    i32 d1 = this->mix.mix(this->x, (usize)node, t);
    i32 d2 = this->mix2.mix(this->x, mctx*8+i, t);
    Arr<i32, 3> y = {d1, d2, 256};
    i32 d = this->mf.mix(y, 0, t);
    u32 pa = this->apm.pp(d, c1*256+(usize)node);
    u32 pb = this->apm2.pp(d, ((usize)this->hashes[2]&0xFF)*256+(usize)node);
    u32 p = clamp_p((2*t.squash(d)+pa+pb)>>2);
    u32 bit = coder.code((byte>>(7-i))&1, p);
    for( usize k = 0; k<NORD; k++ ) {
      this->tabs[k].update(slot, bit, t.recip);
    }
    this->mix.update(this->x, bit);
    this->mix2.update(this->x, bit);
    this->mf.update(y, bit);
    this->apm.update(bit);
    this->apm2.update(bit);
    node = (node<<1)|bit;
  }
  u8 b = (u8)(node&255);
  if( expected.has_value() ) {
    if( *expected!=(u32)b ) {
      this->m.len = 0;
    }
  }
  if( bytecm_is_ascii_alphanumeric(b) ) {
    this->word = hash2(this->word, (u32)bytecm_to_ascii_lowercase(b));
  } else {
    this->word = 0;
  }
  this->hist.push_back(b);
  return b;
}
