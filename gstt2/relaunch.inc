// relaunch.inc - what follows a device's failure.
//
// A kernel's fault can leave NVIDIA's OpenCL dead for the rest of the
// process: no context opens any more, whatever the pause, while another
// process gets one.  So a device that does not open again after a few pauses
// makes gstt2 start itself anew, with the same command line, and wait for
// that: an encoder goes on after its finished segments (a file beside the
// archive has their code), a decoder starts over.
//
// Failures are counted by segment and by what the device ran.  At the second
// of a kind the host does that part of that segment, and the device all else.

enum { DEV_BANK, DEV_TRAIN };
static thread_local int g_seg = 0;               // the segment in work
static thread_local int g_fails[2] = {};                    // its failures: the bank's, the training's

struct Resume {
  int total = 0;                                 // the processes started so far
  int most = 0;                                  // and at most; 0: none can be started
  int seg = -1, fails[2] = {}, nodev = 0;        // where the last one failed; the bank was off for good
  double secs = 0;                               // the time spent
  double t0 = 0;                                 // this process's start
  std::string path;                              // the finished segments (an encoder)
  int next = 0;                                  // the first segment not written
  char** argv = 0;
  std::function<bool(FILE*)> save;               // writes them; none: nothing to write
  std::function<void()> undo;                    // before another process starts over
};
static Resume g_re;
static thread_local const std::atomic<bool>* g_stop = 0;     // set: the bank's run on the thread's device ends early, and is not done
// how far such a run was: the time at which its steps began, the part of them
// that was done; from, of: the part of the call that is before it, and its own
static thread_local struct { double t = 0, part = 0, from = 0, of = 1; void Did(double x) { part = from+of*x; } void Start() { if( !t ) t = wall(); } } g_went;
static thread_local bool g_aide = false;         // a device's thread, beside others that do the same: no new process for it

// GSTT2_RESUME, as Relaunch sets it
static void ResumeInit(char** argv) {
  g_re.argv = argv;
  g_re.t0 = wall();
  const char* e = getenv("GSTT2_RESUME");
  int n = 0;
  if( !e ) return;
  if( sscanf(e, "%d %d %d %d %d %lf %n", &g_re.total, &g_re.seg, &g_re.fails[0], &g_re.fails[1], &g_re.nodev, &g_re.secs, &n)<6 ) { g_re.total = 0; g_re.seg = -1; return; }
  g_re.path = e+n;
}
static void NewSegment(int s) {
  g_seg = s;
  for( int k = 0; k<2; k++ ) g_fails[k] = s==g_re.seg ? g_re.fails[k] : 0;
}

#if defined(_WIN32)
extern "C" {
struct ReStartup { uint cb; void* p[3]; uint a[8]; unsigned short b[2]; void* q[4]; };      // STARTUPINFOW
struct ReProcess { void* process; void* thread; uint id[2]; };                              // PROCESS_INFORMATION
__declspec(dllimport) unsigned long __stdcall GetModuleFileNameW(void*, wchar_t*, unsigned long);
__declspec(dllimport) wchar_t* __stdcall GetCommandLineW();
__declspec(dllimport) int __stdcall CreateProcessW(const wchar_t*, wchar_t*, void*, void*, int, unsigned long, void*, const wchar_t*, ReStartup*, ReProcess*);
__declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void*, unsigned long);
__declspec(dllimport) int __stdcall GetExitCodeProcess(void*, unsigned long*);
}
// the program again, with its command line; its exit code, or -1: it does not start
static int RunSelf(const std::string& env, char**) {
  std::vector<wchar_t> exe(32768);
  if( !GetModuleFileNameW(0, exe.data(), 32767) || _putenv_s("GSTT2_RESUME", env.c_str()) ) return -1;
  const std::wstring cl = GetCommandLineW();
  std::vector<wchar_t> c(cl.begin(), cl.end());
  c.push_back(0);
  ReStartup s;
  ReProcess p;
  memset(&s, 0, sizeof(s)); memset(&p, 0, sizeof(p));
  s.cb = sizeof(s);
  if( !CreateProcessW(exe.data(), c.data(), 0, 0, 1, 0, 0, 0, &s, &p) ) return -1;
  unsigned long r = 1;
  WaitForSingleObject(p.process, 0xFFFFFFFFul);
  GetExitCodeProcess(p.process, &r);
  return int(r&0x7FFFFFFF);
}
#else
static int RunSelf(const std::string& env, char** argv) {
  if( setenv("GSTT2_RESUME", env.c_str(), 1) ) return -1;
  execv("/proc/self/exe", argv);                 // (in place of this process: no return)
  execvp(argv[0], argv);
  return -1;
}
#endif

// goes on in a new process; returns only if there is none
static void Relaunch() {
  if( !g_re.argv || g_re.total>=g_re.most ) return;
  std::string file;
  if( g_re.save ) {
    file = g_re.path;
    FILE* f = fopen(file.c_str(), "wb");
    bool ok = f && g_re.save(f);
    if( f && fclose(f)!=0 ) ok = false;
    if( !ok ) { say("gstt2: cannot write %s: no new process goes on from here\n", file.c_str()); if( f ) remove(file.c_str()); return; }
  }
  if( g_re.undo ) g_re.undo();
  char z[160];
  snprintf(z, sizeof(z), "%d %d %d %d %d %.3f ", g_re.total+1, g_seg, g_fails[0], g_fails[1], g_re.nodev, g_re.secs+wall()-g_re.t0);
  const std::string from = g_re.save ? "from segment "+std::to_string(g_re.next+1) : "from the start";
  const char* host = g_fails[DEV_BANK]<2 ? g_fails[DEV_TRAIN]<2 ? "" : ", where the host trains" : g_fails[DEV_TRAIN]<2 ? ", where the host runs the bank" : ", which the host does";
  say("gstt2: opencl: the device does not open in this process any more: a new one goes on %s%s\n", from.c_str(),
      g_re.save || !*host ? host : (", the host decodes segment "+std::to_string(g_seg+1)).c_str());
  if( g_line_stop ) g_line_stop();
  fflush(stdout);
  fflush(stderr);
  const int r = RunSelf(z+file, g_re.argv);
  if( r>=0 ) { if( g_re.save ) remove(file.c_str()); Leave(r); }
  say("gstt2: a new process does not start\n");
  if( g_re.save ) remove(file.c_str());
}
