#include <string.h>

#include <gfx_compression.hpp>
#include <gfx_png_image.hpp>
namespace gfx {
namespace {
constexpr uint32_t tag(char a, char b, char c, char d) { return uint32_t(uint8_t(a)) << 24 | uint32_t(uint8_t(b)) << 16 | uint32_t(uint8_t(c)) << 8 | uint8_t(d); }
enum : uint8_t { type_gray = 0, type_rgb = 2, type_indexed = 3, type_gray_alpha = 4, type_rgb_alpha = 6 };
inline uint32_t u32_at(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
GFX_FORCE_INLINE uint8_t paeth(int a, int b, int c) {
    int pa = b - c, pb = a - c, pc = pa + pb;
    if (pa < 0) pa = -pa;
    if (pb < 0) pb = -pb;
    if (pc < 0) pc = -pc;
    return uint8_t(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}
// undoes a row's filter. bpp: the bytes to the pixel on the left (at least 1)
bool unfilter(uint8_t kind, uint8_t* row, const uint8_t* up, size_t size, size_t bpp) {
    size_t i;
    switch (kind) {
        case 0: return true;
        case 1:
            for (i = bpp; i < size; ++i) row[i] = uint8_t(row[i] + row[i - bpp]);
            return true;
        case 2:
            for (i = 0; i < size; ++i) row[i] = uint8_t(row[i] + up[i]);
            return true;
        case 3:
            for (i = 0; i < bpp && i < size; ++i) row[i] = uint8_t(row[i] + (up[i] >> 1));
            for (; i < size; ++i) row[i] = uint8_t(row[i] + ((unsigned(row[i - bpp]) + up[i]) >> 1));
            return true;
        case 4:
            for (i = 0; i < bpp && i < size; ++i) row[i] = uint8_t(row[i] + up[i]);
            for (; i < size; ++i) row[i] = uint8_t(row[i] + paeth(row[i - bpp], up[i], up[i - bpp]));
            return true;
        default: return false;
    }
}
// an interlaced picture's seven passes (0 to 6), each a smaller picture of its
// own: where its first pixel is, and the steps from one to the next
struct pass_grid final {
    unsigned x0, y0, dx, dy;
    pass_grid(bool interlaced, unsigned pass) : x0(0), y0(0), dx(1), dy(1) {
        if (!interlaced) return;
        if ((pass & 1) != 0) x0 = 8u >> ((pass + 1) / 2);
        else if (pass != 0) y0 = 8u >> (pass / 2);
        dx = pass == 0 ? 8 : 8u >> (pass / 2);
        dy = pass < 2 ? 8 : 8u >> ((pass - 1) / 2);
    }
    // (0 for a pass with nothing in it)
    uint32_t columns(uint16_t width) const { return width <= x0 ? 0 : (uint32_t(width) - x0 + dx - 1) / dx; }
    uint32_t rows(uint16_t height) const { return height <= y0 ? 0 : (uint32_t(height) - y0 + dy - 1) / dy; }
};
// goes over the chunks, from one whose header was just read, to the first IDAT
GFX_NOINLINE gfx_result find_picture(stream& source, uint32_t size, uint32_t what, bool can_key, bool* out_keyed) {
    uint8_t buffer[32];
    helpers::byte_reader in(source, buffer, sizeof(buffer));
    while (what != tag('I', 'D', 'A', 'T')) {
        if (what == tag('I', 'E', 'N', 'D') || size > 0x7FFFFFFFu) return gfx_result::invalid_format;
        if (what == tag('t', 'R', 'N', 'S') && can_key) *out_keyed = true;
        in.skip(size + 4);
        size = in.u32();
        what = in.u32();
        if (!in.ok()) return gfx_result::io_error;
    }
    return gfx_result::success;
}
}  // namespace

// one decode's memory: this, the palette, two rows and the row going out
struct png_image_decoder::run final {
    helpers::byte_reader in;
    uint32_t left;  // of the IDAT being read
    bool ended;
    uint16_t key[3];
    helpers::inflate_reader inflate;
    uint8_t buffer[GFX_STREAM_BUFFER_SIZE];

    explicit run(stream& source) : in(source, buffer, sizeof(buffer)), left(0), ended(false), key(), inflate() {}
    // inflate's input: the IDAT chunks, end to end
    static size_t more(void* state, const uint8_t** out) {
        run& r = *static_cast<run*>(state);
        while (r.left == 0) {
            if (r.ended) return 0;
            r.in.skip(4);  // the CRC
            r.left = r.in.u32();
            if (r.in.u32() != tag('I', 'D', 'A', 'T') || !r.in.ok()) {
                r.ended = true;
                return 0;
            }
        }
        const size_t n = r.in.take(r.left, out);
        r.left -= uint32_t(n);
        return n;
    }
};

unsigned png_image_decoder::bits_per_pixel() const {
    return m_depth * (m_type == type_rgb ? 3u : m_type == type_gray_alpha ? 2u : m_type == type_rgb_alpha ? 4u : 1u);
}
pixel_format png_image_decoder::format() const {
    if (m_keyed || m_type >= type_gray_alpha) return pixel_format::rgba8888;
    return m_type == type_gray ? pixel_format::gray8 : pixel_format::rgb888;
}
gfx_result png_image_decoder::initialize() {
    if (initialized()) return gfx_result::success;
    if (!m_stream->caps().read || !m_stream->caps().seek) return gfx_result::invalid_argument;
    if (m_stream->seek(0) != 0) return gfx_result::io_error;
    // the signature, the IHDR and the next chunk's header, in one read: for most
    // pictures that chunk is the first IDAT, and there's nothing more to look at
    uint8_t head[41];
    size_t got = 0;
    while (got < sizeof(head)) {
        const size_t n = m_stream->read(head + got, sizeof(head) - got);
        if (n == 0) break;
        got += n;
    }
    if (got < 8) return gfx_result::io_error;
    static const uint8_t start[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    if (memcmp(head, start, got < sizeof(start) ? got : sizeof(start)) != 0) return gfx_result::invalid_format;
    if (got < sizeof(head)) return gfx_result::io_error;
    const uint32_t w = u32_at(head + 16), h = u32_at(head + 20);
    m_depth = head[24];
    m_type = head[25];
    const uint8_t compression = head[26], filter = head[27], interlace = head[28];
    const bool packed = m_depth == 1 || m_depth == 2 || m_depth == 4;
    const bool known = m_type == type_gray || m_type == type_rgb || m_type == type_indexed || m_type == type_gray_alpha || m_type == type_rgb_alpha;
    if (w == 0 || h == 0 || !known || compression != 0 || filter != 0 || interlace > 1) return gfx_result::invalid_format;
    if (packed ? m_type != type_gray && m_type != type_indexed : m_depth != 8 && (m_depth != 16 || m_type == type_indexed)) return gfx_result::invalid_format;
    if (w > 65535 || h > 65535) return gfx_result::not_supported;
    m_interlaced = interlace != 0;
    m_keyed = false;
    // is anything transparent? (a tRNS comes before the first IDAT)
    uint32_t size = u32_at(head + 33), what = u32_at(head + 37);
    if (what != tag('I', 'D', 'A', 'T')) {
        const gfx_result r = find_picture(*m_stream, size, what, m_type < type_gray_alpha, &m_keyed);
        if (r != gfx_result::success) return r;
    }
    m_size = size16(uint16_t(w), uint16_t(h));
    return gfx_result::success;
}
size_t png_image_decoder::block_size(uint32_t row, uint32_t out) const {
    const uint32_t total = uint32_t(sizeof(run)) + (m_type == type_indexed ? 1024u : 0u) + row * 2 + out;
    // (0: more than a size_t holds)
    return total < out || size_t(total) != total ? 0 : size_t(total);
}
gfx_result png_image_decoder::decode(unsigned reduction, const rect16& window, raster_image_sink& sink) const {
    if (!initialized()) return gfx_result::invalid_state;
    if (reduction != 0) return gfx_result::invalid_argument;
    if (!window.intersects(m_size.bounds())) return gfx_result::success;
    const rect16 wanted = window.crop(m_size.bounds());
    const unsigned bits = bits_per_pixel(), channels = unsigned(format());
    const size_t bpp = bits < 8 ? 1 : bits / 8;
    const uint32_t row_size = (uint32_t(m_size.width) * bits + 7) / 8;
    // rows that are already what's going out go straight from the file's
    const bool direct = !m_interlaced && m_depth == 8 && !m_keyed && m_type != type_indexed && m_type != type_gray_alpha;
    const uint32_t out_row = uint32_t(wanted.width()) * channels;
    const uint32_t out_rows = direct ? 0 : m_interlaced ? wanted.height() : 1;
    if (out_rows != 0 && out_row > 0xFFFFFFFFu / 2 / out_rows) return gfx_result::out_of_memory;
    const size_t size = block_size(row_size, out_row * out_rows);
    void* const memory = size == 0 ? nullptr : m_alloc->allocate(m_alloc->state, size, alignof(run));
    if (memory == nullptr) return gfx_result::out_of_memory;
    run& r = *new (helpers::place{memory}) run(*m_stream);
    uint8_t* at = static_cast<uint8_t*>(memory) + sizeof(run);
    uint8_t* const palette = at;
    if (m_type == type_indexed) {
        at += 1024;
        // (an index past the end of the palette is black)
        for (int i = 0; i < 1024; ++i) palette[i] = (i & 3) == 3 ? 255 : 0;
    }
    uint8_t* up = at;
    uint8_t* row = at + size_t(row_size);
    uint8_t* const made = row + size_t(row_size);

    // the headers again, up to the picture
    gfx_result result = m_stream->seek(8) == 8 ? gfx_result::success : gfx_result::io_error;
    while (result == gfx_result::success) {
        const uint32_t length = r.in.u32(), what = r.in.u32();
        if (!r.in.ok()) {
            result = gfx_result::io_error;
        } else if (what == tag('I', 'D', 'A', 'T')) {
            r.left = length;
            break;
        } else if (what == tag('P', 'L', 'T', 'E') && m_type == type_indexed) {
            if (length > 768 || length % 3 != 0) result = gfx_result::invalid_format;
            else
                for (uint32_t i = 0; i < length; ++i) palette[i / 3 * 4 + i % 3] = r.in.u8();
            r.in.skip(4);
        } else if (what == tag('t', 'R', 'N', 'S') && m_keyed) {
            if (length > 256) result = gfx_result::invalid_format;
            else if (m_type == type_indexed)
                for (uint32_t i = 0; i < length; ++i) palette[i * 4 + 3] = r.in.u8();
            else
                for (uint32_t i = 0; i < length; ++i) {
                    const uint8_t v = r.in.u8();
                    if (i < 6) r.key[i / 2] = uint16_t(r.key[i / 2] << 8 | v);
                }
            r.in.skip(4);
        } else {
            r.in.skip(length + 4);
        }
    }
    if (result == gfx_result::success) {
        // how much there is, so a small picture's window can be small
        uint32_t raw = 0;
        for (unsigned pass = 0; pass < (m_interlaced ? 7u : 1u) && raw < 65536; ++pass) {
            const pass_grid g(m_interlaced, pass);
            const uint32_t across = (g.columns(m_size.width) * bits + 7) / 8;
            // (past the biggest window it doesn't matter how much)
            for (uint32_t n = across == 0 ? 0 : g.rows(m_size.height); n != 0 && raw < 65536; --n) raw += across + 1;
        }
        result = r.inflate.begin(&run::more, &r, *m_alloc, raw);
    }

    const unsigned top = (1u << (m_depth < 8 ? m_depth : 8)) - 1u;
    // pixel x of a row, as it goes out
    auto convert_pixel = [&](const uint8_t* s, uint32_t x, uint8_t* d) {
        if (m_depth < 8) {
            const unsigned shift = 8 - m_depth - unsigned(x * m_depth & 7u);
            const unsigned v = (s[size_t(x * m_depth >> 3)] >> shift) & top;
            if (m_type == type_indexed) {
                memcpy(d, palette + v * 4, channels);
            } else {
                d[0] = uint8_t(v * 255u / top);
                if (m_keyed) {
                    d[1] = d[2] = d[0];
                    d[3] = v == r.key[0] ? 0 : 255;
                }
            }
            return;
        }
        s += size_t(x) * bpp;
        if (m_type == type_indexed) {
            memcpy(d, palette + s[0] * 4u, channels);
            return;
        }
        const unsigned step = m_depth / 8;
        if (m_type == type_gray || m_type == type_gray_alpha) {
            d[0] = s[0];
            if (channels == 1) return;
            d[1] = d[2] = s[0];
            d[3] = m_type == type_gray_alpha ? s[step] : (step == 1 ? s[0] : unsigned(s[0]) << 8 | s[1]) == r.key[0] ? 0 : 255;
            return;
        }
        bool same = true;
        for (unsigned k = 0; k < 3; ++k) {
            d[k] = s[k * step];
            if ((step == 1 ? s[k] : unsigned(s[k * 2]) << 8 | s[k * 2 + 1]) != r.key[k]) same = false;
        }
        if (channels == 4) d[3] = m_type == type_rgb_alpha ? s[3 * step] : same ? 0 : 255;
    };
    // the picture is one pass, or seven, each a smaller picture of its own
    for (unsigned pass = 0; pass < (m_interlaced ? 7u : 1u) && result == gfx_result::success; ++pass) {
        const pass_grid g(m_interlaced, pass);
        const unsigned x0 = g.x0, y0 = g.y0, dx = g.dx, dy = g.dy;
        const uint32_t pw = g.columns(m_size.width);
        if (pw == 0 || m_size.height <= y0) continue;
        const size_t pass_row = size_t((pw * bits + 7) / 8);
        memset(up, 0, pass_row);
        for (uint32_t y = y0; y < m_size.height && result == gfx_result::success; y += dy) {
            if (y > wanted.y2 && (!m_interlaced || pass == 6)) break;
            uint8_t filter;
            result = r.inflate.read(&filter, 1);
            if (result == gfx_result::success) result = r.inflate.read(row, pass_row);
            if (result != gfx_result::success) break;
            if (!unfilter(filter, row, up, pass_row, bpp)) {
                result = gfx_result::invalid_format;
                break;
            }
            if (y >= wanted.y1 && y <= wanted.y2) {
                const uint8_t* out = row + size_t(wanted.x1) * channels;
                if (!direct) {
                    uint8_t* const line = m_interlaced ? made + size_t(y - wanted.y1) * size_t(out_row) : made;
                    uint32_t i = wanted.x1 <= x0 ? 0 : (uint32_t(wanted.x1) - x0 + dx - 1) / dx;
                    for (uint32_t x = x0 + i * dx; x <= wanted.x2; x += dx, ++i) convert_pixel(row, i, line + size_t(x - wanted.x1) * channels);
                    out = made;
                }
                if (!m_interlaced) result = sink.block(image_block{rect16(wanted.x1, uint16_t(y), wanted.x2, uint16_t(y)), out, size_t(out_row), format()});
            }
            uint8_t* const t = up;
            up = row;
            row = t;
        }
    }
    if (m_interlaced && result == gfx_result::success) result = sink.block(image_block{wanted, made, size_t(out_row), format()});
    if (result == gfx_result::invalid_format && !r.in.ok()) result = gfx_result::io_error;  // it was cut short
    r.~run();
    m_alloc->deallocate(m_alloc->state, memory, size);
    return result;
}
}  // namespace gfx
