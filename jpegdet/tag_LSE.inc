
// JPEG-LS preset parameters (T.87 C.2.4.1).  An LSE of id 1 sets MAXVAL, T1,
// T2, T3 and RESET for the scans after it, 0 meaning the default.  One of id 4
// gives the frame's size where that is past 65535 and the frame header had to
// say 0, each number in 2 to 4 bytes.  The other ids are mapping tables, which
// say what the samples mean and not how they are coded, so they are skipped.

void pa_LSE( void ) { CORO_START;

  if( l_tag<1 ) { pjpg_err( E_BADLEN, "LSE segment shorter than 1 byte" ); CORO_EXIT; }

  lse_id = coro2_get();

  if( lse_id==4 ) {
    if( l_tag<1 ) { pjpg_warn( "LSE segment shorter than its parameters" ); CORO_EXIT; }
    ls_wxy = coro2_get();
    if( (ls_wxy<2) || (ls_wxy>4) || (l_tag<2*ls_wxy) ) { pjpg_warn( "LSE of id 4: its sizes are not 2 to 4 bytes wide" ); CORO_EXIT; }
    ls_y = 0; ls_x = 0;
    for( i=0; i<2*ls_wxy; i++ ) {
      ls_v = coro2_get();
      if( i<ls_wxy ) ls_y = (ls_y<<8) | ls_v;
      else           ls_x = (ls_x<<8) | ls_v;
    }
    pf( "JPEG-LS frame size: X=%u Y=%u\n", ls_x, ls_y );
    // The decoder holds two lines, so this is also what bounds its memory.
    if( (ls_x>(1u<<18)) || (ls_y>(1u<<28)) ) { pjpg_warn( "LSE of id 4: the frame size is out of range" ); CORO_EXIT; }
    if( saw_SOF && sof_ls ) {
      if( (image_height==0) && ls_y ) image_height = ls_y;
      if( (image_width==0)  && ls_x ) image_width  = ls_x;
    }
    CORO_EXIT;
  }

  if( lse_id!=1 ) { pf( "JPEG-LS preset parameters, id %u: skipped\n", lse_id ); CORO_EXIT; }
  if( l_tag<10 )  { pjpg_warn( "LSE segment shorter than its parameters" ); CORO_EXIT; }

  ls_maxval = coro2_get2();
  ls_t1     = coro2_get2();
  ls_t2     = coro2_get2();
  ls_t3     = coro2_get2();
  ls_reset  = coro2_get2();

  pf( "JPEG-LS preset parameters: MAXVAL=%u T1=%u T2=%u T3=%u RESET=%u\n", ls_maxval, ls_t1, ls_t2, ls_t3, ls_reset );

  coro_done: CORO_END;
}
