// primitives: struct CtxTable, included by komla-jpeg.cpp inside namespace kj.

// Table of counter blocks. A context selects a block of `1 << block_bits` counters;
// the binarisation node selects the counter inside the block, so all decisions of one
// sample touch the same one or two cache lines.
struct CtxTable {
  SliceMut<u32> t;
  usize mask = 0;
  u32 block_bits = 0;
  usize base = 0;
  u32 limit = 0;

  static CtxTable new_(u32 log_blocks, u32 block_bits, u32 limit) {
    return CtxTable::with_init(log_blocks, block_bits, limit, CTR_INIT);
  }

  // Like `new`, with every counter starting at `init` (probability and hit count).
  static CtxTable with_init(u32 log_blocks, u32 block_bits, u32 limit, u32 init) {
    usize n = (usize)1<<(log_blocks+block_bits);
    return CtxTable{model_vec<u32>(n, init), ((usize)1<<log_blocks)-1, block_bits, 0, limit};
  }

  KJ_INLINE void set(u32 h) {
    this->base = ((usize)h&this->mask)<<this->block_bits;
    prefetch(this->t.data()+this->base);
  }

  KJ_INLINE u32 p(usize slot) const {
    return ctr_p16(this->t[this->base+slot]);
  }

  KJ_INLINE void update(usize slot, u32 bit, const Arr<u32, 1024>& recip) {
    u32 lim = this->limit;
    ctr_update(this->t[this->base+slot], bit, lim, recip);
  }
};
