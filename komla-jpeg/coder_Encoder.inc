// coder: struct Encoder, included by komla-jpeg.cpp inside namespace kj.

struct Encoder : BitCoder<Encoder> {
  u64 low = 0;
  u32 range = 0xFFFFFFFFu;
  u8 cache = 0;
  u64 cache_size = 1;
  Vec<u8> out{};

  static Encoder new_() {
    return Encoder{{}, 0, 0xFFFFFFFFu, 0, 1, Vec<u8>{}};
  }

  inline void shift_low() {
    if( (u32)this->low<0xFF000000u||(this->low>>32)!=0 ) {
      u8 carry = (u8)(this->low>>32);
      u8 temp = this->cache;
      for(;; ) {
        this->out.push_back((u8)(temp+carry));
        temp = 0xFF;
        this->cache_size -= 1;
        if( this->cache_size==0 ) {
          break;
        }
      }
      this->cache = (u8)((this->low>>24)&0xFF);
    }
    this->cache_size += 1;
    this->low = (this->low&0x00FFFFFFull)<<8;
  }

  Vec<u8> finish() {
    for( int k = 0; k<5; k++ ) {
      this->shift_low();
    }
    // The first byte is always 0 by construction; the decoder skips it.
    this->out.erase(this->out.begin());
    return move(this->out);
  }

  // BitCoder::code
  inline u32 code(u32 bit, u32 p1) {
    // debug_assert!(p1 > 0 && p1 < 65536);
    u32 bound = (this->range>>16)*p1;
    if( bit!=0 ) {
      this->range = bound;
    } else {
      this->low += (u64)bound;
      this->range -= bound;
    }
    while( this->range<RC_TOP ) {
      this->range <<= 8;
      this->shift_low();
    }
    return bit;
  }
};
