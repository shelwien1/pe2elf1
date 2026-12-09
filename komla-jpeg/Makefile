# komla-jpeg (C++ port). `make` builds ./komla-jpeg with Clang (as fast as the Rust build);
# `make CXX=g++` uses GCC (correct, but up to 1.7x slower on this code).
ifeq ($(origin CXX),default)
CXX := clang++
endif
OPT      ?= -O3
# Required for bit-exactness with the Rust tool: wrapping signed overflow, no FMA contraction.
# No C++ library: no exceptions or RTTI, no C++ headers, not linked with libstdc++.
KJFLAGS  := -std=c++17 -fwrapv -ffp-contract=off -fno-strict-aliasing -fno-exceptions -fno-rtti -nostdinc++
KJLIBS   := -nostdlib++ -lm
CXXFLAGS ?= -Wall -Wextra
# Build target: x86-64-v3 (AVX2, BMI2: Intel Haswell, AMD Zen and later) compiles the AVX2 code
# paths, `make ARCH=-march=x86-64` the SSE2 ones (any x86-64; same output, slower). 256-bit
# auto-vectorization makes -3 10-15% slower, hence the 128-bit preference (the AVX2 kernels are
# explicit and keep their 256-bit vectors). On other hosts ARCH is empty (portable code) unless given.
ifeq ($(shell uname -m),x86_64)
ARCH     ?= -march=x86-64-v3 -mprefer-vector-width=128
endif

# One translation unit: komla-jpeg.cpp includes its structs and large functions from the
# <section>_*.inc files, and the generated priors.inc.
SRC := komla-jpeg.cpp $(wildcard *_*.inc) priors.inc

all: komla-jpeg

priors.inc: priors/fast_priors.bin priors/strong_priors.bin tools/gen_priors.py
	python3 tools/gen_priors.py priors/fast_priors.bin priors/strong_priors.bin $@

komla-jpeg: $(SRC)
	$(CXX) $(KJFLAGS) $(ARCH) $(OPT) $(CXXFLAGS) -o $@ komla-jpeg.cpp $(KJLIBS)

# bounds-checked containers plus ASan/UBSan, for damaged-input tests
komla-jpeg-san: $(SRC)
	$(CXX) $(KJFLAGS) $(ARCH) -O1 -g -fsanitize=address,undefined -DKJ_BOUNDS $(CXXFLAGS) -o $@ komla-jpeg.cpp $(KJLIBS)

# trainer of the priors (tools/train.cpp, see README.md)
komla-jpeg-train: tools/train.cpp $(SRC)
	$(CXX) $(KJFLAGS) $(ARCH) $(OPT) $(CXXFLAGS) -o $@ tools/train.cpp $(KJLIBS)

# Windows x86-64 cross build (MinGW-w64): compiled by Clang, linked by MinGW's gcc (C only).
# `make komla-jpeg.exe WINCC=$(MINGW)-g++` compiles with MinGW's GCC instead (slower code).
MINGW ?= x86_64-w64-mingw32
WINCC ?= clang++ --target=$(MINGW)
komla-jpeg.exe: $(SRC)
	$(WINCC) $(KJFLAGS) $(ARCH) $(OPT) $(CXXFLAGS) -c -o komla-jpeg.exe.o komla-jpeg.cpp
	$(MINGW)-gcc -static -o $@ komla-jpeg.exe.o
	rm -f komla-jpeg.exe.o

clean:
	rm -f komla-jpeg komla-jpeg-san komla-jpeg-train komla-jpeg.exe komla-jpeg.exe.o priors.inc

.PHONY: all clean
