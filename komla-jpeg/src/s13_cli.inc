// ===== cli =====
// ---------------------------------------------------------------------------------------------
// console frontend (plan section 4.3)

// (not in the prelude: errno for the io::Error texts, steady_clock for the timing)
#include <cerrno>
#include <chrono>

namespace kj {

constexpr const char* USAGE =
    "komla-jpeg - lossless JPEG recompression (Komla JPEG models, single thread)\n"
    "\n"
    "  komla-jpeg c [-s|-f|-m] [-t] <input> <output>\n"
    "  komla-jpeg d <input> <output>\n"
    "\n"
    "  -s, --strong   Komla strong (default)      -f, --fast   Komla fast\n"
    "  -m, --maximum  Komla maximum               -t           decode the result and compare before writing";

// (C++ helpers for the Rust std behaviour of the console frontend)

// The chunks of `b` as Rust's `Utf8Chunks` splits them (core::str::lossy): each call returns
// (valid bytes, invalid bytes) from `pos` on and advances `pos`.
inline std::pair<Slice<u8>, Slice<u8>> cli_utf8_chunk(Slice<u8> source, usize& pos) {
    Slice<u8> src = source.subspan(pos);
    auto safe_get = [&](usize i) -> u8 { return i < src.size() ? src[i] : (u8)0; };
    usize i = 0;
    usize valid_up_to = 0;
    while (i < src.size()) {
        u8 byte = src[i];
        i += 1;
        if (byte < 128) {
        } else {
            // utf8_char_width
            usize w = byte >= 0xC2 && byte <= 0xDF ? 2 : byte >= 0xE0 && byte <= 0xEF ? 3 : byte >= 0xF0 && byte <= 0xF4 ? 4 : 0;
            bool bad = false;
            if (w == 2) {
                if ((safe_get(i) & 192) != 128) {
                    bad = true;
                } else {
                    i += 1;
                }
            } else if (w == 3) {
                u8 b1 = safe_get(i);
                bool ok = (byte == 0xE0 && b1 >= 0xA0 && b1 <= 0xBF) || (byte >= 0xE1 && byte <= 0xEC && b1 >= 0x80 && b1 <= 0xBF) ||
                          (byte == 0xED && b1 >= 0x80 && b1 <= 0x9F) || (byte >= 0xEE && byte <= 0xEF && b1 >= 0x80 && b1 <= 0xBF);
                if (!ok) {
                    bad = true;
                } else {
                    i += 1;
                    if ((safe_get(i) & 192) != 128) {
                        bad = true;
                    } else {
                        i += 1;
                    }
                }
            } else if (w == 4) {
                u8 b1 = safe_get(i);
                bool ok = (byte == 0xF0 && b1 >= 0x90 && b1 <= 0xBF) || (byte >= 0xF1 && byte <= 0xF3 && b1 >= 0x80 && b1 <= 0xBF) ||
                          (byte == 0xF4 && b1 >= 0x80 && b1 <= 0x8F);
                if (!ok) {
                    bad = true;
                } else {
                    i += 1;
                    if ((safe_get(i) & 192) != 128) {
                        bad = true;
                    } else {
                        i += 1;
                        if ((safe_get(i) & 192) != 128) {
                            bad = true;
                        } else {
                            i += 1;
                        }
                    }
                }
            } else {
                bad = true;
            }
            if (bad) break;
        }
        valid_up_to = i;
    }
    pos += i;
    return {src.subspan(0, valid_up_to), src.subspan(valid_up_to, i - valid_up_to)};
}

inline Slice<u8> cli_bytes(const String& s) { return Slice<u8>((const u8*)s.data(), s.size()); }

// OsStr::to_str: None unless the bytes are valid UTF-8
inline Option<String> cli_to_str(const String& s) {
    Slice<u8> b = cli_bytes(s);
    usize pos = 0;
    while (pos < b.size()) {
        auto [valid, invalid] = cli_utf8_chunk(b, pos);
        (void)valid;
        if (!invalid.empty()) return std::nullopt;
    }
    return s;
}

// Path::display (lossy UTF-8: every invalid sequence becomes U+FFFD)
inline String cli_display(const String& s) {
    Slice<u8> b = cli_bytes(s);
    String out;
    usize pos = 0;
    while (pos < b.size()) {
        auto [valid, invalid] = cli_utf8_chunk(b, pos);
        out.append((const char*)valid.data(), valid.size());
        if (!invalid.empty()) out += "\xEF\xBF\xBD";
    }
    return out;
}

// Display of an io::Error from the OS
inline String cli_io_error(int code) {
    return String(std::strerror(code)) + " (os error " + std::to_string(code) + ")";
}

// std::fs::read
inline Vec<u8> cli_read(const String& path) {
    errno = 0;
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) {
        fail(cli_display(path) + ": " + cli_io_error(errno));
    }
    Vec<u8> data;
    Vec<u8> chunk((usize)1 << 16);
    while (true) {
        usize n = std::fread(chunk.data(), 1, chunk.size(), fp);
        data.insert(data.end(), chunk.begin(), chunk.begin() + n);
        if (n < chunk.size()) {
            if (std::ferror(fp)) {
                int e = errno;
                std::fclose(fp);
                fail(cli_display(path) + ": " + cli_io_error(e));
            }
            break;
        }
    }
    std::fclose(fp);
    return data;
}

// std::fs::write (a partial file stays, as with Rust)
inline void cli_write(const String& path, Slice<u8> data) {
    errno = 0;
    std::FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) {
        fail(cli_display(path) + ": " + cli_io_error(errno));
    }
    if (!data.empty() && std::fwrite(data.data(), 1, data.size(), fp) != data.size()) {
        int e = errno;
        std::fclose(fp);
        fail(cli_display(path) + ": " + cli_io_error(e));
    }
    // (write errors only: Rust's File ignores errors of close)
    if (std::fflush(fp) != 0) {
        int e = errno;
        std::fclose(fp);
        fail(cli_display(path) + ": " + cli_io_error(e));
    }
    std::fclose(fp);
}

// format!("{:.2}", x)
inline String cli_f2(f64 x) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.2f", x);
    return buf;
}

String jpeg_mode(const JpegInfo& info) {
    const char* model;
    switch (info.mode) {
        case MODE_FAST:
            model = "Komla fast";
            break;
        case MODE_STRONG:
            model = "Komla strong";
            break;
        case MODE_JPEG:
            model = "Komla maximum";
            break;
        default:
            return "stored (" + (info.note.empty() ? String("not recompressed") : info.note) + ")";
    }
    return String(model) + ", " + std::to_string(info.width) + " x " + std::to_string(info.height) + " " + info.sampling + " " +
           (info.progressive ? "progressive " : "") + "JPEG, " + std::to_string(info.stripes) + " stripe(s)";
}

void run(Slice<String> args) {
    String cmd = cli_to_str(args[0]).value_or("");
    if (cmd != "c" && cmd != "d") {
        fail(String("unknown command\n\n") + USAGE);
    }
    Option<u8> mode;
    bool test = false;
    bool opts = true;
    Vec<String> pos;
    for (usize ai = 1; ai < args.size(); ai++) {
        const String& a = args[ai];
        Option<String> as = cli_to_str(a);
        if (as && *as == "--" && opts) {
            opts = false;
        } else if (as && opts && as->size() > 1 && (*as)[0] == '-') {
            const String& s = *as;
            u8 m;
            if (s == "-s" || s == "--strong") {
                m = MODE_STRONG;
            } else if (s == "-f" || s == "--fast") {
                m = MODE_FAST;
            } else if (s == "-m" || s == "--maximum") {
                m = MODE_JPEG;
            } else if (s == "-t" && cmd == "c") {
                test = true;
                continue;
            } else {
                fail("unknown option " + s + "\n\n" + USAGE);
            }
            // cmd != "c" || mode.replace(m).is_some()
            bool bad = cmd != "c";
            if (!bad) {
                bad = mode.has_value();
                mode = m;
            }
            if (bad) {
                fail(s + ": one mode option, with c only\n\n" + USAGE);
            }
        } else {
            pos.push_back(a);
        }
    }
    if (pos.size() != 2) {
        fail(String("expected <input> <output>\n\n") + USAGE);
    }
    const String& input = pos[0];
    const String& output = pos[1];
    Vec<u8> data = cli_read(input);
    auto t0 = std::chrono::steady_clock::now();
    Vec<u8> out;
    String msg;
    if (cmd == "c") {
        std::pair<Vec<u8>, JpegInfo> r;
        switch (mode.value_or(MODE_STRONG)) {
            case MODE_FAST:
                r = compress_fast(data);
                break;
            case MODE_JPEG:
                r = compress(data, [](f32) {});
                break;
            default:
                r = compress_strong(data);
                break;
        }
        out = std::move(r.first);
        const JpegInfo& info = r.second;
        if (test) {
            // decompress_with(&out).ok().as_deref() != Some(&data[..])
            bool same = false;
            try {
                Vec<u8> back = decompress_with(out);
                same = back == data;
            } catch (const Error&) {
                same = false;
            }
            if (!same) {
                fail("self-test failed: the result does not restore the input");
            }
        }
        msg = jpeg_mode(info) + ", " + std::to_string(data.size()) + " -> " + std::to_string(out.size()) + " bytes (" +
              cli_f2(100.0 * (1.0 - (f64)out.size() / (f64)std::max<usize>(data.size(), 1))) + "% smaller)";
    } else {
        out = decompress_with(data);
        msg = std::to_string(out.size()) + " bytes, checksum OK,";
    }
    f64 dt = std::chrono::duration<f64>(std::chrono::steady_clock::now() - t0).count();
    cli_write(output, out);
    String line = cli_display(input) + " -> " + cli_display(output) + ": " + msg + " in " + cli_f2(dt) + "s\n";
    std::fwrite(line.data(), 1, line.size(), stdout);
}

}  // namespace kj

int main(int argc, char** argv) {
    kj::Vec<kj::String> args;
    for (int i = 1; i < argc; i++) args.push_back(kj::String(argv[i]));
    if (args.empty() || args[0] == "-h" || args[0] == "--help") {
        std::printf("%s\n", kj::USAGE);
        return 0;
    }
    try {
        kj::run(args);
    } catch (const kj::Error& e) {
        std::fflush(stdout);
        kj::String line = "error: " + e.msg + "\n";
        std::fwrite(line.data(), 1, line.size(), stderr);
        std::exit(1);
    }
    return 0;
}
