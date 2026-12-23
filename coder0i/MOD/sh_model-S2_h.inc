
static const int S2_Cx_Volume = 1* (1<<8)* 255; // 65280

struct S2_T { 
#undef USE_NEW
#define USE_NEW 0


  SSE2::Row S2_tbl[S2_Cx_Volume];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long S2_Size = 0
                              + (unsigned long long)sizeof(SSE2::Row) * (unsigned long long)(S2_Cx_Volume);
  void S2_Init( void ) {
  
  }
  void S2_Quit( void ) {
  
  }
};
