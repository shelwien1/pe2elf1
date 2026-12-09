// coder: struct Decoder, included by komla-jpeg.cpp inside namespace kj.

struct Decoder : BitCoder<Decoder> {
  u32 code_ = 0;    // Rust field `code` (renamed: clashes with the method `code`)
  u32 range = 0xFFFFFFFFu;
  Slice<u8> data{};
  usize pos = 0;

  static Decoder new_(Slice<u8> data) {
    Decoder d{{}, 0, 0xFFFFFFFFu, data, 0};
    for( int k = 0; k<4; k++ ) {
      d.code_ = (d.code_<<8)|d.next_byte();
    }
    return d;
  }

  // True once the decoder has read well past the end of its input, which a valid stream
  // never does (the encoder flushes only a few bytes).
  bool overrun() const {
    return this->pos>this->data.size()+8;
  }

  inline u32 next_byte() {
    u8 b = this->pos<this->data.size() ? this->data[this->pos] : (u8)0;
    this->pos += 1;
    return (u32)b;
  }

  // BitCoder::code
  inline u32 code(u32 _bit, u32 p1) {
    (void)_bit;
    u32 bound = (this->range>>16)*p1;
    u32 bit;
    if( this->code_<bound ) {
      this->range = bound;
      bit = 1;
    } else {
      this->code_ -= bound;
      this->range -= bound;
      bit = 0;
    }
    while( this->range<RC_TOP ) {
      this->range <<= 8;
      this->code_ = (this->code_<<8)|this->next_byte();
    }
    return bit;
  }
};
