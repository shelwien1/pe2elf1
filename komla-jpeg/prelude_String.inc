// prelude: struct String, included by komla-jpeg.cpp inside namespace kj.

// Rust's String (bytes, kept with a terminating 0 for C)
struct String {
  char* p = nullptr;
  usize n = 0;
  usize cap = 0;

  String() = default;
  String(const char* s) {
    append(s, strlen(s));
  }

  String(const char* s, usize len) {
    append(s, len);
  }

  String(const String& o) {
    append(o.p, o.n);
  }

  String(String&& o) noexcept : p(o.p), n(o.n), cap(o.cap) {
    o.p = nullptr;
    o.n = 0;
    o.cap = 0;
  }

  ~String() {
    heap_free(p);
  }

  String& operator=(String&& o) noexcept {
    if( this!=&o ) {
      heap_free(p);
      p = o.p;
      n = o.n;
      cap = o.cap;
      o.p = nullptr;
      o.n = 0;
      o.cap = 0;
    }
    return *this;
  }

  const char* c_str() const {
    return p!=nullptr ? p : "";
  }

  const char* data() const {
    return c_str();
  }

  usize size() const {
    return n;
  }

  bool empty() const {
    return n==0;
  }

  char operator[](usize i) const {
    KJ_BOUND(i<n);
    return p[i];
  }

  /// Appends `len` bytes at `s` (which may be in this string).
  String& append(const char* s, usize len) {
    if( len==0 ) return *this;
    if( n+len>cap ) {
      usize c = cap*2;
      if( c<n+len ) c = n+len;
      char* q = (char*)heap_alloc_like(c+1, p);
      if( n>0 ) memcpy(q, p, n);
      memcpy(q+n, s, len);
      heap_free(p);
      p = q;
      cap = c;
    } else {
      memmove(p+n, s, len);
    }
    n += len;
    p[n] = 0;
    return *this;
  }

  String& operator+=(const String& s) {
    return append(s.c_str(), s.n);
  }

  String& operator+=(const char* s) {
    return append(s, strlen(s));
  }

  bool operator==(const char* s) const {
    return n==strlen(s)&&memcmp(c_str(), s, n)==0;
  }

  bool operator!=(const char* s) const {
    return !(*this==s);
  }
};
