// prelude: struct Trap, included by komla-jpeg.cpp inside namespace kj.

// ----- errors
// Rust's Err(String) and `?`: `fail` jumps back to the innermost `attempt` (which returns
// false) and frees the memory allocated since it started (the values Rust drops on the way),
// model memory included; the message is in `g_err`. Without an `attempt`, it ends the program
// as main does. (No destructor runs on the way: only memory may be left to them.)
struct Trap {
  jmp_buf jb;
  Trap* prev;
  u64 mark;
  usize model_used;
  bool model_open;
};
