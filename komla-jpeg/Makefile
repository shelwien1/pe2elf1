# komla-jpeg (C++ port). `make` builds ./komla-jpeg with Clang (as fast as the Rust build);
# `make CXX=g++` uses GCC (correct, but 1.3-2x slower on this code).
ifeq ($(origin CXX),default)
CXX := clang++
endif
OPT      ?= -O3
# Required for bit-exactness with the Rust tool: wrapping signed overflow, no FMA contraction.
# No C++ library: no exceptions or RTTI, no C++ headers, not linked with libstdc++.
KJFLAGS  := -std=c++17 -fwrapv -ffp-contract=off -fno-strict-aliasing -fno-exceptions -fno-rtti -nostdinc++
KJLIBS   := -nostdlib++ -lm
CXXFLAGS ?= -Wall -Wextra

all: komla-jpeg

priors.inc: priors/fast_priors.bin priors/strong_priors.bin tools/gen_priors.py
	python3 tools/gen_priors.py priors/fast_priors.bin priors/strong_priors.bin $@

komla-jpeg: komla-jpeg.cpp priors.inc
	$(CXX) $(KJFLAGS) $(OPT) $(CXXFLAGS) -o $@ komla-jpeg.cpp $(KJLIBS)

# bounds-checked containers plus ASan/UBSan, for damaged-input tests
komla-jpeg-san: komla-jpeg.cpp priors.inc
	$(CXX) $(KJFLAGS) -O1 -g -fsanitize=address,undefined -DKJ_BOUNDS $(CXXFLAGS) -o $@ komla-jpeg.cpp $(KJLIBS)

# trainer of the priors (tools/train.cpp, see README.md)
komla-jpeg-train: tools/train.cpp komla-jpeg.cpp priors.inc
	$(CXX) $(KJFLAGS) $(OPT) $(CXXFLAGS) -o $@ tools/train.cpp $(KJLIBS)

# Windows x86-64 cross build (MinGW-w64): compiled by Clang, linked by MinGW's gcc (C only).
# `make komla-jpeg.exe WINCC=$(MINGW)-g++` compiles with MinGW's GCC instead (slower code).
MINGW ?= x86_64-w64-mingw32
WINCC ?= clang++ --target=$(MINGW)
komla-jpeg.exe: komla-jpeg.cpp priors.inc
	$(WINCC) $(KJFLAGS) $(OPT) $(CXXFLAGS) -c -o komla-jpeg.exe.o komla-jpeg.cpp
	$(MINGW)-gcc -static -o $@ komla-jpeg.exe.o
	rm -f komla-jpeg.exe.o

clean:
	rm -f komla-jpeg komla-jpeg-san komla-jpeg-train komla-jpeg.exe komla-jpeg.exe.o priors.inc

.PHONY: all clean
