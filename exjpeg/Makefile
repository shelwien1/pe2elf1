CXX      ?= g++
CXXFLAGS ?= -O3 -march=x86-64-v3
# the prediction must be reproducible: no FP contraction, no fast-math
override CXXFLAGS += -std=c++17 -ffp-contract=off -fno-fast-math -fwrapv -pthread -Wall -Wextra -Wno-misleading-indentation
HDRS = $(wildcard *.hpp)

all: exjpeg
exjpeg: exjpeg.cpp $(HDRS)
	$(CXX) $(CXXFLAGS) exjpeg.cpp -o $@ $(LDFLAGS)
test/modelcheck: test/modelcheck.cpp $(HDRS)
	$(CXX) $(CXXFLAGS) test/modelcheck.cpp -o $@ $(LDFLAGS)
clean:
	rm -f exjpeg test/modelcheck
.PHONY: all clean
