//=============================================================================
// s: sort
//
// The files in groups, with an empty line after each.  The first of a group is the
// one to keep, and all others can be made of it, or of another one before them.
// So the biggest is first.  Then come those that nothing else can be made of and
// that cannot be made of others, each a group of its own.
//
// That two match is not enough for one to be made of the other.  jpegdiff gains a
// lot if one shows next to nothing that the other does not, and little if they only
// have a part in common.  So it is
//
//  - a match by hashes, with a higher percentage than for m.  Those are of most of
//    the image.  Below it are other photos of the same thing, too, or
//  - a match by points that puts all of the smaller one into the bigger one, but for
//    a tenth at each side at most (jpegdiff looks for the middle of it), where
//    that has at least about as many pixels for it, or
//  - the same file.  That needs no fingerprint, and jpegdiff no time for it.
//
// If it can be made of several it goes by the one that matches best.  That one can
// itself be made of another one, and they all are one group then.
//
// With opt_script it is a script that runs jpegdiff for each group instead: called
// with "c" it keeps the first and makes one .dif of the others, called with "d" it
// makes them of it again.  With opt_j the .dif is JPEG files, which "d" sees by itself.
// What it must not do is to lose anything:
//
//  - Files are deleted only when jpegdiff says that all went well, and it checks
//    that what it wrote gives them again.  The same goes for a .dif when "d" is done.
//  - A .dif that exists is never written over (-n), as it may be the only thing left
//    of files that an earlier script has deleted.  If it is there when the script is
//    made the new one gets another name.
//  - In a .bat it is %errorlevel% that decides.  "if errorlevel" is wrong when a
//    program has crashed, and Wine's cmd does not know about "&&".
//  - One file can come with several names.  It is only used once: made of itself, it
//    would be gone.
//=============================================================================

enum { FP_MADE = 75 };                  // opt_min, if not given
enum { NO_SCRIPT, BAT, BASH };
static uint opt_script, opt_j;

// Which file it is, by whatever name, and its size
static void file_id( const char* name, Item& I ) {
#ifdef _WIN32
  BY_HANDLE_FILE_INFORMATION f; HANDLE h = CreateFileA( name, 0, FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE, 0, OPEN_EXISTING, 0, 0 );
  if( h==INVALID_HANDLE_VALUE ) return;
  if( GetFileInformationByHandle( h, &f ) ) {
    I.id[0] = f.dwVolumeSerialNumber; I.id[1] = (qword(f.nFileIndexHigh)<<32)|f.nFileIndexLow;
    I.bytes = (qword(f.nFileSizeHigh)<<32)|f.nFileSizeLow;
  }
  CloseHandle( h );
#else
  struct stat s;
  if( stat( name, &s ) ) return;
  I.id[0] = qword(s.st_dev); I.id[1] = qword(s.st_ino); I.bytes = qword(s.st_size);
#endif
}

static void sort_item( const FPP& F, const char* name ) {
  add_item( F, name, 0 );
  Item& I = it.p[it.n-1];
  file_id( name, I );
  if( F.f_bad ) I.bytes = 0;                                 // others are not made of it if there is a choice
}

static void sort_file( const char* name, void* ) {
  uint i,f_again; const uint x = look( name, f_again );
  if( x==~0u ) { n_fail++; return; }
  Seen& Q = seen.p[x];
  if( Q.why==0 ) { sort_item( Q.F, name ); return; }
  if( f_again==0 ) { fprintf( stderr, "jpgfp: %s: %s\n", name, Q.why ); n_fail++; return; }
  // Nothing to compare it by, but that file was there before.  They get something that
  // no other has.
  if( Q.f_item==0 ) {
    memset( &Q.F, 0, sizeof(Q.F) ); for( i=0; i<FP_ALL; i++ ) Q.F.hs[i] = FP_VOID;
    Q.F.f_bad = 1; Q.F.coef = ~qword(x); Q.f_item = 1; sort_item( Q.F, Q.name );
  }
  sort_item( Q.F, name );
}

static int by_id( const void* x, const void* y ) {
  const uint a=*(const uint*)x, b=*(const uint*)y; const Item &A=it.p[a], &B=it.p[b];
  for( uint i=0; i<2; i++ ) if( A.id[i]!=B.id[i] ) return A.id[i]<B.id[i] ? -1 : 1;
  if( A.F.coef!=B.F.coef ) return A.F.coef<B.F.coef ? -1 : 1;  // (not all systems have good ids)
  if( A.bytes!=B.bytes ) return A.bytes<B.bytes ? -1 : 1;
  return a<b ? -1 : a>b;
}

// Leave out other names of files that are there already.
static void drop_same( uint* ord ) {
  uint i,j,n = uint(it.n);
  for( i=0; i<n; i++ ) ord[i] = i;
  qsort( ord, n, sizeof(uint), by_id );
  for( i=0; i<n; i=j ) {
    const Item& A = it.p[ord[i]];
    for( j=i+1; j<n; j++ ) {
      Item& B = it.p[ord[j]];
      if( (A.id[0]!=B.id[0]) || (A.id[1]!=B.id[1]) || (A.F.coef!=B.F.coef) || (A.bytes!=B.bytes) ) break;
      fprintf( stderr, "jpgfp: %s is the same file as %s\n", B.name, A.name );
    }
    for( uint k=i+1; k<j; k++ ) it.p[ord[k]].name = 0;
  }
  for( i=0,j=0; i<n; i++ ) if( it.p[i].name ) { it.p[j] = it.p[i]; it.p[j].head = j; j++; }
  it.n = j;
}

// Can p.b be made of p.a?
static uint is_made( const Pair& p ) {
  const FP &A=it.p[p.a].F, &B=it.p[p.b].F; double w,h,s;
  if( p.f_hash ) return 1;
  extent( B, w, h );
  if( (p.rb.x0>w*0.1) || (p.rb.x1<w*0.9) || (p.rb.y0>h*0.1) || (p.rb.y1<h*0.9) ) return 0;
  s = double( A.w>A.h ? A.w : A.h )/FP_PLACE;
  return (p.ra.x1-p.ra.x0)*s*(p.ra.y1-p.ra.y0)*s >= 0.7*double(area( B ));
}

struct Member { uint i, base, f_alone; };

static int by_first( const void* x, const void* y ) {
  const uint a=((const Member*)x)->i, b=((const Member*)y)->i;
  return a==b ? 0 : is_first( a, b ) ? -1 : 1;
}
static int by_group( const void* x, const void* y ) {
  const Member *a=(const Member*)x, *b=(const Member*)y;
  if( a->f_alone!=b->f_alone ) return a->f_alone ? 1 : -1;
  if( a->base!=b->base ) return a->base<b->base ? -1 : 1;
  if( (a->i==a->base)!=(b->i==b->base) ) return a->i==a->base ? -1 : 1;
  return by_first( x, y );
}

// The items in groups.  Returns how many are in one with others.
static uint make_groups( Member* M ) {
  uint i,x,n = uint(it.n); uint *up,*base,*keep;
  up = (uint*)malloc( (size_t(n)+1)*3*sizeof(uint) );
  if( up==0 ) { fprintf( stderr, "jpgfp: out of memory\n" ); exit(2); }
  base = up+n; keep = base+n;
  for( i=0; i<n; i++ ) { up[i] = ~0u; keep[i] = i; M[i].i = i; M[i].f_alone = 1; }
  for( i=0; i<pr.n; i++ ) {                                  // the best one to make it of
    const Pair &p=pr.p[i];
    if( is_made( p )==0 ) continue;
    x = up[p.b];
    if( (x==~0u) || (p.n>pr.p[x].n) || ((p.n==pr.p[x].n) && is_first( p.a, pr.p[x].a )) ) up[p.b] = i;
  }
  qsort( M, n, sizeof(Member), by_first );                   // what it is made of comes before it
  for( i=0; i<n; i++ ) { x = M[i].i; base[x] = up[x]==~0u ? x : base[pr.p[up[x]].a]; }
  // Of those with the same coefficients the smallest file is as good as any.
  for( x=0; x<n; x++ ) {
    const Item &A=it.p[keep[base[x]]], &B=it.p[x];
    if( (A.F.coef==B.F.coef) && !A.F.f_bad && !B.F.f_bad && (B.bytes<A.bytes) ) keep[base[x]] = x;
  }
  for( i=0; i<n; i++ ) M[i].base = keep[base[M[i].i]];
  for( i=0; i<n; i++ ) up[i] = 0;
  for( i=0; i<n; i++ ) up[M[i].base]++;
  for( i=0,x=0; i<n; i++ ) if( up[M[i].base]>1 ) { M[i].f_alone = 0; x++; }
  qsort( M, n, sizeof(Member), by_group );
  free( up );
  return x;
}

struct Text : Vec<char> {
  void put( const char* s ) { for( ; *s; s++ ) add( *s ); }

  // The name of a file, and what comes after it, for the script
  void name( const char* s, const char* s1="" ) {
    const char q = opt_script==BAT ? '"' : '\''; uint i; char c;
    add( ' ' ); add( q );
    if( s[0]=='-' ) put( opt_script==BAT ? ".\\" : "./" );   // it is no option
    for( i=0; i<2; i++,s=s1 ) for( ; (c=*s)!=0; s++ ) {
      if( opt_script==BAT ) { if( c=='/' ) c = '\\'; if( c=='%' ) add( c ); } else if( c==q ) put( "'\\'" );
      add( c );
    }
    add( q );
  }
};

struct Script {
  // One .dif: the Members from+1..to, made of from.  All are in one if possible, but
  // cmd.exe takes no more than 8191 characters in a line.
  enum { LINE = 7900 };
  struct Part { uint base,from,to,num; };
  Vec<Part> P;
  Member* M;

  static const char* ending( char* s, uint num ) { if( num>1 ) sprintf( s, ".%u.dif", num ); else strcpy( s, ".dif" ); return s; }

  static uint exists( const char* name, uint num ) {
    char s[32]; Text t; FILE* f;
    t.init(); t.put( name ); t.put( ending( s, num ) ); t.add( 0 );
    f = fopen( t.p, "rb" ); if( f ) fclose( f );
    t.done();
    return f!=0;
  }

  // Leave out names that cannot be in a .bat, and what would be made of these.
  // Windows has no such files.
  uint drop_bad( uint n ) {
    uint i,j,k; const char* s;
    for( i=0,k=0,j=~0u; i<n; i++ ) {
      s = it.p[M[i].i].name;
      if( strpbrk( s, "\"\r\n" ) ) { fprintf( stderr, "jpgfp: %s: such a name cannot be in a .bat\n", s ); n_fail++; continue; }
      if( M[i].i==M[i].base ) j = M[i].base;
      if( M[i].base==j ) M[k++] = M[i];
    }
    return k;
  }

  // The commands for it.  Returns the length of the first, which is the longer one.
  uint line( const Part& p, uint f_c, Text& t ) {
    uint i,l; char s[32]; const char* base = it.p[M[p.base].i].name;
    const uint f_bat = opt_script==BAT;
    ending( s, p.num );
    t.n = 0;
    t.put( f_c ? opt_j ? "jpegdiff c -j -n" : "jpegdiff c -n" : "jpegdiff d -n" ); t.name( base ); if( f_c==0 ) t.name( base, s );
    for( i=p.from; i<p.to; i++ ) t.name( it.p[M[i].i].name );
    if( f_c ) t.name( base, s );
    l = uint(t.n);
    t.put( f_bat ? "\r\nif %errorlevel%==0 (del" : " && rm" );
    if( f_c ) for( i=p.from; i<p.to; i++ ) t.name( it.p[M[i].i].name ); else t.name( base, s );
    t.put( f_bat ? ") else set r=1\r\n" : " || r=1\n" );
    return l;
  }

  void run( Member* _M, uint n ) {
    uint i,j,l,f_c,f_high=0,cp=65001; Part p; Text t; const char* s;
    M = _M; P.init(); t.init();
    if( opt_script==BAT ) n = drop_bad( n );
    for( i=0; i<n; i=j ) {
      for( j=i+1; (j<n) && (M[j].base==M[i].base); j++ );
      p.base = i; p.num = 0;
      for( p.to=i+1; p.to<j; ) {
        p.from = p.to;
        do p.num++; while( exists( it.p[M[i].i].name, p.num ) );
        do { p.to++; l = line( p, 1, t ); } while( (p.to<j) && (l<=LINE) );
        if( (l>LINE) && (p.to-p.from>1) ) p.to--;
        P.add( p );
      }
    }
    for( i=0; i<n; i++ ) for( s=it.p[M[i].i].name; *s; s++ ) if( byte(*s)>127 ) f_high = 1;
#ifdef _WIN32
    cp = GetACP(); fflush( stdout ); _setmode( _fileno( stdout ), _O_BINARY );
#endif
    if( opt_script==BAT ) {
      printf( "@echo off\r\n"
              "rem Made by jpgfp.  \"%%~nx0 c\" replaces files that can be made of others by\r\n"
              "rem .dif files, \"%%~nx0 d\" makes them again.  Needs jpegdiff.\r\n"
              "setlocal disabledelayedexpansion\r\n"
              "set errorlevel=\r\n"
              "set r=0\r\n" );
      if( f_high ) printf( "for /f \"tokens=2 delims=:.\" %%%%a in ('chcp') do set cp=%%%%a\r\nchcp %u >nul\r\n", cp );
      printf( "if \"%%~1\"==\"c\" goto c\r\n"
              "if \"%%~1\"==\"d\" goto d\r\n"
              "echo usage: %%~nx0 c  or  %%~nx0 d\r\n"
              "set r=2\r\n"
              "goto end\r\n" );
    } else
      printf( "#!/bin/bash\n"
              "# Made by jpgfp.  \"$0 c\" replaces files that can be made of others by .dif\n"
              "# files, \"$0 d\" makes them again.  Needs jpegdiff.\n"
              "PATH=$PATH:.\n"
              "r=0\n"
              "case $1 in\n" );
    for( f_c=2; f_c-->0; ) {
      printf( opt_script==BAT ? "\r\n:%c\r\n@echo on\r\n" : "\n%c)\n", f_c ? 'c' : 'd' );
      for( i=0; i<P.n; i++ ) { line( P.p[i], f_c, t ); fwrite( t.p, 1, t.n, stdout ); }
      if( opt_script==BASH ) printf( ";;\n" ); else if( f_c ) printf( "@goto end\r\n" );
    }
    if( opt_script==BAT ) printf( "\r\n:end\r\n%s@exit /b %%r%%\r\n", f_high ? "@chcp %cp% >nul\r\n" : "" );
    else printf( "\n*) echo \"usage: $0 c  or  $0 d\"; r=2;;\nesac\nexit $r\n" );
  }
};

static int cmd_s( int argc, char** argv ) {
  int i; uint j,k,n; Member* M; uint* ord; Script S;
  init_match();
  if( opt_min==0 ) opt_min = FP_MADE;
  for( i=0; i<argc; i++ ) if( !each_file( argv[i], sort_file, 0 ) ) n_fail++;
  M = (Member*)malloc( (it.n+1)*sizeof(Member) ); ord = (uint*)malloc( (it.n+1)*sizeof(uint) );
  if( (M==0) || (ord==0) ) { fprintf( stderr, "jpgfp: out of memory\n" ); return 2; }
  drop_same( ord );
  find_pairs();
  n = make_groups( M );
  if( opt_script ) S.run( M, n );
  else for( j=0; j<it.n; j=k ) {
    for( k=j; (k<it.n) && (M[k].base==M[j].base); k++ ) printf( "%s\n", it.p[M[k].i].name );
    putchar( '\n' );
  }
  return finish();
}
