
// (pjpg) JPEG-LS preset parameters (T.87 C.2.4.1): an LSE of id 1 sets
// MAXVAL, T1, T2, T3 and RESET for the scans after it (0 the default); one
// of id 4 the frame's lines and columns past 65535 (version 76: its own 0;
// each in 2 to 4 bytes, as CharLS reads them; a line of 2^18 samples at
// most, 2^28 lines, a JPEG-LS frame's only). The other ids (mapping
// tables) are skipped: a scan that names a mapping table codes its indices
// (version 76; until then it was not decoded).

void pa_LSE( void ) { CORO_START;

  if( l_tag<1 ) { pjpg_err( E_BADLEN, "LSE segment shorter than 1 byte" ); CORO_EXIT; }

  lse_id = coro2_get();
  if( lse_id==4 ) {
    if( l_tag<1 ) { pjpg_warn( "LSE segment shorter than its parameters" ); CORO_EXIT; }
    ls_wxy = coro2_get();
    if( (ls_wxy<2) || (ls_wxy>4) || (l_tag<2*ls_wxy) ) { pjpg_warn( "LSE of id 4: its sizes' width not 2 to 4" ); CORO_EXIT; }
    ls_y = 0; ls_x = 0;
    for( i=0; i<2*ls_wxy; i++ ) {
      ls_v = coro2_get();
      if( i<ls_wxy ) ls_y = (ls_y<<8) | ls_v;
      else ls_x = (ls_x<<8) | ls_v;
    }
    pf( "JPEG-LS frame size: X=%u Y=%u\n", ls_x, ls_y );
    // (a line of at most 2^18 samples, 2^28 lines: the model's rows are a
    // line's, the planes 2^28 samples at most, cap_geometry())
    if( (ls_x>(1u<<18)) || (ls_y>(1u<<28)) ) { pjpg_warn( "LSE of id 4: a frame size past pjpg's" ); CORO_EXIT; }
    if( saw_SOF && sof_ls ) {
      if( (image_height==0) && ls_y ) image_height = ls_y;
      if( (image_width==0) && ls_x ) image_width = ls_x;
    }
    CORO_EXIT;
  }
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
