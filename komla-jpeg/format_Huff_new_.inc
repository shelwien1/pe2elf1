// format: Huff::new_, included in the body of struct Huff (format_Huff.inc).

static Huff new_(Arr<u8, 17> counts, Slice<u8> syms) {
  Huff h;
  h.syms = Vec<u8>(syms.begin(), syms.end());
  h.code.fill(0);
  h.len.fill(0);
  h.look = Vec<u16>((usize)1<<LOOK_BITS, 0);
  h.maxcode.fill(-1);
  h.valptr.fill(0);
  h.mincode.fill(0);
  u32 code = 0u;
  usize k = 0;
  for( usize l = 1; l<=16; l++ ) {
    h.valptr[l] = (i32)k;
    h.mincode[l] = (i32)code;
    for( u32 q = 0; q<(u32)counts[l]; q++ ) {
      if( code>=((u32)1<<l) ) {
        fail("invalid Huffman table");
      }
      usize s = (usize)h.syms[k];
      if( h.len[s]==0 ) {
        h.code[s] = (u16)code;
        h.len[s] = (u8)l;
      }
      if( (u32)l<=LOOK_BITS ) {
        u32 sh = LOOK_BITS-(u32)l;
        for( u32 j = (code<<sh); j<((code+1)<<sh); j++ ) {
          h.look[(usize)j] = (u16)(((u16)l<<8)|(u16)s);
        }
      }
      code += 1;
      k += 1;
    }
    if( counts[l]>0 ) {
      h.maxcode[l] = (i32)code-1;
    }
    if( code>=((u32)1<<l) ) {
      fail("invalid Huffman table");
    }
    code <<= 1;
  }
  h.maxcode[17] = Lim<i32>::max();
  return h;
}
