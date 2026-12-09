// prelude: struct Vec, included by komla-jpeg.cpp inside namespace kj.

// Rust's Vec<T>
template <class T> struct Vec {
  static_assert(alignof(T)<=HEAP_ALIGN, "heap blocks are 16-byte aligned");
  T* p = nullptr;
  usize n = 0;
  usize cap = 0;

  Vec() = default;
  explicit Vec(usize count) {
    resize(count);
  }

  Vec(usize count, const T& v) {
    resize(count, v);
  }

  Vec(const T* first, const T* last) {
    append(first, (usize)(last-first));
  }

  Vec(const Vec& o) {
    append(o.p, o.n);
  }

  Vec(Vec&& o) noexcept : p(o.p), n(o.n), cap(o.cap) {
    o.p = nullptr;
    o.n = 0;
    o.cap = 0;
  }

  ~Vec() {
    clear();
    heap_free(p);
  }

  Vec& operator=(Vec&& o) noexcept {
    if( this!=&o ) {
      clear();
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

  T* data() {
    return p;
  }

  const T* data() const {
    return p;
  }

  usize size() const {
    return n;
  }

  bool empty() const {
    return n==0;
  }

  usize capacity() const {
    return cap;
  }

  T* begin() {
    return p;
  }

  T* end() {
    return p+n;
  }

  const T* begin() const {
    return p;
  }

  const T* end() const {
    return p+n;
  }

  T& operator[](usize i) {
    KJ_BOUND(i<n);
    return p[i];
  }

  const T& operator[](usize i) const {
    KJ_BOUND(i<n);
    return p[i];
  }

  T& back() {
    KJ_BOUND(n>0);
    return p[n-1];
  }

  /// Capacity for `c` elements (exactly, if it grows).
  void reserve(usize c) {
    if( c>cap ) relocate(c);
  }

  void push_back(const T& v) {
    if( n==cap ) {
      T* old = relocate_keep(grown(n+1));          // (v may be an element: copied before the free)
      KJ_PLACE(p+n) T(v);
      heap_free(old);
    } else {
      KJ_PLACE(p+n) T(v);
    }
    n++;
  }

  void push_back(T&& v) {
    if( n==cap ) {
      // (v is not an element: Rust cannot move out of one)
      KJ_BOUND(!(&v>=p&&&v<p+n));
      relocate(grown(n+1));
      KJ_PLACE(p+n) T(move(v));
    } else {
      KJ_PLACE(p+n) T(move(v));
    }
    n++;
  }

  void resize(usize m) {
    if( m<n ) {
      truncate(m);
      return;
    }
    if( m>cap ) relocate(grown(m));
    if constexpr( __is_trivially_constructible(T) ) {
      if( m>n ) memset((void*)(p+n), 0, (m-n)*sizeof(T));               // (value-initialized: zero)
    } else {
      for( usize i = n; i<m; i++ ) KJ_PLACE(p+i) T();
    }
    n = m;
  }

  void resize(usize m, const T& v) {
    if( m<n ) {
      truncate(m);
      return;
    }
    if( m>cap ) {
      T* old = relocate_keep(grown(m));        // (v may be an element: copied before the free)
      fill_into(p+n, m-n, v);
      heap_free(old);
    } else {
      fill_into(p+n, m-n, v);
    }
    n = m;
  }

  /// Rust's set_len: the first `m` (at most the capacity) elements are the vector's; for
  /// elements without constructors written through data() beyond the length.
  void set_len(usize m) {
    KJ_BOUND(m<=cap);
    n = m;
  }

  void truncate(usize m) {
    if( m>=n ) return;
    for( usize i = m; i<n; i++ ) p[i].~T();
    n = m;
  }

  void clear() {
    truncate(0);
  }

  void assign(usize m, const T& v) {
    clear();
    resize(m, v);
  }

  /// Appends copies of `k` elements at `src` (which may be in this vector).
  void append(const T* src, usize k) {
    if( k==0 ) return;
    if( n+k>cap ) {
      usize c = grown(n+k);
      T* q = (T*)heap_alloc_like(bytes(c), p);
      if( n>0 ) memcpy((void*)q, (const void*)p, n*sizeof(T));
      copy_into(q+n, src, k);
      heap_free(p);
      p = q;
      cap = c;
    } else {
      copy_into(p+n, src, k);
    }
    n += k;
  }

  /// Inserts copies of `first..last` at `pos`, which must be the end (Rust's extend_from_slice,
  /// the only use; in the middle a new block would lose the old one's age, see `fail`).
  T* insert(T* pos, const T* first, const T* last) {
    usize i = (usize)(pos-p);
    KJ_ASSERT(i==n);
    append(first, (usize)(last-first));
    return p+i;
  }

  T* erase(T* first, T* last) {
    usize i = (usize)(first-p);
    usize k = (usize)(last-first);
    for( usize j = i; j<i+k; j++ ) p[j].~T();
    if( n-i-k>0 ) memmove((void*)(p+i), (const void*)(p+i+k), (n-i-k)*sizeof(T));
    n -= k;
    return p+i;
  }

  T* erase(T* pos) {
    return erase(pos, pos+1);
  }

  void swap(Vec& o) {
    T* tp = p;
    usize tn = n, tc = cap;
    p = o.p;
    n = o.n;
    cap = o.cap;
    o.p = tp;
    o.n = tn;
    o.cap = tc;
  }

  bool operator==(const Vec& o) const {
    if( n!=o.n ) return false;
    for( usize i = 0; i<n; i++ ) {
      if( !(p[i]==o.p[i]) ) return false;
    }
    return true;
  }

  bool operator!=(const Vec& o) const {
    return !(*this==o);
  }

private:
  static usize bytes(usize c) {
    if( c>((usize)1<<60)/sizeof(T) ) out_of_memory();
    return c*sizeof(T);
  }

  usize grown(usize need) const {
    usize c = cap*2;
    if( c<need ) c = need;
    if( c<4 ) c = 4;
    return c;
  }

  /// Moves the elements to a new block for `c` elements; returns the old block, which the
  /// caller frees (`heap_free`) once nothing reads it any more.
  T* relocate_keep(usize c) {
    T* old = p;
    T* q = (T*)heap_alloc_like(bytes(c), p);
    if( n>0 ) memcpy((void*)q, (const void*)p, n*sizeof(T));
    p = q;
    cap = c;
    return old;
  }

  void relocate(usize c) {
    heap_free(relocate_keep(c));
  }

  /// `k` copies of `v` at d (memset when its bytes are all 0)
  static void fill_into(T* d, usize k, const T& v) {
    fill_val(d, k, v);
  }

  static void copy_into(T* d, const T* s, usize k) {
    if( k==0 ) return;       // (d or s may be null)
    if constexpr( __is_trivially_copyable(T) ) {
      memcpy((void*)d, (const void*)s, k*sizeof(T));
    } else {
      for( usize i = 0; i<k; i++ ) KJ_PLACE(d+i) T(s[i]);
    }
  }
};
