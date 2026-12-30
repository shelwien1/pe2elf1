// clsrc part K sets h e file: the kernels of many_cl.inc (part 3: bm_code, 2:
// the updates; h 0: no network) as a source file, their options on stdout; for
// a compiler that tells of a device that is not there (clang to nvptx, then
// ptxas -v: the registers and the spills of sm_70)
#define main gstt2_main
#include "../gstt2.cpp"
#undef main
int main(int ac, char** av) {
  if( ac<7 ) return 1;
  ManyCl::Prog p;
  p.z = {atoi(av[2]), atoi(av[3]), atoi(av[4]), atoi(av[5]), 8, BK_MAXLANES};
  std::string src, o;
  ManyCl::Source(p.z, atoi(av[1]), src, o);
  FILE* f = fopen(av[6], "wb");
  if( !f || fwrite(src.data(), 1, src.size(), f)!=src.size() || fclose(f) ) return 1;
  printf("%s%s\n", o.c_str(), ManyCl::Places(p).c_str());
}
