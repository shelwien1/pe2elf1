// root: RansEnc::flush_chunk, included in the body of struct RansEnc (root_RansEnc.inc).

/// Codes the buffered symbols in reverse as one chunk: its number of blocks and two final
/// states, then the renormalization words in the order the decoder reads them.
void flush_chunk() {
  // at most one renormalization word per symbol, then the two states and the count
  Vec<u16> words(ops.size()+6, 0);
  usize n = 0;
  const Arr<u64, PROB_ONE>& rcp = reciprocals();
  // (the renormalization without a branch: it is unpredictable)
  auto put = [&](u32 st, u32 op) -> u32 {
               usize f = (usize)(op>>16)&((usize)PROB_ONE-1);
               u32 freq = (u32)f+1;
               bool big = st>=(freq<<(32-PROB_BITS));
               words[n] = (u16)st;
               n += (usize)big;
               st = select_unpredictable<u32>(big, st>>16, st);
               // (the quotient is one short for frequency 1: made up for in the start)
               u32 q = (u32)(((u128)st*(u128)rcp[f])>>64);
               u32 start = (op&0xFFFF)+(u32)(f==0)*(PROB_ONE-1);
               // (q << PROB_BITS) + st % freq + start
               return st+start+q*(PROB_ONE-freq);
             };
  // (symbol i goes with state i & 1; two at a time so that both states stay in registers)
  u32 x0 = RANS_L;
  u32 x1 = RANS_L;
  usize i = ops.size();
  if( (i&1)==1 ) {
    i -= 1;
    x0 = put(x0, ops[i]);
  }
  while( i>0 ) {
    x1 = put(x1, ops[i-1]);
    x0 = put(x0, ops[i-2]);
    i -= 2;
  }
  for( u32 s : Arr<u32, 3>{x1, x0, blocks} ) {
    words[n] = (u16)s;
    words[n+1] = (u16)(s>>16);
    n += 2;
  }
  out.reserve(out.size()+n*2);
  for( usize k = n; k-->0; ) {
    u16 w = words[k];
    out.push_back((u8)(w>>8));
    out.push_back((u8)w);
  }
  ops.clear();
  blocks = 0;
}
