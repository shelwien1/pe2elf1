// exjpeg - the types and helpers which ols.inc takes from the project it comes from

typedef uint8_t u8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
typedef size_t sz;
#define INLINE inline

#ifdef __AVX2__ // (both paths give the same results)
#define PJPG_AVX2
inline i64 h_lo64(__m128i h) { return _mm_cvtsi128_si64(h); }
inline i64 h_hi64(__m128i h) { return _mm_extract_epi64(h, 1); }
#endif

enum { JF_MAX = 64 }; // most inputs of a fit
template <class T> inline T q_clamp(T x, T a, T b) { return x < a ? a : x > b ? b : x; }
inline u64 q_abs64(i64 x) { return x < 0 ? -u64(x) : u64(x); }
// division by an invariant divisor: no tricks here
inline u64 j_divm(u32) { return 0; }
inline u64 j_div(u64 a, u32 d, u64) { return a / d; }
// a fit takes less than 35 KB; at most 15 are in use (ResidualCoder), and all of them are released together
alignas(64) static byte ols_mem[15][36 << 10];
static int ols_used = 0;
inline void *mem_alloc(sz n) {
  if(ols_used == 15 || n > sizeof ols_mem[0])
    no_memory();
  return ols_mem[ols_used++];
}
inline void mem_free(void *p) {
  if(p)
    ols_used--;
}
