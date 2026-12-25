#include <string.h>

#include <gfx_compression.hpp>
#include <gfx_jpg_image.hpp>
namespace gfx {
namespace {
// where each coefficient goes in its block, in the order they're stored
const uint8_t k_zigzag[64] GFX_PROGMEM = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
                                          41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
                                          30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

GFX_FORCE_INLINE uint8_t clamp8(int32_t v) { return uint8_t(uint32_t(v) <= 255u ? v : v < 0 ? 0 : 255); }

// A block's coefficients to its pixels, N to a side: 8, or 4, 2 or 1 for a
// halved picture, from the coefficients that survive the halving. Each is the
// inverse DCT of N points, columns then rows, in 13-bit fixed point (the 8 point
// one is Loeffler, Ligtenberg and Moschytz's). In the smaller ones a coefficient
// is weakened by what averaging the pixels would have done to it: without that
// the picture is too sharp, and shimmers. The sums are unsigned so a
// damaged file's wrap rather than overflow.
constexpr uint32_t fix(double v) { return uint32_t(int32_t(v * 8192 + (v < 0 ? -0.5 : 0.5))); }
template <int N>
struct idct;
template <>
struct idct<8> {
    static GFX_FORCE_INLINE void line(const uint32_t* s, uint32_t* d) {
        // even
        const uint32_t e = (s[2] + s[6]) * fix(0.541196100);
        const uint32_t e2 = e - s[6] * fix(1.847759065), e3 = e + s[2] * fix(0.765366865);
        const uint32_t p = (s[0] + s[4]) << 13, q = (s[0] - s[4]) << 13;
        const uint32_t x0 = p + e3, x3 = p - e3, x1 = q + e2, x2 = q - e2;
        // odd
        const uint32_t z3 = s[7] + s[3], z4 = s[5] + s[1], z5 = (z3 + z4) * fix(1.175875602);
        const uint32_t z1 = z5 + (s[7] + s[1]) * fix(-0.899976223), z2 = z5 + (s[5] + s[3]) * fix(-2.562915447);
        const uint32_t a3 = z3 * fix(-1.961570560), a4 = z4 * fix(-0.390180644);
        const uint32_t t3 = s[1] * fix(1.501321110) + z1 + a4;
        const uint32_t t2 = s[3] * fix(3.072711026) + z2 + a3;
        const uint32_t t1 = s[5] * fix(2.053119869) + z2 + a4;
        const uint32_t t0 = s[7] * fix(0.298631336) + z1 + a3;
        d[0] = x0 + t3;
        d[7] = x0 - t3;
        d[1] = x1 + t2;
        d[6] = x1 - t2;
        d[2] = x2 + t1;
        d[5] = x2 - t1;
        d[3] = x3 + t0;
        d[4] = x3 - t0;
    }
};
template <>
struct idct<4> {
    static GFX_FORCE_INLINE void line(const uint32_t* s, uint32_t* d) {
        const uint32_t e = s[2] * fix(0.923879533), p = (s[0] << 13) + e, q = (s[0] << 13) - e;
        const uint32_t a = s[1] * fix(1.281457724) + s[3] * fix(0.449988112), b = s[1] * fix(0.530797169) - s[3] * fix(1.086367402);
        d[0] = p + a;
        d[3] = p - a;
        d[1] = q + b;
        d[2] = q - b;
    }
};
template <>
struct idct<2> {
    static GFX_FORCE_INLINE void line(const uint32_t* s, uint32_t* d) {
        const uint32_t e = s[1] * fix(0.906127446);
        d[0] = (s[0] << 13) + e;
        d[1] = (s[0] << 13) - e;
    }
};
template <int N>
void to_pixels(const int16_t* c, uint32_t* mid, uint8_t* out_rows, size_t stride) {
    uint32_t s[size_t(N)], d[size_t(N)];
    for (int x = 0; x < N; ++x) {
        int32_t any = 0;
        for (int y = 0; y < N; ++y) {
            s[y] = uint32_t(int32_t(c[y * 8 + x]));
            if (y != 0) any |= c[y * 8 + x];
        }
        if (any == 0) {
            for (int y = 0; y < N; ++y) mid[y * N + x] = s[0] << 2;
            continue;
        }
        idct<N>::line(s, d);
        for (int y = 0; y < N; ++y) mid[y * N + x] = uint32_t(int32_t(d[y] + 1024u) >> 11);
    }
    for (int y = 0; y < N; ++y, out_rows += stride) {
        idct<N>::line(mid + y * N, d);
        int32_t all = 0;
        for (int x = 0; x < N; ++x) {
            const int32_t v = (int32_t(d[x] + (uint32_t(1) << 17)) >> 18) + 128;
            d[x] = uint32_t(v);
            all |= v;
        }
        if (uint32_t(all) > 255u) {
            for (int x = 0; x < N; ++x) d[x] = clamp8(int32_t(d[x]));
        }
        for (int x = 0; x < N; ++x) out_rows[x] = uint8_t(d[x]);
    }
}
// how a component is made: its blocks' side, and what's left to repeat
struct jpg_plane final {
    uint8_t* at;
    size_t stride;
    uint8_t side, across, down;  // across, down: how far to shift a pixel's position
};
// An MCU's pixels, cw by ch of its w across, from its three components. (Not
// inlined: what it needs shouldn't be there while the piece is drawn.)
GFX_NOINLINE void colors(const jpg_plane* planes, bool rgb, uint8_t* made, uint32_t w, uint32_t cw, uint32_t ch) {
    uint8_t* d = made;
    for (uint32_t v = 0; v < ch; ++v, d += (w - cw) * 3) {
        const uint8_t* a[3];
        for (int i = 0; i < 3; ++i) a[i] = planes[i].at + size_t(v >> planes[i].down) * planes[i].stride;
        if (rgb) {
            for (uint32_t u = 0; u < cw; ++u, d += 3) {
                for (int i = 0; i < 3; ++i) d[i] = a[i][u >> planes[i].across];
            }
            continue;
        }
        // what the color adds is the same for each pixel it's repeated over
        const uint32_t repeat = 1u << (planes[1].across < planes[2].across ? planes[1].across : planes[2].across);
        for (uint32_t u = 0; u < cw;) {
            const int32_t cb = int32_t(a[1][u >> planes[1].across]) - 128, cr = int32_t(a[2][u >> planes[2].across]) - 128;
            const int32_t red = (91881 * cr + 32768) >> 16, green = (-22554 * cb - 46802 * cr + 32768) >> 16, blue = (116130 * cb + 32768) >> 16;
            for (const uint32_t past = cw - u < repeat ? cw : u + repeat; u < past; ++u, d += 3) {
                const int32_t l = a[0][u >> planes[0].across];
                int32_t x0 = l + red, x1 = l + green, x2 = l + blue;
                // (one test for all three: few pixels need clamping)
                if (uint32_t(x0 | x1 | x2) > 255u) {
                    x0 = clamp8(x0);
                    x1 = clamp8(x1);
                    x2 = clamp8(x2);
                }
                d[0] = uint8_t(x0);
                d[1] = uint8_t(x1);
                d[2] = uint8_t(x2);
            }
        }
    }
}
unsigned log2_of(unsigned v) { return v >= 8 ? 3 : v >> 1; }  // 1, 2, 4 or 8
}  // namespace

// one decode's memory: this, then the picture's MCU in its own channels and in rgb
struct jpg_image_decoder::run final {
    struct bit_reader final {
        helpers::byte_reader& in;
        uint32_t hold;   // the next bit on top
        uint8_t count;
        uint8_t marker;  // the one that ended the data
        uint8_t past;    // zero bytes made up after it
        explicit bit_reader(helpers::byte_reader& source) : in(source), hold(0), count(0), marker(0), past(0) {}
        void reset() {
            hold = 0;
            count = marker = past = 0;
        }
        uint8_t next() {
            if (marker == 0) {
                const uint8_t v = in.u8();
                if (v != 0xFF && in.ok()) return v;
                uint8_t m;
                do {
                    m = in.u8();
                } while (m == 0xFF);
                if (in.ok()) {
                    if (m == 0) return v;  // (an FF in the data has a 0 after it)
                    marker = m;
                } else {
                    marker = 0xD9;
                }
            }
            if (past < 255) ++past;
            return 0;
        }
        GFX_FORCE_INLINE void need() {
            while (count <= 24) {
                hold |= uint32_t(next()) << (24 - count);
                count = uint8_t(count + 8);
            }
        }
        bool overran() const { return past != 0 && unsigned(past) * 8u > count; }
        GFX_FORCE_INLINE uint32_t peek() const { return hold >> (32 - GFX_HUFFMAN_BITS); }
        GFX_FORCE_INLINE uint32_t window() const { return hold >> 16; }
        GFX_FORCE_INLINE void skip(unsigned n) {
            hold <<= n;
            count = uint8_t(count - n);
        }
        // an n-bit value (1 to 15) as JPEG writes them: the top half are positive
        GFX_FORCE_INLINE int32_t value(unsigned n) {
            if (count < 16) need();
            const int32_t v = int32_t(hold >> (32 - n));
            skip(n);
            return v < (int32_t(1) << (n - 1)) ? v + 1 - (int32_t(1) << n) : v;
        }
    };
    helpers::byte_reader in;
    bit_reader bits;
    uint16_t restart;  // MCUs between restart markers
    bool rgb;          // its channels are red, green and blue
    uint8_t has;       // the tables read so far: quant 0-3, dc 0-1, ac 0-1
    uint8_t dc_of[3], ac_of[3];
    int16_t before[3];  // each component's last DC
    int16_t block[64];
    uint32_t mid[64];  // the transform's, between its columns and its rows
    uint16_t quant[4][64];
    helpers::huffman_table dc[2], ac[2];
    uint16_t dc_symbols[2][16], ac_symbols[2][256];
    uint16_t dc_lookup[2][helpers::huffman_lookup_size], ac_lookup[2][helpers::huffman_lookup_size];
    uint8_t buffer[GFX_STREAM_BUFFER_SIZE];

    explicit run(stream& source) : in(source, buffer, sizeof(buffer)), bits(in), restart(0), rgb(false), has(0), dc_of(), ac_of(), before(), block() {}

    // the next segment's marker, its length already read; 0 at the end of the file
    static uint8_t segment(helpers::byte_reader& in, uint16_t* out_length) {
        uint8_t m;
        do {
            if (in.u8() != 0xFF) return 0;
            do {
                m = in.u8();
            } while (m == 0xFF);
        } while (m == 0x01 || (m >= 0xD0 && m <= 0xD8));  // (those have nothing in them)
        if (m == 0 || m == 0xD9) return 0;
        const uint16_t n = in.u16();
        *out_length = uint16_t(n < 2 ? 0 : n - 2);
        return n < 2 || !in.ok() ? uint8_t(0) : m;
    }
    gfx_result read_quant(uint32_t left) {
        while (left != 0) {
            const uint8_t what = in.u8();
            const uint32_t size = what >> 4 != 0 ? 129 : 65;
            if (what >> 4 > 1 || (what & 15) > 3 || left < size) return gfx_result::invalid_format;
            left -= size;
            for (int i = 0; i < 64; ++i) quant[what & 15][i] = what >> 4 != 0 ? in.u16() : in.u8();
            has = uint8_t(has | 1u << (what & 15));
        }
        return gfx_result::success;
    }
    gfx_result read_huffman(uint32_t left) {
        while (left != 0) {
            if (left < 17) return gfx_result::invalid_format;
            const uint8_t what = in.u8();
            const bool is_ac = what >> 4 != 0;
            const unsigned id = what & 15;
            if (what >> 4 > 1 || id > 3) return gfx_result::invalid_format;
            if (id > 1) return gfx_result::not_supported;
            uint16_t counts[17];
            uint32_t total = 0;
            counts[0] = 0;
            for (int i = 1; i <= 16; ++i) total += counts[i] = in.u8();
            if (total > (is_ac ? 256u : 16u) || left < 17 + total) return gfx_result::invalid_format;
            left -= 17 + total;
            uint16_t* const symbols = is_ac ? ac_symbols[id] : dc_symbols[id];
            for (uint32_t i = 0; i < total; ++i) {
                symbols[i] = in.u8();
                if (!is_ac && symbols[i] > 15) return gfx_result::invalid_format;
            }
            if (!(is_ac ? ac[id].build(counts, symbols, ac_lookup[id], false) : dc[id].build(counts, symbols, dc_lookup[id], false))) return gfx_result::invalid_format;
            has = uint8_t(has | (is_ac ? 64u : 16u) << id);
        }
        return gfx_result::success;
    }
    // Reads a block's coefficients: the corner a picture of side x side pixels
    // needs, or none of them (0). out_last: the last that isn't 0
    bool coefficients(int part, const uint16_t* q, int side, int* out_last) {
        bits.need();
        const int32_t size = dc[dc_of[part]].decode(bits);
        if (size < 0) return false;
        if (size != 0) before[part] = int16_t(uint16_t(before[part]) + uint16_t(bits.value(unsigned(size))));
        auto put = [&](int at, int32_t v) { block[at] = int16_t(v < -16383 ? -16383 : v > 16383 ? 16383 : v); };
        *out_last = 0;
        if (side != 0) put(0, int32_t(before[part]) * q[0]);
        const helpers::huffman_table& t = ac[ac_of[part]];
        for (int k = 1; k < 64; ++k) {
            if (bits.count < 16) bits.need();
            const int32_t s = t.decode(bits);
            if (s < 0) return false;
            const unsigned n = unsigned(s) & 15u;
            if (n == 0) {
                if (s != 0xF0) break;
                k += 15;
                continue;
            }
            k += s >> 4;
            if (k > 63) return false;
            const int32_t v = bits.value(n);
            if (side == 0) continue;
            const int at = GFX_TABLE_AT(k_zigzag, k);
            if ((at & 7) >= side || at >= side * 8) continue;
            put(at, v * int32_t(q[k]));
            *out_last = k;
        }
        return true;
    }
    // (not inlined: its rows of sums shouldn't be there while a piece is drawn)
    GFX_NOINLINE void pixels(int side, int last, uint8_t* out_rows, size_t stride) {
        if (last == 0) {
            // one color
            const uint8_t v = clamp8(((int32_t(block[0]) + 4) >> 3) + 128);
            for (int y = 0; y < side; ++y, out_rows += stride) memset(out_rows, v, size_t(side));
            return;
        }
        if (side == 8) to_pixels<8>(block, mid, out_rows, stride);
        else if (side == 4) to_pixels<4>(block, mid, out_rows, stride);
        else to_pixels<2>(block, mid, out_rows, stride);
        memset(block, 0, sizeof(block));
    }
    // a restart marker: what came before doesn't matter to what's next
    bool resync() {
        bits.count = 0;
        while (bits.marker == 0) (void)bits.next();
        const bool ok = bits.marker >= 0xD0 && bits.marker <= 0xD7;
        bits.reset();
        before[0] = before[1] = before[2] = 0;
        return ok;
    }
};

gfx_result jpg_image_decoder::initialize() {
    if (initialized()) return gfx_result::success;
    if (!m_stream->caps().read || !m_stream->caps().seek) return gfx_result::invalid_argument;
    if (m_stream->seek(0) != 0) return gfx_result::io_error;
    uint8_t buffer[32];
    helpers::byte_reader in(*m_stream, buffer, sizeof(buffer));
    if (in.u16() != 0xFFD8u) return in.ok() ? gfx_result::invalid_format : gfx_result::io_error;
    for (;;) {
        uint16_t length = 0;
        const uint8_t m = run::segment(in, &length);
        if (m == 0 || m == 0xDA) return in.ok() ? gfx_result::invalid_format : gfx_result::io_error;
        if (m < 0xC0 || m > 0xCF || m == 0xC4 || m == 0xC8 || m == 0xCC) {
            in.skip(length);
            continue;
        }
        if (m > 0xC1) return gfx_result::not_supported;  // progressive, lossless or arithmetic
        const uint8_t depth = in.u8();
        const uint16_t h = in.u16(), w = in.u16();
        m_count = in.u8();
        if (length != 6u + 3u * m_count || w == 0 || m_count == 0) return in.ok() ? gfx_result::invalid_format : gfx_result::io_error;
        // (a height of 0 is one that comes after the picture)
        if (depth != 8 || h == 0 || (m_count != 1 && m_count != 3)) return gfx_result::not_supported;
        m_across = m_down = 1;
        for (int i = 0; i < m_count; ++i) {
            component& c = m_parts[i];
            c.id = in.u8();
            const uint8_t sampling = in.u8();
            c.quant = in.u8();
            // (one component isn't interleaved, whatever its sampling says)
            c.across = m_count == 1 ? uint8_t(1) : uint8_t(sampling >> 4);
            c.down = m_count == 1 ? uint8_t(1) : uint8_t(sampling & 15);
            if (c.across == 0 || c.down == 0 || c.across > 4 || c.down > 4 || c.quant > 3) return gfx_result::invalid_format;
            if (c.across > m_across) m_across = c.across;
            if (c.down > m_down) m_down = c.down;
        }
        if (!in.ok()) return gfx_result::io_error;
        for (int i = 0; i < m_count; ++i) {
            // 1, 2 or 4 to one
            const unsigned x = unsigned(m_across) / m_parts[i].across, y = unsigned(m_down) / m_parts[i].down;
            if (x * m_parts[i].across != m_across || y * m_parts[i].down != m_down || x == 3 || y == 3) return gfx_result::not_supported;
        }
        m_size = size16(w, h);
        return gfx_result::success;
    }
}
gfx_result jpg_image_decoder::headers(run& r) const {
    if (m_stream->seek(2) != 2) return gfx_result::io_error;
    helpers::byte_reader& in = r.in;
    r.rgb = m_count == 3 && m_parts[0].id == 'R' && m_parts[1].id == 'G' && m_parts[2].id == 'B';
    for (;;) {
        uint16_t length = 0;
        const uint8_t m = run::segment(in, &length);
        gfx_result result = gfx_result::success;
        if (m == 0) {
            result = gfx_result::invalid_format;
        } else if (m == 0xDB) {
            result = r.read_quant(length);
        } else if (m == 0xC4) {
            result = r.read_huffman(length);
        } else if (m == 0xDD) {
            r.restart = in.u16();
            in.skip(uint32_t(length < 2 ? 0 : length - 2));
        } else if (m == 0xEE && length >= 12) {
            // Adobe's: 0 says there was no color transform
            const bool adobe = in.u32() == 0x41646F62u && in.u8() == 'e';
            in.skip(6);
            if (in.u8() == 0 && adobe && m_count == 3) r.rgb = true;
            in.skip(uint32_t(length - 12));
        } else if (m == 0xDA) {
            const uint8_t parts = in.u8();
            if (length != 4u + 2u * parts) return gfx_result::invalid_format;
            // (each component in a scan of its own would need them all held)
            if (parts != m_count) return gfx_result::not_supported;
            for (int i = 0; i < m_count; ++i) {
                if (in.u8() != m_parts[i].id) return gfx_result::invalid_format;
                const uint8_t which = in.u8();
                r.dc_of[i] = which >> 4;
                r.ac_of[i] = which & 15;
                if (r.dc_of[i] > 1 || r.ac_of[i] > 1) return gfx_result::invalid_format;
                const unsigned uses = 1u << m_parts[i].quant | 16u << r.dc_of[i] | 64u << r.ac_of[i];
                if ((r.has & uses) != uses) return gfx_result::invalid_format;
            }
            in.skip(3);
            return in.ok() ? gfx_result::success : gfx_result::io_error;
        } else {
            in.skip(length);
        }
        if (!in.ok()) return gfx_result::io_error;
        if (result != gfx_result::success) return result;
    }
}
gfx_result jpg_image_decoder::picture(run& r, unsigned reduction, const rect16& wanted, raster_image_sink& sink) const {
    jpg_plane planes[3];
    const unsigned side = 8u >> reduction, w = side * m_across, h = side * m_down;
    uint8_t* at = reinterpret_cast<uint8_t*>(&r + 1);
    for (int i = 0; i < m_count; ++i) {
        const component& c = m_parts[i];
        const unsigned x = unsigned(m_across) / c.across, y = unsigned(m_down) / c.down;
        // a halved picture has halved chroma's full detail
        unsigned s = side * (x < y ? x : y);
        if (s > 8) s = 8;
        planes[i] = jpg_plane{at, size_t(s) * c.across, uint8_t(s), uint8_t(log2_of(side * x / s)), uint8_t(log2_of(side * y / s))};
        at += planes[i].stride * s * c.down;
    }
    uint8_t* const made = at;
    const unsigned up = (1u << reduction) - 1u;
    const uint32_t width = (uint32_t(m_size.width) + up) >> reduction, height = (uint32_t(m_size.height) + up) >> reduction;
    uint16_t until = r.restart;
    for (uint32_t y = 0; y <= wanted.y2; y += h) {
        for (uint32_t x = 0; x < width; x += w) {
            if (r.restart != 0 && until-- == 0) {
                if (!r.resync()) return gfx_result::invalid_format;
                until = uint16_t(r.restart - 1);
            }
            if (y + h > wanted.y2 && x > wanted.x2) return gfx_result::success;  // that was the last of it
            const bool skip = y + h <= wanted.y1 || x > wanted.x2 || x + w <= wanted.x1;
            for (int i = 0; i < m_count; ++i) {
                const jpg_plane& p = planes[i];
                for (int k = 0; k < m_parts[i].down; ++k) {
                    for (int j = 0; j < m_parts[i].across; ++j) {
                        int last = 0;
                        if (!r.coefficients(i, r.quant[m_parts[i].quant], skip ? 0 : p.side, &last)) return gfx_result::invalid_format;
                        if (!skip) r.pixels(p.side, last, p.at + (size_t(k) * p.stride + size_t(j)) * p.side, p.stride);
                    }
                }
            }
            if (r.bits.overran()) return gfx_result::invalid_format;
            if (skip) continue;
            const uint32_t cw = width - x < w ? width - x : w, ch = height - y < h ? height - y : h;
            const rect16 bounds(uint16_t(x), uint16_t(y), uint16_t(x + cw - 1), uint16_t(y + ch - 1));
            gfx_result result;
            if (m_count == 1) {
                result = sink.block(image_block{bounds, planes[0].at, planes[0].stride, pixel_format::gray8});
            } else {
                colors(planes, r.rgb, made, w, cw, ch);
                result = sink.block(image_block{bounds, made, size_t(w) * 3, pixel_format::rgb888});
            }
            if (result != gfx_result::success) return result;
        }
    }
    return gfx_result::success;
}
gfx_result jpg_image_decoder::decode(unsigned reduction, const rect16& window, raster_image_sink& sink) const {
    if (!initialized()) return gfx_result::invalid_state;
    if (reduction > reductions()) return gfx_result::invalid_argument;
    const unsigned up = (1u << reduction) - 1u;
    const rect16 all(0, 0, uint16_t(((uint32_t(m_size.width) + up) >> reduction) - 1), uint16_t(((uint32_t(m_size.height) + up) >> reduction) - 1));
    if (!window.intersects(all)) return gfx_result::success;
    // the MCU in its own channels, each at most as big as the picture's, then in rgb
    const size_t mcu = size_t(8u >> reduction) * (8u >> reduction) * m_across * m_down;
    const size_t size = sizeof(run) + (m_count == 1 ? mcu : mcu * 6);
    void* const memory = m_alloc->allocate(m_alloc->state, size, alignof(run));
    if (memory == nullptr) return gfx_result::out_of_memory;
    run& r = *new (helpers::place{memory}) run(*m_stream);
    gfx_result result = headers(r);
    if (result == gfx_result::success) result = picture(r, reduction, window.crop(all), sink);
    if (result == gfx_result::invalid_format && !r.in.ok()) result = gfx_result::io_error;  // it was cut short
    r.~run();
    m_alloc->deallocate(m_alloc->state, memory, size);
    return result;
}
}  // namespace gfx
