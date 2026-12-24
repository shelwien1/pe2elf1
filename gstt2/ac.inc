// ac.inc - the binary arithmetic coder of a lane: 32-bit interval [x1,x2],
// 16-bit probabilities, whole bytes, no carries.  One multiplication a bit
// and no division, so the same code runs in an OpenCL work-item.

struct Encoder {
  std::vector<byte>* out = 0;
  uint x1 = 0, x2 = ~0u;
  void Start(std::vector<byte>* o) { out = o; x1 = 0; x2 = ~0u; }
  // p1: P(bit=1) in 1/65536, 1..65535
  INLINE void Code(int bit, uint p1) {
    const uint xm = x1+uint((qword(x2-x1)*p1)>>16);
    if( bit ) x2 = xm; else x1 = xm+1;
    while( ((x1^x2)>>24)==0 ) { out->push_back(byte(x2>>24)); x1 <<= 8; x2 = (x2<<8)|255; }
  }
  // the fewest bytes that keep the decoder in [x1,x2]; it reads zeros past the end
  void Finish() {
    if( x1==0 ) return;
    for( int k = 1; k<=4; k++ ) {
      const uint m = k==4 ? 0 : (~0u>>(8*k));
      const qword v = (qword(x1)+m)&~qword(m);
      if( v<=x2 ) { for( int j = 0; j<k; j++ ) out->push_back(byte(v>>(24-8*j))); return; }
    }
  }
};

struct Decoder {
  const byte* p = 0;
  const byte* e = 0;
  uint x1 = 0, x2 = ~0u, x = 0;
  INLINE uint Get() { return p<e ? *p++ : 0; }
  void Start(const byte* a, const byte* z) { p = a; e = z; x1 = 0; x2 = ~0u; x = 0; for( int k = 0; k<4; k++ ) x = (x<<8)|Get(); }
  INLINE int Code(uint p1) {
    const uint xm = x1+uint((qword(x2-x1)*p1)>>16);
    const int bit = x<=xm;
    if( bit ) x2 = xm; else x1 = xm+1;
    while( ((x1^x2)>>24)==0 ) { x1 <<= 8; x2 = (x2<<8)|255; x = (x<<8)|Get(); }
    return bit;
  }
};

// An adaptive bit for the headers and the weights: 16-bit probability, rate
// 1/(n+1.5) down to 1/2^lim.
struct ABit {
  uint p = 32768, n = 0;
  INLINE void Upd(int bit) {
    const int d = n<255 ? int(131072/(2*n+3)) : 256, t = bit ? 65536 : 0;
    p = uint(std::min(65535-31, std::max(32, int(p)+int(((long long)(t-int(p))*d)>>16))));
    if( n<255 ) n++;
  }
};
struct BitIO {                       // one interface for writing and reading
  Encoder* e = 0;
  Decoder* d = 0;
  int Bit(ABit& b, int bit) { if( e ) e->Code(bit, b.p); else bit = d->Code(b.p); b.Upd(bit); return bit; }
  int Raw(int bit) { if( e ) e->Code(bit, 32768); else bit = d->Code(32768); return bit; }
  uint Raws(uint v, int n) { uint r = 0; for( int k = n-1; k>=0; k-- ) r = 2*r+Raw((v>>k)&1); return r; }
};
