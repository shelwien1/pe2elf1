// pjpg: the single translation unit's include list (pjpg.cpp includes it).
//
// Order: C and platform headers; Lib3 (types, stack-copying coroutines); the
// model framework from ttf-2 (namespace pjpg_fw; an H.264 codec's before
// it); the JPEG layer from jpegdet (global namespace: cinfo, the parser
// pjpg0/pjpg, its scan decoder and the scan writer); then the codec
// (namespace pj): families, predictors, model, codec coroutine.
//
// Only C headers: the codec is built with -nostdinc++ and linked without the
// C++ library (PLAN.md section 3). No floating point (section 9).

// (files of 2 GB and more in a 32-bit build too)
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#if defined(__AVX2__)
#include <immintrin.h>
#endif

// placement new without <new>: the parser objects have constructors
// (cinfo's JQUANT_TBL) and live in mapped memory
inline void* operator new(size_t, void* p) noexcept { return p; }

#include "Lib3/common.inc"
#include "Lib3/coro3b.inc"

#include "err.inc"
#include "mem.inc"
#include "thr.inc"
#include "cmbase.inc"
#include "rcio.inc"
#include "rc.inc"
namespace pjpg_fw {
#include "tables.inc"
}
#include "cm.inc"
#include "mapping.inc"
#include "kalman.inc"
#include "acnt.inc"
#include "ptab.inc"
#include "fam.inc"
#include "bm.inc"

// --- JPEG layer (jpegdet)
#include "cinfo.inc"
// (the codec's standard tables: the parser takes Huffman ones from them)
namespace pj {
using namespace pjpg_fw;
#include "jstd.inc"
}  // namespace pj
#include "pjpg0j.inc"
#include "pjpg1.inc"

// --- the codec
namespace pj {
using namespace pjpg_fw;
using pjpg_fw::byte;
using pjpg_fw::word;
using pjpg_fw::uint;
using pjpg_fw::Min;
using pjpg_fw::Max;
#include "famvars.inc"
#include "jfam.inc"
#include "levels.inc"
#include "jpred.inc"
#include "jbank.inc"
#include "ols.inc"
#include "prior.inc"
#include "metaprime.inc"
#include "iccdict.inc"
#include "model.inc"
#include "jmodel.inc"
#include "md5.inc"
#include "io.inc"
#include "coro.inc"
#include "thumb.inc"
}  // namespace pj
