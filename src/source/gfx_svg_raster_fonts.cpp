#include <gfx_svg_image.hpp>
#include <gfx_vlw_font.hpp>
#include <gfx_win_font.hpp>
// (a file of its own: naming fallback_font(font) or enable_embedded_raster_fonts() is what links it)
namespace gfx {
namespace {
// A glyph's picture. It's rendered as it's placed, at the size it comes to on the destination,
// so the font does the resizing. Only what's turned or stretched is sampled.
class glyph_mask final : public vector_mask {
    const helpers::svg_glyph& m_glyph;
    allocator& m_alloc;
    uint8_t* m_bits;
    size_t m_bytes, m_stride;
    size16 m_size;
    unsigned m_depth;
    helpers::paint_mapper m_map;
    bool m_still;  // on whole pixels
    int32_t m_x, m_y;

    // its coverage; none outside it
    uint32_t at(int32_t x, int32_t y) const {
        if (x < 0 || y < 0 || x >= m_size.width || y >= m_size.height) return 0;
        return helpers::coverage_at(m_bits + size_t(y) * m_stride, int(x), m_depth);
    }
    void release() {
        if (m_bits != nullptr) deallocate_array(m_alloc, m_bits, m_bytes);
        m_bits = nullptr;
    }

   public:
    glyph_mask(const helpers::svg_glyph& glyph, allocator& alloc)
        : m_glyph(glyph), m_alloc(alloc), m_bits(nullptr), m_bytes(0), m_stride(0), m_size(), m_depth(8), m_map(), m_still(false), m_x(0), m_y(0) {}
    glyph_mask(const glyph_mask&) = delete;
    glyph_mask& operator=(const glyph_mask&) = delete;
    ~glyph_mask() { release(); }
    gfx_result place(const matrix& xform, srect16* out_area) override {
        const font& f = *m_glyph.from;
        release();
        // how tall it comes out: its size along the way that's down, 24.8
        const int64_t c = xform.c.raw, d = xform.d.raw;
        const int64_t down = int64_t(math::isqrt(uint64_t(c * c + d * d)));
        const int64_t tall = (down * m_glyph.size + 32768) >> 16;
        if (tall < 64) return gfx_result::success;  // (a quarter of a pixel)
        int32_t size = int32_t(tall < 256 ? 256 : tall > 65536 ? 65536 : tall);
        // one of its own, if that's as good as the same
        for (size_t i = 0, n = f.sizes(); i < n; ++i) {
            const int32_t one = f.size_at(i).raw;
            if ((math::abs)(one - size) * 32 <= one) {
                size = one;
                break;
            }
        }
        font_glyph g;
        gfx_result r = f.glyph(fixed24_8::from_raw(size), m_glyph.codepoint, 0, &g);
        if (r != gfx_result::success || g.dimensions.width == 0 || g.dimensions.height == 0) return r;
        m_size = g.dimensions;
        m_depth = g.depth;
        m_stride = helpers::coverage_stride(m_size.width, m_depth);
        m_bytes = m_stride * m_size.height;
        m_bits = allocate_array<uint8_t>(m_alloc, m_bytes);
        if (m_bits == nullptr) return gfx_result::out_of_memory;
        r = f.render(g, m_size.bounds(), m_bits, m_stride);
        if (r != gfx_result::success) return r;
        // the picture's pixels to the destination's (in 64 bits: xform can be a small scale, and
        // this a large one)
        const int64_t each = (int64_t(m_glyph.size) << 24) / g.size.raw;  // a pixel of it in the shape's coordinates, 24 fraction bits
        auto term = [&](int32_t t) { return int32_t((int64_t(t) * each + (int64_t(1) << 23)) >> 24); };
        auto pen = [&](int32_t p, int32_t q, int32_t more) { return int32_t((int64_t(p) * m_glyph.x + int64_t(q) * m_glyph.y + 128) >> 8) + more; };
        const int32_t a = term(xform.a.raw), b = term(xform.b.raw), cc = term(xform.c.raw), dd = term(xform.d.raw);
        const int32_t ox = g.offset.x, oy = g.offset.y, w = m_size.width, h = m_size.height;
        const int32_t e = int32_t(int64_t(a) * ox + int64_t(cc) * oy) + pen(xform.a.raw, xform.c.raw, xform.e.raw), ff = int32_t(int64_t(b) * ox + int64_t(dd) * oy) + pen(xform.b.raw, xform.d.raw, xform.f.raw);
        const int32_t most = w > h ? w : h, slack = 24576 / most;
        const bool upright = (math::abs)(b) <= slack && (math::abs)(cc) <= slack;
        m_still = upright && (math::abs)(a - 65536) <= 2048 && (math::abs)(dd - 65536) <= 2048;
        if (m_still) {
            // the pen on a whole pixel, as draw::text() has it
            m_x = ((pen(xform.a.raw, xform.c.raw, xform.e.raw) + 32768) >> 16) + ox;
            m_y = ((pen(xform.b.raw, xform.d.raw, xform.f.raw) + 32768) >> 16) + oy;
            *out_area = srect16(helpers::coord_pixel(m_x * 256), helpers::coord_pixel(m_y * 256), helpers::coord_pixel((m_x + w - 1) * 256), helpers::coord_pixel((m_y + h - 1) * 256));
            return gfx_result::success;
        }
        const matrix all = matrix::from_raw(a, b, cc, dd, e, ff);
        matrix inverse;
        if (!matrix::invert(all, &inverse)) return gfx_result::success;
        m_map.set(inverse);
        // (sampling reaches half a pixel past its edges)
        const helpers::raster_xform x(all);
        int32_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        for (int i = 0; i < 4; ++i) {
            int32_t u, v;
            x.map((i & 1) != 0 ? w * 256 + 128 : -128, (i & 2) != 0 ? h * 256 + 128 : -128, &u, &v);
            if (i == 0 || u < x1) x1 = u;
            if (i == 0 || u > x2) x2 = u;
            if (i == 0 || v < y1) y1 = v;
            if (i == 0 || v > y2) y2 = v;
        }
        *out_area = srect16(helpers::coord_pixel(x1), helpers::coord_pixel(y1), helpers::coord_pixel(x2), helpers::coord_pixel(y2));
        return gfx_result::success;
    }
    void apply(int x, int y, int count, uint8_t* cov) const override {
        if (m_still) {
            for (int i = 0; i < count; ++i) cov[i] = uint8_t(helpers::div255(at(int32_t(x) + i - m_x, int32_t(y) - m_y) * cov[i]));
            return;
        }
        int32_t u, v;
        m_map.at(x, y, &u, &v);
        for (int i = 0; i < count; ++i, u += m_map.a, v += m_map.b) {
            const int32_t uu = u - 32768, vv = v - 32768, x0 = uu >> 16, y0 = vv >> 16;
            const uint32_t fx = (uint32_t(uu) >> 8) & 0xFFu, fy = (uint32_t(vv) >> 8) & 0xFFu;
            const uint32_t top = at(x0, y0) * (256u - fx) + at(x0 + 1, y0) * fx, bottom = at(x0, y0 + 1) * (256u - fx) + at(x0 + 1, y0 + 1) * fx;
            cov[i] = uint8_t(helpers::div255(((top * (256u - fy) + bottom * fy + 32768u) >> 16) * cov[i]));
        }
    }
};
gfx_result draw_glyph(const helpers::svg_glyph& glyph, vector_image_sink& sink, const vector_paint& paint, allocator& scratch) {
    glyph_mask mask(glyph, scratch);
    return sink.mask(mask, paint);
}

// an embedded one
struct held final {
    union either {
        win_font_decoder win;
        vlw_font_decoder vlw;
        either() {}
        ~either() {}
    } decoder;
    union room {
        raster_font font;
        room() {}
        ~room() {}
    } text;
    bool is_win;
};
void close_font(const helpers::svg_font& font, allocator& alloc) {
    held* const h = static_cast<held*>(font.held);
    if (h->is_win) h->decoder.win.~win_font_decoder(); else h->decoder.vlw.~vlw_font_decoder();
    h->~held();
    alloc.deallocate(alloc.state, h, sizeof(held));
}
bool open_font(stream& in, allocator& alloc, helpers::svg_font* out_font, gfx_result* out_result) {
    const font_format format = detect_font(in);
    if (format != font_format::win && format != font_format::vlw) return false;
    void* const m = alloc.allocate(alloc.state, sizeof(held), alignof(held));
    if (m == nullptr) {
        *out_result = gfx_result::out_of_memory;
        return false;
    }
    held& h = *new (helpers::place{m}) held();
    h.is_win = format == font_format::win;
    raster_font_decoder* d;
    if (h.is_win) d = new (helpers::place{&h.decoder.win}) win_font_decoder(in, nullptr, alloc); else d = new (helpers::place{&h.decoder.vlw}) vlw_font_decoder(in, alloc);
    *out_result = d->initialize();
    const helpers::svg_font font{nullptr, &h.text.font, draw_glyph, &h};
    if (*out_result != gfx_result::success) {
        close_font(font, alloc);
        return false;
    }
    new (helpers::place{&h.text.font}) raster_font(*d);
    *out_font = font;
    return true;
}
const helpers::svg_fonts k_fonts = {open_font, close_font};
}  // namespace
void svg_image_decoder::fallback_font(const font& value) {
    // (one with outlines is better drawn from them)
    if (value.outlines() != nullptr) {
        fallback_font(value.outlines()->decoder());
    } else {
        m_fallback = helpers::svg_font{nullptr, &value, draw_glyph, nullptr};
    }
}
void svg_image_decoder::enable_embedded_raster_fonts() {
    if (m_raster_fonts == nullptr) free_embedded();
    m_raster_fonts = &k_fonts;
}
}  // namespace gfx
