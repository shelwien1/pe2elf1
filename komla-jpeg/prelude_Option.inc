// prelude: struct Option, included by komla-jpeg.cpp inside namespace kj.

template <class T> struct Option {
  union {
    char e_;
    T v;
  };
  bool has;

  constexpr Option() : e_(0), has(false) {
  }

  constexpr Option(NoneT) : e_(0), has(false) {
  }

  Option(const T& x) : has(true) {
    KJ_PLACE(&v) T(x);
  }

  Option(T&& x) : has(true) {
    KJ_PLACE(&v) T(move(x));
  }

  Option(const Option& o) : has(o.has) {
    if( has ) KJ_PLACE(&v) T(o.v);
  }

  Option(Option&& o) : has(o.has) {
    if( has ) KJ_PLACE(&v) T(move(o.v));
  }

  ~Option() {
    reset();
  }

  Option& operator=(const Option& o) {
    if( this!=&o ) {
      reset();
      if( o.has ) {
        KJ_PLACE(&v) T(o.v);
        has = true;
      }
    }
    return *this;
  }

  Option& operator=(Option&& o) {
    if( this!=&o ) {
      reset();
      if( o.has ) {
        KJ_PLACE(&v) T(move(o.v));
        has = true;
      }
    }
    return *this;
  }

  Option& operator=(NoneT) {
    reset();
    return *this;
  }

  Option& operator=(const T& x) {
    reset();
    KJ_PLACE(&v) T(x);
    has = true;
    return *this;
  }

  Option& operator=(T&& x) {
    reset();
    KJ_PLACE(&v) T(move(x));
    has = true;
    return *this;
  }

  explicit operator bool() const {
    return has;
  }

  bool has_value() const {
    return has;
  }

  T& operator*() {
    KJ_BOUND(has);
    return v;
  }

  const T& operator*() const {
    KJ_BOUND(has);
    return v;
  }

  T* operator->() {
    KJ_BOUND(has);
    return &v;
  }

  const T* operator->() const {
    KJ_BOUND(has);
    return &v;
  }

  template <class U> T value_or(U&& d) const {
    return has ? v : (T)forward<U>(d);
  }

  /// Rust's take(): the value, leaving None
  Option take() {
    Option r = move(*this);
    reset();
    return r;
  }

  void reset() {
    if( has ) {
      v.~T();
      has = false;
    }
  }

  template <class... A> T& emplace(A&&... a) {
    reset();
    KJ_PLACE(&v) T(forward<A>(a)...);
    has = true;
    return v;
  }

  bool operator==(const Option& o) const {
    return has==o.has&&(!has||v==o.v);
  }

  bool operator!=(const Option& o) const {
    return !(*this==o);
  }
};
