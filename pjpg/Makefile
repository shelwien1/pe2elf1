# pjpg: builds from the generated files kept in the tree (pjpg0j.inc, MOD/),
# so no perl is needed; ./mk.sh regenerates them (PLAN.md section 3).
#
#   make              ./pjpg (Clang if present, AVX2: x86-64-v3)
#   make PARCH=       the plain C++ paths, any target (same archives, slower)
#   make CXX=g++      GCC (same archives)
#   make pjpg.exe     Windows x86-64, MinGW-w64 cross build (same archives)
#   make pjpg32       32-bit x86 (-m32: a multilib compiler; PARCH= for the
#                     plain C++ paths; same archives)
#   make san          ./pjpg-san: GCC with ASan and UBSan, for damage tests
#   make nofp         ./pjpg-nofp: GCC with -mgeneral-regs-only, which refuses
#                     any floating-point or vector code (same archives)
#   make test CORPUS=DIR
#                     round trip of the files in DIR (test/rt.sh)
ifeq ($(origin CXX),default)
CXX := $(shell command -v clang++ >/dev/null 2>&1 && echo clang++ || echo g++)
endif
OPT    ?= -O2
PARCH  ?= -march=x86-64-v3
MINGW  ?= x86_64-w64-mingw32-g++
# no C++ library: no exceptions or RTTI, no C++ headers, not linked with it;
# no library linked that nothing calls (libm, libgcc_s: a faster start)
FLAGS  := -std=c++20 -fwrapv -fno-exceptions -fno-rtti -nostdinc++ -Wno-format -ILib3
LIBS   := -nostdlib++ -Wl,--as-needed
# (threads: pthreads, not on Windows, which has its own)
PTHR   := -pthread
SRC    := pjpg.cpp $(wildcard *.inc) $(wildcard MOD/l3/*.inc) $(wildcard Lib3/*)
CORPUS ?= test/corpus

all: pjpg

pjpg: $(SRC)
	$(CXX) $(OPT) $(PARCH) $(FLAGS) $(CXXFLAGS) -o $@ pjpg.cpp $(PTHR) $(LIBS) $(LDFLAGS)

pjpg32: $(SRC)
	$(CXX) $(OPT) -m32 $(PARCH) $(FLAGS) $(CXXFLAGS) -o $@ pjpg.cpp $(PTHR) $(LIBS) $(LDFLAGS)

# (small: a macro of the Microsoft SDK's windows.h, by rpcndr.h, not of MinGW's)
pjpg.exe: $(SRC)
	$(MINGW) $(OPT) $(PARCH) $(FLAGS) -Dsmall=char -static -Wl,--stack,8388608 -o $@ pjpg.cpp $(LIBS)

# (ASan cannot follow Lib3's copies of the coroutine stacks: no stack
# instrumentation; run with
# ASAN_OPTIONS=detect_leaks=0:detect_stack_use_after_return=0:intercept_memcpy=0)
pjpg-san: $(SRC)
	g++ -O1 -g $(PARCH) $(FLAGS) -fsanitize=address,undefined -fno-sanitize-recover=undefined \
	  -fno-sanitize=vptr --param asan-stack=0 -fno-sanitize-address-use-after-scope -o $@ pjpg.cpp $(PTHR) $(LIBS)

san: pjpg-san

# the integer-only check: GCC stops on any float or double operation
pjpg-nofp: $(SRC)
	g++ $(OPT) -mgeneral-regs-only $(FLAGS) -o $@ pjpg.cpp $(PTHR) $(LIBS)

nofp: pjpg-nofp

test: pjpg
	test/rt.sh ./pjpg $(CORPUS)

clean:
	rm -f pjpg pjpg32 pjpg.exe pjpg-san pjpg-nofp pjpg-tune pjpg-ref famtune

.PHONY: all san nofp test clean
