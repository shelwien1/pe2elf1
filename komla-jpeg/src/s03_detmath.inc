// ===== detmath =====
// exp/ln built only from IEEE-754 basic operations (+, -, *, /), which are
// correctly rounded on every platform. Platform libm implementations differ in
// the last bit between macOS, Linux and WebAssembly; any such difference would
// desynchronise encoder and decoder models, so nothing in the codec may call them.

namespace kj {

constexpr f64 LN2_HI = 6.93147180369123816490e-01;
constexpr f64 LN2_LO = 1.90821492927058770002e-10;
constexpr f64 INV_LN2 = 1.44269504088896340735992468100189214;  // std::f64::consts::LOG2_E
constexpr f64 SQRT2 = 1.41421356237309504880168872420969808;    // std::f64::consts::SQRT_2

inline f64 pow2i(i32 k) { return std::bit_cast<f64>((u64)(k + 1023) << 52); }

f64 exp(f64 x) {
    if (std::isnan(x) || x < -740.0) {
        return 0.0;
    }
    if (x > 709.0) {
        return std::numeric_limits<f64>::max();
    }
    f64 k = std::round(x * INV_LN2);
    f64 r = (x - k * LN2_HI) - k * LN2_LO;
    f64 p = 1.0 / 6227020800.0;
    p = p * r + 1.0 / 479001600.0;
    p = p * r + 1.0 / 39916800.0;
    p = p * r + 1.0 / 3628800.0;
    p = p * r + 1.0 / 362880.0;
    p = p * r + 1.0 / 40320.0;
    p = p * r + 1.0 / 5040.0;
    p = p * r + 1.0 / 720.0;
    p = p * r + 1.0 / 120.0;
    p = p * r + 1.0 / 24.0;
    p = p * r + 1.0 / 6.0;
    p = p * r + 0.5;
    p = p * r + 1.0;
    p = p * r + 1.0;
    i32 ki = f2i<i32>(k);
    if (ki < -1000) {
        return p * pow2i(-1000) * pow2i(ki + 1000);
    } else {
        return p * pow2i(ki);
    }
}

// Natural log for finite x > 0 (subnormals are treated as the smallest normal).
f64 ln(f64 x) {
    x = x < std::numeric_limits<f64>::min() ? std::numeric_limits<f64>::min() : x;  // f64::MIN_POSITIVE
    u64 bits = std::bit_cast<u64>(x);
    i32 e = (i32)((bits >> 52) & 0x7ff) - 1023;
    f64 m = std::bit_cast<f64>((bits & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull);
    if (m > SQRT2) {
        m *= 0.5;
        e += 1;
    }
    f64 s = (m - 1.0) / (m + 1.0);
    f64 s2 = s * s;
    f64 p = 1.0 / 23.0;
    p = p * s2 + 1.0 / 21.0;
    p = p * s2 + 1.0 / 19.0;
    p = p * s2 + 1.0 / 17.0;
    p = p * s2 + 1.0 / 15.0;
    p = p * s2 + 1.0 / 13.0;
    p = p * s2 + 1.0 / 11.0;
    p = p * s2 + 1.0 / 9.0;
    p = p * s2 + 1.0 / 7.0;
    p = p * s2 + 1.0 / 5.0;
    p = p * s2 + 1.0 / 3.0;
    p = p * s2 + 1.0;
    f64 ef = (f64)e;
    return 2.0 * s * p + ef * LN2_HI + ef * LN2_LO;
}

}  // namespace kj
