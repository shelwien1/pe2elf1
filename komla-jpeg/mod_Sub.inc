// mod: struct Sub, included by komla-jpeg.cpp inside namespace kj.

// A byte range of another input (a container nested in a trailer; see `Input::read_at`).
struct Sub : Input {
  Sub(const Input* inner_, u64 off_, u64 len_) {
    inner = inner_;
    off = off_;
    len = len_;
  }
};
