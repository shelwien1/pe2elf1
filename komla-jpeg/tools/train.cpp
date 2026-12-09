// komla-jpeg-train: learns the priors of the fast and strong models (priors/fast_priors.bin,
// priors/strong_priors.bin) from a set of JPEG files, or compares priors files with the built-in
// ones. Build: `make komla-jpeg-train`. C++ only: upstream's `komla jtrain` is not part of the
// Rust tool this port follows, so the procedure here is this port's own (README.md, "Priors").
//
//   komla-jpeg-train [-a A] [-m N] <fast out> <strong out> <jpeg>...
//   komla-jpeg-train -e <fast priors> <strong priors> <jpeg>...
//
// Training starts from flat distributions and zero prediction weights and makes two passes over
// the files, each encoding every file in the fast and the strong mode with counts on every table
// entry:
//   1. fit the interior prediction weights (least squares, see `lsw`) and count the symbols;
//   2. count again with the priors of pass 1 (the contexts depend on the prediction weights).
// Each distribution is the counts with A (default 2) pseudo-counts spread as its initial
// distribution: p(s) = (count(s) + A p0(s)) / (N + A). An entry with fewer than N (default 1)
// counts keeps its initial distribution (fast) or is not stored (strong). The update counts the
// models start from are those of the shipped priors: fast 16 (distributions) and 6 (bits),
// strong 8 and 6.
//
// Priors other than the shipped ones make another format: files compressed with one set cannot
// be decompressed with another. To use new priors, copy them over priors/*.bin and rebuild.
//
// -e compresses every file in the fast and strong modes with the given priors and with the
// built-in ones, checks that each result decompresses to the input, and prints the sizes.

#define KJ_TRAIN
#define KJ_NO_MAIN
#include "../komla-jpeg.cpp"

#include <math.h>

using namespace kj;

namespace {

f64 pseudo = 2.0;
u64 min_count = 1;

Vec<u8> read_file(const String& f) {
    FILE* h = fopen(f.c_str(), "rb");
    if (!h) fail(f + ": " + strerror(errno));
    Vec<u8> v;
    u8 buf[1 << 16];
    usize n;
    while ((n = fread(buf, 1, sizeof buf, h)) > 0) v.insert(v.end(), buf, buf + n);
    fclose(h);
    return v;
}

void write_file(const String& f, Slice<u8> d) {
    FILE* h = fopen(f.c_str(), "wb");
    if (!h || fwrite(d.data(), 1, d.size(), h) != d.size() || fclose(h) != 0) fail(f + ": cannot write");
}

void put16(Vec<u8>& o, u32 v) {
    o.push_back((u8)v);
    o.push_back((u8)(v >> 8));
}

/// The learned distribution (interior cumulative values in r[1..n)) of an entry with counts `c`
/// and initial distribution `d`, or false if it has too few counts.
template <class C> bool learned_cdf(const u64* c, usize n, const C& d, Arr<u16, 16>& r) {
    u64 tot = 0;
    for (usize s = 0; s < n; s++) tot += c[s];
    if (tot < min_count) return false;
    f64 cum = 0;
    r[0] = 0;
    for (usize j = 1; j < n; j++) {
        f64 p0 = ((f64)d._0[j] - (f64)d._0[j - 1]) / (f64)PROB_ONE;
        cum += ((f64)c[j - 1] + pseudo * p0) / ((f64)tot + pseudo);
        // at least 1/2^15 for every symbol
        r[j] = (u16)(floor(cum * ((f64)PROB_ONE - (f64)n) + 0.5) + (f64)j);
    }
    return true;
}

/// The learned P(0) of a bit with counts `c` and initial probability `d`, or false.
bool learned_bit(const u64* c, Bit d, u16& r) {
    u64 tot = c[0] + c[1];
    if (tot < min_count) return false;
    f64 p0 = ((f64)c[0] + pseudo * (f64)d / (f64)PROB_ONE) / ((f64)tot + pseudo);
    r = (u16)clamp<f64>(floor(p0 * (f64)PROB_ONE + 0.5), 1, (f64)PROB_ONE - 1);
    return true;
}

/// A table's part of the fast priors (see `FTable::load`, `FBits::load`, `FCountedBits::load`):
/// every entry, with its update count (0: untrained, initial distribution).
template <class T> void put_fast(Vec<u8>& o, const T& init, const u64* st) {
    if constexpr (HasCdf<T>::value) {
        for (usize i = 0; i < init.cdf.size(); i++) {
            Arr<u16, 16> r;
            bool l = learned_cdf(&st[i * init.n], init.n, init.cdf[i], r);
            for (usize j = 1; j < init.n; j++) put16(o, l ? r[j] : init.cdf[i]._0[j]);
            o.push_back(l ? 16 : 0);
        }
    } else {
        for (usize i = 0; i < init.p.size(); i++) {
            u16 r;
            bool l = learned_bit(&st[i * 2], init.p[i], r);
            put16(o, l ? r : init.p[i]);
            o.push_back(l ? 6 : 0);
        }
    }
}

/// A table's part of the strong priors (see `STable::load`, `SCountedBits::load`): the update
/// count, the bitmap of the stored entries, the stored entries.
template <class T> void put_strong(Vec<u8>& o, const T& init, const u64* st) {
    constexpr bool dist = HasCdf<T>::value;
    usize len;
    if constexpr (dist) {
        len = init.cdf.size();
    } else {
        len = init.p.size();
    }
    o.push_back(dist ? 8 : 6);
    usize bm = o.size();
    o.resize(o.size() + (len + 7) / 8, 0);
    for (usize i = 0; i < len; i++) {
        if constexpr (dist) {
            Arr<u16, 16> r;
            if (!learned_cdf(&st[i * init.n], init.n, init.cdf[i], r)) continue;
            o[bm + i / 8] |= (u8)(1u << (i % 8));
            for (usize j = 1; j < init.n; j++) put16(o, r[j]);
        } else {
            u16 r;
            if (!learned_bit(&st[i * 2], init.p[i], r)) continue;
            o[bm + i / 8] |= (u8)(1u << (i % 8));
            put16(o, r);
        }
    }
}

/// The interior prediction weights (`lsw`, in 2^-12) from the least-squares sums: per class and
/// position, ridge regression of the dequantized value on the NLSW inputs.
void put_lsw(Vec<u8>& o) {
    const f64* ls = train_ls(2 * 49 * (NLSW * NLSW + NLSW));
    for (usize g = 0; g < 2 * 49; g++) {
        const f64* a = &ls[g * (NLSW * NLSW + NLSW)];
        f64 m[NLSW][NLSW + 1];
        f64 tr = 0;
        for (usize r = 0; r < NLSW; r++) tr += a[r * NLSW + r];
        // (inputs that are always 0, such as the other components' for luma, get weight 0)
        f64 lam = 1e-4 * tr / (f64)NLSW + 1e-9;
        for (usize r = 0; r < NLSW; r++) {
            for (usize c = 0; c < NLSW; c++) m[r][c] = a[r * NLSW + c] + (r == c ? lam : 0.0);
            m[r][NLSW] = a[NLSW * NLSW + r];
        }
        for (usize c = 0; c < NLSW; c++) {  // Gauss-Jordan elimination, partial pivoting
            usize pv = c;
            for (usize r = c + 1; r < NLSW; r++)
                if (fabs(m[r][c]) > fabs(m[pv][c])) pv = r;
            for (usize k = 0; k <= NLSW; k++) swap(m[c][k], m[pv][k]);
            for (usize r = 0; r < NLSW; r++) {
                if (r == c) continue;
                f64 q = m[r][c] / m[c][c];
                for (usize k = c; k <= NLSW; k++) m[r][k] -= q * m[c][k];
            }
        }
        for (usize r = 0; r < NLSW; r++) {
            f64 w = m[r][NLSW] / m[r][r] * 4096.0;
            put16(o, (u16)(i16)clamp<f64>(floor(w + 0.5), -32768, 32767));
        }
    }
}

/// Encodes every file in the fast and the strong mode (with the current priors), counting.
void count(const Vec<Vec<u8>>& files) {
    train_clear();
    for (const Vec<u8>& d : files) {
        compress_fast(d);
        compress_strong(d);
    }
}

/// The number of counts of table `t` (entries times symbols).
template <class T> usize count_len(const T& t) {
    if constexpr (HasCdf<T>::value) {
        return t.cdf.size() * t.n;
    } else {
        return t.p.size() * 2;
    }
}

/// The counts of table `m`.`name` (zeros, in `zeros`, for a table no file reached).
const u64* counts(const char* m, const char* name, usize len, Vec<u64>& zeros) {
    const u64* c = train_find((String(m) + "." + name).c_str());
    if (c != nullptr) return c;
    zeros.assign(len, 0);
    return zeros.data();
}

/// The fast priors from the current counts, for the model with flat initial distributions.
/// (One model is in use at a time: the fast and the strong one are built one after the other.)
Vec<u8> fast_priors() {
    const Slice<u8> b = F_PRIORS;
    F_PRIORS = {};
    ModelScope ms;
    FModel fi = FModel::build();
    F_PRIORS = b;
    Vec<u8> f;
    Vec<u64> zeros;
    auto pf = [&](const auto& t, const char* name) { put_fast(f, t, counts("f", name, count_len(t), zeros)); };
    pf(fi.nz_hi, "nz_hi"), pf(fi.nz_lo, "nz_lo"), pf(fi.zero, "zero"), pf(fi.mag, "mag"), pf(fi.nze, "nze");
    pf(fi.ezero, "ezero"), pf(fi.emag, "emag"), pf(fi.esign, "esign"), pf(fi.esc, "esc"), pf(fi.dc, "dc");
    pf(fi.emant, "emant");
    return f;
}

/// The strong priors from the current counts, for the model with flat initial distributions.
Vec<u8> strong_priors() {
    const Slice<u8> b = S_PRIORS;
    S_PRIORS = {};
    ModelScope ms;
    SModel si = SModel::build();
    S_PRIORS = b;
    Vec<u8> s;
    Vec<u64> zeros;
    auto ps = [&](const auto& t, const char* name) { put_strong(s, t, counts("s", name, count_len(t), zeros)); };
    ps(si.nz_hi, "nz_hi"), ps(si.nz_lo, "nz_lo"), ps(si.zero, "zero"), ps(si.mag, "mag"), ps(si.nze, "nze");
    ps(si.ezero, "ezero"), ps(si.emag, "emag"), ps(si.esign, "esign"), ps(si.esc, "esc"), ps(si.dc, "dc");
    ps(si.emant, "emant"), ps(si.isign, "isign"), ps(si.imant, "imant"), ps(si.csign, "csign");
    ps(si.ezero2, "ezero2"), ps(si.emag2, "emag2"), ps(si.emag3, "emag3"), ps(si.mag2, "mag2"), ps(si.mag3, "mag3");
    ps(si.dc2, "dc2"), ps(si.nz_hi2, "nz_hi2"), ps(si.nz_lo2, "nz_lo2"), ps(si.nze2, "nze2"), ps(si.emant2, "emant2");
    ps(si.imant2, "imant2");
    put_lsw(s);
    return s;
}

Vec<Vec<u8>> read_all(Slice<String> names) {
    Vec<Vec<u8>> v;
    for (const String& n : names) v.push_back(read_file(n));
    return v;
}

int train(Slice<String> args) {
    usize k = 0;
    while (k + 1 < args.size() && (args[k] == "-a" || args[k] == "-m")) {
        if (args[k] == "-a") pseudo = atof(args[k + 1].c_str());
        else min_count = (u64)atoll(args[k + 1].c_str());
        k += 2;
    }
    if (args.size() < k + 3) fail("expected <fast out> <strong out> <jpeg>...");
    const String& fout = args[k];
    const String& sout = args[k + 1];
    Vec<Vec<u8>> files = read_all(args.subspan(k + 2));
    usize total = 0;
    for (const Vec<u8>& d : files) total += d.size();
    fprintf(stderr, "%zu files, %zu bytes\n", files.size(), total);
    // flat: the initial distributions of the tables
    F_PRIORS = {};
    S_PRIORS = {};
    // the two passes
    Vec<u8> f, s;
    for (int pass = 1; pass <= 2; pass++) {
        count(files);
        Vec<u8> nf = fast_priors();
        Vec<u8> ns = strong_priors();
        f = move(nf);
        s = move(ns);
        F_PRIORS = Slice<u8>(f);
        S_PRIORS = Slice<u8>(s);
        {  // (checks that the model accepts them)
            ModelScope ms;
            FModel::build();
        }
        {
            ModelScope ms;
            SModel::build();
        }
        fprintf(stderr, "pass %d: fast priors %zu bytes, strong priors %zu bytes\n", pass, f.size(), s.size());
    }
    write_file(fout, f);
    write_file(sout, s);
    return 0;
}

/// Whether `f` and `s` are fast and strong priors of this model (the loads of `FModel::build` and
/// `SModel::build`, which panic on a mismatch).
bool priors_fit(Slice<u8> f, Slice<u8> s) {
    const Slice<u8> bf = F_PRIORS, bs = S_PRIORS;
    F_PRIORS = {};
    S_PRIORS = {};
    bool ok;
    {
        ModelScope ms;
        FModel fm = FModel::build();
        ok = fm.nz_hi.load(f) && fm.nz_lo.load(f) && fm.zero.load(f) && fm.mag.load(f) && fm.nze.load(f) && fm.ezero.load(f) &&
              fm.emag.load(f) && fm.esign.load(f) && fm.esc.load(f) && fm.dc.load(f) && fm.emant.load(f) && f.empty();
    }
    if (ok) {
        ModelScope ms;
        SModel sm = SModel::build();
        ok = sm.nz_hi.load(s) && sm.nz_lo.load(s) && sm.zero.load(s) && sm.mag.load(s) && sm.nze.load(s) && sm.ezero.load(s) &&
         sm.emag.load(s) && sm.esign.load(s) && sm.esc.load(s) && sm.dc.load(s) && sm.emant.load(s) && sm.isign.load(s) &&
         sm.imant.load(s) && sm.csign.load(s);
    ok = ok && sm.ezero2.load(s) && sm.emag2.load(s) && sm.emag3.load(s) && sm.mag2.load(s) && sm.mag3.load(s) && sm.dc2.load(s) &&
         sm.nz_hi2.load(s) && sm.nz_lo2.load(s) && sm.nze2.load(s) && sm.emant2.load(s) && sm.imant2.load(s) && s.size() == 2 * NLS;
    }
    F_PRIORS = bf;
    S_PRIORS = bs;
    return ok;
}

int evaluate(Slice<String> args) {
    if (args.size() < 3) fail("expected -e <fast priors> <strong priors> <jpeg>...");
    Vec<u8> f = read_file(args[0]);
    Vec<u8> s = read_file(args[1]);
    if (!priors_fit(f, s)) fail("these are not fast and strong priors of this model: " + args[0] + ", " + args[1]);
    Vec<String> names(args.begin() + 2, args.end());
    const Slice<u8> bf = F_PRIORS, bs = S_PRIORS;
    // sizes[priors][mode]
    u64 sizes[2][2] = {{0, 0}, {0, 0}};
    u64 orig = 0;
    for (const String& n : names) {
        Vec<u8> d = read_file(n);
        orig += d.size();
        for (int which = 0; which < 2; which++) {
            F_PRIORS = which ? Slice<u8>(f) : bf;
            S_PRIORS = which ? Slice<u8>(s) : bs;
            for (int m = 0; m < 2; m++) {
                Vec<u8> c = m ? compress_strong(d).first : compress_fast(d).first;
                if (decompress_with(c) != d) fail(n + ": does not decompress to the input");
                sizes[which][m] += c.size();
            }
        }
    }
    printf("%zu files, %llu bytes\n", names.size(), (unsigned long long)orig);
    const char* mn[2] = {"fast", "strong"};
    for (int m = 0; m < 2; m++) {
        printf("%-6s  built-in %10llu   given %10llu   %+.2f%%\n", mn[m], (unsigned long long)sizes[0][m],
                    (unsigned long long)sizes[1][m], 100.0 * ((f64)sizes[1][m] / (f64)sizes[0][m] - 1.0));
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    Vec<String> args;
    for (int i = 1; i < argc; i++) args.push_back(argv[i]);
    if (args.empty() || args[0] == "-h" || args[0] == "--help") {
        printf("komla-jpeg-train [-a A] [-m N] <fast out> <strong out> <jpeg>...\n"
                    "komla-jpeg-train -e <fast priors> <strong priors> <jpeg>...\n");
        return 0;
    }
    int rc = 0;
    if (!attempt([&] { rc = args[0] == "-e" ? evaluate(Slice<String>(args).subspan(1)) : train(args); })) {
        fprintf(stderr, "error: %s\n", error_msg().c_str());
        return 1;
    }
    return rc;
}
