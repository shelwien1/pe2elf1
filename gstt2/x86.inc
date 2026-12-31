// x86.inc - the x86 branch transform of a segment (mode flag MODE_X86).
//
// CALL/JMP rel32 (E8/E9 xx xx xx xx) and Jcc rel32 (0F 8x xx xx xx xx) carry
// an offset from the next instruction; calls to one function from different
// places have different offsets.  The transform replaces the offset with the
// target's position in the segment, so they become the same bytes, which the
// network and the match model can learn.
//
// Only offsets in the signed 25-bit range (top byte 00 or FF) are converted,
// modulo 2^25, so the converted value is in that range as well.  The scan
// goes forward, and after an opcode it always skips the 4 offset bytes,
// converted or not.  So the scan positions and the opcode bytes depend on no
// converted byte, each offset is touched by its own opcode only, and the
// range test answers the same before and after conversion: the decoder makes
// the same decisions, and the transform inverts exactly whatever the data is.

static INLINE int X86At(const byte* d, uint i, uint n) {   // offset at i+k, or 0 (i < n)
  if( n-i>=5 && (d[i]==0xE8 || d[i]==0xE9) ) return 1;
  if( n-i>=6 && d[i]==0x0F && (d[i+1]&0xF0)==0x80 ) return 2;
  return 0;
}
static INLINE bool X86Near(const byte* p) { return p[3]==0 || p[3]==0xFF; }

// dir 1: offsets -> targets; dir -1: back
static void X86Transform(byte* d, uint n, int dir) {
  for( uint i = 0; i<n; ) {
    const int k = X86At(d, i, n);
    if( !k ) { i++; continue; }
    byte* p = d+i+k;
    const uint next = i+k+4;
    i = next;
    if( !X86Near(p) ) continue;
    uint v = p[0]|(p[1]<<8)|(p[2]<<16)|(uint(p[3])<<24);
    v = dir>0 ? v+next : v-next;
    v = uint(int(v<<7)>>7);                 // sign-extend from bit 24
    p[0] = byte(v); p[1] = byte(v>>8); p[2] = byte(v>>16); p[3] = byte(v>>24);
  }
}

// x86 code: many branches to the same targets.  Calls to a function from
// many places are typical of code and very rare in other data; a target in
// the segment is not required, since a slice of a program calls outside it.
// Returns the number of branches whose target another branch shares if it
// decides for the transform, else 0.
static uint X86Detect(const byte* d, uint n) {
  std::vector<uint> t;
  for( uint i = 0; i<n; ) {
    const int k = X86At(d, i, n);
    if( !k ) { i++; continue; }
    const byte* p = d+i+k;
    i += k+4;
    if( !X86Near(p) ) continue;
    const int v = int(p[0]|(p[1]<<8)|(p[2]<<16)|(uint(p[3])<<24));
    t.push_back(i+uint(v));                    // i: the next instruction
  }
  std::sort(t.begin(), t.end());
  uint rep = 0;
  for( size_t a = 0, b; a<t.size(); a = b ) {
    for( b = a+1; b<t.size() && t[b]==t[a]; b++ ) {}
    if( b-a>1 ) rep += uint(b-a);
  }
  return rep>=32 && rep>=n/400 ? rep : 0;
}
