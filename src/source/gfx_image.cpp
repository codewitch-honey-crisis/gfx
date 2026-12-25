#include <string.h>

#include <gfx_image.hpp>
namespace gfx {
image_format detect_image(stream& source) {
    uint8_t b[64];
    if (!source.caps().read || !source.caps().seek || source.seek(0) != 0) return image_format::unknown;
    const size_t n = source.read(b, sizeof(b));
    (void)source.seek(0);
    if (n >= 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G' && b[4] == 0x0D && b[5] == 0x0A && b[6] == 0x1A && b[7] == 0x0A) return image_format::png;
    if (n >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return image_format::jpg;
    if (n >= 2 && b[0] == 0x72 && b[1] == 0x56) return image_format::tvg;
    // markup: an <svg element (or a prolog, comment or doctype before it)
    size_t i = n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF ? 3 : 0;
    while (i < n && (b[i] == ' ' || (b[i] >= 9 && b[i] <= 13))) ++i;
    if (i + 4 <= n && b[i] == '<') {
        if (b[i + 1] == '?' && b[i + 2] == 'x' && b[i + 3] == 'm') return image_format::svg;
        if (b[i + 1] == '!' && (b[i + 2] == '-' || b[i + 2] == 'D')) return image_format::svg;
        if (b[i + 1] == 's' && b[i + 2] == 'v' && b[i + 3] == 'g') return image_format::svg;
    }
    return image_format::unknown;
}

namespace {
// One direction of a resize: which source pixels an output pixel takes, and
// how much of each.
struct axis final {
    enum kind : uint8_t { same, nearest, area, linear };
    uint32_t in, out;
    uint32_t step;   // linear: source pixels to an output pixel, 16.16
    uint32_t scale;  // area: what turns a sum into an average
    uint8_t shift;   // area: weights are in units of 1 / (in << shift)
    kind how;
    axis() : in(1), out(1), step(0), scale(0), shift(0), how(same) {}
    axis(uint32_t in_, uint32_t out_, bool hard) : in(in_), out(out_), step(0), scale(0), shift(0), how(same) {
        if (in == out) return;
        if (hard) {
            how = nearest;
        } else if (out < in) {
            how = area;
            // scaled so a pixel's weights come to 2^15..2^16: a sum is under
            // 2^24, and dividing it takes one 32-bit multiply
            while ((in << shift) < 32768u) ++shift;
            scale = ((uint32_t(1) << 29) + (in << shift) / 2) / (in << shift);
        } else {
            how = linear;
            step = (in << 16) / out;
        }
    }
    GFX_FORCE_INLINE uint8_t average(uint32_t sum) const {
        const uint32_t v = ((sum >> 6) * scale + (uint32_t(1) << 22)) >> 23;
        return uint8_t(v > 255 ? 255 : v);
    }
    uint32_t nearest_at(uint32_t j) const { return (2 * j + 1) * in / (2 * out); }
    // linear: the first of the two source pixels, and how far to the next (0..255)
    uint32_t linear_at(uint32_t j, uint32_t* fraction) const {
        const int32_t u = int32_t(j * step + step / 2) - 32768;
        *fraction = 0;
        if (u < 0) return 0;
        const uint32_t i = uint32_t(u) >> 16;
        if (i + 1 >= in) return in - 1;
        *fraction = (uint32_t(u) >> 8) & 255u;
        return i;
    }
    uint32_t first(uint32_t j) const {
        uint32_t f;
        return how == same ? j : how == nearest ? nearest_at(j) : how == area ? j * in / out : linear_at(j, &f);
    }
    uint32_t last(uint32_t j) const {
        uint32_t f;
        if (how == area) return ((j + 1) * in - 1) / out;
        if (how != linear) return first(j);
        const uint32_t i = linear_at(j, &f);
        return f != 0 ? i + 1 : i;
    }
};

// Resizes a picture as its pieces arrive. Pieces side by side are gathered into
// whole rows; each row is resized across, and rows are then combined down.
class resizer final : public raster_image_sink {
    raster_image_sink& m_to;
    axis m_x, m_y;
    rect16 m_from, m_window;
    allocator& m_alloc;
    uint8_t* m_memory;
    size_t m_size;
    uint8_t* m_band;  // the rows being gathered
    uint8_t* m_row;   // the last row, resized across
    uint8_t* m_before;  // linear: the one before it. Otherwise the row going out
    uint32_t* m_sums;  // area: what the row being made has so far
    uint32_t m_next;   // the next row to go out
    pixel_format m_pixels;

    size_t channels() const { return size_t(m_pixels); }

    // a row resized across. s: the pixel at m_from.x1. (Compiled for each count
    // of channels: this is where a resize spends its time)
    void across(const uint8_t* s) {
        if (m_pixels == pixel_format::rgb888) across_as<3>(s);
        else if (m_pixels == pixel_format::rgba8888) across_as<4>(s);
        else across_as<1>(s);
    }
    template <size_t n>
    void across_as(const uint8_t* s) {
        constexpr bool alpha = n == 4;
        uint8_t* d = m_row;
        if (m_x.how == axis::area) {
            const uint32_t whole = m_x.out << m_x.shift;
            uint32_t at = uint32_t(m_from.x1) * m_x.out;
            uint32_t edge = uint32_t(m_window.x1) * m_x.in;
            for (uint32_t j = m_window.x1; j <= m_window.x2; ++j, d += n) {
                const uint32_t start = edge;
                edge += m_x.in;
                uint32_t sum[4] = {0, 0, 0, 0};
                // (n == 4, not alpha: MSVC won't read a constexpr local of the function in here)
                auto add = [&](uint32_t w) {
                    if constexpr (n == 4) w = (w * s[3] + 127) / 255;  // (colors weigh what their alpha says)
                    sum[0] += w * s[0];
                    if constexpr (n >= 3) {
                        sum[1] += w * s[1];
                        sum[2] += w * s[2];
                        if constexpr (n == 4) sum[3] += w * 255u;
                    }
                };
                // the end of one it shares with the pixel before, those that
                // are all its own, and the start of one it shares with the next
                uint32_t past = at + m_x.out;
                if (at < start) {
                    add((past - start) << m_x.shift);  // (it can't reach past this one: they're no wider)
                    at = past;
                    s += n;
                }
                for (past = at + m_x.out; past <= edge; at = past, past += m_x.out, s += n) add(whole);
                if (at < edge) add((edge - at) << m_x.shift);
                for (size_t k = 0; k < n; ++k) d[k] = m_x.average(sum[k]);
            }
            return;
        }
        for (uint32_t j = m_window.x1; j <= m_window.x2; ++j, d += n) {
            uint32_t f = 0;
            const uint32_t i = m_x.how == axis::linear ? m_x.linear_at(j, &f) : m_x.first(j);
            const uint8_t* const a = s + size_t(i - m_from.x1) * n;
            const uint8_t* const b = f != 0 ? a + n : a;
            if constexpr (alpha) {
                const uint32_t wa = (256 - f) * a[3], wb = f * b[3];
                for (int k = 0; k < 3; ++k) d[k] = uint8_t(((wa * a[k] + wb * b[k]) / 255 + 128) >> 8);
                d[3] = uint8_t((wa + wb + 128) >> 8);
            } else {
                for (size_t k = 0; k < n; ++k) d[k] = uint8_t((a[k] * (256 - f) + b[k] * f + 128) >> 8);
            }
        }
    }
    // a finished row (its colors have their alpha multiplied in: take it out)
    gfx_result out(uint8_t* row) {
        if (m_pixels == pixel_format::rgba8888) {
            uint8_t* p = row;
            for (uint32_t j = m_window.x1; j <= m_window.x2; ++j, p += 4) {
                const uint32_t a = p[3];
                if (a == 255 || a == 0) continue;
                for (int k = 0; k < 3; ++k) {
                    const uint32_t v = (p[k] * 255u + a / 2) / a;
                    p[k] = uint8_t(v > 255 ? 255 : v);
                }
            }
        }
        const uint16_t y = uint16_t(m_next++);
        return m_to.block(image_block{rect16(m_window.x1, y, m_window.x2, y), row, row_bytes(), m_pixels});
    }
    size_t row_bytes() const { return size_t(m_window.width()) * channels(); }
    gfx_result row(uint32_t i, const uint8_t* s) {
        const size_t bytes = row_bytes();
        if (m_y.how == axis::linear) {
            uint8_t* const t = m_before;
            m_before = m_row;
            m_row = t;
        }
        across(s);
        gfx_result r = gfx_result::success;
        if (m_y.how == axis::area) {
            uint32_t at = i * m_y.out;
            const uint32_t past = at + m_y.out;
            while (at < past && m_next <= m_window.y2) {
                const uint32_t start = m_next * m_y.in, edge = start + m_y.in;
                if (at < start) at = start;
                if (at >= past) break;
                const uint32_t w = ((past < edge ? past : edge) - at) << m_y.shift;
                for (size_t k = 0; k < bytes; ++k) m_sums[k] += w * m_row[k];
                if (past < edge) break;
                at = edge;
                for (size_t k = 0; k < bytes; ++k) {
                    m_before[k] = m_y.average(m_sums[k]);
                    m_sums[k] = 0;
                }
                r = out(m_before);
                if (r != gfx_result::success) return r;
            }
            return r;
        }
        uint8_t* const made = m_y.how == axis::linear ? reinterpret_cast<uint8_t*>(m_sums) : m_before;
        while (m_next <= m_window.y2 && m_y.last(m_next) <= i) {
            uint32_t f = 0;
            const uint32_t from = m_y.how == axis::linear ? m_y.linear_at(m_next, &f) : i;
            if (f == 0) {
                memcpy(made, from == i ? m_row : m_before, bytes);
            } else {
                for (size_t k = 0; k < bytes; ++k) made[k] = uint8_t((m_before[k] * (256 - f) + m_row[k] * f + 128) >> 8);
            }
            r = out(made);
            if (r != gfx_result::success) return r;
        }
        return r;
    }

   public:
    resizer(raster_image_sink& to, size16 in, size16 size, const rect16& window, bool hard, pixel_format pixels, allocator& alloc)
        : m_to(to), m_x(in.width, size.width, hard), m_y(in.height, size.height, hard), m_from(), m_window(window), m_alloc(alloc), m_memory(nullptr), m_size(0),
          m_band(nullptr), m_row(nullptr), m_before(nullptr), m_sums(nullptr), m_next(window.y1), m_pixels(pixels) {
        m_from = rect16(uint16_t(m_x.first(window.x1)), uint16_t(m_y.first(window.y1)), uint16_t(m_x.last(window.x2)), uint16_t(m_y.last(window.y2)));
    }
    resizer(const resizer&) = delete;
    resizer& operator=(const resizer&) = delete;
    ~resizer() {
        if (m_memory != nullptr) m_alloc.deallocate(m_alloc.state, m_memory, m_size);
    }
    // the part of the source it needs
    const rect16& from() const { return m_from; }
    bool reserve(uint16_t band_height) {
        const uint32_t row = uint32_t(row_bytes()), sums = m_y.how == axis::area ? row * 4 : m_y.how == axis::linear ? (row + 3) & ~uint32_t(3) : 0;
        const uint32_t band = uint32_t(m_from.width()) * uint32_t(channels()) * band_height;
        const uint32_t total = sums + row * 2 + band;
        m_size = size_t(total);
        if (m_size != total) return false;
        m_memory = static_cast<uint8_t*>(m_alloc.allocate(m_alloc.state, m_size, alignof(uint32_t)));
        if (m_memory == nullptr) return false;
        m_sums = reinterpret_cast<uint32_t*>(m_memory);
        m_row = m_memory + size_t(sums);
        m_before = m_row + size_t(row);
        m_band = m_before + size_t(row);
        memset(m_memory, 0, size_t(sums));
        return true;
    }
    gfx_result block(const image_block& b) override {
        const rect16 c = b.bounds.crop(m_from);
        const size_t n = channels(), stride = size_t(m_from.width()) * n;
        const uint8_t* s = b.data + size_t(c.y1 - b.bounds.y1) * b.stride + size_t(c.x1 - b.bounds.x1) * n;
        const bool whole = c.x1 == m_from.x1 && c.x2 == m_from.x2;
        if (!whole) {
            uint8_t* d = m_band + size_t(c.x1 - m_from.x1) * n;
            for (uint32_t y = c.y1; y <= c.y2; ++y, s += b.stride, d += stride) memcpy(d, s, size_t(c.width()) * n);
            if (c.x2 != m_from.x2) return gfx_result::success;
            s = m_band;
        }
        for (uint32_t y = c.y1; y <= c.y2; ++y, s += whole ? b.stride : stride) {
            const gfx_result r = row(y, s);
            if (r != gfx_result::success) return r;
        }
        return gfx_result::success;
    }
};
size16 halved(size16 size, unsigned times) {
    const uint32_t up = (uint32_t(1) << times) - 1u;
    return size16(uint16_t((size.width + up) >> times), uint16_t((size.height + up) >> times));
}
// how many times the decoder should halve the picture on the way to size: as
// many as leave enough pixels, and don't stretch it. (Halving rounds up: 36
// pixels halved three times are 5, which stand for 40. A 64th can't be seen)
unsigned choose(const raster_image_decoder& d, size16 size, resample_mode how) {
    if (how == resample_mode::nearest) return 0;
    unsigned n = d.reductions();
    for (; n != 0; --n) {
        const size16 h = halved(d.dimensions(), n);
        const uint32_t w = d.dimensions().width, t = d.dimensions().height;
        const bool close = ((uint32_t(h.width) << n) - w) * 64u <= w && ((uint32_t(h.height) << n) - t) * 64u <= t;
        if (close && h.width >= size.width && h.height >= size.height) break;
    }
    return n;
}
}  // namespace

uint16_t raster_image::block_height(size16 size) const {
    const unsigned n = choose(*m_decoder, size, m_interpolation);
    return halved(m_decoder->dimensions(), n) == size ? m_decoder->block_height(n) : uint16_t(0);
}
gfx_result raster_image::render(size16 size, const rect16& window, raster_image_sink& sink, resample_mode how) const {
    if (!m_decoder->initialized()) return gfx_result::invalid_state;
    if (size.width == 0 || size.height == 0) return gfx_result::success;
    const rect16 w = window.normalize();
    if (!w.intersects(size.bounds())) return gfx_result::success;
    const unsigned n = choose(*m_decoder, size, how);
    const size16 from = halved(m_decoder->dimensions(), n);
    if (from == size) return m_decoder->decode(n, w.crop(size.bounds()), sink);
    // (the products of an input and an output size have to fit 32 bits)
    if (from.width > 32767 || from.height > 32767 || size.width > 32767 || size.height > 32767) return gfx_result::not_supported;
    resizer to(sink, from, size, w.crop(size.bounds()), how == resample_mode::nearest, m_decoder->format(), *m_alloc);
    if (!to.reserve(m_decoder->block_height(n))) return gfx_result::out_of_memory;
    return m_decoder->decode(n, to.from(), to);
}
}  // namespace gfx
