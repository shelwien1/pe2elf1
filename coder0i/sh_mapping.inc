// -------------------------------------------------------------
// sh_mapping.inc -- a live knob of the tuning build.  The descriptor starts with
// "!MAP!", so IDX/opt.pl and setp.pl find the pattern in the executable and patch
// it; the value is the pattern read as a binary number, plus Ofs.
// -------------------------------------------------------------

struct mapping {
  volatile int value;
  NOINLINE mapping( int Ofs, const char* S ) {
    int v = 0;
    for( S += strlen(S) + 1; *S; S++ ) v = v*2 + (*S & 1);
    value = v + Ofs;
  }
};
#define pdesc(Desc, Ofs, Map) mapping Desc(Ofs, "!MAP!" #Desc "!" #Ofs "\x00" Map)
