// A whole JPEG file in memory: from its bytes to the DCT coefficients and back,
// bit by bit.  For jpegdiff.
//
// The coefficients do not say everything about a file.  The rest is in
//
//   - the header stream: all bytes that are not entropy-coded data, in order.
//     Huffman and quantisation tables that can be told in short are (HTOK).
//   - the ways a scan can be written: see Scan.
//
// rebuild() makes the file of the three.  Whoever writes a file with it has to
// compare: damaged files and odd encoders come out differently.

enum {
  JMAX_BLOCKS = 6<<20,      // a frame bigger than this is not decoded
  JMAX_SCANS  = 1000,
};

static const byte zz_nat[64+16] = {
   0, 1, 8,16, 9, 2, 3,10,17,24,32,25,18,11, 4, 5,
  12,19,26,33,40,48,41,34,27,20,13, 6, 7,14,21,28,
  35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,
  58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63,
  63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63
};

// T.81 K.1, in natural order: what libjpeg makes its tables of.
static const byte std_quant[2][64] = {
 {16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55,
  14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
  18, 22, 37, 56, 68,109,103, 77, 24, 35, 55, 64, 81,104,113, 92,
  49, 64, 78, 87,103,121,120,101, 72, 92, 95, 98,112,100,103, 99},
 {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
  24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
  99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
  99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99} };

static void quality_table( uint which, uint q, word* t ) {
  uint i,v,s = q<50 ? 5000/q : 200-q*2;
  for( i=0; i<64; i++ ) { v = (std_quant[which][i]*s+50)/100; t[i] = word( v<1 ? 1 : v>255 ? 255 : v ); }
}

//=============================================================================
// Huffman tables.
//=============================================================================

struct Huff {
  uint f_ok,n;
  byte bits[17], val[256];
  word code[256]; byte size[256];         // by symbol
  word look[512];                         // size<<8 | symbol, of codes up to 9 bits
  int  maxcode[18], valoff[17];

  uint set( const byte* b16, const byte* v, uint nv ) {
    uint i,j,l,c,p;
    f_ok = 0; n = 0;
    bits[0] = 0;
    for( i=1; i<=16; i++ ) { bits[i] = b16[i-1]; n += bits[i]; }
    if( (n>256) || (n>nv) ) { n=0; return 0; }
    bzero( val ); memcpy( val, v, n );
    bzero( code ); bzero( size ); bzero( look );
    for( l=1,c=0,p=0; l<=16; l++, c*=2 ) {
      valoff[l] = int(p) - int(c);
      for( i=0; i<bits[l]; i++,p++,c++ ) {
        if( c>=(1u<<l) ) return 0;
        code[val[p]] = word(c); size[val[p]] = byte(l);
        if( l<=9 ) for( j=0; j<(1u<<(9-l)); j++ ) look[(c<<(9-l))+j] = word( l*256+val[p] );
      }
      maxcode[l] = bits[l] ? int(c)-1 : -1;
    }
    maxcode[17] = 0x7FFFFFFF;
    return f_ok = 1;
  }
};

// libjpeg's jpeg_gen_optimal_table(), whose choices among equals matter here.
// The symbol 256 reserves the code of all ones.
static uint huff_optimal( uint* freq, byte* bits16, byte* vals ) {
  uint bits[64], size[257]; int others[257];
  uint i,j,n; int c1,c2; uint v;
  bzero( bits ); bzero( size );
  for( i=0; i<257; i++ ) others[i] = -1;
  freq[256] = 1;
  while(1) {
    for( c1=-1,v=~0u,i=0; i<=256; i++ ) if( freq[i] && (freq[i]<=v) ) { v = freq[i]; c1 = int(i); }
    for( c2=-1,v=~0u,i=0; i<=256; i++ ) if( freq[i] && (freq[i]<=v) && (int(i)!=c1) ) { v = freq[i]; c2 = int(i); }
    if( c2<0 ) break;
    freq[c1] += freq[c2]; freq[c2] = 0;
    size[c1]++; while( others[c1]>=0 ) { c1 = others[c1]; size[c1]++; }
    others[c1] = c2;
    size[c2]++; while( others[c2]>=0 ) { c2 = others[c2]; size[c2]++; }
  }
  for( i=0; i<=256; i++ ) if( size[i] ) bits[size[i]<63 ? size[i] : 63]++;
  for( i=63; i>16; i-- ) while( bits[i]>0 ) {
    for( j=i-2; (j>0) && (bits[j]==0); j-- );
    bits[i] -= 2; bits[i-1]++; bits[j+1] += 2; bits[j]--;
  }
  for( i=16; (i>0) && (bits[i]==0); i-- );
  bits[i]--;
  for( i=1; i<=16; i++ ) bits16[i-1] = byte(bits[i]);
  for( n=0,i=1; i<=63; i++ ) for( j=0; j<256; j++ ) if( size[j]==i ) vals[n++] = byte(j);
  return n;
}

//=============================================================================
// Bits, in and out.
//=============================================================================

struct BitIn {
  const byte *p,*e;       // e: the marker that ends the data
  qword acc; int n;       // bits
  uint  f_over;           // read past the end
  void init( const byte* _p, const byte* _e ) { p=_p; e=_e; acc=0; n=0; f_over=0; }
  void fill( void ) {
    uint c;
    while( n<=48 ) {
      if( (p<e) && !((p[0]==0xFF) && (p+1<e) && (p[1]!=0)) ) { c = *p++; if( (c==0xFF) && (p<e) ) p++; }
      else { c = 0; f_over += 8; }
      acc = (acc<<8) | c; n += 8;
    }
  }
  uint peek( uint k ) { return uint( acc>>(n-int(k)) ) & ((1u<<k)-1); }
  uint get( uint k ) { uint r; if( k==0 ) return 0; if( n<int(k) ) fill(); r = peek(k); n -= int(k); return r; }
  uint over( void ) { return f_over>uint(n); }
  int  sym( const Huff& H ) {
    uint l,c;
    if( n<16 ) fill();
    c = H.look[peek(9)];
    if( c ) { n -= int(c>>8); return int(c&255); }
    for( l=10; l<=16; l++ ) {
      c = peek(l);
      if( int(c)<=H.maxcode[l] ) { n -= int(l); return H.val[(int(c)+H.valoff[l])&255]; }
    }
    return -1;
  }
};

struct Bytes : Vec<byte> {
  void put( uint c ) { add( byte(c) ); }
  void put( const byte* s, size_t l ) {
    if( n+l>cap ) grow( n+l );
    if( l ) memcpy( p+n, s, l );
    n += l;
  }
};

struct BitOut {
  Bytes* o; qword acc; int n;
  void init( Bytes* _o ) { o=_o; acc=0; n=0; }
  void put( uint v, uint k ) {
    acc = (acc<<k) | (v & ((qword(1)<<k)-1)); n += int(k);
    while( n>=8 ) { uint c = uint(acc>>(n-8))&255; n -= 8; o->put(c); if( c==255 ) o->put(0); }
  }
  void pad( uint bit ) { if( n&7 ) put( bit ? 0xFF : 0, uint(8-(n&7)) ); acc=0; n=0; }
};

//=============================================================================
// The QM coder of arithmetic-coded files, libjpeg's (jcarith.c, jdarith.c).
//=============================================================================

#define QM(qe,nm,sw,nl) ((qe<<16)|(nm<<8)|(sw<<7)|nl)
static const uint qm_tab[113] = {
  QM(0x5a1d,1,1,1),    QM(0x2586,2,0,14),   QM(0x1114,3,0,16),   QM(0x080b,4,0,18),   QM(0x03d8,5,0,20),
  QM(0x01da,6,0,23),   QM(0x00e5,7,0,25),   QM(0x006f,8,0,28),   QM(0x0036,9,0,30),   QM(0x001a,10,0,33),
  QM(0x000d,11,0,35),  QM(0x0006,12,0,9),   QM(0x0003,13,0,10),  QM(0x0001,13,0,12),  QM(0x5a7f,15,1,15),
  QM(0x3f25,16,0,36),  QM(0x2cf2,17,0,38),  QM(0x207c,18,0,39),  QM(0x17b9,19,0,40),  QM(0x1182,20,0,42),
  QM(0x0cef,21,0,43),  QM(0x09a1,22,0,45),  QM(0x072f,23,0,46),  QM(0x055c,24,0,48),  QM(0x0406,25,0,49),
  QM(0x0303,26,0,51),  QM(0x0240,27,0,52),  QM(0x01b1,28,0,54),  QM(0x0144,29,0,56),  QM(0x00f5,30,0,57),
  QM(0x00b7,31,0,59),  QM(0x008a,32,0,60),  QM(0x0068,33,0,62),  QM(0x004e,34,0,63),  QM(0x003b,35,0,32),
  QM(0x002c,9,0,33),   QM(0x5ae1,37,1,37),  QM(0x484c,38,0,64),  QM(0x3a0d,39,0,65),  QM(0x2ef1,40,0,67),
  QM(0x261f,41,0,68),  QM(0x1f33,42,0,69),  QM(0x19a8,43,0,70),  QM(0x1518,44,0,72),  QM(0x1177,45,0,73),
  QM(0x0e74,46,0,74),  QM(0x0bfb,47,0,75),  QM(0x09f8,48,0,77),  QM(0x0861,49,0,78),  QM(0x0706,50,0,79),
  QM(0x05cd,51,0,48),  QM(0x04de,52,0,50),  QM(0x040f,53,0,50),  QM(0x0363,54,0,51),  QM(0x02d4,55,0,52),
  QM(0x025c,56,0,53),  QM(0x01f8,57,0,54),  QM(0x01a4,58,0,55),  QM(0x0160,59,0,56),  QM(0x0125,60,0,57),
  QM(0x00f6,61,0,58),  QM(0x00cb,62,0,59),  QM(0x00ab,63,0,61),  QM(0x008f,32,0,61),  QM(0x5b12,65,1,65),
  QM(0x4d04,66,0,80),  QM(0x412c,67,0,81),  QM(0x37d8,68,0,82),  QM(0x2fe8,69,0,83),  QM(0x293c,70,0,84),
  QM(0x2379,71,0,86),  QM(0x1edf,72,0,87),  QM(0x1aa9,73,0,87),  QM(0x174e,74,0,72),  QM(0x1424,75,0,72),
  QM(0x119c,76,0,74),  QM(0x0f6b,77,0,74),  QM(0x0d51,78,0,75),  QM(0x0bb6,79,0,77),  QM(0x0a40,48,0,77),
  QM(0x5832,81,1,80),  QM(0x4d1c,82,0,88),  QM(0x438e,83,0,89),  QM(0x3bdd,84,0,90),  QM(0x34ee,85,0,91),
  QM(0x2eae,86,0,92),  QM(0x299a,87,0,93),  QM(0x2516,71,0,86),  QM(0x5570,89,1,88),  QM(0x4ca9,90,0,95),
  QM(0x44d9,91,0,96),  QM(0x3e22,92,0,97),  QM(0x3824,93,0,99),  QM(0x32b4,94,0,99),  QM(0x2e17,86,0,93),
  QM(0x56a8,96,1,95),  QM(0x4f46,97,0,101), QM(0x47e5,98,0,102), QM(0x41cf,99,0,103), QM(0x3c3d,100,0,104),
  QM(0x375e,93,0,99),  QM(0x5231,102,0,105), QM(0x4c0f,103,0,106), QM(0x4639,104,0,107), QM(0x415e,99,0,103),
  QM(0x5627,106,1,105), QM(0x50e7,107,0,108), QM(0x4b85,103,0,109), QM(0x5597,109,0,110), QM(0x504f,107,0,111),
  QM(0x5a10,111,1,110), QM(0x5522,109,0,112), QM(0x59eb,111,1,112),
};
#undef QM

struct QMcoder {
  uint a,c; int ct;
  // decoder
  uint f_dec, over; const byte *p,*e;
  // encoder: bytes held back because of a carry
  Bytes* o; int buffer; uint sc,zc;

  void init_dec( const byte* _p, const byte* _e ) { f_dec=1; p=_p; e=_e; over=0; restart(); }
  void init_enc( Bytes* _o ) { f_dec=0; o=_o; restart(); }
  void restart( void ) {
    c = 0;
    if( f_dec ) { a=0; ct=-16; } else { a=0x10000; ct=11; sc=0; zc=0; buffer=-1; }
  }
  uint in( void ) {
    uint x;
    if( (p>=e) || ((p[0]==0xFF) && (p+1<e) && (p[1]!=0)) ) { over++; return 0; }
    x = *p++; if( (x==0xFF) && (p<e) ) p++;
    return x;
  }
  void out( uint x ) { o->put(x); if( x==255 ) o->put(0); }
  void zeros( void ) { for( ; zc; zc-- ) o->put(0); }
  void carry( void ) {
    if( buffer>=0 ) { zeros(); out( uint(buffer+1) ); }
    zc += sc; sc = 0;
  }
  void no_carry( void ) {
    if( buffer==0 ) zc++; else if( buffer>=0 ) { zeros(); out( uint(buffer) ); }
    if( sc ) { zeros(); for( ; sc; sc-- ) out(255); }
  }

  // A decision: v if this encodes, and what it was if it decodes.
  uint code( byte* st, uint v ) {
    uint sv = *st, q = qm_tab[sv&127], qe = q>>16, t;
    byte nl = byte(q), nm = byte((q>>8)&127);
    if( f_dec ) {
      while( a<0x8000 ) {
        if( --ct<0 ) {
          c = (c<<8) | in();
          if( (ct+=8)<0 ) if( ++ct==0 ) a = 0x8000;
        }
        a <<= 1;
      }
      a -= qe; t = a<<ct; v = sv>>7;
      if( c>=t ) {
        c -= t;
        if( a<qe ) *st = byte( (sv&128)^nm ); else { *st = byte( (sv&128)^nl ); v ^= 1; }
        a = qe;
      } else if( a<0x8000 ) {
        if( a<qe ) { *st = byte( (sv&128)^nl ); v ^= 1; } else *st = byte( (sv&128)^nm );
      }
      return v;
    }
    a -= qe;
    if( v!=(sv>>7) ) {
      if( a>=qe ) { c += a; a = qe; }
      *st = byte( (sv&128)^nl );
    } else {
      if( a>=0x8000 ) return v;
      if( a<qe ) { c += a; a = qe; }
      *st = byte( (sv&128)^nm );
    }
    do {
      a <<= 1; c <<= 1;
      if( --ct==0 ) {
        t = c>>19;
        if( t>0xFF ) { carry(); buffer = int(t&255); }
        else if( t==0xFF ) sc++;
        else { no_carry(); buffer = int(t); }
        c &= 0x7FFFF; ct += 8;
      }
    } while( a<0x8000 );
    return v;
  }
  void finish( void ) {
    uint t = (a-1+c) & 0xFFFF0000;
    c = t<c ? t+0x8000 : t;
    c <<= ct;
    if( c & 0xF8000000 ) carry(); else no_carry();
    if( c & 0x7FFF800 ) {
      zeros(); out( (c>>19)&255 );
      if( c & 0x7F800 ) out( (c>>11)&255 );
    }
  }
};

//=============================================================================
// Frame, scans, coefficients.
//=============================================================================

struct Comp {
  uint   id,h,v,tq;
  uint   w8,h8;           // blocks there are pixels in
  uint   bw,bh;           // and up to whole MCUs, which is how they are stored
  short* p;               // coefficients, of 64 in natural order
  byte*  cov;             // for a block: 1 if a scan has its DC, 2 AC
  word   q[64];           // natural order
  uint   q_ok;
};

struct Scan {
  uint nc,c[4],td[4],ta[4],ss,se,ah,al;
  uint ri;                // restart interval
  // The ways to write it, all libjpeg's unless said otherwise:
  uint pad;               // bit that fills the last byte (1)
  uint eobmax;            // the longest run of EOBs is under 2<<this (14)
  uint stop;              // MCUs there are data for (~0: all)
  uint rst;               // a restart marker follows the last one too (0)
  uint def( void ) const { return (pad==1) && (eobmax==14) && (stop==~0u) && (rst==0); }
};

struct Frame {
  uint f_ok, w,h,prec,nc,f_prog,f_arith;
  uint maxh,maxv,mcux,mcuy;
  uint f_ycck;            // of 4 components: as libjpeg sees it, by the Adobe marker
  Comp c[4];

  void clear( void ) { bzero( *this ); }
  void done( void ) { uint i; for( i=0; i<4; i++ ) { free( c[i].p ); free( c[i].cov ); } clear(); }

  // Of the fields above to the geometry, and the memory for it.
  uint setup( void ) {
    uint i; qword n=0;
    f_ok = 0;
    if( (w==0) || (h==0) || (nc<1) || (nc>4) || (w>65535) || (h>65535) ) return 0;
    maxh = maxv = 1;
    for( i=0; i<nc; i++ ) {
      if( (c[i].h<1) || (c[i].h>4) || (c[i].v<1) || (c[i].v>4) || (c[i].tq>3) ) return 0;
      if( c[i].h>maxh ) maxh = c[i].h;
      if( c[i].v>maxv ) maxv = c[i].v;
    }
    mcux = (w+maxh*8-1)/(maxh*8); mcuy = (h+maxv*8-1)/(maxv*8);
    for( i=0; i<nc; i++ ) {
      Comp& C = c[i];
      C.w8 = (w*C.h+maxh*8-1)/(maxh*8); C.h8 = (h*C.v+maxv*8-1)/(maxv*8);
      C.bw = mcux*C.h; C.bh = mcuy*C.v;
      n += qword(C.bw)*C.bh;
    }
    if( n>JMAX_BLOCKS ) return 0;
    for( i=0; i<nc; i++ ) {
      Comp& C = c[i];
      C.p   = (short*)calloc( size_t(C.bw)*C.bh, 64*sizeof(short) );
      C.cov = (byte*)calloc( C.bw, C.bh );
      if( (C.p==0) || (C.cov==0) ) out_of_memory();
    }
    return f_ok = 1;
  }

  uint sof( uint m, const byte* s, uint l ) {
    uint i;
    if( l<6 ) return 0;
    prec = s[0]; h = s[1]*256+s[2]; w = s[3]*256+s[4]; nc = s[5];
    f_prog = (m&3)==2; f_arith = m>=0xC8;
    if( (nc<1) || (nc>4) || (l!=6+nc*3) || (prec<8) || (prec>12) ) return 0;
    for( i=0; i<nc; i++ ) {
      c[i].id = s[6+i*3]; c[i].h = s[7+i*3]>>4; c[i].v = s[7+i*3]&15; c[i].tq = s[8+i*3];
    }
    return setup();
  }

  uint mcus( const Scan& S ) const {
    return S.nc==1 ? c[S.c[0]].w8*c[S.c[0]].h8 : mcux*mcuy;
  }

  // Mark what the scan has data for.
  void cover( const Scan& S ) {
    uint i,x,y,m,f; uint n = mcus(S); if( S.stop<n ) n = S.stop;
    f = (S.ss==0 ? 1 : 0) | (S.se>0 ? 2 : 0);
    for( i=0; i<S.nc; i++ ) {
      Comp& C = c[S.c[i]];
      if( S.nc==1 ) { for( m=0; m<n; m++ ) C.cov[m/C.w8*C.bw+m%C.w8] |= f; continue; }
      for( m=0; m<n; m++ ) for( y=0; y<C.v; y++ ) for( x=0; x<C.h; x++ )
        C.cov[(m/mcux*C.v+y)*C.bw+m%mcux*C.h+x] |= f;
    }
  }
};

// What the marker segments have set.
struct Tables {
  word q[4][64]; uint q_ok[4];
  Huff dc[4],ac[4];
  uint ri, adobe;         // 1+the transform in the Adobe marker
  byte dcL[16],dcU[16],acK[16];
  void init( void ) {
    uint i; const byte* s;
    bzero( *this );
    for( i=0; i<16; i++ ) { dcU[i]=1; acK[i]=5; }
    for( i=0; i<4; i++ ) { s = jstd_huff( i<2, i&1 ); (i<2 ? dc : ac)[i&1].set( s, s+16, 256 ); }   // as in Motion JPEG
  }

  // Segment m of l bytes at s (without marker and length).  0 if it is not good.
  uint seg( uint m, const byte* s, uint l ) {
    uint i,j,n;
    switch( m ) {
    case 0xDB:
      while( l ) {
        i = s[0]; n = i>>4 ? 128 : 64;
        if( (i>0x1F) || ((i&15)>3) || (l<n+1) ) return 0;
        for( j=0; j<64; j++ ) q[i&3][zz_nat[j]] = word( n==64 ? s[1+j] : s[1+j*2]*256+s[2+j*2] );
        q_ok[i&3] = 1; s += n+1; l -= n+1;
      }
      return 1;
    case 0xC4:
      while( l ) {
        if( (l<17) || (s[0]>0x1F) || ((s[0]&15)>3) ) return 0;
        Huff& H = (s[0]>>4 ? ac : dc)[s[0]&3];
        H.set( s+1, s+17, l-17 );
        for( n=0,j=1; j<=16; j++ ) n += s[j];
        if( n>l-17 ) return 0;
        s += 17+n; l -= 17+n;
      }
      return 1;
    case 0xEE:
      if( (l>=12) && (memcmp( s, "Adobe", 5 )==0) ) adobe = 1+s[11];
      return 1;
    case 0xDD:
      if( l!=2 ) return 0;
      ri = s[0]*256+s[1];
      return 1;
    case 0xCC:
      if( l&1 ) return 0;
      for( ; l; l-=2,s+=2 ) {
        i = s[0]&15;
        if( s[0]>0x1F ) return 0;
        if( s[0]>>4 ) { if( (s[1]<1) || (s[1]>63) ) return 0; acK[i] = s[1]; }
        else { if( (s[1]&15)>(s[1]>>4) ) return 0; dcL[i] = s[1]&15; dcU[i] = s[1]>>4; }
      }
      return 1;
    }
    return 1;
  }
};

// The parameters of a scan from its SOS segment.
static uint read_sos( Frame& F, const Tables& T, const byte* s, uint l, Scan& S ) {
  uint i,j,k,n=0;
  bzero( S );
  if( !F.f_ok || (l<1) || (s[0]<1) || (s[0]>4) || (l!=s[0]*2+4u) ) return 0;
  F.f_ycck = (F.nc==4) && (T.adobe>1);
  S.nc = s[0]; S.ri = T.ri; S.pad = 1; S.eobmax = 14; S.stop = ~0u;
  for( i=0; i<S.nc; i++ ) {
    // (one that the scan has already is not meant again, if there is another with the id)
    for( j=0; j<F.nc; j++ ) {
      if( F.c[j].id!=s[1+i*2] ) continue;
      for( k=0; (k<i) && (S.c[k]!=j); k++ ) {}
      if( k==i ) break;
    }
    if( j==F.nc ) return 0;
    S.c[i] = j; S.td[i] = s[2+i*2]>>4; S.ta[i] = s[2+i*2]&15;
    if( (F.f_arith==0) && ((S.td[i]>3) || (S.ta[i]>3)) ) return 0;
    n += F.c[S.c[i]].h*F.c[S.c[i]].v;
  }
  s += 1+S.nc*2;
  S.ss = s[0]; S.se = s[1]; S.ah = s[2]>>4; S.al = s[2]&15;
  if( F.f_prog ) {
    if( (S.se>63) || (S.ss>S.se) || (S.al>13) || (S.ah && (S.ah!=S.al+1)) ) return 0;
    if( S.ss==0 ? S.se!=0 : S.nc!=1 ) return 0;
  } else {
    S.ss = 0; S.se = 63; S.ah = S.al = 0;
  }
  if( (S.nc>1) && (n>16) ) return 0;
  // The quantisation table of a component is the one there is at its first scan.
  for( i=0; i<S.nc; i++ ) {
    Comp& C = F.c[S.c[i]];
    if( C.q_ok || !T.q_ok[C.tq] ) continue;
    memcpy( C.q, T.q[C.tq], sizeof(C.q) ); C.q_ok = 1;
  }
  return 1;
}

static uint nbits( uint v ) { return v ? 32-uint(__builtin_clz(v)) : 0; }
static int  absi( int x ) { return x<0 ? -x : x; }
static int  shr( int x, uint n ) { return x>>n; }                    // (rounds down)

// The coder of one scan's entropy-coded data, any kind of it.  One of these is
// set: BitIn or QMcoder to decode, BitOut or QMcoder to encode, freq to count
// the symbols that encoding would take.
struct ScanCoder {
  Frame* F; const Tables* T; const Scan* S;
  uint   f_dec, f_dead;
  BitIn  I; BitOut O; QMcoder Q;
  uint   (*freq)[257];              // [td, 4+ta]
  int    last[4]; uint cx[4];       // DC of the components before, and its context
  uint   eobrun, eobcap;
  Bytes  bits;                      // correction bits of the blocks in it
  byte   dcst[16][64], acst[16][256];

  void put_sym( uint t, uint s ) {  // t: table, 4 and up AC
    if( freq ) { freq[t][s]++; return; }
    const Huff& H = t<4 ? T->dc[t] : T->ac[t-4];
    if( H.size[s]==0 ) f_dead = 1;  // the table is not for this data
    O.put( H.code[s], H.size[s] );
  }
  void put( uint v, uint n ) { if( freq==0 ) O.put( v, n ); }
  static int extend( uint v, uint n ) { return n && (v<(1u<<(n-1))) ? int(v)-int((1u<<n)-1) : int(v); }

  // --- Huffman, decoding.

  uint h_dc( const Huff& H, uint i ) {
    int s = I.sym( H );
    if( (s<0) || (s>15) ) return 0;
    last[i] = short( last[i]+extend( I.get( uint(s) ), uint(s) ) );
    return 1;
  }
  uint h_seq( short* b, uint i ) {
    uint k,r,s; int x;
    if( !h_dc( T->dc[S->td[i]], i ) ) return 0;
    b[0] = short(last[i]);
    const Huff& H = T->ac[S->ta[i]];
    for( k=1; k<64; k++ ) {
      x = I.sym( H ); if( x<0 ) return 0;
      r = uint(x)>>4; s = uint(x)&15;
      if( s==0 ) { if( r<15 ) break; k += 15; if( k>63 ) return 0; continue; }
      k += r; if( k>63 ) return 0;
      b[zz_nat[k]] = short( extend( I.get(s), s ) );
    }
    return 1;
  }
  uint h_first( short* b ) {
    uint k,r,s; int x;
    if( eobrun ) { eobrun--; return 1; }
    const Huff& H = T->ac[S->ta[0]];
    for( k=S->ss; k<=S->se; k++ ) {
      x = I.sym( H ); if( x<0 ) return 0;
      r = uint(x)>>4; s = uint(x)&15;
      if( s==0 ) {
        if( r==15 ) { k += 15; continue; }
        eobrun = (1u<<r)-1 + I.get(r);
        break;
      }
      k += r; if( k>S->se ) return 0;
      b[zz_nat[k]] = short( extend( I.get(s), s )*(1<<S->al) );
    }
    return 1;
  }
  uint h_refine( short* b ) {
    uint k = S->ss, r,s; int x, p1 = 1<<S->al, v;
    const Huff& H = T->ac[S->ta[0]];
    if( eobrun==0 ) for( ; k<=S->se; k++ ) {
      x = I.sym( H ); if( x<0 ) return 0;
      r = uint(x)>>4; s = uint(x)&15; v = 0;
      if( s ) { if( s!=1 ) return 0; v = I.get(1) ? p1 : -p1; }
      else if( r<15 ) { eobrun = (1u<<r) + I.get(r); break; }
      for( ; k<=S->se; k++ ) {
        short& c = b[zz_nat[k]];
        if( c ) { if( I.get(1) && ((absi(c)&p1)==0) ) c = short( c<0 ? c-p1 : c+p1 ); }
        else { if( r==0 ) break; r--; }
      }
      if( v ) { if( k>S->se ) return 0; b[zz_nat[k]] = short(v); }
    }
    if( eobrun ) {
      for( ; k<=S->se; k++ ) {
        short& c = b[zz_nat[k]];
        if( c && I.get(1) && ((absi(c)&p1)==0) ) c = short( c<0 ? c-p1 : c+p1 );
      }
      eobrun--;
    }
    return 1;
  }

  // --- Huffman, encoding.

  void e_dc( uint t, uint i, int v ) {
    int d = v-last[i]; uint n = nbits( uint(absi(d)) );
    last[i] = v;
    if( n>15 ) { f_dead = 1; return; }
    put_sym( t, n ); put( uint(d<0 ? d-1 : d), n );
  }
  void e_ac( uint t, uint r, int v, uint a ) {
    uint n = nbits(a);
    for( ; r>15; r-=16 ) put_sym( t, 0xF0 );
    if( n>15 ) { f_dead = 1; return; }
    put_sym( t, r*16+n ); put( v<0 ? ~a : a, n );
  }
  void e_seq( const short* b, uint i ) {
    uint k,r=0,t = 4+S->ta[i]; int v;
    e_dc( S->td[i], i, b[0] );
    for( k=1; k<64; k++ ) {
      v = b[zz_nat[k]];
      if( v==0 ) r++; else { e_ac( t, r, v, uint(absi(v)) ); r=0; }
    }
    if( r ) put_sym( t, 0 );
  }
  void e_eobrun( void ) {
    uint n;
    if( eobrun ) {
      n = nbits(eobrun)-1;
      put_sym( 4+S->ta[0], n*16 ); put( eobrun, n );
      eobrun = 0;
    }
    e_bits( 0 );
  }
  void e_bits( size_t from ) { size_t i; for( i=from; i<bits.n; i++ ) put( bits.p[i], 1 ); bits.n = from; }
  void e_first( const short* b ) {
    uint k,r=0,a; int v;
    for( k=S->ss; k<=S->se; k++ ) {
      v = b[zz_nat[k]]; a = uint(absi(v))>>S->al;
      if( a==0 ) { r++; continue; }
      e_eobrun();
      e_ac( 4+S->ta[0], r, v, a ); r=0;
    }
    if( r ) if( ++eobrun==eobcap ) e_eobrun();
  }
  void e_refine( const short* b ) {
    uint k,r=0,a,eob=0; size_t br;
    for( k=S->ss; k<=S->se; k++ ) if( uint(absi(b[zz_nat[k]]))>>S->al==1 ) eob = k;
    br = bits.n;
    for( k=S->ss; k<=S->se; k++ ) {
      a = uint(absi(b[zz_nat[k]]))>>S->al;
      if( a==0 ) { r++; continue; }
      while( (r>15) && (k<=eob) ) { r_eobrun( br ); put_sym( 4+S->ta[0], 0xF0 ); r -= 16; e_bits(0); br = 0; }
      if( a>1 ) { bits.put( a&1 ); continue; }
      r_eobrun( br ); put_sym( 4+S->ta[0], r*16+1 ); put( b[zz_nat[k]]<0 ? 0 : 1, 1 ); e_bits(0); br = 0;
      r = 0;
    }
    if( r || (bits.n>br) ) {
      eobrun++;
      if( (eobrun==eobcap) || (bits.n>937) ) e_eobrun();
    }
  }
  // Write the run with the first br of the correction bits; keep the others.
  void r_eobrun( size_t br ) {
    size_t n = bits.n-br;
    if( br || eobrun ) {
      uint k = eobrun ? nbits(eobrun)-1 : 0;
      if( eobrun ) { put_sym( 4+S->ta[0], k*16 ); put( eobrun, k ); eobrun = 0; }
      for( size_t i=0; i<br; i++ ) put( bits.p[i], 1 );
      if( n ) memmove( bits.p, bits.p+br, n ); bits.n = n;
    }
  }

  // --- Arithmetic, both ways: the values given matter only when encoding.

  int a_mag( byte* st, byte* up, uint more, int m, int& r ) {   // the magnitude m, less 1
    int v;
    r = int( Q.code( st, m!=0 ) );
    if( r ) {
      if( more ) { if( Q.code( st, m>1 ) ) r = 2; else up = 0; }
      if( up ) for( st=up; Q.code( st, (m>>1)>=r ); st++ ) if( (r*=2)==0x8000 ) { f_dead=1; return 0; }
    }
    st += 14; v = r;
    for( more=uint(r); more>>=1; ) if( Q.code( st, (uint(m)&more)!=0 ) ) v |= int(more);
    return v;
  }
  int a_dc( uint i, int v ) {
    uint t = S->td[i], s; int d = v-last[i], r, m; byte* st = dcst[t]+cx[i];
    if( Q.code( st, d!=0 )==0 ) { cx[i] = 0; return last[i]; }
    s = Q.code( st+1, d<0 );
    m = a_mag( st+2+s, dcst[t]+20, 0, absi(d)-1, r );
    cx[i] = r<((1<<T->dcL[t])>>1) ? 0 : (r>((1<<T->dcU[t])>>1) ? 12 : 4)+s*4;
    return last[i] = short( last[i]+(s ? -(m+1) : m+1) );
  }
  uint a_sign( uint v ) { byte st = 0; return Q.code( &st, v ); }
  int  a_val( uint t, byte* st, uint k, int v ) {
    int r; uint s = a_sign( v<0 );
    r = a_mag( st, acst[t]+(k<=T->acK[t] ? 189 : 217), 1, absi(v)-1, r );
    return s ? -(r+1) : r+1;
  }
  // The AC coefficients of a scan that has their first bits.
  uint a_first( short* b, uint t, uint ss, uint se, uint al ) {
    uint k,ke=0; int v; byte* st;
    if( !f_dec ) for( ke=se; (ke>=ss) && (uint(absi(b[zz_nat[ke]]))>>al==0); ke-- );
    for( k=ss; k<=se; k++ ) {
      st = acst[t]+3*(k-1);
      if( Q.code( st, k>ke ) ) break;
      for(;;) {
        v = b[zz_nat[k]]; v = v<0 ? -int(uint(-v)>>al) : v>>al;
        if( Q.code( st+1, v!=0 ) ) break;
        st += 3; k++;
        if( k>se ) return 0;
      }
      v = a_val( t, st+2, k, v );
      if( f_dead ) return 0;
      if( f_dec ) b[zz_nat[k]] = short( v*(1<<al) );
    }
    return 1;
  }
  uint a_refine( short* b ) {
    uint k,ke=0,kex,t = S->ta[0],a; int p1 = 1<<S->al; byte* st;
    if( !f_dec ) for( ke=S->se; (ke>0) && (uint(absi(b[zz_nat[ke]]))>>S->al==0); ke-- );
    for( kex=f_dec ? S->se : ke; (kex>0) && (uint(absi(b[zz_nat[kex]]))>>S->ah==0); kex-- );
    for( k=S->ss; k<=S->se; k++ ) {
      st = acst[t]+3*(k-1);
      if( k>kex ) if( Q.code( st, k>ke ) ) break;
      for(;;) {
        short& c = b[zz_nat[k]];
        a = uint(absi(c))>>S->al;
        if( a>1 ) {
          if( Q.code( st+2, a&1 ) && f_dec ) c = short( c<0 ? c-p1 : c+p1 );
          break;
        }
        if( Q.code( st+1, a ) ) { a = a_sign( c<0 ); if( f_dec ) c = short( a ? -p1 : p1 ); break; }
        st += 3; k++;
        if( k>S->se ) return 0;
      }
    }
    return 1;
  }

  // --- All.

  uint block( short* b, uint i ) {
    uint al = S->al; int v; byte st = 0;
    if( F->f_prog ) {
      if( S->ss==0 ) {
        if( S->ah==0 ) {
          v = shr( b[0], al );
          if( F->f_arith ) v = a_dc( i, v );
          else if( f_dec ) { if( !h_dc( T->dc[S->td[i]], i ) ) return 0; v = last[i]; }
          else e_dc( S->td[i], i, v );
          if( f_dec ) b[0] = short( v*(1<<al) );
        } else {
          v = shr( b[0], al )&1;
          if( F->f_arith ) v = int( Q.code( &st, uint(v) ) );
          else if( f_dec ) v = int( I.get(1) );
          else put( uint(v), 1 );
          if( f_dec && v ) b[0] = short( b[0] | (1<<al) );
        }
        return 1;
      }
      if( F->f_arith ) return S->ah ? a_refine( b ) : a_first( b, S->ta[0], S->ss, S->se, al );
      if( f_dec ) return S->ah ? h_refine( b ) : h_first( b );
      if( S->ah ) e_refine( b ); else e_first( b );
      return 1;
    }
    if( F->f_arith ) {
      v = a_dc( i, b[0] );
      if( f_dec ) b[0] = short(v);
      return f_dead ? 0 : a_first( b, S->ta[i], 1, 63, 0 );
    }
    if( f_dec ) return h_seq( b, i );
    e_seq( b, i );
    return 1;
  }

  void reset( void ) { bzero( last ); bzero( cx ); eobrun = 0; memset( dcst, 0, sizeof(dcst) ); memset( acst, 0, sizeof(acst) ); }

  // All MCUs, or up to the first bad one when decoding.  Returns their number.
  uint run( void ) {
    uint i,j,m,x,y,n,rst=0; const byte* p;
    n = F->mcus( *S );
    if( !f_dec && (S->stop<n) ) n = S->stop;
    eobcap = S->eobmax>=14 ? 0x7FFF : (2u<<S->eobmax)-1;
    bits.init(); f_dead = 0;
    reset();
    for( m=0; m<n; m++ ) {
      if( S->ri && m && (m%S->ri==0) ) {
        if( f_dec ) {
          // The arithmetic decoder can do without the last few bytes.
          if( F->f_arith ) while( (Q.p<Q.e) && !((Q.p[0]==0xFF) && (Q.p+1<Q.e) && (Q.p[1]!=0)) ) Q.p++;
          p = F->f_arith ? Q.p : I.p;
          if( (F->f_arith ? Q.e : I.e)-p<2 || (p[0]!=0xFF) || (p[1]!=0xD0+rst) ) break;
          if( !F->f_arith && ((I.n-int(I.f_over)>=8) || eobrun) ) break;
          if( F->f_arith ) { Q.p = p+2; Q.over = 0; Q.restart(); } else I.init( p+2, I.e );
        } else if( F->f_arith ) { Q.finish(); Q.o->put(0xFF); Q.o->put(0xD0+rst); Q.restart(); }
        else { e_eobrun(); if( freq==0 ) { O.pad(S->pad); O.o->put(0xFF); O.o->put(0xD0+rst); } }
        rst = (rst+1)&7;
        reset();
      }
      if( S->nc==1 ) {
        Comp& C = F->c[S->c[0]];
        if( !block( C.p + size_t(m/C.w8*C.bw+m%C.w8)*64, 0 ) ) break;
      } else {
        for( i=0,j=0; (i<S->nc) && (j==0); i++ ) {
          Comp& C = F->c[S->c[i]];
          for( y=0; (y<C.v) && (j==0); y++ ) for( x=0; x<C.h; x++ )
            if( !block( C.p + size_t((m/F->mcux*C.v+y)*C.bw + m%F->mcux*C.h+x)*64, i ) ) { j=1; break; }
        }
        if( j ) break;
      }
      if( f_dead ) break;
      if( f_dec && !F->f_arith && I.over() ) break;
      if( f_dec && F->f_arith && (Q.over>64) ) break;
    }
    if( !f_dec && !F->f_arith ) { e_eobrun(); if( freq==0 ) O.pad( S->pad ); }
    if( !f_dec && F->f_arith ) Q.finish();
    if( !f_dec && S->rst && (freq==0) ) { Bytes* o = F->f_arith ? Q.o : O.o; o->put(0xFF); o->put(0xD0+rst); }
    bits.done();
    return m;
  }
  // The blocks of MCU m are not to be used.
  void undo( uint m ) {
    uint i,x,y;
    if( F->f_prog || (m>=F->mcus(*S)) ) return;
    for( i=0; i<S->nc; i++ ) {
      Comp& C = F->c[S->c[i]];
      if( S->nc==1 ) bzero( C.p + size_t(m/C.w8*C.bw+m%C.w8)*64, 64 );
      else for( y=0; y<C.v; y++ ) for( x=0; x<C.h; x++ ) bzero( C.p + size_t((m/F->mcux*C.v+y)*C.bw + m%F->mcux*C.h+x)*64, 64 );
    }
  }
};

static ScanCoder SC;

// Decode the entropy-coded data of S at p, up to the marker at e.
static void decode_scan( Frame& F, const Tables& T, Scan& S, const byte* p, const byte* e ) {
  uint m,i,j;
  SC.F = &F; SC.T = &T; SC.S = &S; SC.f_dec = 1; SC.freq = 0;
  if( F.f_arith ) SC.Q.init_dec( p, e ); else SC.I.init( p, e );
  m = SC.run();
  if( m<F.mcus(S) ) { SC.undo( m ); S.stop = m; }
  else if( S.ri && (m%S.ri==0) && (e-p>1) && (e[-2]==0xFF) && ((e[-1]&0xF8)==0xD0) ) S.rst = 1;
  if( (S.stop==~0u) && !F.f_arith && (SC.I.n&7) ) S.pad = SC.I.peek(1);
  if( F.f_prog && S.ss && !F.f_arith ) {
    for( i=0,j=0; i<15; i++ ) if( T.ac[S.ta[0]].size[i*16] ) j = i;
    S.eobmax = j;
  }
}

static uint encode_scan( Frame& F, const Tables& T, const Scan& S, Bytes& o ) {
  SC.F = &F; SC.T = &T; SC.S = &S; SC.f_dec = 0; SC.freq = 0;
  if( F.f_arith ) SC.Q.init_enc( &o ); else SC.O.init( &o );
  SC.run();
  return SC.f_dead==0;
}

// How often each symbol comes in S.
static void count_scan( Frame& F, const Tables& T, const Scan& S, uint (*freq)[257] ) {
  memset( freq, 0, 8*sizeof(freq[0]) );
  SC.F = &F; SC.T = &T; SC.S = &S; SC.f_dec = 0; SC.freq = freq;
  SC.run();
  SC.freq = 0;
}

//=============================================================================
// Files.
//=============================================================================

// Where the header stream has a DQT or DHT segment, a byte follows the marker:
// the number of tables, or 0 if the segment is there as it was: its length and the
// rest (when it has none, or more than a byte can tell).  Each table is a
// byte: that of the segment, the class or precision and the number, with this
// in the high 3 bits:
enum {
  HTOK_RAW,             // the table follows
  // DHT
  HTOK_STD0, HTOK_STD1, // one of jstd.inc
  HTOK_OPT,             // what libjpeg makes for the next scan's data
  // DQT, both followed by the difference to the last quality
  HTOK_LUM = 1, HTOK_CHR, HTOK_LUMT, HTOK_CHRT,   // T: transposed
};

struct Seg { uint m; const byte* s; uint l; uint next; };

struct Jfile {
  Frame     F;
  Tables    T;
  Vec<Scan> scans;
  Bytes     H;          // the header stream
  uint      nseg;       // segments in it; bytes after them are just bytes
  uint      end;        // where they are, in a file that was read

  // For reading it
  Bytes     tmp;
  uint      at,quality; // scan that comes next
  uint      f_counted; uint freq[8][257];

  void init( void ) { F.clear(); scans.init(); H.init(); tmp.init(); nseg = 0; }
  void done( void ) { F.done(); scans.done(); H.done(); tmp.done(); }
  void rewind( void ) { T.init(); at = 0; quality = 75; f_counted = ~0u; }

  // The segment at p of a file.
  static uint get_seg( const byte* b, uint n, uint p, Seg& G ) {
    uint m,l;
    if( (p+2>n) || (b[p]!=0xFF) ) return 0;
    m = b[p+1]; G.m = m; G.s = b+p+2; G.l = 0; G.next = p+2;
    if( m==0xFF ) { G.next = p+1; return 1; }                 // fill byte
    if( m==0xD8 ) return p==0;
    if( (m<0xC0) || ((m>=0xD0) && (m<=0xD9)) || (p+4>n) ) return 0;
    l = b[p+2]*256+b[p+3];
    if( (l<2) || (p+2+l>n) ) return 0;
    G.s = b+p+4; G.l = l-2; G.next = p+2+l;
    return 1;
  }

  // libjpeg's table of class and number id for the next scan.
  uint optimal( uint id, byte* bits, byte* vals ) {
    uint f[257];
    if( (at>=scans.n) || F.f_arith ) return ~0u;
    if( f_counted!=at ) { count_scan( F, T, scans.p[at], freq ); f_counted = at; }
    memcpy( f, freq[(id>>4)*4+(id&3)], sizeof(f) );
    return huff_optimal( f, bits, vals );
  }

  // The segment at p of the header stream, as it was in the file (in tmp).
  // Without coefficients optimal tables are left empty.
  uint get_tok( uint p, Seg& G, uint f_coef ) {
    uint i,j,k,c,l; byte t[17+256]; word w[64]; const byte* b=H.p; const byte* s; uint n = uint(H.n);
    if( (p+3<=n) && (b[p]==0xFF) && ((b[p+1]==0xDB) || (b[p+1]==0xC4)) ) {
      G.m = b[p+1]; p += 3; c = b[p-1];
      if( c==0 ) {
        if( p+2>n ) return 0;
        l = b[p]*256+b[p+1];
        if( (l<2) || (p+l>n) ) return 0;
        G.s = b+p+2; G.l = l-2; G.next = p+l;
        return 1;
      }
      for( tmp.n=0,i=0; i<c; i++ ) {
        if( p>=n ) return 0;
        t[0] = b[p]&0x1F; k = b[p]>>5; p++; l = 0;
        if( G.m==0xC4 ) {
          if( k==HTOK_RAW ) {
            if( p+16>n ) return 0;
            for( j=0; j<16; j++ ) l += b[p+j];
            l += 16; if( (l>16+256) || (p+l>n) ) return 0;
            memcpy( t+1, b+p, l ); p += l;
          } else if( k!=HTOK_OPT ) {
            s = jstd_huff( (t[0]>>4)==0, k==HTOK_STD1 );
            l = t[0]>>4 ? 178 : 28; memcpy( t+1, s, l );
          } else {
            bzero( t+1, 16 ); l = 16;
            if( f_coef ) { l = optimal( t[0], t+1, t+17 ); if( l==~0u ) return 0; l += 16; }
          }
        } else {
          l = t[0]>>4 ? 128 : 64;
          if( k==HTOK_RAW ) { if( p+l>n ) return 0; memcpy( t+1, b+p, l ); p += l; }
          else {
            if( p>=n ) return 0;
            quality = (quality+b[p++])&255;
            if( (quality<1) || (quality>100) || (k>HTOK_CHRT) ) return 0;
            quality_table( (k-1)&1, quality, w );
            for( j=0; j<64; j++ ) {
              uint z = zz_nat[j]; if( k>=HTOK_LUMT ) z = (z&7)*8+(z>>3);
              if( l==64 ) t[1+j] = byte(w[z]); else { t[1+j*2] = byte(w[z]>>8); t[2+j*2] = byte(w[z]); }
            }
          }
        }
        tmp.put( t, l+1 );
      }
      G.s = tmp.p; G.l = uint(tmp.n); G.next = p;
      return 1;
    }
    return get_seg( b, n, p, G );
  }

  // Take note of a segment.  0 if it cannot be, 2 for the start of a scan.
  uint use( const Seg& G, uint f_first, Scan& S ) {
    uint m = G.m;
    if( (m==0xFF) || (m==0xD8) ) return 1;
    if( m==0xDA ) return read_sos( F, T, G.s, G.l, S ) ? 2 : 0;
    if( (m>=0xC0) && (m<=0xCF) && (m!=0xC4) && (m!=0xC8) && (m!=0xCC) ) {
      if( !f_first ) return 1;
      if( F.f_ok || ((m!=0xC0) && (m!=0xC1) && (m!=0xC2) && (m!=0xC9) && (m!=0xCA)) ) return 0;
      return F.sof( m, G.s, G.l );
    }
    return T.seg( m, G.s, G.l );
  }

  // --- For the one that has the file.

  // Decode it.  0 if there is nothing in it to decode.
  uint parse( const byte* b, uint n ) {
    uint p,e,r; Seg G; Scan S;
    rewind();
    for( p=0,nseg=0; get_seg( b, n, p, G ); p=e ) {
      r = use( G, 1, S ); e = G.next;
      if( (r==0) || ((p==0) && (G.m!=0xD8)) || (scans.n>=JMAX_SCANS) ) break;
      if( r==2 ) {
        for( ; e<n; e++ ) if( (b[e]==0xFF) && (e+1<n) && (b[e+1]!=0) && ((b[e+1]&0xF8)!=0xD0) ) break;
        decode_scan( F, T, S, b+G.next, b+e );
        if( S.stop==0 ) break;
        F.cover( S );
        scans.add( S );
      }
      nseg++;
    }
    if( scans.n==0 ) return 0;
    end = p;
    header( b, n );
    return 1;
  }

  // How many tables there are in a DQT or DHT segment that seg() took
  static uint count_tables( const Seg& G ) {
    uint n,x,j,l=G.l; const byte* s=G.s;
    for( n=0; l; n++,s+=x,l-=x ) if( G.m==0xC4 ) for( x=17,j=1; j<=16; j++ ) x += s[j]; else x = s[0]>>4 ? 129 : 65;
    return n;
  }

  // Make the header stream.
  void header( const byte* b, uint n ) {
    uint i,j,k,l,p,x,z; Seg G; Scan S; byte t[16+256], v[256]; word w[64]; const byte* s;
    rewind(); H.n = 0;
    for( p=0,i=0; i<nseg; i++,p=G.next ) {
      get_seg( b, n, p, G );
      if( (G.m!=0xDB) && (G.m!=0xC4) ) H.put( b+p, G.next-p );
      else if( x=count_tables( G ), (x==0) || (x>255) ) { H.put( b+p, 2 ); H.put( 0 ); H.put( b+p+2, G.next-p-2 ); }
      else {
        H.put( 0xFF ); H.put( G.m );
        size_t cnt = H.n; H.put( 0 );
        for( s=G.s,l=G.l; l; ) {
          uint id = *s++; l--; H.p[cnt]++;
          if( G.m==0xC4 ) {
            for( x=16,j=0; j<16; j++ ) x += s[j];
            for( k=HTOK_STD0; k<=HTOK_STD1; k++ )
              if( (x==(id>>4 ? 178 : 28)) && (memcmp( s, jstd_huff( id<16, k-1 ), x )==0) ) break;
            if( k==HTOK_OPT ) {
              z = optimal( id, t, v );
              if( (z!=x-16) || memcmp( s, t, 16 ) || memcmp( s+16, v, z ) ) k = HTOK_RAW;
            }
            H.put( id|(k<<5) );
            if( k==HTOK_RAW ) H.put( s, x );
          } else {
            x = id>>4 ? 128 : 64;
            for( k=1; k<=HTOK_CHRT; k++ ) {
              for( z=1; z<=100; z++ ) {
                quality_table( (k-1)&1, z, w );
                for( j=0; j<64; j++ ) {
                  uint c = zz_nat[j]; if( k>=HTOK_LUMT ) c = (c&7)*8+(c>>3);
                  if( w[c]!=(x==64 ? s[j] : s[j*2]*256u+s[j*2+1]) ) break;
                }
                if( j==64 ) break;
              }
              if( z<=100 ) break;
            }
            if( k>HTOK_CHRT ) { H.put( id ); H.put( s, x ); }
            else { H.put( id|(k<<5) ); H.put( z-quality ); quality = z; }
          }
          s += x; l -= x;
        }
      }
      if( use( G, 0, S )!=2 ) continue;
      at++;
      for( ; G.next<n; G.next++ )
        if( (b[G.next]==0xFF) && (G.next+1<n) && (b[G.next+1]!=0) && ((b[G.next+1]&0xF8)!=0xD0) ) break;
    }
    H.put( b+p, n-p );
  }

  // --- For the one that has H and nseg.

  // The frame and the scans, without coefficients.
  uint survey( void ) {
    uint i,p,r; Seg G; Scan S;
    rewind();
    for( i=0,p=0; i<nseg; i++,p=G.next ) {
      if( !get_tok( p, G, 0 ) ) return 0;
      r = use( G, 1, S );
      if( r==0 ) return 0;
      if( r==2 ) scans.add( S );
    }
    return scans.n>0;
  }

  // The file, of the coefficients and the scans.
  uint rebuild( Bytes& o ) {
    uint i,p,r; Seg G; Scan S;
    rewind();
    for( i=0,p=0; i<nseg; i++,p=G.next ) {
      if( !get_tok( p, G, 1 ) ) return 0;
      o.put( 0xFF );
      if( G.m!=0xFF ) {
        o.put( G.m );
        if( G.m!=0xD8 ) { o.put( (G.l+2)>>8 ); o.put( G.l+2 ); o.put( G.s, G.l ); }
      }
      r = use( G, 0, S );
      if( r==0 ) return 0;
      if( r==2 ) { if( at>=scans.n ) return 0; encode_scan( F, T, scans.p[at], o ); at++; }
    }
    o.put( H.p+p, H.n-p );
    return 1;
  }
};
