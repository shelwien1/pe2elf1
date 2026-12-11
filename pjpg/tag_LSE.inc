
// (pjpg) JPEG-LS preset parameters (T.87 C.2.4.1): an LSE of id 1 sets
// MAXVAL, T1, T2, T3 and RESET for the scans after it (0 the default). The
// other ids (mapping tables, sizes past 65535) are skipped: a scan that
// names a mapping table is not decoded.

void pa_LSE( void ) { CORO_START;

  if( l_tag<1 ) { pjpg_err( E_BADLEN, "LSE segment shorter than 1 byte" ); CORO_EXIT; }

  lse_id = coro2_get();
  if( lse_id!=1 ) { pf( "JPEG-LS preset parameters, id %u: skipped\n", lse_id ); CORO_EXIT; }
  if( l_tag<10 ) { pjpg_warn( "LSE segment shorter than its parameters" ); CORO_EXIT; }

  ls_maxval = coro2_get2();
  ls_t1 = coro2_get2();
  ls_t2 = coro2_get2();
  ls_t3 = coro2_get2();
  ls_reset = coro2_get2();

  pf( "JPEG-LS preset parameters: MAXVAL=%u T1=%u T2=%u T3=%u RESET=%u\n", ls_maxval, ls_t1, ls_t2, ls_t3, ls_reset );

  coro_done: CORO_END;
}
