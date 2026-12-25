// ac.inc - the binary range coder of a lane: 32-bit range, 64-bit low with
// carries, 16-bit probabilities, whole bytes.  A decision takes one
// multiplication (its upper half, so nothing of the range is lost) and moves
// at most two bytes: the range is 2^24 or more before it, and at least 2^8
// after.  A byte is due every 8 decisions (noise) to 170 (a bitmap), so a
// branch for that is mostly right, and the next decision need not wait for
// the shift.  The device has the same in bank_cl.inc.  A stream ends without
// the 0xFF bytes that it could end with: the decoder reads 0xFF past the end.

struct Encoder {
  std::vector<byte>* out = 0;
  qword low = 0, ffs = 0;              // ffs: bytes 0xFF after the last one, which wait for a carry too
  uint range = ~0u, carry = 0, cache = 0, skip = 5;        // cache: the last byte; skip: it is none at first, then low's upper half is 0
  void Start(std::vector<byte>* o) { *this = Encoder(); out = o; }
  // goes on from n bytes (with low's four zeros) that no carry will reach
  void Resume(std::vector<byte>* o, const byte* p, size_t n, qword l, uint r) {
    Start(o);
    low = l; range = r;
    const size_t z = std::min(n, size_t(4));
    skip -= uint(z);
    o->assign(p+z, p+n);
  }
  // p1: P(bit=1) in 1/65536, 1..65535; the 1 has the lower part
  INLINE void Code(int bit, uint p1) {
    const uint r = uint((qword(range)*p1)>>16);
    Add(r&(uint(bit)-1));
    range = bit ? r : range-r;
    Renorm();
  }
  // n equally likely bits, 0..8
  INLINE void Raw(uint v, int n) {
    range >>= n;
    Add(range*v);
    Renorm();
  }
  // the value of [low,low+range) that ends in the most 0xFF bytes, without those
  void Finish() {
    if( range==~0u ) return;           // nothing was coded
    const qword high = low+range;
    qword v = ~qword(0);
    if( high>low ) for( int k = 56;; k -= 8 ) { const qword m = high>>k<<k; if( m>low ) { v = m-1; break; } }
    Flush();
    for( int k = 56; k>=0; k -= 8 ) Put(byte(v>>k));
    while( out->size() && out->back()==255 ) out->pop_back();
  }
private:
  INLINE void Add(uint r) { low += r; carry |= uint(low<r); }
  INLINE void Renorm() { while( range<(1u<<24) ) { range <<= 8; Shift(); } }
  void Put(byte c) { if( skip ) skip--; else out->push_back(c); }
  void Flush() { Put(byte(cache+carry)); for( ; ffs; ffs-- ) Put(byte(255+carry)); }
  void Shift() {
    const uint c = uint(low>>56);
    low <<= 8;
    if( c==255 && !carry ) { ffs++; return; }
    Flush();
    cache = c; carry = 0;
  }
};

struct Decoder {
  const byte* p = 0;
  const byte* e = 0;
  uint range = ~0u, code = 0;
  INLINE uint Get() { return p<e ? *p++ : 255; }
  void Start(const byte* a, const byte* z) { p = a; e = z; range = ~0u; code = 0; for( int k = 0; k<4; k++ ) code = (code<<8)|Get(); }
  INLINE int Code(uint p1) {
    const uint r = uint((qword(range)*p1)>>16);
    const int bit = code<r;
    code -= r&(uint(bit)-1);
    range = bit ? r : range-r;
    Renorm();
    return bit;
  }
  INLINE uint Raw(int n) {
    range >>= n;
    const uint v = std::min(code/range, (1u<<n)-1);        // more: a corrupt stream
    code -= range*v;
    Renorm();
    return v;
  }
private:
  INLINE void Renorm() { while( range<(1u<<24) ) { range <<= 8; code = (code<<8)|Get(); } }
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
  // n equally likely bits, up to eight at a time
  uint Raws(uint v, int n) {
    uint r = 0;
    while( n>0 ) {
      const int k = std::min(n, 8);
      n -= k;
      uint x = (v>>n)&((1u<<k)-1);
      if( e ) e->Raw(x, k); else x = d->Raw(k);
      r = (r<<k)|x;
    }
    return r;
  }
};
