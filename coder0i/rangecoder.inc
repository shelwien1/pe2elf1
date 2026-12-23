// -------------------------------------------------------------
// rangecoder.inc -- the binary range coder of coder0/sh_v2f.inc: 32-bit low with
// a separate carry, output bit by bit.  Same code words; the one change is that
// low and carry are two variables with an explicit carry instead of the two
// halves of a 64-bit union, which held on little-endian machines only.
// -------------------------------------------------------------

struct Rangecoder {
  FILE* f;
  bool  dec;
  uint  past;    // decoder: bytes read past the end of the input (the encoder leaves out trailing 1 bits)
  u32   low;     // decoder: the code
  u32   Carry, FFNum, Cache, range, bits;

  byte get() { const int c = getc( f ); if( c==EOF ) past++; return byte( c ); }

  void inpbit() {
    bits <<= 1;
    if( !(bits >> 31) ) bits = 0xFF000000u + get();
    low = low*2 + ((bits >> 7) & 1);
  }
  void outbit( u32 c ) {
    bits = bits*2 + (c & 1);
    if( !(bits >> 31) ) { putc( byte( bits ), f ); bits = 0xFF000000u; }
  }

  void Start( FILE* F, bool decode ) {
    f = F; dec = decode; past = 0;
    low = Carry = FFNum = 0; range = 0x80000000u; Cache = 0xC0000000u; bits = 0xFF000000u;
    if( dec ) { bits = 0; for( int i=0; i<31; i++ ) inpbit(); }
  }

  void FinishEncode() {
    // Carry=0: cache   .. FF x FFNum .. low
    // Carry=1: cache+1 .. 00 x FFNum .. low
    u64 l = low, mask = 1; const u64 high = l + range;
    int n = 32;                      // the bits of low that have to be written
    for( int i=0; i<32; i++ ) { if( (l | mask) < high ) l |= mask, n--; mask = mask*2 + 1; }
    low = u32( l );
    if( !(Cache >> 31) && (n!=0 || (Cache ^ Carry)!=1) ) outbit( Cache ^ Carry );
    // the pending bits are 1s too: left out, but for a long run (a file that ends in
    // FF bytes), which the decoder would take for a truncated input
    if( n==0 && Carry==0 && FFNum<64 ) FFNum = 0;
    for( ; FFNum!=0; FFNum-- ) outbit( Carry ^ 1 );
    for( ; n>0; n-- ) { outbit( low >> 31 ); low <<= 1; }
    while( bits>>24 != 0xFF ) outbit( 1 );
  }

  void ShiftLow() {
    if( !(low >> 31) || Carry ) {
      if( !(Cache >> 31) ) outbit( Cache ^ Carry );
      for( ; FFNum!=0; FFNum-- ) outbit( Carry ^ 1 );
      Cache = 2*(Cache & 0xFF000000u) + (low >> 31);
      Carry = 0;
    } else FFNum++;
    low <<= 1;
  }

  // one binary symbol; freq of SCALE is the share of bit 0
  uint Code( uint freq, uint bit ) {
    const u32 split = range - u32( (u64( SCALE - freq )*range) >> SCALElog );   // = ceil( freq*range/SCALE )
    if( dec ) bit = low >= split;
    if( bit ) {
      if( dec ) low -= split; else { low += split; Carry += low < split; }
      range -= split;
    } else range = split;
    while( !(range >> 31) ) { range <<= 1; if( dec ) inpbit(); else ShiftLow(); }
    return bit;
  }
};
