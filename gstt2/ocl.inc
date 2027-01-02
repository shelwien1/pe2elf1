// ocl.inc (gstt2) - the OpenCL host side: loading, device listing (gstt2 l), the
// device chosen with -d, program builds, buffers, launches and the -v
// device statistics.
//
// Nothing here is required.  Without -d gstt2 runs on the host only, and a
// device that cannot be opened, or any call that fails, reports the error
// and leaves the work to the host code path, which is still there and is
// what the device results are checked against.
//
// The ICD loader is opened at run time on every platform (dlopen /
// LoadLibraryA), so a build with OpenCL support still starts on a machine
// with no OpenCL installed.  The headers are only needed to build: without
// <CL/cl.h> the program is built with no device support at all.

#if !defined(GSTT_OPENCL)
#if defined(__has_include)
#if __has_include(<CL/cl.h>)
#define GSTT_OPENCL 1
#endif
#endif
#endif
#if !defined(GSTT_OPENCL)
#define GSTT_OPENCL 0
#pragma message("CL/cl.h not found: this gstt2 is built for the host only, without OpenCL")
#endif

// -K dir, or GSTT2_CL_CACHE=dir: where the built OpenCL programs are kept
static std::string g_cl_cache;

#if GSTT_OPENCL

#define CL_TARGET_OPENCL_VERSION 300
#define CL_USE_DEPRECATED_OPENCL_1_2_APIS
#include <CL/cl.h>
#include <map>
#include <set>
#include <string>
#include <vector>

#if defined(_WIN32) || defined(_MSC_VER)
extern "C" {
typedef int(__stdcall* OCL_PROC)();
__declspec(dllimport) void* __stdcall LoadLibraryA(const char*);
__declspec(dllimport) OCL_PROC __stdcall GetProcAddress(void*, const char*);
}
static void* OclOpenLib() { return LoadLibraryA("OpenCL.dll"); }
static void* OclSym(void* h, const char* n) { return (void*)GetProcAddress(h, n); }
#else
#include <dlfcn.h>
static void* OclOpenLib() {
  static const char* names[] = {"libOpenCL.so.1", "libOpenCL.so",
                                "/System/Library/Frameworks/OpenCL.framework/OpenCL"};
  for( const char* n : names )
    if( void* h = dlopen(n, RTLD_NOW|RTLD_LOCAL) ) return h;
  return 0;
}
static void* OclSym(void* h, const char* n) { return dlsym(h, n); }
#endif

// every entry point used; of the two queue constructors one has to be there
#define OCL_EACH(F)                                                          \
  F(clGetPlatformIDs) F(clGetPlatformInfo) F(clGetDeviceIDs)                 \
  F(clGetDeviceInfo) F(clCreateContext) F(clCreateProgramWithSource)         \
  F(clBuildProgram) F(clGetProgramBuildInfo) F(clCreateKernel)               \
  F(clGetKernelWorkGroupInfo) F(clCreateBuffer) F(clSetKernelArg)            \
  F(clEnqueueNDRangeKernel) F(clEnqueueReadBuffer) F(clEnqueueWriteBuffer)   \
  F(clFlush) F(clFinish) F(clWaitForEvents) F(clGetEventProfilingInfo) F(clReleaseEvent)\
  F(clReleaseProgram) F(clReleaseKernel) F(clReleaseMemObject)               \
  F(clReleaseCommandQueue) F(clReleaseContext)
#define OCL_EACH_OPT(F) F(clCreateCommandQueueWithProperties) F(clCreateCommandQueue) F(clSetEventCallback) \
  F(clGetProgramInfo) F(clCreateProgramWithBinary) F(clSVMAlloc) F(clSVMFree) F(clSetKernelArgSVMPointer)

#define OCL_PTR(n) static decltype(&::n) p_##n = 0;
OCL_EACH(OCL_PTR)
OCL_EACH_OPT(OCL_PTR)
#undef OCL_PTR

// 1: loaded; 0: no loader, or one without the entry points
static int OclLoad() {
  static std::mutex mx;                          // (devices may open in threads of their own)
  std::lock_guard<std::mutex> g(mx);
  static int state = -1;
  if( state>=0 ) return state;
  state = 0;
  void* h = OclOpenLib();
  if( !h ) return 0;
  int ok = 1;
#define OCL_GET(n) p_##n = (decltype(p_##n))OclSym(h, #n); if( !p_##n ) ok = 0;
  OCL_EACH(OCL_GET)
#undef OCL_GET
#define OCL_GETOPT(n) p_##n = (decltype(p_##n))OclSym(h, #n);
  OCL_EACH_OPT(OCL_GETOPT)
#undef OCL_GETOPT
  if( !p_clCreateCommandQueueWithProperties && !p_clCreateCommandQueue ) ok = 0;
  return state = ok;
}

static const char* OclErr(cl_int e) {
  switch( e ) {
#define E(x) case x: return #x;
    E(CL_SUCCESS) E(CL_DEVICE_NOT_FOUND) E(CL_DEVICE_NOT_AVAILABLE) E(CL_COMPILER_NOT_AVAILABLE)
    E(CL_MEM_OBJECT_ALLOCATION_FAILURE) E(CL_OUT_OF_RESOURCES) E(CL_OUT_OF_HOST_MEMORY)
    E(CL_BUILD_PROGRAM_FAILURE) E(CL_INVALID_VALUE) E(CL_INVALID_DEVICE) E(CL_INVALID_CONTEXT)
    E(CL_INVALID_COMMAND_QUEUE) E(CL_INVALID_MEM_OBJECT) E(CL_INVALID_BINARY) E(CL_INVALID_PROGRAM)
    E(CL_INVALID_PROGRAM_EXECUTABLE) E(CL_INVALID_KERNEL_NAME) E(CL_INVALID_KERNEL)
    E(CL_INVALID_ARG_INDEX) E(CL_INVALID_ARG_VALUE) E(CL_INVALID_ARG_SIZE) E(CL_INVALID_KERNEL_ARGS)
    E(CL_INVALID_WORK_DIMENSION) E(CL_INVALID_WORK_GROUP_SIZE) E(CL_INVALID_WORK_ITEM_SIZE)
    E(CL_INVALID_GLOBAL_WORK_SIZE) E(CL_INVALID_BUFFER_SIZE) E(CL_INVALID_OPERATION)
#undef E
    case -9999: return "NVIDIA's error -9999 (an illegal read or write of a buffer)";
    default: { static thread_local char z[32]; snprintf(z, sizeof(z), "error %d", int(e)); return z; }
  }
}

// a string property, whatever its length (a GPU's extensions run to kilobytes)
template<class Id, class Get> static std::string OclStr(Get get, Id id, cl_uint what) {
  size_t n = 0;
  if( get(id, what, 0, 0, &n)!=CL_SUCCESS || !n ) return "";
  std::string s(n, 0);
  if( get(id, what, n, &s[0], 0)!=CL_SUCCESS ) return "";
  return s.c_str();
}
static std::string OclDevStr(cl_device_id d, cl_device_info i) { return OclStr(p_clGetDeviceInfo, d, i); }
static std::string OclPlatStr(cl_platform_id p, cl_platform_info i) { return OclStr(p_clGetPlatformInfo, p, i); }
static const char* OclType(cl_device_type t) {
  if( t&CL_DEVICE_TYPE_GPU ) return "GPU";
  if( t&CL_DEVICE_TYPE_CPU ) return "CPU";
  if( t&CL_DEVICE_TYPE_ACCELERATOR ) return "ACC";
  return "OTHER";
}

// the progress line's marks (progress.inc): a launch's event, once it has
// run, tells how far the step is.  The device's slot, the step's generation
// and the units go in the callback's pointer, so a late callback needs
// nothing kept alive (32-bit pointers: the slot, and the units in 16s).
static void* OclPack(int slot, uint g, qword u) {
  if( sizeof(void*)<8 ) return (void*)(uintptr_t)((qword(slot)<<28)|std::min<qword>(u>>4, 0xFFFFFFFu));
  return (void*)(uintptr_t)((qword(slot)<<60)|(qword(g&0xFFFFF)<<40)|std::min<qword>(u, (qword(1)<<40)-1));
}
static void CL_CALLBACK OclMark(cl_event, cl_int st, void* p) {
  if( st!=CL_COMPLETE ) return;
  const qword v = qword(uintptr_t(p));
  if( sizeof(void*)<8 ) g_prog.DevAt(int(v>>28)&15, g_prog.DevGen(int(v>>28)&15), (v&0xFFFFFFFu)<<4);
  else g_prog.DevAt(int(v>>60), uint(v>>40)&0xFFFFF, v&((qword(1)<<40)-1));
}

// When to wait for the queue, in a run that may be stopped or tells how far
// it is: every so many rounds of launches, as many as take 20 to 60 ms (a
// stop waits for what is queued; a wait costs about 0.1 ms)
struct Pace {
  uint each = 2, from = 0;
  double t = wall();
  bool Due(uint k) const { return k+1-from>=each; }
  void Did(uint k) {
    const double x = wall(), dt = x-t;
    if( dt<0.02 ) each = std::min(2048u, each*2);
    else if( dt>0.06 ) each = std::max(1u, uint(each*0.04/dt));
    t = x; from = k+1;
  }
};

static std::recursive_mutex g_ocl_open;          // one device after another opens
// every (platform, device) pair, in the order -d counts them (upto: up to
// that one; a platform's devices cost time to list on some)
struct OclDevList {
  std::vector<cl_platform_id> plat;
  std::vector<cl_device_id> dev;
  void Enumerate(int upto = -1) {
    std::lock_guard<std::recursive_mutex> g(g_ocl_open);
    cl_uint np = 0;
    if( !OclLoad() || p_clGetPlatformIDs(0, 0, &np)!=CL_SUCCESS || !np ) return;
    std::vector<cl_platform_id> ps(np);
    p_clGetPlatformIDs(np, ps.data(), 0);
    for( cl_uint i = 0; i<np && (upto<0 || (int)dev.size()<=upto); i++ ) {
      cl_uint nd = 0;
      if( p_clGetDeviceIDs(ps[i], CL_DEVICE_TYPE_ALL, 0, 0, &nd)!=CL_SUCCESS || !nd ) continue;
      std::vector<cl_device_id> ds(nd);
      p_clGetDeviceIDs(ps[i], CL_DEVICE_TYPE_ALL, nd, ds.data(), 0);
      for( auto d : ds ) { plat.push_back(ps[i]); dev.push_back(d); }
    }
  }
};

// what the driver itself has to say about a failure (a few lines of it)
static void CL_CALLBACK OclNotify(const char* what, const void*, size_t, void*) {
  static std::atomic<int> n{0};
  if( what && *what && n.fetch_add(1)<8 ) say("gstt2: opencl: the driver: %s\n", what);
}

// The opened device.  Every failure is reported once and turns the device
// off: the callers then run the host code, or open it again (Reopen).
struct OclDev {
  int ok = 0, prof = 0, index = -1;
  int slot = 0;                                 // its place on the progress line, below Progress::SLOTS
  cl_platform_id plat = 0;
  cl_device_id dev = 0;
  cl_context ctx = 0;
  cl_command_queue q = 0;
  size_t maxwg = 0;
  cl_uint cu = 0;                               // compute units
  cl_uint vf = 0;                               // floats of a vector register
  bool nvopt = false;                           // NVIDIA's compiler options (the register cap)
  int cc = 0;                                   // NVIDIA's compute capability, 86 for 8.6; 0: not known
  cl_ulong maxbuf = 0, gmem = 0;
  size_t maxparam = 1024;                       // bytes of a launch's arguments
  cl_device_type type = 0;
  std::string name;
  std::map<std::string, cl_program> progs;
  // -v: device time and launches per kernel, transfers, build time
  // a kernel's launches: their time, and how it spreads (16 bins an octave
  // of microseconds, from a quarter)
  struct KStat {
    double ms = 0, mx = 0; long n = 0, nt = 0; uint h[288] = {};
    double At(double f) const {                  // the time that a fraction f of the launches took at most, us
      long c = 0;
      for( int i = 0; i<288; i++ ) if( (c += h[i])>=f*nt ) return std::min(mx*1000, exp2((i-31.5)/16));
      return mx*1000;
    }
  };
  std::map<std::string, KStat> kst;
  struct Ev { cl_event e; KStat* s; int tag; };
  std::vector<Ev> evs;                                     // launches whose times are not read yet
  // the times of the launches with a tag (Launch's), added up
  enum { NTAG = 32 };
  double tsum[NTAG] = {}; long tcnt[NTAG] = {};
  double up = 0, down = 0, build_s = 0, open_s = 0;
  long nup = 0, ndown = 0;
  // -K dir (GSTT2_CL_CACHE=dir): each program's binary goes to dir (NVIDIA's
  // binary is its PTX), with a .txt of its options and build log beside it,
  // and later runs load it instead of building.  A file's name is the
  // program's and a hash of its source, its options, the platform, the
  // device and the driver.  What goes wrong is said, once a kind
  std::string cache, cid;
  int cache_hits = 0, cache_saved = 0;
  bool cache_err = false, cache_nobin = false, cached = false;   // cached: the last Program came from the cache
  std::vector<cl_program> loaded;               // the programs that did
  std::map<cl_program, std::string> saved_log;  // their logs when they were built (the cache's .txt)
  // a failure's report: the last launch, and how many since the host last
  // waited for the device (a kernel's fault shows at the next wait)
  const std::string* last = 0;
  long since = 0;
  long tested = 0;                              // GSTT2_CL_FAIL: the launches so far

  ~OclDev() { Close(); }

  int Fail(const char* what, cl_int e) {
    if( last && since ) say("gstt2: opencl: %s: %s (%ld launch%s since the last wait, the last %s)\n", what, OclErr(e), since, since>1 ? "es" : "", last->c_str());
    else say("gstt2: opencl: %s: %s\n", what, OclErr(e));
    ok = 0;
    return 0;
  }

  // GSTT2_CL_FAIL=n: the test's launches between failures; after the first
  // one of -n the device does not open again in this process
  static long TestFail() {
    static const long n = getenv("GSTT2_CL_FAIL") ? atol(getenv("GSTT2_CL_FAIL")) : 0;
    return n;
  }

  // a device's type, without opening it; 0: there is none
  static cl_device_type TypeOf(int index) {
    OclDevList l;
    l.Enumerate(index);
    cl_device_type t = 0;
    if( index>=0 && index<int(l.dev.size()) ) p_clGetDeviceInfo(l.dev[index], CL_DEVICE_TYPE, sizeof(t), &t, 0);
    return t;
  }
  int Open(int index, int profile) {
    std::lock_guard<std::recursive_mutex> g(g_ocl_open);
    const double t0 = wall();
    prof = profile;
    OclDevList l;
    l.Enumerate(index);
    if( l.dev.empty() ) { say("gstt2: opencl: no devices (gstt2 l lists them)\n"); return 0; }
    if( index<0 || index>=(int)l.dev.size() ) {
      say("gstt2: opencl: -d %d: there %s %zu device%s (gstt2 l lists them)\n", index,
              l.dev.size()==1 ? "is" : "are", l.dev.size(), l.dev.size()==1 ? "" : "s");
      return 0;
    }
    this->index = index;
    plat = l.plat[index];
    dev = l.dev[index];
    cl_int e = CL_SUCCESS;
    cl_context_properties props[] = {CL_CONTEXT_PLATFORM, (cl_context_properties)plat, 0};
    ctx = p_clCreateContext(props, 1, &dev, OclNotify, 0, &e);
    if( e!=CL_SUCCESS ) return Fail("clCreateContext", e);
    if( p_clCreateCommandQueueWithProperties ) {
      const cl_queue_properties qp[] = {CL_QUEUE_PROPERTIES, CL_QUEUE_PROFILING_ENABLE, 0};
      q = p_clCreateCommandQueueWithProperties(ctx, dev, prof ? qp : 0, &e);
    } else
      q = p_clCreateCommandQueue(ctx, dev, prof ? CL_QUEUE_PROFILING_ENABLE : 0, &e);
    if( e!=CL_SUCCESS ) return Fail("clCreateCommandQueue", e);
    p_clGetDeviceInfo(dev, CL_DEVICE_MAX_WORK_GROUP_SIZE, sizeof(maxwg), &maxwg, 0);
    p_clGetDeviceInfo(dev, CL_DEVICE_TYPE, sizeof(type), &type, 0);
    p_clGetDeviceInfo(dev, CL_DEVICE_MAX_MEM_ALLOC_SIZE, sizeof(maxbuf), &maxbuf, 0);
    p_clGetDeviceInfo(dev, CL_DEVICE_MAX_COMPUTE_UNITS, sizeof(cu), &cu, 0);
    nvopt = OclDevStr(dev, CL_DEVICE_EXTENSIONS).find("cl_nv_compiler_options")!=std::string::npos;
    cl_uint c1 = 0, c0 = 0;
    cc = 0;
    if( OclDevStr(dev, CL_DEVICE_EXTENSIONS).find("cl_nv_device_attribute_query")!=std::string::npos &&
        p_clGetDeviceInfo(dev, 0x4000 /* CL_DEVICE_COMPUTE_CAPABILITY_MAJOR_NV */, sizeof(c1), &c1, 0)==CL_SUCCESS &&
        p_clGetDeviceInfo(dev, 0x4001 /* ..._MINOR_NV */, sizeof(c0), &c0, 0)==CL_SUCCESS ) cc = int(c1*10+c0);
    p_clGetDeviceInfo(dev, CL_DEVICE_GLOBAL_MEM_SIZE, sizeof(gmem), &gmem, 0);
    p_clGetDeviceInfo(dev, CL_DEVICE_MAX_PARAMETER_SIZE, sizeof(maxparam), &maxparam, 0);
    p_clGetDeviceInfo(dev, CL_DEVICE_NATIVE_VECTOR_WIDTH_FLOAT, sizeof(vf), &vf, 0);
    open_s = wall()-t0;
    name = std::string("[")+OclType(type)+"] "+OclDevStr(dev, CL_DEVICE_NAME)+" ("+
           OclPlatStr(plat, CL_PLATFORM_NAME)+")";
    cache = g_cl_cache;
    if( cache.empty() ) if( const char* c = getenv("GSTT2_CL_CACHE") ) cache = c;
    if( !cache.empty() ) {
      while( cache.size()>1 && (cache.back()=='/' || cache.back()=='\\') ) cache.pop_back();
      cid = OclPlatStr(plat, CL_PLATFORM_NAME)+", "+OclPlatStr(plat, CL_PLATFORM_VERSION)+"; "+OclDevStr(dev, CL_DEVICE_NAME)+", "+
            OclDevStr(dev, CL_DEVICE_VERSION)+", driver "+OclDevStr(dev, CL_DRIVER_VERSION);
      if( !MakeDir(cache.c_str()) ) {
        say("gstt2: opencl: kernel cache: cannot make the directory %s: %s; no cache\n", FullPath(cache).c_str(), strerror(errno));
        cache.clear();
      } else if( prof && !reopened ) say("opencl: kernel cache %s\n", FullPath(cache).c_str());
    }
    return ok = 1;
  }

  void Close() {
    Times();
    for( auto& p : progs ) if( p.second ) p_clReleaseProgram(p.second);
    progs.clear();
    loaded.clear();
    saved_log.clear();
    if( q ) p_clReleaseCommandQueue(q);
    if( ctx ) p_clReleaseContext(ctx);
    q = 0; ctx = 0; ok = 0;
    last = 0; since = 0;
  }
  // after a failure: the device anew, its programs built again (or loaded
  // from the cache); what used it has to let go of its kernels and buffers
  // first
  int reopens = 0;                               // how many times that worked
  bool reopened = false;
  int Reopen() {
    if( index<0 ) return 0;
    Close();
    if( TestFail()<0 ) return Fail("GSTT2_CL_FAIL", CL_DEVICE_NOT_AVAILABLE);
    reopened = true;
    const double o = open_s;
    const int r = Open(index, prof);
    open_s += o;
    reopens += r;
    return r;
  }

  // a program's binary (NVIDIA: PTX, with its terminating zero); empty if
  // there is none
  std::string Binary(cl_program p) {
    size_t n = 0;
    if( !p || !p_clGetProgramInfo || p_clGetProgramInfo(p, CL_PROGRAM_BINARY_SIZES, sizeof(n), &n, 0)!=CL_SUCCESS || !n ) return "";
    std::string s(n, 0);
    byte* d = (byte*)&s[0];
    if( p_clGetProgramInfo(p, CL_PROGRAM_BINARIES, sizeof(d), &d, 0)!=CL_SUCCESS ) return "";
    return s;
  }
  // a program from a binary; 0 if it does not build (*log: why, if known)
  cl_program FromBinary(const std::string& s, const char* opts, std::string* log = 0) {
    if( !p_clCreateProgramWithBinary || s.empty() ) return 0;
    const byte* c = (const byte*)s.data();
    size_t n = s.size();
    cl_int e = CL_SUCCESS, st = CL_SUCCESS;
    cl_program x = p_clCreateProgramWithBinary(ctx, 1, &dev, &n, &c, &st, &e);
    if( e!=CL_SUCCESS || !x ) { if( log ) *log = "clCreateProgramWithBinary: "+std::to_string(e); return 0; }
    if( p_clBuildProgram(x, 1, &dev, opts, 0, 0)!=CL_SUCCESS ) { if( log ) *log = Log(x); p_clReleaseProgram(x); return 0; }
    return x;
  }
  // PTX that another compiler wrote, as NVIDIA's OpenCL takes it: its target
  // texmode_independent, and its kernels' 64-bit parameters pointers to
  // global memory (nvcc's PTX has neither; clang's nvcl PTX has both)
  static void PtxForCl(std::string& s) {
    const size_t t = s.find("\n.target ");
    if( t!=std::string::npos ) {
      size_t e = s.find('\n', t+1);
      if( e!=std::string::npos && s.substr(t, e-t).find("texmode")==std::string::npos ) {
        if( s[e-1]=='\r' ) e--;
        s.insert(e, ", texmode_independent");
      }
    }
    for( size_t a = s.find(".entry "); a!=std::string::npos; a = s.find(".entry ", a+1) ) {
      size_t z = s.find(')', a);
      for( size_t p = s.find(".param .u64 ", a); p<z; p = s.find(".param .u64 ", p+1) )
        if( s.compare(p+12, 4, ".ptr")!=0 ) { s.insert(p+12, ".ptr .global .align 1 "); z += 22; }
    }
  }
  // clang (newer than 18) compiles an OpenCL kernel k to a .func
  // __clang_ocl_kern_imp_k that k's .entry only calls: k is then a
  // function's body, which reads its by-value struct from local memory
  // (ld.local), gets its other parameters copied and its register cap
  // through a call.  This moves the function's body into the entry, its
  // parameters the entry's, the struct read with ld.param through the
  // addresses made of its own (as NVIDIA's PTX reads it).  1: done, 0: no
  // such function, -1: a function this cannot move (s as it was).
  static int PtxInlineStub(std::string& s, const std::string& k) {
    const std::string imp = "__clang_ocl_kern_imp_"+k, fn = "\n.func "+imp;
    if( s.find(fn)==std::string::npos ) return 0;
    std::string t = s;
    auto close = [&t](size_t a) {               // the '}' of the '{' at a
      int d = 0;
      for( size_t i = a; i<t.size(); i++ ) {
        if( t[i]=='/' && i+1<t.size() && t[i+1]=='/' ) { i = t.find('\n', i); if( i==std::string::npos ) break; continue; }
        if( t[i]=='{' ) d++;
        else if( t[i]=='}' && --d==0 ) return i;
      }
      return std::string::npos;
    };
    auto open = [&t](size_t a) {                // the '{' after a, past comments
      for( size_t i = a; i<t.size(); i++ ) {
        if( t[i]=='/' && i+1<t.size() && t[i+1]=='/' ) { i = t.find('\n', i); if( i==std::string::npos ) break; continue; }
        if( t[i]=='{' ) return i;
        if( t[i]==';' ) break;
      }
      return std::string::npos;
    };
    // the function's definition (a declaration ends its parameters with ';')
    size_t f = std::string::npos, fb = 0;
    for( size_t a = t.find(fn); a!=std::string::npos && f==std::string::npos; a = t.find(fn, a+1) ) {
      const size_t p = t.find("\n)", a);
      if( p==std::string::npos ) return -1;
      if( (fb = open(p+2))!=std::string::npos ) f = a;
    }
    const size_t fe = f==std::string::npos ? f : close(fb);
    if( fe==std::string::npos ) return -1;
    std::string body = t.substr(fb+1, fe-fb-1);
    for( size_t p = 0; (p = body.find(imp+"_param_", p))!=std::string::npos; p += k.size() )
      body.replace(p, imp.size(), k);
    // the struct's address and the addresses made of it: then only loads
    std::vector<std::string> ls;
    for( size_t a = 0, b; a<body.size(); a = b+1 ) {
      b = body.find('\n', a);
      if( b==std::string::npos ) b = body.size();
      ls.push_back(body.substr(a, b-a));
    }
    auto regs = [](const std::string& l) {      // its registers, the first the destination
      std::vector<std::string> r;
      const size_t c = l.find("//");
      for( size_t i = 0; i<l.size() && i<c; i++ )
        if( l[i]=='%' && i+1<l.size() && isalpha((unsigned char)l[i+1]) ) {
          size_t j = i+1;
          while( j<l.size() && (isalnum((unsigned char)l[j]) || l[j]=='_') ) j++;
          r.push_back(l.substr(i, j-i));
          i = j-1;
        }
      return r;
    };
    auto op = [](const std::string& l) { const size_t a = l.find_first_not_of(" \t"); return a==std::string::npos ? std::string() : l.substr(a, l.find_first_of(" \t", a)-a); };
    std::set<std::string> D;
    for( const std::string& l : ls )
      if( (op(l)=="mov.b64" || op(l)=="mov.u64") && l.find(", "+k+"_param_0;")!=std::string::npos && !regs(l).empty() ) D.insert(regs(l)[0]);
    for( bool more = true; more; ) {
      more = false;
      for( const std::string& l : ls ) {
        const std::string o = op(l);
        if( o!="add.s64" && o!="add.u64" && o!="mov.b64" && o!="mov.u64" ) continue;
        const std::vector<std::string> r = regs(l);
        if( r.size()<2 || D.count(r[0]) ) continue;
        for( size_t i = 1; i<r.size(); i++ ) if( D.count(r[i]) ) { D.insert(r[0]); more = true; break; }
      }
    }
    for( std::string& l : ls ) {
      const std::vector<std::string> r = regs(l);
      bool any = false;
      for( const std::string& x : r ) any |= D.count(x)>0;
      if( !any ) continue;
      const std::string o = op(l);
      if( (o.compare(0, 4, "add.")==0 || o.compare(0, 4, "mov.")==0) && D.count(r[0]) ) continue;
      const size_t q = l.find('[');
      if( o.compare(0, 9, "ld.local.")!=0 || q==std::string::npos ) return -1;
      bool addr = false, other = false;
      for( const std::string& x : regs(l.substr(0, q)) ) other |= D.count(x)>0;
      for( const std::string& x : regs(l.substr(q)) ) addr |= D.count(x)>0;
      if( other || !addr ) return -1;
      l.replace(l.find("ld.local."), 9, "ld.param.");
    }
    body.clear();
    for( size_t i = 0; i<ls.size(); i++ ) body += ls[i]+(i+1<ls.size() ? "\n" : "");
    // the definition out (and its ".globl" comment), the declarations out
    size_t a = f+1;
    const size_t lb = f ? t.rfind('\n', f-1) : std::string::npos;
    const std::string gl = "\t// .globl\t"+imp;          // (its line may end in \r)
    if( lb!=std::string::npos && f-lb-1>=gl.size() && f-lb-1<=gl.size()+1 && t.compare(lb+1, gl.size(), gl)==0 ) a = lb+1;
    t.erase(a, fe+1-a);
    for( size_t d; (d = t.find(fn))!=std::string::npos; ) {
      const size_t p = t.find("\n)", d), c = p==std::string::npos ? p : t.find(';', p);
      if( c==std::string::npos ) return -1;
      t.erase(d+1, c-d);
    }
    // the entry's body: the function's
    const size_t e = t.find("\n.entry "+k+"(");
    const size_t ep = e==std::string::npos ? e : t.find("\n)", e);
    const size_t eb = ep==std::string::npos ? ep : open(ep+2);
    const size_t ee = eb==std::string::npos ? eb : close(eb);
    if( ee==std::string::npos ) return -1;
    t.replace(eb+1, ee-eb-1, body);
    if( t.find(imp)!=std::string::npos ) return -1;
    s = t;
    return 1;
  }
  static bool IsPtx(const std::string& s) { return s.find(".version")!=std::string::npos && s.find(".target")!=std::string::npos; }
  // the cache's file for a program (without its extension)
  std::string CacheName(const std::string& key, const std::string& tag) const {
    char h[24];
    snprintf(h, sizeof(h), "%016llx", (unsigned long long)Hash64(cid+"\n"+key));
    return cache+"/"+(tag.empty() ? std::string("prog") : tag)+"-"+h;
  }
  cl_program Load(const std::string& f, const char* opts) {
    for( int b = 0; b<2; b++ ) {
      const std::string n = f+(b ? ".bin" : ".ptx");
      FILE* h = fopen(n.c_str(), "rb");
      if( !h ) continue;
      std::string s;
      char buf[65536];
      for( size_t r; (r = fread(buf, 1, sizeof(buf), h))>0; ) s.append(buf, r);
      fclose(h);
      if( !b ) s += '\0';                         // (a .ptx is written without it)
      if( cl_program p = FromBinary(s, opts) ) {
        // the log of its first build, for what a build from the binary may
        // not say again (NVIDIA's registers)
        if( FILE* g = fopen((f+".txt").c_str(), "rb") ) {
          std::string t;
          for( size_t r; (r = fread(buf, 1, sizeof(buf), g))>0; ) t.append(buf, r);
          fclose(g);
          const size_t k = t.find("\nbuild log:\n");
          if( k!=std::string::npos ) saved_log[p] = t.substr(k+12);
        }
        return p;
      }
      say("gstt2: opencl: kernel cache: %s does not build; the source is compiled\n", n.c_str());
    }
    return 0;
  }
  static bool Exists(const std::string& f) { FILE* h = fopen(f.c_str(), "rb"); if( h ) fclose(h); return h!=0; }
  // f written whole, or not at all; an error: what went wrong
  const char* Put(const std::string& f, const std::string& s) const {
    const std::string t = f+"."+std::to_string(index)+".tmp";       // (another device of the kind may write it too)
    FILE* h = fopen(t.c_str(), "wb");
    if( !h ) return strerror(errno);
    const bool w = fwrite(s.data(), 1, s.size(), h)==s.size();
    const int e = errno;
    if( fclose(h)!=0 || !w ) { remove(t.c_str()); return strerror(w ? errno : e); }
    remove(f.c_str());
    if( rename(t.c_str(), f.c_str())==0 ) return 0;
    const int r = errno;
    remove(t.c_str());
    return Exists(f) ? 0 : strerror(r);
  }
  void Save(cl_program p, const std::string& f, const std::string& opts, const std::string& tag) {
    std::string s = Binary(p);
    if( IsPtx(s) ) while( !s.empty() && !s.back() ) s.pop_back();
    if( s.empty() ) {
      if( !cache_nobin ) cache_nobin = true, say("gstt2: opencl: kernel cache: the driver gives no binary for %s; nothing to keep\n", tag.c_str());
      return;
    }
    const std::string info = "gstt2 built " __DATE__ " " __TIME__ "\n"+cid+"\n"+tag+"\noptions: "+opts+"\n\nbuild log:\n"+Log(p);
    const std::string b = f+(IsPtx(s) ? ".ptx" : ".bin");
    const char* e = Put(b, s);
    if( !e && !(e = Put(f+".txt", info)) ) cache_saved++;
    else if( !cache_err ) cache_err = true, say("gstt2: opencl: kernel cache: cannot write %s: %s\n", FullPath(b).c_str(), e);
  }

  // one program per source and build options, built once (try_it: a failure
  // to build is no error).  tag: its name in GSTT2_CL_CACHE
  cl_program Program(const std::string& src, const std::string& opts, bool try_it = false, const std::string& tag = std::string()) {
    if( !ok ) return 0;
    const std::string key = opts+"\n"+src;
    auto it = progs.find(key);
    if( it!=progs.end() ) { cached = it->second && std::count(loaded.begin(), loaded.end(), it->second); return it->second; }
    const double t0 = wall();
    std::string file;
    cached = false;
    if( !cache.empty() ) {
      file = CacheName(key, tag);
      if( cl_program p = Load(file, opts.c_str()) ) { cache_hits++; cached = true; loaded.push_back(p); build_s += wall()-t0; return progs[key] = p; }
    }
    cl_int e = CL_SUCCESS;
    const char* s = src.c_str();
    cl_program p = p_clCreateProgramWithSource(ctx, 1, &s, 0, &e);
    if( e!=CL_SUCCESS ) { Fail("clCreateProgramWithSource", e); return 0; }
    e = p_clBuildProgram(p, 1, &dev, opts.c_str(), 0, 0);
    if( e!=CL_SUCCESS && try_it ) { p_clReleaseProgram(p); return progs[key] = 0; }
    if( e!=CL_SUCCESS ) {
      size_t n = 0;
      p_clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, 0, 0, &n);
      if( n>1 ) {
        std::string log(n, 0);
        p_clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, n, &log[0], 0);
        say("gstt2: opencl: build log:\n%s\n", log.c_str());
      }
      p_clReleaseProgram(p);
      Fail("clBuildProgram", e);
      return 0;
    }
    build_s += wall()-t0;
    progs[key] = p;
    if( !file.empty() ) Save(p, file, opts, tag);
    return p;
  }

  // a built program's log (with -cl-nv-verbose: NVIDIA's register use);
  // one from the kernel cache: then the log of its first build
  std::string Log(cl_program p) {
    const auto it = p ? saved_log.find(p) : saved_log.end();
    std::string log;
    size_t n = 0;
    if( p && p_clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, 0, 0, &n)==CL_SUCCESS && n>=2 ) {
      log.assign(n, 0);
      p_clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, n, &log[0], 0);
      log.resize(strlen(log.c_str()));
    }
    return it==saved_log.end() ? log : log+"\n"+it->second;
  }

  // the registers of a kernel, from NVIDIA's log; 0: it does not say
  static int Regs(const std::string& log, const std::string& kernel) {
    const size_t a = log.find("function '"+kernel+"'"), u = a==std::string::npos ? a : log.find("Used ", a);
    return u==std::string::npos ? 0 : atoi(log.c_str()+u+5);
  }
  // PTX with a limit to the registers of a kernel, .maxnreg after its
  // parameters; false: this is not PTX, or it has no such kernel
  static bool PtxCap(std::string& s, const std::string& kernel, int cap) {
    if( s.find(".version")==std::string::npos ) return false;
    const std::string en = ".entry "+kernel;
    size_t a = s.find(en);
    while( a!=std::string::npos && (isalnum(byte(s[a+en.size()])) || s[a+en.size()]=='_') ) a = s.find(en, a+1);
    const size_t z = a==std::string::npos ? a : s.find('{', a);
    if( z==std::string::npos ) return false;
    const size_t m = s.find(".maxnreg", a);
    if( m<z ) s.erase(m, s.find_first_not_of("0123456789 \t\r\n", s.find_first_of("0123456789", m))-m);
    s.insert(s.find('{', a), ".maxnreg "+std::to_string(cap)+"\n");
    return true;
  }
  // PTX with a kernel's work-group size, .reqntid, if it has none (clang
  // leaves reqd_work_group_size out)
  static void PtxReqntid(std::string& s, const std::string& kernel, int n) {
    const size_t a = s.find(".entry "+kernel+"("), z = a==std::string::npos ? a : s.find('{', a);
    if( z==std::string::npos ) return;
    const std::string d = s.substr(a, z-a);
    if( d.find(".reqntid")==std::string::npos && d.find(".maxntid")==std::string::npos ) s.insert(z, ".reqntid "+std::to_string(n)+", 1, 1\n");
  }
  // NVIDIA: the program again, with a kernel limited to cap registers.  Its
  // driver takes -cl-nv-maxrregcount and may ignore it (581.57 does), but a
  // program's binary is its PTX.  0: it is not (why), or it does not build.
  // With GSTT2_CL_CACHE the PTX and its build log (the registers) go there
  // too, as tag-maxnregN
  cl_program Capped(cl_program p, const char* kernel, int cap, const char* opts, const char*& why, const std::string& tag = std::string()) {
    return Capped(p, {{kernel, cap}}, opts, why, tag);
  }
  // several kernels, each to its cap (tag-maxnregN-M..., in their order)
  cl_program Capped(cl_program p, const std::vector<std::pair<std::string, int>>& caps, const char* opts, const char*& why, const std::string& tag = std::string()) {
    why = "no binary";
    if( !ok || !p || !p_clCreateProgramWithBinary || caps.empty() ) return 0;
    std::string s = Binary(p);
    if( s.empty() ) return 0;
    why = "the binary is not PTX";
    std::string cn;
    for( const auto& c : caps ) {
      if( !PtxCap(s, c.first, c.second) ) return 0;
      cn += (cn.empty() ? "" : "-")+std::to_string(c.second);
    }
    why = "the PTX does not build";
    auto it = progs.find(s);
    if( it!=progs.end() ) return it->second;
    const double t0 = wall();
    cl_program x = FromBinary(s, opts);
    build_s += wall()-t0;
    if( x && !cache.empty() ) {
      const std::string t = (tag.empty() ? std::string("prog") : tag)+"-maxnreg"+cn, f = CacheName(s, t);
      if( !Exists(f+".txt") ) Save(x, f, opts, t);
    }
    return progs[s] = x;
  }

  // a kernel that can run work-groups of ls
  cl_kernel Kernel(cl_program p, const char* name, size_t ls) {
    if( !ok || !p ) return 0;
    cl_int e = CL_SUCCESS;
    cl_kernel k = p_clCreateKernel(p, name, &e);
    if( e!=CL_SUCCESS ) { Fail(name, e); return 0; }
    size_t wg = 0;
    p_clGetKernelWorkGroupInfo(k, dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof(wg), &wg, 0);
    if( ls && wg<ls ) {
      say("gstt2: opencl: %s runs work-groups of at most %zu, %zu needed\n", name, wg, ls);
      p_clReleaseKernel(k);
      ok = 0;
      return 0;
    }
    return k;
  }

  cl_mem Buf(cl_mem_flags f, size_t n) {
    if( !ok ) return 0;
    cl_int e = CL_SUCCESS;
    cl_mem m = p_clCreateBuffer(ctx, f, n ? n : 4, 0, &e);
    if( e!=CL_SUCCESS ) { Fail("clCreateBuffer", e); return 0; }
    return m;
  }
  // memory that kernels and the host both use where it is, with no transfers:
  // what one of them wrote the other one sees after Wait, or with the next
  // launch; 0: not on this device (OpenCL 2.0's fine-grained buffers)
  void* Shared(size_t n) {
    cl_device_svm_capabilities c = 0;
    if( !ok || !p_clSVMAlloc || !p_clSVMFree || !p_clSetKernelArgSVMPointer ) return 0;
    if( const char* e = getenv("GSTT2_CL_SVM") ) if( !atoi(e) ) return 0;   // (a test)
    if( p_clGetDeviceInfo(dev, CL_DEVICE_SVM_CAPABILITIES, sizeof(c), &c, 0)!=CL_SUCCESS || !(c&CL_DEVICE_SVM_FINE_GRAIN_BUFFER) ) return 0;
    return p_clSVMAlloc(ctx, CL_MEM_READ_WRITE|CL_MEM_SVM_FINE_GRAIN_BUFFER, n, 64);
  }
  void Unshare(void* p) { if( p ) p_clSVMFree(ctx, p); }
  // wait false: p is in use until a later transfer that waits, or Finish
  int Write(cl_mem m, const void* p, size_t n, size_t at = 0, bool wait = true) {
    if( !ok ) return 0;
    if( !n ) return 1;
    cl_int e = p_clEnqueueWriteBuffer(q, m, wait ? CL_TRUE : CL_FALSE, at, n, p, 0, 0, 0);
    if( e!=CL_SUCCESS ) return Fail("clEnqueueWriteBuffer", e);
    if( wait ) since = 0;
    up += double(n); nup++;
    return 1;
  }
  int Read(cl_mem m, void* p, size_t n, size_t at = 0, bool wait = true) {
    if( !ok ) return 0;
    if( !n ) return 1;
    cl_int e = p_clEnqueueReadBuffer(q, m, wait ? CL_TRUE : CL_FALSE, at, n, p, 0, 0, 0);
    if( e!=CL_SUCCESS ) return Fail("clEnqueueReadBuffer", e);
    if( wait ) since = 0;
    down += double(n); ndown++;
    return 1;
  }

  // starts the queued launches
  int Flush() {
    if( !ok ) return 0;
    const cl_int e = p_clFlush(q);
    return e==CL_SUCCESS ? 1 : Fail("clFlush", e);
  }
  // waits for them
  int Finish() {
    if( !ok ) return 0;
    const cl_int e = p_clFinish(q);
    Times();
    if( e!=CL_SUCCESS ) return Fail("clFinish", e);
    since = 0;
    return 1;
  }
  // after a failure: until nothing of what was queued is under way
  void Drain() { if( q ) p_clFinish(q); }
  // -v: adds up the times of the launches so far, waiting for them
  void Times() {
    for( auto& x : evs ) {
      cl_ulong t0 = 0, t1 = 0;
      p_clWaitForEvents(1, &x.e);
      p_clGetEventProfilingInfo(x.e, CL_PROFILING_COMMAND_START, sizeof(t0), &t0, 0);
      p_clGetEventProfilingInfo(x.e, CL_PROFILING_COMMAND_END, sizeof(t1), &t1, 0);
      if( t1>t0 ) {
        const double ms = double(t1-t0)/1e6;
        KStat& s = *x.s;
        s.ms += ms; s.mx = std::max(s.mx, ms); s.nt++;
        s.h[std::min(287, std::max(0, int(floor(log2(ms*1000)*16))+32))]++;
        if( x.tag>=0 ) { tsum[x.tag] += ms; tcnt[x.tag]++; }
      }
      p_clReleaseEvent(x.e);
    }
    evs.clear();
  }

  // arguments, in order: cl_mem, int, uint, float as they are given
  struct Arg {
    const void* p; size_t n;
    Arg(const cl_mem& m) : p(&m), n(sizeof(cl_mem)) {}
    Arg(const int& v) : p(&v), n(sizeof(int)) {}
    Arg(const uint& v) : p(&v), n(sizeof(uint)) {}
    Arg(const float& v) : p(&v), n(sizeof(float)) {}
    Arg(const void* v, size_t k) : p(v), n(k) {}           // a struct
    static Arg Shared(const void* v) { return Arg(v, ~size_t(0)); }   // of Shared()'s memory
  };
  // mark: the progress line's units once this launch has run (0: none)
  int Run(cl_kernel k, const char* kname, size_t global, size_t local, std::initializer_list<Arg> args, qword mark = 0) {
    return RunN(k, kname, 1, global, 1, local, 1, args, mark);
  }
  // 2-D: global gx x gy in work-groups of lx x ly
  int Run2(cl_kernel k, const char* kname, size_t gx, size_t gy, size_t lx, size_t ly,
           std::initializer_list<Arg> args) {
    return RunN(k, kname, 2, gx, gy, lx, ly, args);
  }
  // lx 0: work-groups of any size
  int RunN(cl_kernel k, const char* kname, cl_uint dims, size_t gx, size_t gy, size_t lx, size_t ly,
           std::initializer_list<Arg> args, qword mark = 0) {
    return Args(k, kname, 0, args) && Launch(k, kname, dims, gx, gy, lx, ly, mark);
  }
  // 3-D: global gx x gy x gz in work-groups of lx x ly x lz (lx 0: any)
  int Run3(cl_kernel k, const char* kname, size_t gx, size_t gy, size_t gz, size_t lx, size_t ly, size_t lz,
           std::initializer_list<Arg> args, qword mark = 0) {
    return Args(k, kname, 0, args) && Launch(k, kname, 3, gx, gy, lx, ly, mark, -1, gz, lz);
  }
  // the arguments from number i on; the kernel keeps them for later launches
  int Args(cl_kernel k, const char* kname, cl_uint i, std::initializer_list<Arg> args) {
    if( !ok ) return 0;
    for( auto& a : args ) {
      cl_int e = a.n==~size_t(0) ? p_clSetKernelArgSVMPointer(k, i, a.p) : p_clSetKernelArg(k, i, a.n, a.p);
      i++;
      if( e!=CL_SUCCESS ) return Fail(kname, e);
    }
    return 1;
  }
  // mark: as in Run.  Its callback only stores the units; nothing waits
  // for the launch, and without callbacks (OpenCL 1.0) a mark counts when
  // it is queued.  tag: with -v its time goes to tsum[tag] too
  int Launch(cl_kernel k, const char* kname, cl_uint dims, size_t gx, size_t gy, size_t lx, size_t ly, qword mark = 0, int tag = -1,
             size_t gz = 1, size_t lz = 1) {
    if( !ok ) return 0;
    // GSTT2_CL_FAIL=n: every n-th launch fails (a test of what follows a failure)
    if( TestFail() && ++tested%labs(TestFail())==0 ) return Fail(kname, CL_INVALID_COMMAND_QUEUE);
    cl_event ev = 0;
    if( !g_prog.on || g_quiet ) mark = 0;          // no line, no marks
    const bool cb = mark && p_clSetEventCallback;
    const size_t g[3] = {lx ? (gx+lx-1)/lx*lx : gx, lx ? (gy+ly-1)/ly*ly : gy, lx ? (gz+lz-1)/lz*lz : gz}, lo[3] = {lx, ly, lz};
    cl_int e = p_clEnqueueNDRangeKernel(q, k, dims, 0, g, lx ? lo : 0, 0, 0, prof || cb ? &ev : 0);
    if( e!=CL_SUCCESS ) return Fail(kname, e);
    if( mark ) {
      const uint gn = g_prog.DevGen(slot);
      if( !cb || p_clSetEventCallback(ev, CL_COMPLETE, OclMark, OclPack(slot, gn, mark))!=CL_SUCCESS ) g_prog.DevAt(slot, gn, mark);
    }
    auto it = kst.emplace(kname, KStat()).first;
    KStat& s = it->second;
    s.n++;
    last = &it->first;
    since++;
    if( prof ) { evs.push_back({ev, &s, tag<NTAG ? tag : -1}); if( evs.size()>=4096 ) { p_clFlush(q); Times(); } }
    else if( ev ) p_clReleaseEvent(ev);
    return 1;
  }

  void Report(FILE* f) {
    Times();
    fprintf(f, "opencl: %s\n", name.c_str());
    fprintf(f, "  opened in %.2f s, kernel builds %.2f s; to device %.1f MB in %ld writes, from device %.1f MB in %ld reads\n",
            open_s, build_s, up/1e6, nup, down/1e6, ndown);
    if( reopens ) fprintf(f, "  opened again %d time%s, after failures\n", reopens, reopens>1 ? "s" : "");
    if( !cache.empty() ) fprintf(f, "  kernel cache %s: %d programs loaded from it, %d written to it\n", FullPath(cache).c_str(), cache_hits, cache_saved);
    for( auto& k : kst )
      if( prof ) {
        const KStat& s = k.second;
        fprintf(f, "  %-18s %9.2f s  %9ld launches  %9.1f us each", k.first.c_str(), s.ms/1000, s.n, s.ms*1000/std::max(1L, s.n));
        // how they spread: half took at most, nine in ten, 99 in 100, the longest
        if( s.nt>=64 ) fprintf(f, "  (us: half %.0f, 90%% %.0f, 99%% %.0f, most %.0f)", s.At(0.5), s.At(0.9), s.At(0.99), s.mx*1000);
        fprintf(f, "\n");
      } else
        fprintf(f, "  %-18s %9ld launches\n", k.first.c_str(), k.second.n);
  }
};

// vendor queries (from the extensions' headers, which may be missing)
#define OCL_SUB_GROUP_SIZES_INTEL 0x4108          // cl_intel_required_subgroup_size
#define OCL_NUM_SLICES_INTEL 0x4252               // cl_intel_device_attribute_query
#define OCL_NUM_SUB_SLICES_PER_SLICE_INTEL 0x4253
#define OCL_NUM_EUS_PER_SUB_SLICE_INTEL 0x4254
#define OCL_NUM_THREADS_PER_EU_INTEL 0x4255
#define OCL_WARP_SIZE_NV 0x4003                   // cl_nv_device_attribute_query
#define OCL_SIMD_PER_CU_AMD 0x4040                // cl_amd_device_attribute_query
#define OCL_SIMD_WIDTH_AMD 0x4041
#define OCL_WAVEFRONT_WIDTH_AMD 0x4043
#define OCL_MAX_NUM_SUB_GROUPS 0x105C             // OpenCL 2.1+

template<class V> static bool OclGet(cl_device_id d, cl_uint what, V& v) {
  return p_clGetDeviceInfo(d, what, sizeof(V), &v, 0)==CL_SUCCESS;
}
static std::string OclKiB(cl_ulong b) {
  char s[64];
  if( b>=(cl_ulong(1)<<30) ) snprintf(s, sizeof(s), "%.1f GiB", double(b)/(1<<30));
  else if( b>=(cl_ulong(1)<<20) ) snprintf(s, sizeof(s), "%.1f MiB", double(b)/(1<<20));
  else snprintf(s, sizeof(s), "%llu KiB", (unsigned long long)(b>>10));
  return s;
}

// gstt2 l: every device with its geometry; extra (gstt2 l -v) adds what the
// program's own kernels get on it
static void OclList(FILE* f, void (*extra)(OclDev*, FILE*) = 0) {
  OclDevList l;
  l.Enumerate();
  if( l.dev.empty() ) {
    fprintf(f, "no OpenCL devices found\n"
               "  (an ICD loader and a runtime have to be installed: on Debian/Ubuntu\n"
               "   ocl-icd-libopencl1 plus a driver, e.g. intel-oneapi-runtime-opencl\n"
               "   for the CPU, or the GPU vendor's package; on Windows, a GPU driver\n"
               "   or Intel's CPU Runtime for OpenCL Applications)\n");
    return;
  }
  fprintf(f, "OpenCL devices (gstt2 c|a -d N ...):\n");
  cl_platform_id last = 0;
  for( size_t i = 0; i<l.dev.size(); i++ ) {
    if( l.plat[i]!=last ) {
      fprintf(f, "platform: %s, %s\n", OclPlatStr(l.plat[i], CL_PLATFORM_NAME).c_str(),
              OclPlatStr(l.plat[i], CL_PLATFORM_VERSION).c_str());
      last = l.plat[i];
    }
    cl_device_id d = l.dev[i];
    cl_device_type t = 0;
    cl_uint cu = 0, mhz = 0, dims = 0, vf = 0, vi = 0, line = 0, nsub = 0, mxsg = 0;
    cl_ulong gm = 0, lm = 0, gc = 0, cb = 0, ma = 0;
    size_t wg = 0, wis[8] = {};
    cl_device_local_mem_type lt = 0;
    cl_device_fp_config fp64 = 0;
    cl_command_queue_properties qp = 0;
    OclGet(d, CL_DEVICE_TYPE, t);
    OclGet(d, CL_DEVICE_MAX_COMPUTE_UNITS, cu);
    OclGet(d, CL_DEVICE_MAX_CLOCK_FREQUENCY, mhz);
    OclGet(d, CL_DEVICE_GLOBAL_MEM_SIZE, gm);
    OclGet(d, CL_DEVICE_GLOBAL_MEM_CACHE_SIZE, gc);
    OclGet(d, CL_DEVICE_GLOBAL_MEM_CACHELINE_SIZE, line);
    OclGet(d, CL_DEVICE_LOCAL_MEM_SIZE, lm);
    OclGet(d, CL_DEVICE_LOCAL_MEM_TYPE, lt);
    OclGet(d, CL_DEVICE_MAX_CONSTANT_BUFFER_SIZE, cb);
    OclGet(d, CL_DEVICE_MAX_MEM_ALLOC_SIZE, ma);
    OclGet(d, CL_DEVICE_MAX_WORK_GROUP_SIZE, wg);
    OclGet(d, CL_DEVICE_MAX_WORK_ITEM_DIMENSIONS, dims);
    p_clGetDeviceInfo(d, CL_DEVICE_MAX_WORK_ITEM_SIZES, sizeof(wis), wis, 0);
    OclGet(d, CL_DEVICE_NATIVE_VECTOR_WIDTH_FLOAT, vf);
    OclGet(d, CL_DEVICE_NATIVE_VECTOR_WIDTH_INT, vi);
    OclGet(d, CL_DEVICE_DOUBLE_FP_CONFIG, fp64);
    OclGet(d, CL_DEVICE_QUEUE_PROPERTIES, qp);
    OclGet(d, CL_DEVICE_PARTITION_MAX_SUB_DEVICES, nsub);
    if( !OclGet(d, OCL_MAX_NUM_SUB_GROUPS, mxsg) ) mxsg = 0;
    const std::string ext = OclDevStr(d, CL_DEVICE_EXTENSIONS);
    auto has = [&](const char* e) { return ext.find(e)!=std::string::npos; };

    fprintf(f, "  -d %-2d [%s] %s\n", (int)i, OclType(t), OclDevStr(d, CL_DEVICE_NAME).c_str());
    fprintf(f, "        %s, driver %s, vendor %s\n", OclDevStr(d, CL_DEVICE_VERSION).c_str(),
            OclDevStr(d, CL_DRIVER_VERSION).c_str(), OclDevStr(d, CL_DEVICE_VENDOR).c_str());
    // what runs at once
    fprintf(f, "        compute units      %u @ %u MHz\n", cu, mhz);
    if( has("cl_intel_device_attribute_query") ) {
      cl_uint sl = 0, ss = 0, eu = 0, th = 0;
      if( OclGet(d, OCL_NUM_SLICES_INTEL, sl) && OclGet(d, OCL_NUM_SUB_SLICES_PER_SLICE_INTEL, ss) &&
          OclGet(d, OCL_NUM_EUS_PER_SUB_SLICE_INTEL, eu) && OclGet(d, OCL_NUM_THREADS_PER_EU_INTEL, th) )
        fprintf(f, "        Intel geometry     %u slices x %u sub-slices x %u EUs x %u threads = %u hardware threads\n",
                sl, ss, eu, th, sl*ss*eu*th);
    }
    if( has("cl_amd_device_attribute_query") ) {
      cl_uint sp = 0, sw = 0, wf = 0;
      OclGet(d, OCL_SIMD_PER_CU_AMD, sp); OclGet(d, OCL_SIMD_WIDTH_AMD, sw); OclGet(d, OCL_WAVEFRONT_WIDTH_AMD, wf);
      fprintf(f, "        AMD geometry       %u SIMDs per unit, %u wide, wavefront %u\n", sp, sw, wf);
    }
    if( has("cl_nv_device_attribute_query") ) {
      cl_uint ws = 0;
      if( OclGet(d, OCL_WARP_SIZE_NV, ws) ) fprintf(f, "        NVIDIA geometry    warp %u\n", ws);
    }
    // the lockstep width: what the compiler picks for a plain kernel
    size_t simd = 0;
    {
      OclDev D;
      if( D.Open((int)i, 0) ) {
        cl_program p = D.Program("__kernel void probe(__global float* a) { a[get_global_id(0)] += 1.0f; }", "", false, "probe");
        if( cl_kernel k = D.Kernel(p, "probe", 0) ) {
          p_clGetKernelWorkGroupInfo(k, d, CL_KERNEL_PREFERRED_WORK_GROUP_SIZE_MULTIPLE, sizeof(simd), &simd, 0);
          p_clReleaseKernel(k);
        }
      }
    }
    std::string sg;
    if( has("cl_intel_required_subgroup_size") ) {
      size_t sz[16] = {}, got = 0;
      if( p_clGetDeviceInfo(d, OCL_SUB_GROUP_SIZES_INTEL, sizeof(sz), sz, &got)==CL_SUCCESS )
        for( size_t k = 0; k<got/sizeof(size_t); k++ ) sg += (k ? "," : " sizes ")+std::to_string(sz[k]);
    }
    fprintf(f, "        group multiple     %zu work-items (preferred by the compiler: the SIMD or warp width, or a multiple)\n", simd);
    fprintf(f, "        work-group         up to %zu work-items, ", wg);
    for( cl_uint k = 0; k<dims && k<3; k++ ) fprintf(f, "%s%zu", k ? " x " : "dims ", wis[k]);
    if( mxsg || !sg.empty() ) fprintf(f, "; sub-groups%s%s", mxsg ? (" up to "+std::to_string(mxsg)).c_str() : "", sg.c_str());
    fprintf(f, "\n");
    fprintf(f, "        vectors            float %u, int %u lanes native%s\n", vf, vi, fp64 ? "; fp64" : "");
    fprintf(f, "        concurrency        %s queue%s; %s\n",
            (qp&CL_QUEUE_OUT_OF_ORDER_EXEC_MODE_ENABLE) ? "out-of-order" : "in-order",
            (qp&CL_QUEUE_OUT_OF_ORDER_EXEC_MODE_ENABLE) ? " (independent kernels may overlap)" : " only (kernels run one after another)",
            nsub>1 ? ("splits into up to "+std::to_string(nsub)+" sub-devices").c_str() : "no sub-devices");
    // memory
    fprintf(f, "        memory             global %s (cache %s, %u B lines), max buffer %s\n",
            OclKiB(gm).c_str(), OclKiB(gc).c_str(), line, OclKiB(ma).c_str());
    fprintf(f, "                           local %s per work-group (%s), constant %s\n", OclKiB(lm).c_str(),
            lt==CL_LOCAL ? "on-chip" : "in global memory", OclKiB(cb).c_str());
    if( extra ) {
      OclDev D;
      if( D.Open((int)i, 0) ) extra(&D, f);
    }
  }
  if( !extra ) fprintf(f, "(gstt2 l -v also builds gstt2's kernels on each device and shows their use of it)\n");
}

#else  // no OpenCL headers at build time

struct OclDev {
  int ok = 0, index = -1, slot = 0;
  void* ctx = 0;
  double build_s = 0;
  std::string name;
  void Close() {}
  int Open(int, int) {
    say("gstt2: built without OpenCL (no <CL/cl.h>): -d is not available\n");
    return 0;
  }
  void Report(FILE*) {}
};
static void OclList(FILE* f, void (*)(OclDev*, FILE*) = 0) {
  fprintf(f, "gstt2 was built without OpenCL (no <CL/cl.h> at build time)\n");
}

#endif

static thread_local OclDev* g_ocl = 0;           // the device of -d, or none: the host runs everything; of several each thread its own (team.inc)
static INLINE OclDev* Ocl() { return g_ocl && g_ocl->ok ? g_ocl : 0; }
