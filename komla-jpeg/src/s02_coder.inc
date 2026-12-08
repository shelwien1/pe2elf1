// ===== coder =====
// Binary range coder (LZMA-style carry propagation, 32-bit range) driven by
// 16-bit probabilities. `p1` is always P(bit = 1) scaled to (0, 65536).
//
// trait BitCoder:
//   code(bit, p1): Encoder: codes `bit` and returns it. Decoder: ignores `bit`, returns the decoded bit.
//   code_raw(value, nbits): Codes `nbits` raw bits (MSB first) with probability 1/2.
// Both Encoder and Decoder have these two members; generic users take `template <class C>`.

namespace kj {

constexpr u32 RC_TOP = (u32)1 << 24;

struct Encoder {
    u64 low = 0;
    u32 range = 0xFFFFFFFFu;
    u8 cache = 0;
    u64 cache_size = 1;
    Vec<u8> out{};

    static Encoder new_() { return Encoder{0, 0xFFFFFFFFu, 0, 1, Vec<u8>{}}; }

    inline void shift_low() {
        if ((u32)this->low < 0xFF000000u || (this->low >> 32) != 0) {
            u8 carry = (u8)(this->low >> 32);
            u8 temp = this->cache;
            for (;;) {
                this->out.push_back((u8)(temp + carry));
                temp = 0xFF;
                this->cache_size -= 1;
                if (this->cache_size == 0) {
                    break;
                }
            }
            this->cache = (u8)((this->low >> 24) & 0xFF);
        }
        this->cache_size += 1;
        this->low = (this->low & 0x00FFFFFFull) << 8;
    }

    Vec<u8> finish() {
        for (int k = 0; k < 5; k++) {
            this->shift_low();
        }
        // The first byte is always 0 by construction; the decoder skips it.
        this->out.erase(this->out.begin());
        return std::move(this->out);
    }

    // BitCoder::code
    inline u32 code(u32 bit, u32 p1) {
        // debug_assert!(p1 > 0 && p1 < 65536);
        u32 bound = (this->range >> 16) * p1;
        if (bit != 0) {
            this->range = bound;
        } else {
            this->low += (u64)bound;
            this->range -= bound;
        }
        while (this->range < RC_TOP) {
            this->range <<= 8;
            this->shift_low();
        }
        return bit;
    }

    // BitCoder::code_raw (trait default body)
    u32 code_raw(u32 value, u32 nbits) {
        u32 v = 0;
        for (u32 i = nbits; i-- > 0;) {
            v = (v << 1) | this->code((value >> i) & 1, 32768);
        }
        return v;
    }
};

struct Decoder {
    u32 code_ = 0;  // Rust field `code` (renamed: clashes with the method `code`)
    u32 range = 0xFFFFFFFFu;
    Slice<u8> data{};
    usize pos = 0;

    static Decoder new_(Slice<u8> data) {
        Decoder d{0, 0xFFFFFFFFu, data, 0};
        for (int k = 0; k < 4; k++) {
            d.code_ = (d.code_ << 8) | d.next_byte();
        }
        return d;
    }

    // True once the decoder has read well past the end of its input, which a valid stream
    // never does (the encoder flushes only a few bytes).
    bool overrun() const { return this->pos > this->data.size() + 8; }

    inline u32 next_byte() {
        u8 b = this->pos < this->data.size() ? this->data[this->pos] : (u8)0;
        this->pos += 1;
        return (u32)b;
    }

    // BitCoder::code
    inline u32 code(u32 _bit, u32 p1) {
        (void)_bit;
        u32 bound = (this->range >> 16) * p1;
        u32 bit;
        if (this->code_ < bound) {
            this->range = bound;
            bit = 1;
        } else {
            this->code_ -= bound;
            this->range -= bound;
            bit = 0;
        }
        while (this->range < RC_TOP) {
            this->range <<= 8;
            this->code_ = (this->code_ << 8) | this->next_byte();
        }
        return bit;
    }

    // BitCoder::code_raw (trait default body)
    u32 code_raw(u32 value, u32 nbits) {
        u32 v = 0;
        for (u32 i = nbits; i-- > 0;) {
            v = (v << 1) | this->code((value >> i) & 1, 32768);
        }
        return v;
    }
};

}  // namespace kj
