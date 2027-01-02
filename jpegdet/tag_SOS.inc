
//uint i;
//uint n;
uint ci;
uint cc;
uint f_found;

void pa_SOS( void ) { CORO_START;

  // Only this scan's header may set it.  Left over from a previous scan it
  // would tell the entropy decoder to run on a cur_comp_info[] this scan never
  // filled in, because a malformed header exits before resolving components.
  f_SOS = 0;

  // Ns(1) + 2 bytes per component + Ss(1) + Se(1) + AhAl(1) = 4 minimum.
  if( l_tag<4 ) { pjpg_err( E_BADLEN, "SOS segment shorter than 4 bytes" ); CORO_EXIT; }

  n = coro2_get();

  pf( "Start Of Scan: %d components; l_tag=%i\n", n, l_tag );

  // THE fix for the cur_comp_info[4] overflow.  Ns is a whole byte from the
  // file but the scan component table holds exactly 4 entries, which is also
  // the limit T.81 imposes.  Without this, Ns=22 walked far enough past the
  // array to overwrite pjpg0::tag_id and the next byte segfaulted.
  if( (n<1) || (n>uint(DIM(cur_comp_info))) ) {
    pjpg_err( E_BADSOS, "scan declares 0 or more than 4 components" ); CORO_EXIT;
  }
  if( l_tag < 2*n+3 ) { pjpg_err( E_BADSOS, "scan header shorter than its component count" ); CORO_EXIT; }
  if( saw_SOF==0 )    { pjpg_err( E_BADSOS, "scan before any frame header" ); CORO_EXIT; }

  comps_in_scan = n;

  for( i=0; i<uint(comps_in_scan); i++ ) {
    cc = coro2_get();

    // Resolve the component id against the frame.  The old code let ci fall out
    // of the loop equal to num_components and then wrote comp_info[ci], a slot
    // outside the declared frame.
    //
    // There are files whose components all have the same id.  As with libjpeg, one
    // that the scan has already is not meant again: it is the next with that id, and
    // without one the header is wrong.
    for( ci=0; ci<uint(num_components); ci++ ) {
      if( uint(comp_info[ci].component_id)!=cc ) continue;
      for( f_found=1,n=0; n<i; n++ ) if( cs_cmp[n]==ci ) f_found = 0;
      if( f_found ) break;
    }
    if( ci==uint(num_components) ) {
      pjpg_err( E_BADSOS, "scan references a component the frame does not define, or one twice" ); CORO_EXIT;
    }
    cur_comp_info[i] = &comp_info[ci]; cs_cmp[i] = ci;

    comp_info[ci].dc_tbl_no = coro2_getH();
    comp_info[ci].ac_tbl_no = coro2_getL();

    pf( "  Component %d: dc=%02X ac=%02X\n", cc, comp_info[ci].dc_tbl_no, comp_info[ci].ac_tbl_no );
  }

  Ss = coro2_get();
  Se = coro2_get();
  Ah = coro2_getH();
  Al = coro2_getL();

  // T.81 B.2.3: in a lossless frame these four bytes are not a spectral
  // selection.  Ss is the predictor selector, Se is 0, Ah is 0 and Al is the
  // point transform, so naming them Ss/Se/Ah/Al there would be misleading.
  if( sof_ls ) {
    // T.87 C.2.3: NEAR, the interleave mode ILV, 0 and the point transform.
    pf( "  NEAR=%d, ILV=%d, point transform=%d\n", Ss, Se, Al );
    if( Se>2 )             pjpg_warn( "JPEG-LS interleave mode above 2" );
    if( Ah!=0 )            pjpg_warn( "JPEG-LS scan has a non-zero Ah" );
  } else if( sof_lossless ) {
    pf( "  predictor=%d, point transform=%d\n", Ss, Al );
    // T.81 H.2.2: a differential lossless frame codes the difference against
    // the upsampled reference directly, so it uses no prediction at all and
    // its predictor selector must be 0.  Only a non-differential lossless
    // frame picks one of the seven predictors of T.81 table H.1.
    if( sof_diff ) {
      if( Ss!=0 )          pjpg_warn( "differential lossless predictor selector is not 0" );
    } else {
      if( (Ss<1) || (Ss>7) ) pjpg_warn( "lossless predictor selector outside 1..7" );
    }
    if( Se!=0 )            pjpg_warn( "lossless scan has a non-zero Se" );
    if( Ah!=0 )            pjpg_warn( "lossless scan has a non-zero Ah" );
  } else {
    pf( "  Ss=%d, Se=%d, Ah=%d, Al=%d\n", Ss, Se, Ah, Al );
  }

  if( progressive_mode ) {
    if( (Ss>Se) || (Se>63) ) pjpg_warn( "progressive scan spectral range outside 0..63" );
  } else if( !sof_lossless ) {
    if( (Ss!=0) || (Se!=63) ) pjpg_warn( "sequential scan is not a full 0..63 spectral selection" );
  }

  next_restart_num = 0;
  input_scan_number++;

  f_SOS=1; // correctly parsed -> entropy-coded data follows

  coro_done: CORO_END;
}
