// ===== mod =====
// Lossless JPEG recompression: a `.komla` file that decodes back to the exact original bytes.
//
// Container (multi-byte integers little-endian, `varint` = LEB128):
//   "KMLA" | 'J' | version | mode | varint original length | CRC-32 of the original file
//   mode RAW:  the original bytes
//   mode CM:   the original bytes coded with the general-purpose byte model
//   mode JPEG: varint header-blob length | varint coded length | coded header blob
//              varint trailer length | varint coded length | trailer kind | coded trailer
//              varint side-info length | side info
//              varint stripe count | varint byte length of every stripe but the last | stripes
//
// The header blob is the input with the entropy-coded scan data removed (all marker segments,
// including EXIF/ICC/XMP and the Huffman and quantization tables, verbatim). The stripes hold
// the quantized DCT coefficients coded by `model`, in bands of MCU rows that are independent of
// each other. The side info holds what the coefficients do not determine (padding bits, bytes
// between scan data and the next marker, end-of-band run boundaries). Before anything is
// written the scans are regenerated from the coefficients and compared with the input; any
// difference, or anything unsupported, falls back to storing the input as it is.
//
// Data after the end of the image (trailer kind 0) is coded with the byte model; if it is
// itself a JPEG, as cameras append previews and depth maps, it can instead be a complete
// nested .komla JPEG file (kind 1).

namespace kj {

constexpr u8 KIND = (u8)'J';
constexpr u8 VERSION = 1;
constexpr u8 MODE_RAW = 0;
constexpr u8 MODE_CM = 1;
constexpr u8 MODE_JPEG = 2;

// Stripes hold about this many blocks (all components); smaller images use one stripe.
constexpr usize STRIPE_BLOCKS = (usize)1 << 17;

// (C++ helpers for Rust std methods used in this section)
// usize::div_ceil
inline usize mod_div_ceil(usize a, usize b) {
    usize d = a / b;
    usize r = a % b;
    return r > 0 ? d + 1 : d;
}
// out.extend_from_slice(&x.to_le_bytes()) for a u32
inline void mod_put_le32(Vec<u8>& out, u32 x) {
    out.push_back((u8)x);
    out.push_back((u8)(x >> 8));
    out.push_back((u8)(x >> 16));
    out.push_back((u8)(x >> 24));
}
// u32::from_le_bytes of 4 bytes
inline u32 mod_le32(Slice<u8> b) {
    return (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24);
}
// out.extend_from_slice(MAGIC)
inline void mod_put_magic(Vec<u8>& out) {
    for (usize i = 0; i < 4; i++) out.push_back((u8)MAGIC[i]);
}
// a == b for byte slices
inline bool mod_eq(Slice<u8> a, Slice<u8> b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
}
// x.extend_from_slice(s)
inline void mod_extend(Vec<u8>& v, Slice<u8> s) { v.insert(v.end(), s.begin(), s.end()); }

bool is_jpeg(Slice<u8> b) {
    return b.size() >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF;
}

bool is_container(Slice<u8> b) {
    return b.size() >= 6 && b[0] == (u8)MAGIC[0] && b[1] == (u8)MAGIC[1] && b[2] == (u8)MAGIC[2] &&
           b[3] == (u8)MAGIC[3] && b[4] == KIND;
}

void put_varint(Vec<u8>& out, u64 v) {
    while (v >= 0x80) {
        out.push_back((u8)((u8)v | 0x80));
        v >>= 7;
    }
    out.push_back((u8)v);
}

u64 get_varint(Slice<u8> b, usize& pos) {
    u64 v = 0;
    for (u32 shift = 0; shift < 64; shift += 7) {
        if (pos >= b.size()) fail("truncated .komla file");
        u8 byte = b[pos];
        pos += 1;
        v |= ((u64)(u8)(byte & 0x7F)) << shift;
        if ((byte & 0x80) == 0) {
            return v;
        }
    }
    fail("corrupt .komla file");
}

Slice<u8> take(Slice<u8> b, usize& pos, u64 n_) {
    // usize::try_from(u64) cannot fail on 64-bit targets
    usize n = (usize)n_;
    usize end = pos + n;
    if (end < pos || end > b.size()) fail("truncated .komla file");
    Slice<u8> s = b.subspan(pos, end - pos);
    pos = end;
    return s;
}

// Summary of a JPEG for display.
struct JpegInfo {
    u32 width = 0;
    u32 height = 0;
    bool progressive = false;
    // e.g. "4:2:0", "4:4:4", "gray"
    String sampling;
    u32 stripes = 0;
    // how the file is stored: MODE_RAW, MODE_CM or MODE_JPEG
    u8 mode = 0;
    // why the file could not be recompressed (empty if it was)
    String note;
};

String sampling(const Frame& f) {
    if (f.comps.size() == 1) {
        return "gray";
    }
    const Vec<Comp>& c = f.comps;
    auto joined = [&]() {
        String s;
        for (usize i = 0; i < c.size(); i++) {
            if (i > 0) s += ",";
            s += std::to_string(c[i].h) + "x" + std::to_string(c[i].v);
        }
        return s;
    };
    if (c.size() == 3 && c[1].h == c[2].h && c[1].v == c[2].v && c[1].h == 1 && c[1].v == 1) {
        usize h0 = c[0].h, v0 = c[0].v;
        if (h0 == 1 && v0 == 1) return "4:4:4";
        if (h0 == 2 && v0 == 1) return "4:2:2";
        if (h0 == 2 && v0 == 2) return "4:2:0";
        if (h0 == 1 && v0 == 2) return "4:4:0";
        if (h0 == 4 && v0 == 1) return "4:1:1";
        return joined();
    }
    return joined();
}

// MCU rows of each stripe.
Vec<std::pair<usize, usize>> stripe_rows(const Frame& f) {
    usize blocks_per_mcu_row = 0;
    for (const Comp& c : f.comps) blocks_per_mcu_row += c.pw * c.v;
    usize total = blocks_per_mcu_row * f.mcuy;
    usize n = std::clamp<usize>(mod_div_ceil(total, STRIPE_BLOCKS), 1, std::clamp<usize>(f.mcuy, 1, 64));
    usize rows = mod_div_ceil(f.mcuy, n);
    Vec<std::pair<usize, usize>> out;
    for (usize k = 0; k < n; k++) {
        std::pair<usize, usize> r{k * rows, std::min<usize>((k + 1) * rows, f.mcuy)};
        if (r.first < r.second) out.push_back(r);
    }
    return out;
}

// Which blocks of each component the scans cover: (DC coded, AC coded, DC extent, AC extent).
Vec<std::tuple<bool, bool, std::pair<usize, usize>, std::pair<usize, usize>>> coverage(const Layout& l) {
    const Frame& f = l.frame;
    Vec<std::tuple<bool, bool, std::pair<usize, usize>, std::pair<usize, usize>>> out;
    for (usize ci = 0; ci < f.comps.size(); ci++) {
        const Comp& c = f.comps[ci];
        bool dc = false, ac = false, dcp = false, acp = false;
        for (const Scan& s : l.scans) {
            if (std::find(s.comps.begin(), s.comps.end(), ci) == s.comps.end()) {
                continue;
            }
            if (s.ss == 0) {
                dc = true;
                dcp |= s.interleaved();
            }
            if (s.se > 0) {
                ac = true;
                acp |= s.interleaved();
            }
        }
        auto ext = [&](bool p) -> std::pair<usize, usize> {
            if (p) return {c.pw, c.ph};
            return {c.bw, c.bh};
        };
        out.push_back({dc, ac, ext(dcp), ext(acp)});
    }
    return out;
}

std::pair<MModel, Vec<std::pair<usize, usize>>> stripe_model(const Layout& l, usize k) {
    const Frame& f = l.frame;
    std::pair<usize, usize> r = stripe_rows(f)[k];
    usize my0 = r.first, my1 = r.second;
    Vec<std::pair<usize, usize>> rows;
    for (const Comp& c : f.comps) rows.push_back({my0 * c.v, my1 * c.v});
    auto cov = coverage(l);
    Vec<std::pair<bool, bool>> coded;
    for (const auto& c : cov) coded.push_back({std::get<0>(c), std::get<1>(c)});
    MModel m = MModel::new_(f, rows, coded);
    for (usize ci = 0; ci < cov.size(); ci++) {
        const auto& c = cov[ci];
        usize r0 = rows[ci].first;
        m.set_extent(ci, {std::get<2>(c).first, sat_sub<usize>(std::get<2>(c).second, r0)},
                     {std::get<3>(c).first, sat_sub<usize>(std::get<3>(c).second, r0)});
    }
    return {std::move(m), std::move(rows)};
}

Vec<SliceMut<i16>> split_planes(const Frame& f, Slice<std::pair<usize, usize>> rows, SliceMut<i16> buf);

// Codes the coefficients of stripe `k` (`coefs`: every component's rows of the stripe,
// concatenated in component order).
Vec<u8> m_encode_stripe(Slice<u8> blob, usize k, Slice<i16> coefs, const std::function<void(f32)>& progress) {
    Layout l = parse(blob, false);
    if (k >= stripe_rows(l.frame).size()) {
        fail("bad stripe index");
    }
    auto mr = stripe_model(l, k);
    MModel& m = mr.first;
    Vec<std::pair<usize, usize>>& rows = mr.second;
    Vec<i16> buf(coefs.begin(), coefs.end());
    Vec<SliceMut<i16>> planes = split_planes(l.frame, rows, buf);
    Encoder e = Encoder::new_();
    m.code(e, planes, progress);
    if (!m.ok()) {
        fail("coefficients out of the range Komla can code");
    }
    return e.finish();
}

// Decodes stripe `k`; returns its coefficients in the layout of `m_encode_stripe`.
Vec<i16> m_decode_stripe(Slice<u8> blob, usize k, Slice<u8> data, const std::function<void(f32)>& progress) {
    Layout l = parse(blob, false);
    if (k >= stripe_rows(l.frame).size()) {
        fail("bad stripe index");
    }
    auto mr = stripe_model(l, k);
    MModel& m = mr.first;
    Vec<std::pair<usize, usize>>& rows = mr.second;
    usize n = 0;
    for (usize ci = 0; ci < l.frame.comps.size() && ci < rows.size(); ci++) {
        n += l.frame.comps[ci].pw * (rows[ci].second - rows[ci].first) * 64;
    }
    Vec<i16> buf(n, 0);
    {
        Vec<SliceMut<i16>> planes = split_planes(l.frame, rows, buf);
        Decoder d = Decoder::new_(data);
        m.code(d, planes, progress);
    }
    return buf;
}

Vec<SliceMut<i16>> split_planes(const Frame& f, Slice<std::pair<usize, usize>> rows, SliceMut<i16> buf) {
    Vec<SliceMut<i16>> planes;
    planes.reserve(f.comps.size());
    SliceMut<i16> rest = buf;
    for (usize ci = 0; ci < f.comps.size() && ci < rows.size(); ci++) {
        const Comp& c = f.comps[ci];
        const std::pair<usize, usize>& r = rows[ci];
        usize n = c.pw * (r.second - r.first) * 64;
        if (rest.size() < n) {
            fail("stripe size mismatch");
        }
        SliceMut<i16> a = rest.subspan(0, n);
        SliceMut<i16> b = rest.subspan(n);
        planes.push_back(a);
        rest = b;
    }
    return planes;
}

// Gathers the coefficients of one stripe from whole-image planes.
Vec<i16> stripe_coefs(const Frame& f, Slice<Vec<i16>> coefs, usize my0, usize my1) {
    Vec<i16> out;
    for (usize ci = 0; ci < f.comps.size() && ci < coefs.size(); ci++) {
        const Comp& c = f.comps[ci];
        const Vec<i16>& plane = coefs[ci];
        out.insert(out.end(), plane.begin() + my0 * c.v * c.pw * 64, plane.begin() + my1 * c.v * c.pw * 64);
    }
    return out;
}

// Everything needed to code the stripes and write the file.
struct Prepared {
    // container bytes before the stripe table (the complete file in a stored mode)
    Vec<u8> header;
    // header blob (input for `m_encode_stripe`)
    Vec<u8> blob;
    // coefficients of each stripe
    Vec<Vec<i16>> stripes;
    JpegInfo info;
};

Prepared stored(Slice<u8> data, String note) {
    Vec<u8> h;
    h.reserve(data.size() + 16);
    mod_put_magic(h);
    h.push_back(KIND);
    h.push_back(VERSION);
    Vec<u8> cm = encode(data);
    u8 mode = cm.size() < data.size() ? MODE_CM : MODE_RAW;
    h.push_back(mode);
    put_varint(h, (u64)data.size());
    mod_put_le32(h, crc32(data));
    if (mode == MODE_CM) {
        mod_extend(h, cm);
    } else {
        mod_extend(h, data);
    }
    Prepared p;
    p.header = std::move(h);
    p.info.mode = mode;
    p.info.note = std::move(note);
    return p;
}

Prepared analyze(Slice<u8> data);

// Parses and verifies a JPEG and prepares it for coding. Never fails: input that cannot be
// recompressed exactly is stored (see `JpegInfo::note`).
Prepared prepare(Slice<u8> data) {
    String err;
    try {
        return analyze(data);
    } catch (const Error& e) {
        err = e.msg;
    }
    return stored(data, err);
}

constexpr u8 TRAILER_CM = 0;
constexpr u8 TRAILER_JPEG = 1;

std::pair<Vec<u8>, JpegInfo> compress(Slice<u8> data, const std::function<void(f32)>& progress);
Vec<u8> decompress(Slice<u8> b, const std::function<void(f32)>& progress);

// Codes the bytes after the end of the image: recursively as a JPEG if they are one (and that
// is smaller), otherwise with the byte model.
std::pair<u8, Vec<u8>> encode_trailer(Slice<u8> t) {
    Vec<u8> cm = encode(t);
    if (is_jpeg(t)) {
        auto [nested, info] = compress(t, [](f32) {});
        if (info.mode == MODE_JPEG && nested.size() < cm.size()) {
            return {TRAILER_JPEG, std::move(nested)};
        }
    }
    return {TRAILER_CM, std::move(cm)};
}

Vec<u8> decode_trailer(u8 kind, Slice<u8> coded, usize len) {
    Vec<u8> t;
    switch (kind) {
        case TRAILER_CM:
            t = decode(coded, len);
            break;
        case TRAILER_JPEG:
            t = decompress(coded, [](f32) {});
            break;
        default:
            fail("corrupt .komla file");
    }
    if (t.size() != len) {
        fail("checksum mismatch: the .komla file is damaged or incomplete");
    }
    return t;
}

Prepared analyze(Slice<u8> data) {
    if (data.size() > (usize)std::numeric_limits<u32>::max()) {
        fail("file too large");
    }
    Layout l = parse(data, true);
    auto [coefs, sides] = decode_scans(l, data);
    // regenerate every scan from the coefficients; this also codes the side info
    Encoder side_enc = Encoder::new_();
    Arr<Arr<u32, 2>, 8> counts{};
    for (usize i = 0; i < l.scans.size() && i < sides.size(); i++) {
        const Scan& s = l.scans[i];
        const ScanSide& rec = sides[i];
        auto sc = SideCoder<Encoder>::new_(side_enc, &rec, counts);
        Vec<u8> regen = m_encode_scan(l.frame, s, coefs, sc);
        usize seg0 = std::get<0>(s.seg), seg1 = std::get<1>(s.seg);
        if (!mod_eq(regen, data.subspan(seg0, seg1 - seg0))) {
            fail("scan data cannot be reproduced exactly from its coefficients");
        }
    }
    Vec<u8> side = side_enc.finish();
    Slice<u8> trailer = data.subspan(l.end);
    const Frame& f = l.frame;
    Vec<u8> h;
    h.reserve(4096);
    mod_put_magic(h);
    h.push_back(KIND);
    h.push_back(VERSION);
    h.push_back(MODE_JPEG);
    put_varint(h, (u64)data.size());
    mod_put_le32(h, crc32(data));
    {
        Vec<u8> c = encode(l.blob);
        put_varint(h, (u64)l.blob.size());
        put_varint(h, (u64)c.size());
        mod_extend(h, c);
    }
    {
        auto [kind, c] = encode_trailer(trailer);
        put_varint(h, (u64)trailer.size());
        put_varint(h, (u64)c.size());
        h.push_back(kind);
        mod_extend(h, c);
    }
    put_varint(h, (u64)side.size());
    mod_extend(h, side);
    Vec<std::pair<usize, usize>> rows = stripe_rows(f);
    Vec<Vec<i16>> stripes;
    for (const auto& r : rows) stripes.push_back(stripe_coefs(f, coefs, r.first, r.second));
    JpegInfo info;
    info.width = (u32)f.width;
    info.height = (u32)f.height;
    info.progressive = f.progressive;
    info.sampling = sampling(f);
    info.stripes = (u32)rows.size();
    info.mode = MODE_JPEG;
    info.note = String();
    Prepared p;
    p.header = std::move(h);
    p.blob = std::move(l.blob);
    p.stripes = std::move(stripes);
    p.info = std::move(info);
    return p;
}

// Joins the header and the coded stripes into a .komla file.
Vec<u8> assemble(const Prepared& p, Slice<Vec<u8>> streams) {
    if (p.info.mode != MODE_JPEG) {
        return p.header;
    }
    Vec<u8> out = p.header;
    put_varint(out, (u64)streams.size());
    for (usize i = 0; i < sat_sub<usize>(streams.size(), 1); i++) {
        put_varint(out, (u64)streams[i].size());
    }
    for (const Vec<u8>& s : streams) {
        mod_extend(out, s);
    }
    return out;
}

// Compresses a JPEG file (stripes in parallel on native targets). Never fails.
std::pair<Vec<u8>, JpegInfo> compress(Slice<u8> data, const std::function<void(f32)>& progress) {
    Prepared p = prepare(data);
    if (p.info.mode != MODE_JPEG) {
        progress(1.0f);
        Vec<u8> out = p.header;
        return {std::move(out), p.info};
    }
    usize n = p.stripes.size();
    // streams: Result<Vec<Vec<u8>>, String> (the first error, if any)
    Vec<Vec<u8>> streams;
    Option<String> err;
    if (n == 1) {
        try {
            streams.push_back(m_encode_stripe(p.blob, 0, p.stripes[0], progress));
        } catch (const Error& e) {
            err = e.msg;
        }
    } else {
        const std::function<void(f32)> none = [](f32) {};
        for (usize k = 0; k < n; k++) {
            try {
                streams.push_back(m_encode_stripe(p.blob, k, p.stripes[k], none));
            } catch (const Error& e) {
                if (!err) err = e.msg;
            }
        }
        progress(1.0f);
    }
    if (!err) {
        Vec<u8> out = assemble(p, streams);
        p.stripes.clear();
        return {std::move(out), p.info};
    }
    Prepared s = stored(data, *err);
    return {s.header, s.info};
}

// A parsed .komla JPEG container.
struct Container {
    u8 mode = 0;
    usize len = 0;
    u32 crc = 0;
    // stored modes: the payload; JPEG mode: unused
    Slice<u8> payload;
    Vec<u8> blob;
    // data after the end of the image: kind, coded bytes and length (decoded by `finish`)
    std::tuple<u8, Slice<u8>, usize> trailer{TRAILER_CM, Slice<u8>{}, 0};
    Slice<u8> side;
    Vec<Slice<u8>> stripes;
};

Container parse_container(Slice<u8> b) {
    if (!is_container(b)) {
        fail("not a Komla JPEG file");
    }
    if (b[5] != VERSION) {
        fail("unsupported Komla JPEG version " + std::to_string((u32)b[5]));
    }
    if (b.size() <= 6) fail("truncated .komla file");
    u8 mode = b[6];
    usize pos = 7;
    // usize::try_from(u64) cannot fail on 64-bit targets
    usize len = (usize)get_varint(b, pos);
    u32 crc = mod_le32(take(b, pos, 4));
    Container c;
    c.mode = mode;
    c.len = len;
    c.crc = crc;
    switch (mode) {
        case MODE_RAW:
        case MODE_CM:
            c.payload = b.subspan(pos);
            return c;
        case MODE_JPEG: {
            u64 n = get_varint(b, pos);
            u64 cl = get_varint(b, pos);
            if (n > (u64)len) {
                fail("corrupt .komla file");
            }
            c.blob = decode(take(b, pos, cl), (usize)n);
            n = get_varint(b, pos);
            cl = get_varint(b, pos);
            if (n > (u64)len) {
                fail("corrupt .komla file");
            }
            if (pos >= b.size()) fail("truncated .komla file");
            u8 kind = b[pos];
            pos += 1;
            Slice<u8> tc = take(b, pos, cl);
            c.trailer = {kind, tc, (usize)n};
            u64 sl = get_varint(b, pos);
            c.side = take(b, pos, sl);
            usize ns = (usize)get_varint(b, pos);
            if (ns == 0 || ns > 64) {
                fail("corrupt stripe table");
            }
            Vec<u64> lens;
            lens.reserve(ns);
            for (usize i = 0; i < ns - 1; i++) {
                lens.push_back(get_varint(b, pos));
            }
            for (u64 l : lens) {
                c.stripes.push_back(take(b, pos, l));
            }
            c.stripes.push_back(b.subspan(pos));
            return c;
        }
        default:
            fail("unknown Komla JPEG mode");
    }
}

Vec<u8> rebuild(const Container& c, Vec<Vec<i16>> stripes);

// Rebuilds the original file from the decoded stripes and checks its CRC.
Vec<u8> finish(const Container& c, Vec<Vec<i16>> stripes) {
    Vec<u8> out;
    switch (c.mode) {
        case MODE_RAW:
            out = Vec<u8>(c.payload.begin(), c.payload.end());
            break;
        case MODE_CM:
            out = decode(c.payload, c.len);
            break;
        default:
            out = rebuild(c, std::move(stripes));
            break;
    }
    if (out.size() != c.len || crc32(out) != c.crc) {
        fail("checksum mismatch: the .komla file is damaged or incomplete");
    }
    return out;
}

Vec<u8> rebuild(const Container& c, Vec<Vec<i16>> stripes) {
    Layout l = parse(c.blob, false);
    const Frame& f = l.frame;
    Vec<std::pair<usize, usize>> rows = stripe_rows(f);
    if (stripes.size() != rows.size()) {
        fail("corrupt stripe table");
    }
    Vec<Vec<i16>> coefs;
    for (const Comp& comp : f.comps) {
        Vec<i16> v;
        v.reserve(comp.pw * comp.ph * 64);
        coefs.push_back(std::move(v));
    }
    for (usize k = 0; k < stripes.size(); k++) {
        const Vec<i16>& s = stripes[k];
        usize my0 = rows[k].first, my1 = rows[k].second;
        usize off = 0;
        for (usize ci = 0; ci < f.comps.size(); ci++) {
            const Comp& comp = f.comps[ci];
            usize n = (my1 - my0) * comp.v * comp.pw * 64;
            // s.get(off..off + n)
            if (off + n > s.size()) fail("stripe size mismatch");
            coefs[ci].insert(coefs[ci].end(), s.begin() + off, s.begin() + off + n);
            off += n;
        }
    }
    Vec<u8> out;
    out.reserve(c.len);
    Decoder dec = Decoder::new_(c.side);
    Arr<Arr<u32, 2>, 8> counts{};
    usize pos = 0;
    for (const Scan& s : l.scans) {
        out.insert(out.end(), c.blob.begin() + pos, c.blob.begin() + s.blob_pos);
        pos = s.blob_pos;
        auto sc = SideCoder<Decoder>::new_(dec, nullptr, counts);
        sc.limit = c.len;
        Vec<u8> regen = m_encode_scan(f, s, coefs, sc);
        mod_extend(out, regen);
        if (out.size() > c.len) {
            fail("checksum mismatch: the .komla file is damaged or incomplete");
        }
    }
    out.insert(out.end(), c.blob.begin() + pos, c.blob.end());
    Vec<u8> t = decode_trailer(std::get<0>(c.trailer), std::get<1>(c.trailer), std::get<2>(c.trailer));
    mod_extend(out, t);
    return out;
}

// Decompresses a .komla JPEG container (stripes in parallel on native targets).
Vec<u8> decompress(Slice<u8> b, const std::function<void(f32)>& progress) {
    Container c = parse_container(b);
    Vec<Vec<i16>> stripes;
    if (c.mode == MODE_JPEG) {
        usize n = c.stripes.size();
        // r: Result<Vec<Vec<i16>>, String> (the first error, if any)
        Option<String> err;
        if (n == 1) {
            try {
                stripes.push_back(m_decode_stripe(c.blob, 0, c.stripes[0], progress));
            } catch (const Error& e) {
                err = e.msg;
            }
        } else {
            const std::function<void(f32)> none = [](f32) {};
            for (usize k = 0; k < n; k++) {
                try {
                    stripes.push_back(m_decode_stripe(c.blob, k, c.stripes[k], none));
                } catch (const Error& e) {
                    if (!err) err = e.msg;
                }
            }
            progress(1.0f);
        }
        if (err) fail(*err);
    }
    return finish(c, std::move(stripes));
}

// ---------------------------------------------------------------------------------------------
// Fast and strong modes
//
//   "KMLA" | 'J' | version | MODE_FAST or MODE_STRONG | varint original length | CRC-32 of the
//   original file
//   varint header-blob length | varint coded length | header blob (`encode_blob`)
//   varint trailer length | trailer kind | varint coded length | coded trailer
//   varint side-info length | side info (per scan: padding, garbage, end-of-band choices)
//   varint stripe count | per stripe: varint rANS length, varint raw length | stripe data
//
// The side info can be decoded before any scan, so scans and stripes are independent: stripes
// are coded and decoded in parallel, straight from and into the coefficient planes. The two
// modes share the container and differ in the coefficient model (`fast` or `strong`) and in the
// stripe size.

// Stripes of the fast mode hold about this many blocks (all components).
constexpr usize FAST_STRIPE_BLOCKS = (usize)1 << 15;
// Stripes of the strong mode hold about this many blocks: its larger model needs more data to
// adapt.
constexpr usize STRONG_STRIPE_BLOCKS = (usize)1 << 16;
constexpr u8 MODE_FAST = 3;
// Stored with the byte model.
constexpr u8 MODE_BYTES = 4;
constexpr u8 MODE_STRONG = 5;
constexpr u8 TRAILER_FAST = 2;

// (defined further down in the Rust file; needed earlier in C++)
// Nested containers (JPEGs appended to JPEGs) at most this deep.
constexpr u32 MAX_DEPTH = 16;

String damaged() {
    return "checksum mismatch: the .komla file is damaged or incomplete";
}

// MCU rows of each stripe of a `mode` (MODE_FAST or MODE_STRONG) container.
Vec<std::pair<usize, usize>> fast_stripes(const Frame& f, u8 mode) {
    usize per_row = 0;
    for (const Comp& c : f.comps) per_row += c.pw * c.v;
    usize blocks = mode == MODE_STRONG ? STRONG_STRIPE_BLOCKS : FAST_STRIPE_BLOCKS;
    usize n = std::clamp<usize>(mod_div_ceil(per_row * f.mcuy, blocks), 1, std::clamp<usize>(f.mcuy, 1, 256));
    usize rows = mod_div_ceil(f.mcuy, n);
    Vec<std::pair<usize, usize>> out;
    for (usize k = 0; k < n; k++) {
        std::pair<usize, usize> r{k * rows, std::min<usize>((k + 1) * rows, f.mcuy)};
        if (r.first < r.second) out.push_back(r);
    }
    return out;
}

struct StripeGeom {
    Vec<usize> width;
    Vec<usize> v;
    Vec<Arr<u16, 64>> q;
    Vec<std::tuple<bool, bool, std::pair<usize, usize>, std::pair<usize, usize>>> cov;

    static StripeGeom new_(const Layout& l) {
        const Frame& f = l.frame;
        StripeGeom g;
        for (const Comp& c : f.comps) g.width.push_back(c.pw);
        for (const Comp& c : f.comps) g.v.push_back(c.v);
        for (const Comp& c : f.comps) g.q.push_back(c.q);
        g.cov = coverage(l);
        return g;
    }
    Vec<Extent> extents(usize my0) const {
        Vec<Extent> out;
        for (usize i = 0; i < cov.size() && i < this->v.size(); i++) {
            const auto& c = cov[i];
            usize vv = this->v[i];
            usize r0 = my0 * vv;
            Extent e{};
            e.dc = std::get<0>(c);
            e.ac = std::get<1>(c);
            e.dc_w = std::get<2>(c).first;
            e.dc_h = sat_sub<usize>(std::get<2>(c).second, r0);
            e.ac_w = std::get<3>(c).first;
            e.ac_h = sat_sub<usize>(std::get<3>(c).second, r0);
            out.push_back(e);
        }
        return out;
    }
    // Codes a stripe with the model of `mode`; returns (rANS bytes, raw bits), or `None` if
    // the coefficients cannot be represented (the file is then stored).
    Option<std::pair<Vec<u8>, Vec<u8>>> encode(u8 mode, std::pair<usize, usize> rows, SliceMut<SliceMut<i16>> planes) const {
        Vec<Extent> ext = extents(rows.first);
        Vec<usize> held;
        for (usize vv : this->v) held.push_back(vv * (rows.second - rows.first));
        Geometry g{};
        g.rows = held;
        g.width = width;
        g.v = this->v;
        g.ext = ext;
        g.q = q;
        g.mcu_rows = rows.second - rows.first;
        if (mode == MODE_STRONG) {
            return s_encode_stripe(planes, g);
        } else {
            return f_encode_stripe(planes, g);
        }
    }
};

// Decodes a stripe with the model of `mode` (see `f_decode_stripe`,
// `s_decode_stripe`).
template <class F>
void decode_coefs(u8 mode, Slice<u8> rans, Slice<u8> raw, SliceMut<SliceMut<i16>> planes, const Geometry& g, F&& emit) {
    if (mode == MODE_STRONG) {
        s_decode_stripe(rans, raw, planes, g, emit);
    } else {
        f_decode_stripe(rans, raw, planes, g, emit);
    }
}

u64 zigzag(i32 v) {
    return (u64)(u32)((v << 1) ^ (v >> 31));
}

i32 unzigzag(u64 v) {
    return ((i32)(u32)(v >> 1)) ^ -((i32)(v & 1));
}

// Writes a scan's side info: the length of its entropy-coded data, the choices `s` and, for a
// sequential scan, the encoder state at the start of every stripe after the first.
void put_side(Vec<u8>& out, const Side& s, usize scan_len, Slice<SeqState> cps, usize ncomp) {
    put_varint(out, (u64)scan_len);
    put_varint(out, (u64)s.pads.size());
    mod_extend(out, s.pads);
    put_varint(out, (u64)s.garbage.size());
    mod_extend(out, s.garbage);
    put_varint(out, (u64)s.eob_flips.size());
    u32 last = 0;
    for (u32 x : s.eob_flips) {
        put_varint(out, (u64)(u32)(x - last));
        last = x;
    }
    u64 at = 0;
    for (const SeqState& cp : cps) {
        put_varint(out, cp.bytes - at);
        at = cp.bytes;
        put_varint(out, ((u64)cp.bits << 3) | (u64)cp.nbits);
        for (usize j = 0; j < ncomp; j++) {
            put_varint(out, zigzag(cp.pred[j]));
        }
    }
}

// A scan's side info written by `put_side`, with `ncps` encoder states of `ncomp` components.
std::tuple<Side, u64, Vec<SeqState>> get_side(Slice<u8> b, usize& pos, usize limit, usize ncps, usize ncomp) {
    Side s{};
    u64 scan_len = get_varint(b, pos);
    if (scan_len > (u64)limit) {
        fail("corrupt .komla file");
    }
    u64 n = get_varint(b, pos);
    {
        Slice<u8> t = take(b, pos, n);
        s.pads = Vec<u8>(t.begin(), t.end());
    }
    n = get_varint(b, pos);
    if (n > (u64)limit) {
        fail("corrupt .komla file");
    }
    {
        Slice<u8> t = take(b, pos, n);
        s.garbage = Vec<u8>(t.begin(), t.end());
    }
    n = get_varint(b, pos);
    if (n > (u64)limit) {
        fail("corrupt .komla file");
    }
    u64 last = 0;
    for (u64 i = 0; i < n; i++) {
        last += get_varint(b, pos);
        if (last > (u64)std::numeric_limits<u32>::max()) fail("corrupt .komla file");
        s.eob_flips.push_back((u32)last);
    }
    Vec<SeqState> cps;
    cps.reserve(ncps);
    u64 at = 0;
    for (usize i = 0; i < ncps; i++) {
        at += get_varint(b, pos);
        if (at > scan_len) {
            fail("corrupt .komla file");
        }
        u64 nb = get_varint(b, pos);
        SeqState cp{};
        cp.bytes = at;
        cp.nbits = (u32)(nb & 7);
        cp.bits = (u32)((nb >> 3) & 0x7F);
        cp.pred = {0, 0, 0, 0};
        for (usize j = 0; j < cp.pred.size() && j < ncomp; j++) {
            cp.pred[j] = unzigzag(get_varint(b, pos));
        }
        cps.push_back(cp);
    }
    return {std::move(s), scan_len, std::move(cps)};
}

std::pair<Vec<u8>, JpegInfo> stored_fast(Slice<u8> data, String note) {
    Vec<u8> h;
    h.reserve(data.size() + 16);
    mod_put_magic(h);
    h.push_back(KIND);
    h.push_back(VERSION);
    Vec<u8> c = encode_bytes(data);
    u8 mode = c[0] == 1 ? MODE_BYTES : MODE_RAW;
    h.push_back(mode);
    put_varint(h, (u64)data.size());
    mod_put_le32(h, crc32(data));
    if (mode == MODE_BYTES) {
        mod_extend(h, c);
    } else {
        mod_extend(h, data);
    }
    JpegInfo info;
    info.mode = mode;
    info.note = std::move(note);
    return {std::move(h), std::move(info)};
}

std::pair<Vec<u8>, JpegInfo> compress_nested(Slice<u8> data, u32 depth, u8 mode);

// Compresses a JPEG file in the fast mode. Never fails: input
// that cannot be recompressed exactly is stored.
std::pair<Vec<u8>, JpegInfo> compress_fast(Slice<u8> data) {
    return compress_nested(data, 0, MODE_FAST);
}

// `compress_fast` in the strong mode: smaller output in under twice the time.
std::pair<Vec<u8>, JpegInfo> compress_strong(Slice<u8> data) {
    return compress_nested(data, 0, MODE_STRONG);
}

std::pair<Vec<u8>, JpegInfo> analyze_fast(Slice<u8> data, u32 depth, u8 mode);

// `compress_fast` in `mode` for a container nested `depth` deep (see `restore`).
std::pair<Vec<u8>, JpegInfo> compress_nested(Slice<u8> data, u32 depth, u8 mode) {
    String err;
    try {
        return analyze_fast(data, depth, mode);
    } catch (const Error& e) {
        err = e.msg;
    }
    return stored_fast(data, err);
}

// First byte of a coded header blob in the forms of `encode_blob` (`encode_bytes`
// starts with 0 or 1).
constexpr u8 BLOB_PICTURES = 2;
constexpr u8 BLOB_LITE = 3;

// Codes a header blob: JPEG pictures embedded in it (thumbnails in Exif or Photoshop
// segments, often the same one twice) in `mode` where that is smaller, the rest with the
// light context-mixing model, or the byte model where that is not larger. Without pictures
// and with the byte model this is `encode_bytes`; otherwise
//   BLOB_PICTURES or BLOB_LITE | varint count | per picture: varint bytes of the rest before
//   it, varint length, varint coded length, coded picture (length 0: varint index of an
//   earlier picture with the same bytes) | rest (`encode_bytes` or
//   `encode_lite`)
Vec<u8> encode_blob(Slice<u8> blob, u32 depth, u8 mode) {
    // (gap, start, length, coded or earlier index): Result<Vec<u8>, usize> as variant index 0 (Ok)
    // or 1 (Err)
    Vec<std::tuple<usize, usize, usize, std::variant<Vec<u8>, usize>>> pics;
    Vec<u8> rest;
    // (the blob itself starts with a start-of-image marker; every candidate may be parsed up to
    // the end of the blob, so there are only a few)
    usize from = 0, i = 1;
    u32 iters = depth < MAX_DEPTH ? 16 : 0;
    for (u32 it = 0; it < iters; it++) {
        // blob[i..].windows(3).position(|w| w == [0xFF, 0xD8, 0xFF])
        Slice<u8> w = blob.subspan(i);
        Option<usize> kk;
        for (usize q = 0; q + 3 <= w.size(); q++) {
            if (w[q] == 0xFF && w[q + 1] == 0xD8 && w[q + 2] == 0xFF) {
                kk = q;
                break;
            }
        }
        if (!kk) break;
        usize s = i + *kk;
        i = s + 1;
        // let Ok(l) = parse(&blob[s..], true) else { continue };
        usize n;
        try {
            n = parse(blob.subspan(s), true).end;
        } catch (const Error&) {
            continue;
        }
        Slice<u8> pic = blob.subspan(s, n);
        // pics.iter().position(|p| &blob[p.1..p.1 + p.2] == pic)
        Option<usize> pj;
        for (usize j = 0; j < pics.size(); j++) {
            if (mod_eq(blob.subspan(std::get<1>(pics[j]), std::get<2>(pics[j])), pic)) {
                pj = j;
                break;
            }
        }
        std::variant<Vec<u8>, usize> coded;
        if (pj) {
            coded.emplace<1>(*pj);
        } else {
            auto [c, info] = compress_nested(pic, depth + 1, mode);
            if (info.mode == mode && c.size() < n) {
                coded.emplace<0>(std::move(c));
            } else {
                continue;
            }
        }
        mod_extend(rest, blob.subspan(from, s - from));
        pics.push_back({s - from, s, n, std::move(coded)});
        from = s + n;
        i = from;
    }
    mod_extend(rest, blob.subspan(from));
    Vec<u8> plain = encode_bytes(rest);
    Vec<u8> lite = encode_lite(rest);
    if (pics.empty() && plain.size() <= lite.size()) {
        return plain;
    }
    Vec<u8> out{plain.size() <= lite.size() ? BLOB_PICTURES : BLOB_LITE};
    put_varint(out, (u64)pics.size());
    for (const auto& [gap, _s, n, coded] : pics) {
        put_varint(out, (u64)gap);
        put_varint(out, (u64)n);
        if (coded.index() == 0) {
            const Vec<u8>& c = std::get<0>(coded);
            put_varint(out, (u64)c.size());
            mod_extend(out, c);
        } else {
            usize j = std::get<1>(coded);
            put_varint(out, 0);
            put_varint(out, (u64)j);
        }
    }
    if (plain.size() <= lite.size()) {
        mod_extend(out, plain);
    } else {
        mod_extend(out, lite);
    }
    return out;
}

// (the traits Input and Sink and their impls for byte slices and Vec<u8> come further down in
// the Rust file; decode_blob needs them)

// Random-access input of a .komla file.
struct Input {
    virtual u64 size() const = 0;
    // Fills `buf` from position `pos`.
    virtual void read_at(u64 pos, SliceMut<u8> buf) const = 0;
    virtual ~Input() = default;
};

// impl Input for &[u8]
struct SliceInput final : Input {
    Slice<u8> b;
    explicit SliceInput(Slice<u8> b_) : b(b_) {}
    u64 size() const override {
        return (u64)b.size();
    }
    void read_at(u64 pos, SliceMut<u8> buf) const override {
        // usize::try_from(u64) cannot fail on 64-bit targets
        usize p = (usize)pos;
        usize e = p + buf.size();
        if (e < p || e > b.size()) fail("truncated .komla file");
        std::copy(b.begin() + p, b.begin() + e, buf.begin());
    }
};

// Where restored bytes go, by position in the original file.
struct Sink {
    virtual void put(u64 pos, Slice<u8> data) = 0;
    virtual ~Sink() = default;
};

// impl Sink for Vec<u8>
struct VecSink final : Sink {
    Vec<u8>& v;
    explicit VecSink(Vec<u8>& v_) : v(v_) {}
    void put(u64 pos, Slice<u8> data) override {
        usize p = (usize)pos;
        if (v.size() < p + data.size()) {
            v.resize(p + data.size(), 0);
        }
        std::copy(data.begin(), data.end(), v.begin() + p);
    }
};

std::pair<u64, u32> restore(const Input& inp, u64 base, Sink& sink, u32 depth);

// Inverse of `encode_blob` for a blob of `n` bytes in a container nested `depth` deep.
Vec<u8> decode_blob(Slice<u8> c, usize n, u32 depth) {
    Option<u8> kind = c.empty() ? Option<u8>() : Option<u8>(c[0]);
    if (kind != Option<u8>(BLOB_PICTURES) && kind != Option<u8>(BLOB_LITE)) {
        return decode_bytes(c, n);
    }
    usize pos = 1;
    u64 count = get_varint(c, pos);
    if (count > (u64)c.size()) {
        fail("corrupt .komla file");
    }
    // (gap, len, coded picture or earlier index): Result<&[u8], u64> as variant index 0 (Ok) or
    // 1 (Err)
    Vec<std::tuple<u64, u64, std::variant<Slice<u8>, u64>>> pics;
    u64 left = (u64)n;
    for (u64 it = 0; it < count; it++) {
        u64 gap = get_varint(c, pos);
        u64 len = get_varint(c, pos);
        u64 cl = get_varint(c, pos);
        // left.checked_sub(len)
        if (left < len) fail("corrupt .komla file");
        left = left - len;
        std::variant<Slice<u8>, u64> pic;
        if (cl == 0) {
            pic.emplace<1>(get_varint(c, pos));
        } else {
            pic.emplace<0>(take(c, pos, cl));
        }
        pics.push_back({gap, len, pic});
    }
    Vec<u8> rest;
    if (kind == Option<u8>(BLOB_LITE)) {
        rest = decode_lite(c.subspan(pos), (usize)left);
    } else {
        rest = decode_bytes(c.subspan(pos), (usize)left);
    }
    Vec<u8> out;
    out.reserve(n);
    usize at = 0;
    // where each picture went
    Vec<std::pair<usize, u64>> done;
    done.reserve(pics.size());
    for (const auto& [gap, len, pic] : pics) {
        // usize::try_from(gap).ok().filter(|&g| g <= rest.len() - at)
        if (gap > (u64)(rest.size() - at)) fail("corrupt .komla file");
        usize g = (usize)gap;
        out.insert(out.end(), rest.begin() + at, rest.begin() + at + g);
        at += g;
        usize start = out.size();
        if (pic.index() == 0) {
            SliceInput pin(std::get<0>(pic));
            VecSink sk(out);
            auto [m, crc_] = restore(pin, (u64)start, sk, depth + 1);
            (void)crc_;
            if (m != len) {
                fail(damaged());
            }
        } else {
            u64 j = std::get<1>(pic);
            // usize::try_from(j).ok().and_then(|j| done.get(j)).filter(|d| d.1 == len)
            if (j >= (u64)done.size() || done[(usize)j].second != len) fail("corrupt .komla file");
            usize s = done[(usize)j].first;
            u64 m = done[(usize)j].second;
            // out.extend_from_within(s..s + m as usize)
            usize old = out.size();
            out.resize(old + (usize)m);
            std::copy(out.begin() + s, out.begin() + s + (usize)m, out.begin() + old);
        }
        done.push_back({start, len});
    }
    out.insert(out.end(), rest.begin() + at, rest.end());
    return out;
}

// (enum ScanEnc comes further down in the Rust file; verify_scans needs it)
// enum ScanEnc { Seq(SeqScan), Prog(ProgScan) }: exactly one of the two is set.
struct ScanEnc {
    std::unique_ptr<SeqScan> Seq;
    std::unique_ptr<ProgScan> Prog;

    template <class B>
    void rows(const Frame& f, const Scan& s, usize my0, usize my1, B&& blk) {
        if (Seq) {
            Seq->rows(f, s, my0, my1, blk);
        } else {
            Prog->rows(f, s, my0, my1, my1 == f.mcuy, blk);
        }
    }
    Vec<u8>& bytes() {
        if (Seq) return Seq->bytes();
        return Prog->bytes();
    }
    Choices& choices() {
        if (Seq) return Seq->choices();
        return Prog->choices();
    }
};

// A stripe on its way through compression: its coefficients and the choices its scans made.
struct Stripe {
    usize k = 0;
    Vec<Vec<i16>> bufs;
    Vec<ScanSide> sides;
};

// Regenerates every scan from the stripes `next` yields (in order) and checks that the bytes
// match the input, recording the side info that reproduces them; hands each checked stripe to
// `pass`. Returns the side info of all scans.
Vec<u8> verify_scans(const Layout& l, Slice<u8> data, Slice<std::pair<usize, usize>> rows,
                     const std::function<Option<Stripe>()>& next, const std::function<void(Stripe)>& pass) {
    const Frame& f = l.frame;
    usize n = l.scans.size();
    auto mismatch = []() -> String { return "scan data cannot be reproduced exactly from its coefficients"; };
    Vec<Choices> chs;
    chs.reserve(n);
    for (usize i = 0; i < n; i++) chs.push_back(Choices::record());
    Vec<Vec<u8>> outs(n);
    Vec<usize> done(n, 0);
    Vec<Vec<SeqState>> cps(n);
    auto check = [&](usize i, Slice<u8> b, SliceMut<usize> done) {
        const Scan& s = l.scans[i];
        usize seg0 = std::get<0>(s.seg), seg1 = std::get<1>(s.seg);
        Slice<u8> seg = data.subspan(seg0, seg1 - seg0);
        // data[s.seg.0..s.seg.1].get(done[i]..done[i] + b.len()) != Some(b)
        if (done[i] + b.size() > seg.size() || !std::equal(b.begin(), b.end(), seg.begin() + done[i])) {
            fail(mismatch());
        }
        done[i] += b.size();
    };
    {
        Vec<ScanEnc> encs;
        encs.reserve(n);
        for (usize i = 0; i < l.scans.size() && i < chs.size() && i < outs.size(); i++) {
            const Scan& s = l.scans[i];
            Choices& ch = chs[i];
            Vec<u8>& out = outs[i];
            ScanEnc e;
            if (f.progressive) {
                e.Prog.reset(new ProgScan(ProgScan::new_(s, f, ch, Vec<u8>{})));
            } else {
                e.Seq.reset(new SeqScan(SeqScan::new_(s, f, ch, out)));
            }
            encs.push_back(std::move(e));
        }
        while (true) {
            Option<Stripe> nx = next();
            if (!nx) break;
            Stripe& st = *nx;
            usize my0 = rows[st.k].first, my1 = rows[st.k].second;
            for (usize i = 0; i < encs.size() && i < l.scans.size(); i++) {
                ScanEnc& e = encs[i];
                const Scan& s = l.scans[i];
                e.choices().feed(st.sides[i]);
                const Vec<Vec<i16>>& bufs = st.bufs;
                e.rows(f, s, my0, my1, [&](usize ci, usize bx, usize by) -> const Arr<i16, 64>& {
                    const Comp& c = f.comps[ci];
                    return *reinterpret_cast<const Arr<i16, 64>*>(bufs[ci].data() + ((by - my0 * c.v) * c.pw + bx) * 64);
                });
                Vec<u8>& b = e.bytes();
                check(i, b, done);
                b.clear();
                if (e.Seq) {
                    if (st.k + 1 < rows.size()) {
                        cps[i].push_back(e.Seq->state((u64)done[i]));
                    }
                }
            }
            pass(std::move(st));
        }
        for (usize i = 0; i < encs.size() && i < l.scans.size(); i++) {
            ScanEnc& e = encs[i];
            const Scan& s = l.scans[i];
            if (e.Prog) {
                Vec<u8> rest = e.Prog->finish(s);
                check(i, rest, done);
            } else {
                e.Seq->finish();
            }
        }
    }
    Vec<u8> side;
    for (usize i = 0; i < chs.size() && i < l.scans.size(); i++) {
        const Scan& s = l.scans[i];
        check(i, outs[i], done);
        usize seg0 = std::get<0>(s.seg), seg1 = std::get<1>(s.seg);
        if (done[i] != seg1 - seg0) {
            fail(mismatch());
        }
        put_side(side, chs[i].into_side(), seg1 - seg0, cps[i], s.comps.size());
    }
    return side;
}

std::pair<Vec<u8>, JpegInfo> analyze_fast(Slice<u8> data, u32 depth, u8 mode) {
    if (data.size() > (usize)std::numeric_limits<u32>::max()) {
        fail("file too large");
    }
    Layout l = parse(data, true);
    const Frame& f = l.frame;
    Vec<std::pair<usize, usize>> rows = fast_stripes(f, mode);
    StripeGeom geom = StripeGeom::new_(l);
    Slice<u8> trailer = data.subspan(l.end);
    // the header bytes and the trailer (which may be another JPEG)
    auto extras = [&]() -> std::pair<Vec<u8>, std::pair<u8, Vec<u8>>> {
        Vec<u8> blob = encode_blob(l.blob, depth, mode);
        std::pair<u8, Vec<u8>> t;
        bool nested_ok = false;
        if (is_jpeg(trailer) && depth < MAX_DEPTH) {
            auto [nested, info] = compress_nested(trailer, depth + 1, mode);
            if (info.mode == mode && nested.size() < trailer.size()) {
                t = {TRAILER_FAST, std::move(nested)};
                nested_ok = true;
            }
        }
        if (!nested_ok) {
            t = {TRAILER_CM, encode_bytes(trailer)};
        }
        return {std::move(blob), std::move(t)};
    };
    Vec<ScanDec> decs;
    decs.reserve(l.scans.size());
    for (const Scan& s : l.scans) {
        usize seg0 = std::get<0>(s.seg), seg1 = std::get<1>(s.seg);
        decs.push_back(ScanDec::new_(f, s, data.subspan(seg0, seg1 - seg0)));
    }
    // the coefficients of stripe k, from every scan
    auto decode = [&](usize k) -> Stripe {
        usize my0 = rows[k].first, my1 = rows[k].second;
        Vec<Vec<i16>> bufs;
        for (const Comp& c : f.comps) bufs.push_back(Vec<i16>((my1 - my0) * c.v * c.pw * 64, 0));
        Vec<SliceMut<i16>> planes;
        for (Vec<i16>& b : bufs) planes.push_back(SliceMut<i16>(b));
        for (usize i = 0; i < decs.size() && i < l.scans.size(); i++) {
            ScanDec& d = decs[i];
            const Scan& s = l.scans[i];
            d.rows(f, s, my0, my1, my0, planes);
            if (my1 == f.mcuy) {
                d.finish();
            }
        }
        Vec<ScanSide> sides;
        for (ScanDec& d : decs) sides.push_back(std::exchange(d.side, ScanSide{}));
        Stripe st;
        st.k = k;
        st.bufs = std::move(bufs);
        st.sides = std::move(sides);
        return st;
    };
    auto encode = [&](Stripe& st) {
        Vec<SliceMut<i16>> planes;
        for (Vec<i16>& b : st.bufs) planes.push_back(SliceMut<i16>(b));
        return geom.encode(mode, rows[st.k], planes);
    };
    Vec<Option<std::pair<Vec<u8>, Vec<u8>>>> streams(rows.size());
    Vec<u8> side;
    std::pair<Vec<u8>, std::pair<u8, Vec<u8>>> ex;
    {
        usize k = 0;
        auto next = [&]() -> Option<Stripe> {
            if (k == rows.size()) {
                return std::nullopt;
            }
            k += 1;
            return decode(k - 1);
        };
        side = verify_scans(l, data, rows, next, [&](Stripe st) { streams[st.k] = encode(st); });
        ex = extras();
    }
    Vec<u8>& blob = ex.first;
    u8 kind = ex.second.first;
    Vec<u8>& tc = ex.second.second;
    // streams.into_iter().collect::<Option<_>>().ok_or(...)
    Vec<std::pair<Vec<u8>, Vec<u8>>> streams_;
    for (auto& s : streams) {
        if (!s) fail("coefficients out of the range Komla can code");
        streams_.push_back(std::move(*s));
    }
    usize cap = 4096 + blob.size() + tc.size() + side.size();
    for (const auto& s : streams_) cap += s.first.size() + s.second.size();
    Vec<u8> h;
    h.reserve(cap);
    mod_put_magic(h);
    h.push_back(KIND);
    h.push_back(VERSION);
    h.push_back(mode);
    put_varint(h, (u64)data.size());
    mod_put_le32(h, crc32(data));
    put_varint(h, (u64)l.blob.size());
    put_varint(h, (u64)blob.size());
    mod_extend(h, blob);
    put_varint(h, (u64)trailer.size());
    h.push_back(kind);
    put_varint(h, (u64)tc.size());
    mod_extend(h, tc);
    put_varint(h, (u64)side.size());
    mod_extend(h, side);
    put_varint(h, (u64)streams_.size());
    for (const auto& [r, w] : streams_) {
        put_varint(h, (u64)r.size());
        put_varint(h, (u64)w.size());
    }
    for (const auto& [r, w] : streams_) {
        mod_extend(h, r);
        mod_extend(h, w);
    }
    JpegInfo info;
    info.width = (u32)f.width;
    info.height = (u32)f.height;
    info.progressive = f.progressive;
    info.sampling = sampling(f);
    info.stripes = (u32)rows.size();
    info.mode = mode;
    info.note = String();
    return {std::move(h), std::move(info)};
}

// A byte range of another input (a container nested in a trailer).
struct Sub final : Input {
    const Input* inner = nullptr;
    u64 off = 0;
    u64 len = 0;
    Sub(const Input* inner_, u64 off_, u64 len_) : inner(inner_), off(off_), len(len_) {}
    u64 size() const override {
        return len;
    }
    void read_at(u64 pos, SliceMut<u8> buf) const override {
        // pos.checked_add(buf.len() as u64).is_none_or(|e| e > self.len)
        u64 e = pos + (u64)buf.size();
        if (e < pos || e > len) {
            fail("truncated .komla file");
        }
        inner->read_at(off + pos, buf);
    }
};

// Sequential reader over an `Input`.
struct Rd {
    const Input* inp;
    u64 pos;

    u8 byte() {
        Arr<u8, 1> b{0};
        inp->read_at(pos, b);
        pos += 1;
        return b[0];
    }
    u64 varint() {
        u64 v = 0;
        for (u32 shift = 0; shift < 64; shift += 7) {
            u8 b = byte();
            v |= ((u64)(u8)(b & 0x7F)) << shift;
            if ((b & 0x80) == 0) {
                return v;
            }
        }
        fail("corrupt .komla file");
    }
    Vec<u8> bytes(u64 n) {
        if (n > sat_sub<u64>(inp->size(), pos)) {
            fail("truncated .komla file");
        }
        Vec<u8> v((usize)n, 0);
        inp->read_at(pos, v);
        pos += n;
        return v;
    }
    // Skips `n` bytes; returns the position they start at.
    u64 skip(u64 n) {
        u64 p = pos;
        if (n > sat_sub<u64>(inp->size(), p)) {
            fail("truncated .komla file");
        }
        pos += n;
        return p;
    }
};

// The parts of a fast-mode container, with positions in the input.
struct FastContainer {
    Vec<u8> blob;
    // kind, position and coded length in the input, restored length
    std::tuple<u8, u64, u64, u64> trailer;
    Vec<u8> side;
    // position, rANS length and raw length of every stripe
    Vec<std::tuple<u64, u64, u64>> stripes;
};

FastContainer parse_fast(const Input& inp, u64 len, u64 pos, u32 depth) {
    Rd r{&inp, pos};
    u64 n = r.varint();
    u64 cl = r.varint();
    if (n > len) {
        fail("corrupt .komla file");
    }
    Vec<u8> blob;
    {
        Vec<u8> cb = r.bytes(cl);
        blob = decode_blob(cb, (usize)n, depth);
    }
    u64 tl = r.varint();
    if (tl > len) {
        fail("corrupt .komla file");
    }
    u8 kind = r.byte();
    cl = r.varint();
    u64 tpos = r.skip(cl);
    u64 sl = r.varint();
    if (sl > len + 1024) {
        fail("corrupt .komla file");
    }
    Vec<u8> side = r.bytes(sl);
    usize ns = (usize)r.varint();
    if (ns == 0 || ns > 256) {
        fail("corrupt stripe table");
    }
    Vec<std::pair<u64, u64>> lens;
    lens.reserve(ns);
    for (usize i = 0; i < ns; i++) {
        // (r.varint()?, r.varint()?): left to right
        u64 a = r.varint();
        u64 b = r.varint();
        lens.push_back({a, b});
    }
    Vec<std::tuple<u64, u64, u64>> stripes;
    stripes.reserve(ns);
    for (const auto& [a, b] : lens) {
        // a.checked_add(b)
        u64 ab = a + b;
        if (ab < a) fail("corrupt stripe table");
        u64 p = r.skip(ab);
        stripes.push_back({p, a, b});
    }
    FastContainer c;
    c.blob = std::move(blob);
    c.trailer = {kind, tpos, cl, tl};
    c.side = std::move(side);
    c.stripes = std::move(stripes);
    return c;
}

// Bytes a part collects before writing them.
constexpr usize PART_CHUNK = (usize)1 << 15;

// One part of the restored file (a stretch of header bytes, a scan or the trailer), written
// in order and checksummed on the way.
struct Part {
    u64 start = 0;
    u64 at = 0;
    u64 end = 0;
    u32 crc = 0;
    // bytes not yet passed to the sink (they end at `at`); whole chunks write faster
    Vec<u8> buf;

    static Part new_(u64 start, u64 len) {
        Part p;
        p.start = start;
        p.at = start;
        p.end = start + len;
        p.crc = 0;
        return p;
    }
    void write(Sink& sink, Slice<u8> data) {
        if (at + (u64)data.size() > end) {
            fail("checksum mismatch: the .komla file is damaged or incomplete");
        }
        crc = crc32_continue(crc, data);
        at += (u64)data.size();
        if (buf.empty() && data.size() >= PART_CHUNK) {
            sink.put(at - (u64)data.size(), data);
            return;
        }
        mod_extend(buf, data);
        if (buf.size() >= PART_CHUNK) {
            flush(sink);
        }
    }
    void flush(Sink& sink) {
        if (!buf.empty()) {
            sink.put(at - (u64)buf.size(), buf);
            buf.clear();
        }
    }
};

// Restores the fast-mode or stored container in `inp` into `sink` at position `base`;
// returns the restored length and CRC-32 (already checked). Nothing is
// held in memory beyond a few stripes: scans are written straight to their place in the file.
std::pair<u64, u32> restore(const Input& inp, u64 base, Sink& sink, u32 depth) {
    if (depth > MAX_DEPTH) {
        fail("corrupt .komla file");
    }
    Rd r{&inp, 0};
    Vec<u8> head = r.bytes(std::min<u64>(7, inp.size()));
    if (head.size() < 7 || !is_container(head)) {
        fail("not a Komla JPEG file");
    }
    if (head[5] != VERSION) {
        fail("unsupported Komla JPEG version " + std::to_string((u32)head[5]));
    }
    u64 len = r.varint();
    u32 crc = mod_le32(r.bytes(4));
    if (head[6] == MODE_RAW && inp.size() - r.pos == len) {
        Part part = Part::new_(base, len);
        Vec<u8> buf(std::min<usize>((usize)len, (usize)1 << 16), 0);
        while (part.at - base < len) {
            usize n = (usize)std::min<u64>(len - (part.at - base), (u64)buf.size());
            inp.read_at(r.pos + (part.at - base), SliceMut<u8>(buf).subspan(0, n));
            part.write(sink, Slice<u8>(buf).subspan(0, n));
        }
        part.flush(sink);
        if (part.crc != crc) {
            fail(damaged());
        }
        return {len, crc};
    } else if (head[6] == MODE_RAW || head[6] == MODE_BYTES) {
        Vec<u8> rest = r.bytes(inp.size() - r.pos);
        Vec<u8> out;
        if (head[6] == MODE_RAW) {
            out = std::move(rest);
        } else {
            out = decode_bytes(rest, (usize)len);
        }
        if ((u64)out.size() != len || crc32(out) != crc) {
            fail(damaged());
        }
        sink.put(base, out);
        return {len, crc};
    } else if (head[6] == MODE_FAST || head[6] == MODE_STRONG) {
    } else {
        fail("not a fast-mode Komla JPEG file");
    }
    u8 mode = head[6];
    FastContainer c = parse_fast(inp, len, r.pos, depth);
    Layout l = parse(c.blob, false);
    const Frame& f = l.frame;
    Vec<std::pair<usize, usize>> rows = fast_stripes(f, mode);
    if (rows.size() != c.stripes.size()) {
        fail("corrupt stripe table");
    }
    usize ncps = f.progressive ? 0 : rows.size() - 1;
    Vec<Side> sides;
    sides.reserve(l.scans.size());
    Vec<u64> lens;
    lens.reserve(l.scans.size());
    {
        usize pos = 0;
        for (const Scan& s : l.scans) {
            auto [side, n, cps_] = get_side(c.side, pos, (usize)len, ncps, s.comps.size());
            (void)cps_;
            sides.push_back(std::move(side));
            lens.push_back(n);
        }
    }
    // the parts in file order: the header bytes before each scan, the scan, the rest of the
    // header bytes, the trailer
    u64 at = base;
    Vec<std::tuple<Part, usize, usize>> heads;
    heads.reserve(l.scans.size() + 1);
    Vec<Part> scans;
    scans.reserve(l.scans.size());
    usize bpos = 0;
    for (usize i = 0; i < l.scans.size() && i < lens.size(); i++) {
        const Scan& s = l.scans[i];
        u64 n = lens[i];
        heads.push_back({Part::new_(at, (u64)(s.blob_pos - bpos)), bpos, s.blob_pos});
        at += (u64)(s.blob_pos - bpos);
        bpos = s.blob_pos;
        scans.push_back(Part::new_(at, n));
        // at.checked_add(n).ok_or_else(damaged)
        u64 an = at + n;
        if (an < at) fail(damaged());
        at = an;
    }
    heads.push_back({Part::new_(at, (u64)(c.blob.size() - bpos)), bpos, c.blob.size()});
    at += (u64)(c.blob.size() - bpos);
    Part trailer = Part::new_(at, std::get<3>(c.trailer));
    if (at + std::get<3>(c.trailer) - base != len) {
        fail(damaged());
    }
    for (auto& [p, a, b] : heads) {
        p.write(sink, Slice<u8>(c.blob).subspan(a, b - a));
        p.flush(sink);
    }
    StripeGeom geom = StripeGeom::new_(l);
    auto read = [&](usize k, Vec<u8>& v) -> usize {
        auto [p, a, b] = c.stripes[k];
        v.resize((usize)(a + b), 0);
        inp.read_at(p, v);
        return (usize)a;
    };
    {
        Vec<Choices> chs;
        chs.reserve(sides.size());
        for (Side& sd : sides) chs.push_back(Choices::replay(std::move(sd)));
        Vec<Vec<u8>> outs(l.scans.size());
        Vec<ScanEnc> encs;
        encs.reserve(l.scans.size());
        for (usize i = 0; i < l.scans.size() && i < chs.size() && i < outs.size(); i++) {
            const Scan& s = l.scans[i];
            Choices& ch = chs[i];
            Vec<u8>& out = outs[i];
            ScanEnc e;
            if (f.progressive) {
                e.Prog.reset(new ProgScan(ProgScan::new_(s, f, ch, Vec<u8>{})));
            } else {
                e.Seq.reset(new SeqScan(SeqScan::new_(s, f, ch, out)));
            }
            encs.push_back(std::move(e));
        }
        // feeds frame MCU rows my0..my1 to every scan and writes out what they produce; the
        // blocks are in `planes`, `held[c]` block rows per component, from MCU row `top` on
        auto feed = [&](usize top, usize my0, usize my1, Slice<usize> held, Slice<SliceMut<i16>> planes, Sink& sink) {
            for (usize i = 0; i < encs.size() && i < l.scans.size() && i < scans.size(); i++) {
                ScanEnc& e = encs[i];
                const Scan& s = l.scans[i];
                Part& p = scans[i];
                e.rows(f, s, my0, my1, [&](usize ci, usize bx, usize by) -> const Arr<i16, 64>& {
                    const Comp& comp = f.comps[ci];
                    usize slot = (by - top * comp.v) % held[ci];
                    return *reinterpret_cast<const Arr<i16, 64>*>(planes[ci].data() + (slot * comp.pw + bx) * 64);
                });
                Vec<u8>& b = e.bytes();
                p.write(sink, b);
                b.clear();
            }
        };
        {
            // one thread: decode each stripe into a ring of two MCU rows per component and turn
            // every MCU row back into scan data at once
            Vec<usize> held;
            for (usize vv : geom.v) held.push_back(2 * vv);
            Vec<Vec<i16>> ring;
            for (usize ci = 0; ci < f.comps.size() && ci < held.size(); ci++) {
                ring.push_back(Vec<i16>(held[ci] * f.comps[ci].pw * 64, 0));
            }
            Vec<u8> data;
            for (usize k = 0; k < rows.size(); k++) {
                usize my0 = rows[k].first, my1 = rows[k].second;
                if (k > 0) {
                    for (Vec<i16>& b : ring) {
                        std::fill(b.begin(), b.end(), (i16)0);
                    }
                }
                usize split = read(k, data);
                Vec<Extent> ext = geom.extents(my0);
                Vec<SliceMut<i16>> planes;
                for (Vec<i16>& b : ring) planes.push_back(SliceMut<i16>(b));
                Geometry g{};
                g.rows = held;
                g.width = geom.width;
                g.v = geom.v;
                g.ext = ext;
                g.q = geom.q;
                g.mcu_rows = my1 - my0;
                Slice<u8> dd(data);
                decode_coefs(mode, dd.subspan(0, split), dd.subspan(split), planes, g,
                             [&](usize my, Slice<SliceMut<i16>> pl) { feed(my0, my0 + my, my0 + my + 1, held, pl, sink); });
            }
        }
        for (usize i = 0; i < encs.size() && i < l.scans.size() && i < scans.size(); i++) {
            ScanEnc& e = encs[i];
            const Scan& s = l.scans[i];
            Part& p = scans[i];
            if (e.Prog) {
                Vec<u8> rest = e.Prog->finish(s);
                p.write(sink, rest);
            } else if (e.Seq) {
                e.Seq->finish();
            }
        }
        for (usize i = 0; i < outs.size() && i < scans.size(); i++) {
            scans[i].write(sink, outs[i]);
            scans[i].flush(sink);
        }
    }
    auto [kind, tpos, cl, tl] = c.trailer;
    switch (kind) {
        case TRAILER_CM: {
            Arr<u8, 1> first{0};
            inp.read_at(tpos, first);
            if (first[0] == 0 && cl == tl + 1) {
                // stored as it is (such as a video appended to the picture): copied piece by piece
                Vec<u8> buf(std::min<usize>((usize)tl, (usize)1 << 16), 0);
                u64 at2 = 0;
                while (at2 < tl) {
                    usize n = (usize)std::min<u64>(tl - at2, (u64)buf.size());
                    inp.read_at(tpos + 1 + at2, SliceMut<u8>(buf).subspan(0, n));
                    trailer.write(sink, Slice<u8>(buf).subspan(0, n));
                    at2 += (u64)n;
                }
            } else {
                Vec<u8> coded((usize)cl, 0);
                inp.read_at(tpos, coded);
                Vec<u8> t = decode_bytes(coded, (usize)tl);
                Vec<u8>().swap(coded);  // drop(coded)
                trailer.write(sink, t);
            }
            trailer.flush(sink);
            break;
        }
        case TRAILER_FAST: {
            Sub sub(&inp, tpos, cl);
            auto [n, tcrc] = restore(sub, trailer.at, sink, depth + 1);
            if (n != tl) {
                fail(damaged());
            }
            trailer.at += n;
            trailer.crc = tcrc;
            break;
        }
        default:
            fail("corrupt .komla file");
    }
    // the CRC of the whole file from the CRCs of its parts, in file order
    Vec<const Part*> order;
    order.reserve(2 * scans.size() + 2);
    for (usize i = 0; i < heads.size() && i < scans.size(); i++) {
        order.push_back(&std::get<0>(heads[i]));
        order.push_back(&scans[i]);
    }
    order.push_back(&std::get<0>(heads[heads.size() - 1]));
    order.push_back(&trailer);
    u32 total = 0;
    for (const Part* p : order) {
        if (p->at != p->end) {
            fail(damaged());
        }
        total = crc32_combine(total, p->crc, p->end - p->start);
    }
    if (total != crc) {
        fail(damaged());
    }
    return {len, crc};
}

// Decompresses any .komla JPEG container.
Vec<u8> decompress_with(Slice<u8> b) {
    if (!is_container(b)) {
        fail("not a Komla JPEG file");
    }
    if (b.size() > 6 && (b[6] == MODE_FAST || b[6] == MODE_STRONG || b[6] == MODE_BYTES)) {
        Vec<u8> out;
        SliceInput in(b);
        VecSink sk(out);
        restore(in, 0, sk, 0);
        return out;
    }
    return decompress(b, [](f32) {});
}

}  // namespace kj
