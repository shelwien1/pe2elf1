// root: struct Targets, included by komla-jpeg.cpp inside namespace kj.

// Targets of the update for an alphabet of n symbols: the starts of symbols up to the coded one
// move towards LO, the others towards HI, which keeps one unit of frequency for every symbol.
struct Targets {
  Arr<Arr<u16, 16>, 16> lo;
  Arr<Arr<u16, 16>, 16> hi;
};
