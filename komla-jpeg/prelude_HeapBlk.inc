// prelude: struct HeapBlk, included by komla-jpeg.cpp inside namespace kj.

// ----- heap
// Every block of the containers is on one list, oldest first, so that `fail` can free what was
// allocated since the `attempt` it returns to (what dropping the values does in Rust). A block
// that replaces another (a grown vector) takes the other's age and place on the list. The
// blocks are aligned as malloc's (no element needs more; the distributions, which do, are in
// model memory).
struct HeapBlk {
  HeapBlk* prev;
  HeapBlk* next;
  u64 seq;
  void* raw;
};
