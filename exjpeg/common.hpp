// exjpeg - common types and helpers
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cstdarg>
#include <array>
#include <vector>
#include <string>
#include <algorithm>
#include <atomic>
#include <thread>
#include <stdexcept>
#include <type_traits>
#include <limits>
#include <memory>

typedef uint8_t byte;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef std::vector<byte> Bytes;

struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
[[noreturn]] inline void fail( const std::string& s ) {
  throw Error(s);
}

inline int iclamp( int x, int a, int b ) {
  return x<a ? a : x>b ? b : x;
}

inline int cdiv( int a, int b ) {
  return (a+b-1)/b;
}

extern int g_threads, g_verbose;

// run f(i) for i in [0,n), dynamic scheduling; results must not depend on order
template<class F> void parfor( int n, F f ) {
  int nt = std::min(g_threads, n);
  if( nt<=1 ) { for( int i=0; i<n; i++ ) f(i); return; }
  std::atomic<int> next(0);
  std::vector<std::thread> th;
  auto work = [&]{
                for( int i; (i=next++)<n; ) f(i);
              };
  for( int t=1; t<nt; t++ ) th.emplace_back(work);
  work();
  for( auto& t : th ) t.join();
}

inline u32 crc32( const byte* p, size_t n, u32 crc=0 ) {
  static const std::vector<u32> T = []{
                                      std::vector<u32> t(256);
                                      for( u32 i=0; i<256; i++ ) { u32 c=i; for( int k=0; k<8; k++ ) c = (c>>1)^(c&1 ? 0xEDB88320u : 0); t[i]=c; }
                                      return t;
                                    }();
  crc = ~crc;
  while( n-- ) crc = (crc>>8)^T[(crc^*p++)&255];
  return ~crc;
}
