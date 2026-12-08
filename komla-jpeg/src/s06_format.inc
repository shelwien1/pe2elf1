// ===== format =====
// JPEG file structure and bit-exact entropy coding.
//
// `parse` splits a file into its marker segments ("header blob": everything except the
// entropy-coded scan data) and the scans. `decode_scans` turns the scan data into quantized DCT
// coefficients and records everything the coefficients do not determine: the padding bits at
// every flush, bytes between the last coded unit and the next marker, and where end-of-band runs
// of progressive scans were cut. `m_encode_scan` regenerates the scan bytes from the coefficients
// following libjpeg's encoder exactly, taking the recorded choices from a `SideCoder`, so that
// the output can be compared byte for byte with the input.

namespace kj {

// NATURAL (zigzag position -> natural index) is defined in s01_root.

/// Largest image the recompressor accepts (in 8x8 blocks over all components); bigger files
/// are stored verbatim.
constexpr usize MAX_BLOCKS = (usize)1 << 22;

constexpr u32 LOOK_BITS = 9;

struct Huff {
    Vec<u8> syms;
    Arr<u16, 256> code{};
    Arr<u8, 256> len{};
    Vec<u16> look;
    Arr<i32, 18> maxcode{};
    Arr<i32, 17> valptr{};
    Arr<i32, 17> mincode{};

    static Huff new_(Arr<u8, 17> counts, Vec<u8> syms) {
        Huff h;
        h.syms = std::move(syms);
        h.code.fill(0);
        h.len.fill(0);
        h.look = Vec<u16>((usize)1 << LOOK_BITS, 0);
        h.maxcode.fill(-1);
        h.valptr.fill(0);
        h.mincode.fill(0);
        u32 code = 0u;
        usize k = 0;
        for (usize l = 1; l <= 16; l++) {
            h.valptr[l] = (i32)k;
            h.mincode[l] = (i32)code;
            for (u32 q = 0; q < (u32)counts[l]; q++) {
                if (code >= ((u32)1 << l)) {
                    fail("invalid Huffman table");
                }
                usize s = (usize)h.syms[k];
                if (h.len[s] == 0) {
                    h.code[s] = (u16)code;
                    h.len[s] = (u8)l;
                }
                if ((u32)l <= LOOK_BITS) {
                    u32 sh = LOOK_BITS - (u32)l;
                    for (u32 j = (code << sh); j < ((code + 1) << sh); j++) {
                        h.look[(usize)j] = (u16)(((u16)l << 8) | (u16)s);
                    }
                }
                code += 1;
                k += 1;
            }
            if (counts[l] > 0) {
                h.maxcode[l] = (i32)code - 1;
            }
            if (code >= ((u32)1 << l)) {
                fail("invalid Huffman table");
            }
            code <<= 1;
        }
        h.maxcode[17] = std::numeric_limits<i32>::max();
        return h;
    }
};

struct Comp {
    u8 id = 0;
    usize h = 0;
    usize v = 0;
    usize tq = 0;
    /// blocks covering the component's samples
    usize bw = 0;
    usize bh = 0;
    /// blocks including the padding of interleaved MCUs
    usize pw = 0;
    usize ph = 0;
    /// quantization table (natural order) in effect at the component's first scan
    Arr<u16, 64> q{};
};

struct Frame {
    bool progressive = false;
    usize width = 0;
    usize height = 0;
    Vec<Comp> comps;
    usize mcux = 0;
    usize mcuy = 0;
};

struct Scan {
    Vec<usize> comps;
    Vec<Option<Huff>> dc;
    Vec<Option<Huff>> ac;
    usize ss = 0;
    usize se = 0;
    u32 ah = 0;
    u32 al = 0;
    /// restart interval in MCUs (0 = none)
    usize ri = 0;
    /// offset in the header blob just after this scan's SOS segment
    usize blob_pos = 0;
    /// byte range of the entropy-coded data in the parsed input (empty for a blob)
    std::pair<usize, usize> seg{0, 0};

    bool interleaved() const { return comps.size() > 1; }
};

struct Layout {
    Frame frame;
    Vec<Scan> scans;
    /// the input without entropy-coded data, up to and including EOI
    Vec<u8> blob;
    /// offset of the first byte after EOI in the parsed input
    usize end = 0;
};

inline usize be16(Slice<u8> b, usize i) { return ((usize)b[i] << 8) | (usize)b[i + 1]; }

Frame parse_sof(Slice<u8> s, bool progressive);
Scan parse_sos(Slice<u8> s, const Frame& f, const Arr<Arr<Option<Huff>, 4>, 2>& dht, usize ri);

/// Parses the marker structure. `with_entropy`: the input is a JPEG file (scan data follows each
/// SOS); otherwise it is a header blob in which each SOS is directly followed by the next marker.
Layout parse(Slice<u8> b, bool with_entropy) {
    if (b.size() < 4 || b[0] != 0xFF || b[1] != 0xD8) {
        fail("not a JPEG file");
    }
    usize pos = 2;
    Vec<u8> blob;
    blob.reserve(4096);
    usize copied = 0;
    Option<Frame> frame = std::nullopt;
    Arr<Option<Arr<u16, 64>>, 4> qt{};
    Arr<Arr<Option<Huff>, 4>, 2> dht{};
    usize ri = 0;
    Vec<Scan> scans;
    for (;;) {
        while (pos < b.size() && b[pos] != 0xFF) {
            pos += 1;
        }
        while (pos < b.size() && b[pos] == 0xFF) {
            pos += 1;
        }
        if (pos >= b.size()) {
            fail("missing EOI marker");
        }
        u8 m = b[pos];
        pos += 1;
        if (m == 0xD9) {
            break;
        } else if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01 || m == 0x00) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "unexpected marker FF%02X", (unsigned)m);
            fail(buf);
        }
        if (pos + 2 > b.size()) {
            fail("truncated segment");
        }
        usize len = be16(b, pos);
        if (len < 2 || pos + len > b.size()) {
            fail("truncated segment");
        }
        Slice<u8> seg = b.subspan(pos + 2, len - 2);
        pos += len;
        if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
            if (frame.has_value()) {
                fail("more than one frame");
            }
            frame = parse_sof(seg, m == 0xC2);
        } else if (m == 0xC3 || (m >= 0xC5 && m <= 0xC7) || (m >= 0xC9 && m <= 0xCB) || (m >= 0xCD && m <= 0xCF)) {
            fail("unsupported JPEG process (lossless, hierarchical or arithmetic coding)");
        } else if (m == 0xC4) {
            usize i = 0;
            while (i < seg.size()) {
                usize tc = (usize)(seg[i] >> 4);
                usize th = (usize)(seg[i] & 15);
                if (tc > 1 || th > 3 || i + 17 > seg.size()) {
                    fail("bad DHT");
                }
                Arr<u8, 17> counts{};
                std::copy(seg.begin() + (isize)(i + 1), seg.begin() + (isize)(i + 17), counts.begin() + 1);
                usize n = 0;
                for (u8 c : counts) {
                    n += (usize)c;
                }
                if (n > 256 || i + 17 + n > seg.size()) {
                    fail("bad DHT");
                }
                Slice<u8> sy = seg.subspan(i + 17, n);
                dht[tc][th] = Huff::new_(counts, Vec<u8>(sy.begin(), sy.end()));
                i += 17 + n;
            }
        } else if (m == 0xDB) {
            usize i = 0;
            while (i < seg.size()) {
                u8 pq = (u8)(seg[i] >> 4);
                usize tq = (usize)(seg[i] & 15);
                usize n = pq == 0 ? 64 : 128;
                if (pq > 1 || tq > 3 || i + 1 + n > seg.size()) {
                    fail("bad DQT");
                }
                Arr<u16, 64> t{};
                for (usize k = 0; k < 64; k++) {
                    u16 v = pq == 0 ? (u16)seg[i + 1 + k] : (u16)be16(seg, i + 1 + 2 * k);
                    t[NATURAL[k]] = std::max<u16>(v, 1);
                }
                qt[tq] = t;
                i += 1 + n;
            }
        } else if (m == 0xDD) {
            if (seg.size() != 2) {
                fail("bad DRI");
            }
            ri = be16(seg, 0);
        } else if (m == 0xDC) {
            fail("DNL marker not supported");
        } else if (m == 0xDA) {
            if (!frame.has_value()) {
                fail("scan before frame header");
            }
            Frame& f = *frame;
            Scan sc = parse_sos(seg, f, dht, ri);
            for (usize ci : sc.comps) {
                Comp& c = f.comps[ci];
                if (c.q[0] == 0) {
                    if (!qt[c.tq].has_value()) {
                        fail("missing quantization table");
                    }
                    c.q = *qt[c.tq];
                }
            }
            blob.insert(blob.end(), b.begin() + (isize)copied, b.begin() + (isize)pos);
            sc.blob_pos = blob.size();
            usize start = pos;
            if (with_entropy) {
                while (pos + 1 < b.size()) {
                    if (b[pos] == 0xFF) {
                        u8 n = b[pos + 1];
                        if (n == 0x00 || (n >= 0xD0 && n <= 0xD7)) {
                            pos += 2;
                            continue;
                        }
                        break;
                    }
                    pos += 1;
                }
                if (pos + 1 >= b.size()) {
                    fail("scan data runs to the end of the file");
                }
            }
            sc.seg = {start, pos};
            copied = pos;
            scans.push_back(std::move(sc));
        }
    }
    blob.insert(blob.end(), b.begin() + (isize)copied, b.begin() + (isize)pos);
    if (!frame.has_value()) {
        fail("no frame header");
    }
    if (scans.empty()) {
        fail("no scans");
    }
    for (const Comp& c : frame->comps) {
        if (c.q[0] == 0) {
            bool used = false;
            for (const Scan& s : scans) {
                for (usize ci : s.comps) {
                    if (frame->comps[ci].id == c.id) {
                        used = true;
                        break;
                    }
                }
                if (used) {
                    break;
                }
            }
            if (used) {
                fail("missing quantization table");
            }
        }
    }
    Layout l;
    l.frame = std::move(*frame);
    l.scans = std::move(scans);
    l.blob = std::move(blob);
    l.end = pos;
    return l;
}

Frame parse_sof(Slice<u8> s, bool progressive) {
    // usize::div_ceil
    auto div_ceil = [](usize a, usize d) -> usize {
        usize q = a / d;
        usize r = a % d;
        return r > 0 ? q + 1 : q;
    };
    if (s.size() < 6) {
        fail("bad SOF");
    }
    if (s[0] != 8) {
        fail(std::to_string((unsigned)s[0]) + "-bit JPEG not supported");
    }
    usize height = be16(s, 1);
    usize width = be16(s, 3);
    usize n = (usize)s[5];
    if (width == 0 || height == 0) {
        fail("image size missing (DNL) or zero");
    }
    if (n == 0 || n > 4 || s.size() != 6 + 3 * n) {
        fail("bad SOF");
    }
    Vec<Comp> comps;
    comps.reserve(n);
    for (usize i = 0; i < n; i++) {
        u8 id = s[6 + 3 * i];
        usize h = (usize)(s[7 + 3 * i] >> 4);
        usize v = (usize)(s[7 + 3 * i] & 15);
        usize tq = (usize)s[8 + 3 * i];
        bool dup = false;
        for (const Comp& c : comps) {
            if (c.id == id) {
                dup = true;
                break;
            }
        }
        if (!(h >= 1 && h <= 4) || !(v >= 1 && v <= 4) || tq > 3 || dup) {
            fail("bad SOF component");
        }
        Comp c;
        c.id = id;
        c.h = h;
        c.v = v;
        c.tq = tq;
        c.bw = 0;
        c.bh = 0;
        c.pw = 0;
        c.ph = 0;
        c.q.fill(0);
        comps.push_back(c);
    }
    usize hmax = comps[0].h;
    usize vmax = comps[0].v;
    for (const Comp& c : comps) {
        hmax = std::max<usize>(hmax, c.h);
        vmax = std::max<usize>(vmax, c.v);
    }
    usize mcux = div_ceil(width, 8 * hmax);
    usize mcuy = div_ceil(height, 8 * vmax);
    usize total = 0;
    for (Comp& c : comps) {
        c.bw = div_ceil(div_ceil(width * c.h, hmax), 8);
        c.bh = div_ceil(div_ceil(height * c.v, vmax), 8);
        c.pw = mcux * c.h;
        c.ph = mcuy * c.v;
        total += c.pw * c.ph;
    }
    if (total > MAX_BLOCKS) {
        fail("image too large for recompression");
    }
    Frame fr;
    fr.progressive = progressive;
    fr.width = width;
    fr.height = height;
    fr.comps = std::move(comps);
    fr.mcux = mcux;
    fr.mcuy = mcuy;
    return fr;
}

Scan parse_sos(Slice<u8> s, const Frame& f, const Arr<Arr<Option<Huff>, 4>, 2>& dht, usize ri) {
    if (s.empty()) {
        fail("bad SOS");
    }
    usize n = (usize)s[0];
    if (n == 0 || n > 4 || s.size() != 4 + 2 * n) {
        fail("bad SOS");
    }
    Vec<usize> comps;
    comps.reserve(n);
    Vec<usize> td;
    td.reserve(n);
    Vec<usize> ta;
    ta.reserve(n);
    for (usize j = 0; j < n; j++) {
        u8 id = s[1 + 2 * j];
        Option<usize> position = std::nullopt;
        for (usize q = 0; q < f.comps.size(); q++) {
            if (f.comps[q].id == id) {
                position = q;
                break;
            }
        }
        if (!position.has_value()) {
            fail("scan refers to an unknown component");
        }
        usize ci = *position;
        if (std::find(comps.begin(), comps.end(), ci) != comps.end()) {
            fail("component twice in one scan");
        }
        comps.push_back(ci);
        td.push_back((usize)(s[2 + 2 * j] >> 4));
        ta.push_back((usize)(s[2 + 2 * j] & 15));
    }
    usize ss = (usize)s[1 + 2 * n];
    usize se = (usize)s[2 + 2 * n];
    u32 ah = (u32)(s[3 + 2 * n] >> 4);
    u32 al = (u32)(s[3 + 2 * n] & 15);
    if (f.progressive) {
        bool ok = ss == 0 ? se == 0 : (n == 1 && se >= ss && se <= 63);
        if (!ok || ah > 13 || al > 13) {
            fail("invalid progressive scan");
        }
    } else {
        ss = 0;
        se = 63;
        ah = 0;
        al = 0;
    }
    if (n > 1) {
        usize sum = 0;
        for (usize ci : comps) {
            sum += f.comps[ci].h * f.comps[ci].v;
        }
        if (sum > 10) {
            fail("too many blocks per MCU");
        }
    }
    bool need_dc = ss == 0 && ah == 0;
    bool need_ac = se > 0;
    Vec<Option<Huff>> dc;
    dc.reserve(n);
    Vec<Option<Huff>> ac;
    ac.reserve(n);
    for (usize j = 0; j < n; j++) {
        if (need_dc) {
            const Option<Huff>& t = dht[0][std::min<usize>(td[j], 3)];
            if (!t.has_value()) {
                fail("missing Huffman table");
            }
            dc.push_back(*t);
        } else {
            dc.push_back(std::nullopt);
        }
        if (need_ac) {
            const Option<Huff>& t = dht[1][std::min<usize>(ta[j], 3)];
            if (!t.has_value()) {
                fail("missing Huffman table");
            }
            ac.push_back(*t);
        } else {
            ac.push_back(std::nullopt);
        }
        if (td[j] > 3 || ta[j] > 3) {
            fail("bad Huffman table index");
        }
    }
    Scan sc;
    sc.comps = std::move(comps);
    sc.dc = std::move(dc);
    sc.ac = std::move(ac);
    sc.ss = ss;
    sc.se = se;
    sc.ah = ah;
    sc.al = al;
    sc.ri = ri;
    sc.blob_pos = 0;
    sc.seg = {0, 0};
    return sc;
}

/// Block coordinates (component, x, y) of every block coded in each MCU of a scan.
struct McuMap {
    usize count = 0;
    bool interleaved = false;
    usize mcux = 0;
    Vec<std::tuple<usize, usize, usize>> units;

    static McuMap new_(const Frame& f, const Scan& s) {
        if (s.interleaved()) {
            Vec<std::tuple<usize, usize, usize>> units;
            for (usize j = 0; j < s.comps.size(); j++) {
                const Comp& c = f.comps[s.comps[j]];
                for (usize v = 0; v < c.v; v++) {
                    for (usize h = 0; h < c.h; h++) {
                        units.push_back(std::tuple<usize, usize, usize>{j, h, v});
                    }
                }
            }
            return McuMap{f.mcux * f.mcuy, true, f.mcux, std::move(units)};
        } else {
            const Comp& c = f.comps[s.comps[0]];
            Vec<std::tuple<usize, usize, usize>> units;
            units.push_back(std::tuple<usize, usize, usize>{0, 0, 0});
            return McuMap{c.bw * c.bh, false, c.bw, std::move(units)};
        }
    }
    /// Calls `f(scan component index, block x, block y)` for every block of MCU `m`.
    template <class F>
    inline void blocks(const Frame& f, const Scan& s, usize m, F&& cb) const {
        usize mx = m % mcux;
        usize my = m / mcux;
        if (!interleaved) {
            cb((usize)0, mx, my);
            return;
        }
        for (const auto& [j, h, v] : units) {
            const Comp& c = f.comps[s.comps[j]];
            cb(j, mx * c.h + h, my * c.v + v);
        }
    }
};

/// Choices recorded while decoding one scan.
struct ScanSide {
    /// padding bits written at each flush (restart interval end and scan end)
    Vec<u8> pads;
    /// bytes after the final flush, before the next marker
    Vec<u8> garbage;
    /// for every end-of-band event of a progressive AC scan: did the run end there?
    Vec<bool> eob_end;
    /// some padding bits were not all ones
    bool pads_not_ones = false;
};

struct BitReader {
    Slice<u8> seg;
    usize pos = 0;
    u64 acc = 0;
    u32 nbits = 0;
    Arr<u8, 16> hist{};
    usize hn = 0;
    u32 fake = 0;

    static BitReader new_(Slice<u8> seg) {
        BitReader r;
        r.seg = seg;
        r.pos = 0;
        r.acc = 0;
        r.nbits = 0;
        r.hist.fill(0);
        r.hn = 0;
        r.fake = 0;
        return r;
    }
    inline void fill() {
        while (nbits <= 56) {
            u8 byte;
            u8 l;
            if (pos < seg.size()) {
                u8 v = seg[pos];
                if (v == 0xFF) {
                    if (pos + 1 < seg.size() && seg[pos + 1] == 0) {
                        byte = 0xFF;
                        l = 2;
                    } else {
                        byte = 0;
                        l = 0;
                    }
                } else {
                    byte = v;
                    l = 1;
                }
            } else {
                byte = 0;
                l = 0;
            }
            if (l == 0) {
                fake += 1;
            }
            pos += (usize)l;
            hist[hn & 15] = l;
            hn += 1;
            acc |= (u64)byte << (56 - nbits);
            nbits += 8;
        }
    }
    inline u32 bits(u32 n) {
        if (n == 0) {
            return 0;
        }
        if (nbits < n) {
            fill();
        }
        u32 v = (u32)(acc >> (64 - n));
        acc <<= n;
        nbits -= n;
        return v;
    }
    inline u8 huff(const Huff& h) {
        if (nbits < 16) {
            fill();
        }
        u32 p = (u32)(acc >> 48);
        u16 e = h.look[(usize)(p >> (16 - LOOK_BITS))];
        if (e != 0) {
            u32 l = (u32)(e >> 8);
            acc <<= l;
            nbits -= l;
            return (u8)e;
        }
        for (u32 l = LOOK_BITS + 1; l <= 16; l++) {
            i32 code = (i32)(p >> (16 - l));
            if (code <= h.maxcode[(usize)l]) {
                acc <<= l;
                nbits -= l;
                i32 idx = h.valptr[(usize)l] + code - h.mincode[(usize)l];
                // h.syms.get(idx as usize): a negative idx sign-extends to a huge index (None)
                usize ui = (usize)idx;
                if (ui < h.syms.size()) {
                    return h.syms[ui];
                }
                fail("corrupt Huffman data");
            }
        }
        fail("corrupt Huffman data");
    }
    /// Reads the padding bits of the current byte and moves to the next whole byte.
    /// Fails if the data consumed so far ran past the end of the segment.
    std::pair<u8, bool> align() {
        u32 n = nbits % 8;
        u8 pad = (u8)bits(n);
        bool ones = (u32)pad == ((u32)1 << n) - 1;
        usize unread = (usize)(nbits / 8);
        u32 fake_unread = 0;
        for (usize i = 0; i < unread; i++) {
            u8 l = hist[(hn - 1 - i) & 15];
            if (l == 0) {
                fake_unread += 1;
            }
            pos -= (usize)l;
        }
        if (fake_unread != fake) {
            fail("scan data ends early");
        }
        fake = 0;
        acc = 0;
        nbits = 0;
        hn = 0;
        return {pad, ones};
    }
};

inline i32 extend(u32 v, u32 s) {
    if (s == 0) {
        return 0;
    } else if (v < ((u32)1 << (s - 1))) {
        return (i32)v - ((i32)1 << s) + 1;
    } else {
        return (i32)v;
    }
}

inline void put_coef(i16& c, i32 v) {
    if (!(v >= -32767 && v <= 32767)) {
        fail("coefficient out of range");
    }
    c = (i16)v;
}

void decode_seq(BitReader& r, const Scan& s, usize j, SliceMut<i16> blk, i32& pred);
void decode_dc_first(BitReader& r, const Scan& s, usize j, SliceMut<i16> blk, i32& pred);
void decode_ac_first(BitReader& r, const Scan& s, SliceMut<i16> blk, u32& eobrun, Vec<bool>& ends);
void decode_ac_refine(BitReader& r, const Scan& s, SliceMut<i16> blk, u32& eobrun, Vec<bool>& ends);

/// Incremental decoder of one scan, fed frame MCU rows in order, so all scans of a file can be
/// decoded stripe by stripe.
struct ScanDec {
    BitReader r;
    McuMap map;
    Arr<i32, 4> pred{};
    u32 eobrun = 0;
    usize rst = 0;
    /// MCUs (interleaved scan) or blocks decoded so far
    usize m = 0;
    /// the choices found so far (the caller may take them between calls)
    ScanSide side;

    static ScanDec new_(const Frame& f, const Scan& s, Slice<u8> seg) {
        ScanDec d;
        d.r = BitReader::new_(seg);
        d.map = McuMap::new_(f, s);
        d.pred = Arr<i32, 4>{0, 0, 0, 0};
        d.eobrun = 0;
        d.rst = 0;
        d.m = 0;
        d.side = ScanSide{};
        return d;
    }

    /// Decodes what the scan codes in frame MCU rows `my0..my1` into `planes`: the blocks of
    /// every component from MCU row `top` on, `pw` blocks per row.
    void rows(const Frame& f, const Scan& s, usize my0, usize my1, usize top, SliceMut<SliceMut<i16>> planes) {
        usize& done = this->m;
        usize m0;
        usize m1;
        if (map.interleaved) {
            m0 = my0 * f.mcux;
            m1 = my1 * f.mcux;
        } else {
            const Comp& c = f.comps[s.comps[0]];
            m0 = std::min<usize>(my0 * c.v, c.bh) * c.bw;
            m1 = std::min<usize>(my1 * c.v, c.bh) * c.bw;
        }
        if (m0 != done) {
            fail("scan rows out of order");
        }
        Arr<usize, 4> pw{};
        Arr<usize, 4> first{};
        for (usize j = 0; j < s.comps.size(); j++) {
            usize ci = s.comps[j];
            pw[j] = f.comps[ci].pw;
            first[j] = top * f.comps[ci].v;
        }
        for (usize m = m0; m < m1; m++) {
            if (s.ri > 0 && m > 0 && m % s.ri == 0) {
                if (eobrun > 0) {
                    fail("end-of-band run crosses a restart marker");
                }
                auto [pad, ones] = r.align();
                side.pads.push_back(pad);
                side.pads_not_ones |= !ones;
                bool ff = r.pos < r.seg.size() && r.seg[r.pos] == 0xFF;
                bool rn = r.pos + 1 < r.seg.size() && r.seg[r.pos + 1] == (u8)(0xD0 + (u8)(rst % 8));
                if (!ff || !rn) {
                    fail("missing or unexpected restart marker");
                }
                r.pos += 2;
                rst += 1;
                pred = Arr<i32, 4>{0, 0, 0, 0};
            }
            // The Rust closure records the first Err and skips the remaining blocks, then returns
            // it: an exception thrown out of the callback has the same effect.
            map.blocks(f, s, m, [&](usize j, usize bx, usize by) {
                usize off = ((by - first[j]) * pw[j] + bx) * 64;
                SliceMut<i16> blk = planes[s.comps[j]].subspan(off, 64);
                if (!f.progressive) {
                    decode_seq(r, s, j, blk, pred[j]);
                } else if (s.ss == 0) {
                    if (s.ah == 0) {
                        decode_dc_first(r, s, j, blk, pred[j]);
                    } else {
                        if (r.bits(1) != 0) {
                            blk[0] = (i16)(blk[0] | (i16)((i16)1 << s.al));
                        }
                    }
                } else if (s.ah == 0) {
                    decode_ac_first(r, s, blk, eobrun, side.eob_end);
                } else {
                    decode_ac_refine(r, s, blk, eobrun, side.eob_end);
                }
            });
        }
        done = m1;
    }

    /// Ends the scan after its last rows: the final padding and the bytes after it.
    void finish() {
        if (m != map.count) {
            fail("scan rows missing");
        }
        if (eobrun > 0) {
            fail("end-of-band run past the end of the scan");
        }
        auto [pad, ones] = r.align();
        side.pads.push_back(pad);
        side.pads_not_ones |= !ones;
        Slice<u8> rest = r.seg.subspan(r.pos);
        side.garbage = Vec<u8>(rest.begin(), rest.end());
    }
};

/// Decodes all scans into coefficients (per component, `pw * ph` blocks of 64 in natural order).
std::pair<Vec<Vec<i16>>, Vec<ScanSide>> decode_scans(const Layout& l, Slice<u8> data) {
    const Frame& f = l.frame;
    Vec<Vec<i16>> coefs;
    coefs.reserve(f.comps.size());
    for (const Comp& c : f.comps) {
        coefs.push_back(Vec<i16>(c.pw * c.ph * 64, (i16)0));
    }
    Vec<ScanSide> sides;
    sides.reserve(l.scans.size());
    for (const Scan& s : l.scans) {
        ScanDec d = ScanDec::new_(f, s, data.subspan(s.seg.first, s.seg.second - s.seg.first));
        Vec<SliceMut<i16>> planes;
        planes.reserve(coefs.size());
        for (Vec<i16>& p : coefs) {
            planes.push_back(SliceMut<i16>(p));
        }
        d.rows(f, s, 0, f.mcuy, 0, SliceMut<SliceMut<i16>>(planes));
        d.finish();
        sides.push_back(std::move(d.side));
    }
    return {std::move(coefs), std::move(sides)};
}

void decode_seq(BitReader& r, const Scan& s, usize j, SliceMut<i16> blk, i32& pred) {
    KJ_ASSERT(s.dc[j].has_value());
    const Huff& dc = *s.dc[j];
    KJ_ASSERT(s.ac[j].has_value());
    const Huff& ac = *s.ac[j];
    u32 t = (u32)r.huff(dc);
    if (t > 15) {
        fail("bad DC code");
    }
    i32 d = extend(r.bits(t), t);
    pred += d;
    put_coef(blk[0], pred);
    usize k = 1;
    while (k < 64) {
        usize rs = (usize)r.huff(ac);
        usize run = rs >> 4;
        u32 size = (u32)(rs & 15);
        if (size == 0) {
            if (run == 15) {
                k += 16;
                continue;
            }
            break;
        }
        k += run;
        if (k > 63) {
            fail("coefficient index out of range");
        }
        put_coef(blk[NATURAL[k]], extend(r.bits(size), size));
        k += 1;
    }
    if (k > 64) {
        fail("coefficient index out of range");
    }
}

void decode_dc_first(BitReader& r, const Scan& s, usize j, SliceMut<i16> blk, i32& pred) {
    KJ_ASSERT(s.dc[j].has_value());
    u32 t = (u32)r.huff(*s.dc[j]);
    if (t > 15) {
        fail("bad DC code");
    }
    pred += extend(r.bits(t), t);
    put_coef(blk[0], (i32)std::clamp<i64>((i64)pred * ((i64)1 << s.al), -((i64)1 << 20), (i64)1 << 20));
}

void decode_ac_first(BitReader& r, const Scan& s, SliceMut<i16> blk, u32& eobrun, Vec<bool>& ends) {
    if (eobrun > 0) {
        eobrun -= 1;
        ends.push_back(eobrun == 0);
        return;
    }
    KJ_ASSERT(s.ac[0].has_value());
    const Huff& ac = *s.ac[0];
    usize k = s.ss;
    while (k <= s.se) {
        u32 rs = (u32)r.huff(ac);
        u32 run = rs >> 4;
        u32 size = rs & 15;
        if (size == 0) {
            if (run == 15) {
                k += 16;
                if (k > s.se + 1) {
                    fail("zero run past the end of the band");
                }
                continue;
            }
            u32 n = ((u32)1 << run) + r.bits(run) - 1;
            eobrun = n;
            ends.push_back(n == 0);
            return;
        }
        k += (usize)run;
        if (k > s.se) {
            fail("coefficient index out of range");
        }
        put_coef(blk[NATURAL[k]], extend(r.bits(size), size) * ((i32)1 << s.al));
        k += 1;
    }
}

void decode_ac_refine(BitReader& r, const Scan& s, SliceMut<i16> blk, u32& eobrun, Vec<bool>& ends) {
    i32 p1 = (i32)1 << s.al;
    i32 m1 = -p1;
    usize k = s.ss;
    auto refine = [&](BitReader& r, i16& c) {
        if (r.bits(1) != 0 && ((i32)c & p1) == 0) {
            c = (i16)((i32)c + (c >= 0 ? p1 : m1));
        }
    };
    if (eobrun == 0) {
        KJ_ASSERT(s.ac[0].has_value());
        const Huff& ac = *s.ac[0];
        while (k <= s.se) {
            u32 rs = (u32)r.huff(ac);
            i32 run = (i32)(rs >> 4);
            u32 size = rs & 15;
            i32 newv = 0;
            if (size != 0) {
                if (size != 1) {
                    fail("bad refinement code");
                }
                newv = r.bits(1) != 0 ? p1 : m1;
            } else if (run != 15) {
                eobrun = ((u32)1 << run) + r.bits((u32)run);
                break;
            }
            for (;;) {
                i16& c = blk[NATURAL[k]];
                if (c != 0) {
                    refine(r, c);
                } else {
                    run -= 1;
                    if (run < 0) {
                        break;
                    }
                }
                k += 1;
                if (k > s.se) {
                    break;
                }
            }
            if (newv != 0) {
                if (k > s.se) {
                    fail("coefficient index out of range");
                }
                blk[NATURAL[k]] = (i16)newv;
            }
            k += 1;
        }
    }
    if (eobrun > 0) {
        while (k <= s.se) {
            i16& c = blk[NATURAL[k]];
            if (c != 0) {
                refine(r, c);
            }
            k += 1;
        }
        eobrun -= 1;
        ends.push_back(eobrun == 0);
    }
}

constexpr usize S_PAD = 0;
constexpr usize S_EOB = 2;
constexpr usize S_GARBAGE = 4;

/// Source of the choices that coefficients do not determine. While compressing it replays the
/// recorded `ScanSide` and codes each choice; while decompressing it decodes them.
template <class C>
struct SideCoder {
    C* coder = nullptr;
    const ScanSide* rec = nullptr;
    /// bit counts per context (Krichevsky-Trofimov estimate), shared by all scans of a file
    Arr<Arr<u32, 2>, 8>* counts = nullptr;
    usize pad_i = 0;
    usize eob_i = 0;
    /// upper bound for decoded byte counts (the size of the original file)
    usize limit = std::numeric_limits<usize>::max();

    static SideCoder new_(C& coder, const ScanSide* rec, Arr<Arr<u32, 2>, 8>& counts) {
        SideCoder sc;
        sc.coder = &coder;
        sc.rec = rec;
        sc.counts = &counts;
        sc.pad_i = 0;
        sc.eob_i = 0;
        sc.limit = std::numeric_limits<usize>::max();
        return sc;
    }
    u32 bit(usize ctx, u32 bit) {
        u32 n0 = (*counts)[ctx][0];
        u32 n1 = (*counts)[ctx][1];
        u32 p = (u32)std::clamp<u64>(((2 * (u64)n1 + 1) << 16) / (2 * ((u64)n0 + (u64)n1) + 2), 1, 65535);
        u32 b = coder->code(bit, p);
        u32& c = (*counts)[ctx][(usize)b];
        c = c == std::numeric_limits<u32>::max() ? c : c + 1;  // saturating_add(1)
        return b;
    }
    u32 pad(u32 n) {
        u32 ones = ((u32)1 << n) - 1;
        u32 v = rec == nullptr ? 0u : ((u32)(pad_i < rec->pads.size() ? rec->pads[pad_i] : (u8)0xFF) & ones);
        pad_i += 1;
        if (n == 0) {
            return 0;
        }
        if (bit(S_PAD, (u32)(v == ones)) != 0) {
            return ones;
        } else {
            return coder->code_raw(v, n);
        }
    }
    /// Whether an end-of-band run ends at a point where the encoder was free to continue it.
    bool eob_end(bool libjpeg_flushes) {
        bool v = rec == nullptr ? false : (eob_i < rec->eob_end.size() ? (bool)rec->eob_end[eob_i] : true);
        return bit(S_EOB + (usize)libjpeg_flushes, (u32)v) != 0;
    }
    Vec<u8> garbage() {
        Slice<u8> g = rec == nullptr ? Slice<u8>{} : Slice<u8>(rec->garbage);
        if (bit(S_GARBAGE, (u32)!g.empty()) == 0) {
            return Vec<u8>{};
        }
        usize n = (usize)coder->code_raw((u32)g.size(), 32);
        if (n > limit) {
            fail("corrupt side information");
        }
        Vec<u8> out;
        out.reserve(n);
        for (usize i = 0; i < n; i++) {
            out.push_back((u8)coder->code_raw(i < g.size() ? (u32)g[i] : 0u, 8));
        }
        return out;
    }
};

struct BitWriter {
    Vec<u8> out;
    u64 acc = 0;
    u32 nbits = 0;

    static BitWriter new_(usize cap) {
        BitWriter w;
        w.out.reserve(cap);
        w.acc = 0;
        w.nbits = 0;
        return w;
    }
    inline void put(u32 v, u32 n) {
        if (n == 0) {
            return;
        }
        acc = (acc << n) | ((u64)v & (((u64)1 << n) - 1));
        nbits += n;
        while (nbits >= 8) {
            u8 b = (u8)(acc >> (nbits - 8));
            out.push_back(b);
            if (b == 0xFF) {
                out.push_back(0);
            }
            nbits -= 8;
        }
    }
    inline void sym(const Huff& h, usize s) {
        // Rust's bounds check on h.len[s]: s can reach 256 for a coefficient of -32768
        // (bitlen 16) after a zero run of 15 (only on coefficients decoded from damaged input).
        if (s >= 256) {
            panic("index out of bounds: the len is 256");
        }
        u8 l = h.len[s];
        if (l == 0) {
            fail("symbol missing from Huffman table");
        }
        put((u32)h.code[s], (u32)l);
    }
    u32 pad_len() const { return (8 - nbits % 8) % 8; }
};

struct ProgState {
    u32 eobrun = 0;
    Vec<u8> be;
};

void m_encode_dc(BitWriter& w, const Huff& h, i32 v, i32& pred);
void m_encode_seq(BitWriter& w, const Scan& s, usize j, Slice<i16> blk, i32& pred);
void m_emit_eobrun(BitWriter& w, const Scan& s, ProgState& st);
template <class C>
void m_encode_ac_first(BitWriter& w, const Scan& s, Slice<i16> blk, ProgState& st, bool free, SideCoder<C>& side);
template <class C>
void m_end_of_band(BitWriter& w, const Scan& s, ProgState& st, bool free, bool libjpeg_flushes, SideCoder<C>& side);
template <class C>
void m_encode_ac_refine(BitWriter& w, const Scan& s, Slice<i16> blk, ProgState& st, bool free, SideCoder<C>& side);

/// Regenerates the entropy-coded bytes of one scan.
template <class C>
Vec<u8> m_encode_scan(const Frame& f, const Scan& s, Slice<Vec<i16>> coefs, SideCoder<C>& side) {
    McuMap map = McuMap::new_(f, s);
    BitWriter w = BitWriter::new_(64 * 1024);
    Arr<i32, 4> pred{0, 0, 0, 0};
    usize rst = 0;
    Vec<usize> pw;
    pw.reserve(s.comps.size());
    for (usize ci : s.comps) {
        pw.push_back(f.comps[ci].pw);
    }
    bool ac_scan = f.progressive && s.ss > 0;
    ProgState st{0, Vec<u8>{}};
    // For progressive AC scans: does each block emit no Huffman symbol (it can only extend a run)?
    Vec<bool> pure;
    if (ac_scan) {
        const Vec<i16>& c = coefs[s.comps[0]];
        pure.reserve(map.count);
        for (usize m = 0; m < map.count; m++) {
            usize bx = m % f.comps[s.comps[0]].bw;
            usize by = m / f.comps[s.comps[0]].bw;
            Slice<i16> blk = Slice<i16>(c).subspan((by * pw[0] + bx) * 64, 64);
            bool all = true;
            for (usize k = s.ss; k <= s.se; k++) {
                u32 a = uabs32((i32)blk[NATURAL[k]]) >> s.al;
                bool ok = s.ah == 0 ? a == 0 : a != 1;
                if (!ok) {
                    all = false;
                    break;
                }
            }
            pure.push_back(all);
        }
    }
    for (usize m = 0; m < map.count; m++) {
        if (s.ri > 0 && m > 0 && m % s.ri == 0) {
            m_emit_eobrun(w, s, st);
            u32 n = w.pad_len();
            u32 v = side.pad(n);
            w.put(v, n);
            w.out.push_back(0xFF);
            w.out.push_back((u8)(0xD0 + (u8)(rst % 8)));
            rst += 1;
            pred = Arr<i32, 4>{0, 0, 0, 0};
        }
        usize interval_end = std::min<usize>(s.ri > 0 ? (m / s.ri + 1) * s.ri : map.count, map.count);
        bool free = ac_scan && m + 1 < interval_end && pure[m + 1];
        // The Rust closure records the first Err and skips the remaining blocks, then returns
        // it: an exception thrown out of the callback has the same effect.
        map.blocks(f, s, m, [&](usize j, usize bx, usize by) {
            usize ci = s.comps[j];
            Slice<i16> blk = Slice<i16>(coefs[ci]).subspan((by * pw[j] + bx) * 64, 64);
            if (!f.progressive) {
                m_encode_seq(w, s, j, blk, pred[j]);
            } else if (s.ss == 0) {
                if (s.ah == 0) {
                    KJ_ASSERT(s.dc[j].has_value());
                    m_encode_dc(w, *s.dc[j], (i32)blk[0] >> s.al, pred[j]);
                } else {
                    w.put((u32)((i32)blk[0] >> s.al) & 1u, 1);
                }
            } else if (s.ah == 0) {
                m_encode_ac_first(w, s, blk, st, free, side);
            } else {
                m_encode_ac_refine(w, s, blk, st, free, side);
            }
        });
    }
    m_emit_eobrun(w, s, st);
    u32 n = w.pad_len();
    u32 v = side.pad(n);
    w.put(v, n);
    Vec<u8> g = side.garbage();
    w.out.insert(w.out.end(), g.begin(), g.end());
    return std::move(w.out);
}

void m_encode_dc(BitWriter& w, const Huff& h, i32 v, i32& pred) {
    i32 d = v - pred;
    pred = v;
    u32 a = uabs32(d);
    u32 n = bitlen(a);
    if (n > 15) {
        fail("DC difference out of range");
    }
    w.sym(h, (usize)n);
    w.put(d < 0 ? (u32)(d - 1) : (u32)d, n);
}

void m_encode_seq(BitWriter& w, const Scan& s, usize j, Slice<i16> blk, i32& pred) {
    KJ_ASSERT(s.dc[j].has_value());
    m_encode_dc(w, *s.dc[j], (i32)blk[0], pred);
    KJ_ASSERT(s.ac[j].has_value());
    const Huff& ac = *s.ac[j];
    usize r = 0;
    for (usize k = 1; k < 64; k++) {
        usize nat = NATURAL[k];
        i32 v = (i32)blk[nat];
        if (v == 0) {
            r += 1;
            continue;
        }
        while (r > 15) {
            w.sym(ac, 0xF0);
            r -= 16;
        }
        u32 n = bitlen(uabs32(v));
        w.sym(ac, (r << 4) + (usize)n);
        w.put(v < 0 ? (u32)(v - 1) : (u32)v, n);
        r = 0;
    }
    if (r > 0) {
        w.sym(ac, 0);
    }
}

void m_emit_eobrun(BitWriter& w, const Scan& s, ProgState& st) {
    if (st.eobrun > 0) {
        u32 n = bitlen(st.eobrun) - 1;
        if (n > 14) {
            fail("end-of-band run too long");
        }
        KJ_ASSERT(s.ac[0].has_value());
        w.sym(*s.ac[0], (usize)(n << 4));
        w.put(st.eobrun, n);
        st.eobrun = 0;
        for (u8 b : st.be) {
            w.put((u32)b, 1);
        }
        st.be.clear();
    }
}

template <class C>
void m_encode_ac_first(BitWriter& w, const Scan& s, Slice<i16> blk, ProgState& st, bool free, SideCoder<C>& side) {
    KJ_ASSERT(s.ac[0].has_value());
    const Huff& ac = *s.ac[0];
    usize r = 0;
    for (usize k = s.ss; k <= s.se; k++) {
        usize nat = NATURAL[k];
        i32 v = (i32)blk[nat];
        u32 a = uabs32(v) >> s.al;
        if (a == 0) {
            r += 1;
            continue;
        }
        m_emit_eobrun(w, s, st);
        while (r > 15) {
            w.sym(ac, 0xF0);
            r -= 16;
        }
        u32 n = bitlen(a);
        w.sym(ac, (r << 4) + (usize)n);
        w.put(v < 0 ? ~a : a, n);
        r = 0;
    }
    if (r > 0) {
        st.eobrun += 1;
        m_end_of_band(w, s, st, free, false, side);
    }
}

template <class C>
void m_end_of_band(BitWriter& w, const Scan& s, ProgState& st, bool free, bool libjpeg_flushes, SideCoder<C>& side) {
    bool forced = st.eobrun == 0x7FFF;
    bool flush = (forced || !free) ? forced : side.eob_end(libjpeg_flushes);
    side.eob_i += 1;
    if (flush) {
        m_emit_eobrun(w, s, st);
    }
}

template <class C>
void m_encode_ac_refine(BitWriter& w, const Scan& s, Slice<i16> blk, ProgState& st, bool free, SideCoder<C>& side) {
    KJ_ASSERT(s.ac[0].has_value());
    const Huff& ac = *s.ac[0];
    Arr<u32, 64> abs{};
    usize eob = 0;
    for (usize k = s.ss; k <= s.se; k++) {
        abs[k] = uabs32((i32)blk[NATURAL[k]]) >> s.al;
        if (abs[k] == 1) {
            eob = k;
        }
    }
    usize r = 0;
    Vec<u8> br;
    for (usize k = s.ss; k <= s.se; k++) {
        u32 a = abs[k];
        if (a == 0) {
            r += 1;
            continue;
        }
        while (r > 15 && k <= eob) {
            m_emit_eobrun(w, s, st);
            w.sym(ac, 0xF0);
            r -= 16;
            for (u8 b : br) {
                w.put((u32)b, 1);
            }
            br.clear();
        }
        if (a > 1) {
            br.push_back((u8)(a & 1));
            continue;
        }
        m_emit_eobrun(w, s, st);
        w.sym(ac, (r << 4) + 1);
        w.put((u32)(blk[NATURAL[k]] >= 0), 1);
        for (u8 b : br) {
            w.put((u32)b, 1);
        }
        br.clear();
        r = 0;
    }
    if (r > 0 || !br.empty()) {
        st.eobrun += 1;
        st.be.insert(st.be.end(), br.begin(), br.end());
        bool libjpeg = st.be.size() > 937;
        m_end_of_band(w, s, st, free, libjpeg, side);
    }
}

}  // namespace kj
