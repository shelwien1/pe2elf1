# komla-jpeg (C++). `make` builds build/komla-jpeg; `make CXX=clang++` for Clang.
CXX      ?= g++
OPT      ?= -O2
# Required for bit-exactness with the Rust reference: wrapping signed overflow, no FMA contraction.
KJFLAGS  := -std=c++20 -fwrapv -ffp-contract=off -fno-strict-aliasing
CXXFLAGS ?= -Wall -Wextra
SRC      := $(wildcard src/*.inc) src/komla-jpeg.cpp

all: build/komla-jpeg

src/priors.inc: priors/fast_priors.bin priors/strong_priors.bin tools/gen_priors.py
	python3 tools/gen_priors.py priors/fast_priors.bin priors/strong_priors.bin $@

build/komla-jpeg: $(SRC) src/priors.inc
	@mkdir -p build
	$(CXX) $(KJFLAGS) $(OPT) $(CXXFLAGS) -o $@ src/komla-jpeg.cpp

# bounds-checked build (std::vector/span/array indexing) for damage tests
build/komla-jpeg-checked: $(SRC) src/priors.inc
	@mkdir -p build
	$(CXX) $(KJFLAGS) -O1 -g -D_GLIBCXX_ASSERTIONS $(CXXFLAGS) -o $@ src/komla-jpeg.cpp

clean:
	rm -rf build

.PHONY: all clean
