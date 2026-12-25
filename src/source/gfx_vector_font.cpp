#include <gfx_vector_font.hpp>
namespace gfx {
namespace {
// sizes are held to this, so the scaling stays in 32 bits
constexpr int32_t k_max_size = 1024;
// how far a cut curve may stray, 24.8: 1/16 pixel
constexpr size_t k_scratch = 1536;
constexpr int32_t k_tolerance = 16;

// font units to pixels at a size. The factor has 22 fraction bits, so long
// lines don't drift.
struct unit_scale final {
    int32_t factor;
    unit_scale(const vector_font_metrics& m, int32_t size_raw) {
        const int32_t cell = int32_t(m.ascent) + m.descent;
        factor = cell <= 0 ? 0 : int32_t(math::div_shift(uint32_t(size_raw), uint32_t(cell), 14, 0x1FFFFFFFu));
    }
    // units with 8 fraction bits to pixels in 24.8
    int32_t operator()(int32_t v) const {
        // (nothing real is this far out: a damaged file's points stay in range)
        constexpr int32_t lim = helpers::geometry_limit;
        v = helpers::geometry_clamp(v, lim);
        return helpers::geometry_clamp((helpers::fx16_mul(v, factor) + 32) >> 6, lim);
    }
};
int32_t clamp_size(int32_t raw) { return raw < 256 ? 256 : raw > k_max_size * 256 ? k_max_size * 256 : raw; }

// turns a point about the pen (y downward), as text_layout turns text
void turn(rotation r, int32_t* x, int32_t* y) {
    const int32_t u = (uint8_t(r) & 4u) ? -*x : *x, v = *y;
    switch (uint8_t(r) & 3u) {
        case 0: *x = u; break;
        case 1: *x = -v; *y = u; break;
        case 2: *x = -u; *y = -v; break;
        default: *x = v; *y = -u; break;
    }
}

// a glyph's outline to lines on the destination: edges to fill, or contours
// for a stroke
struct outline_pen final : vector_outline_sink {
    const helpers::raster_sink_ref* sink;    // one of these
    const helpers::stroke_pen_ref* contour;  // is null
    unit_scale to_pixels;
    int32_t ox, oy;
    rotation turned;
    uint32_t scale;
    int32_t top, bottom;
    int32_t x, y, sx, sy;  // where it is, and where the contour started
    bool open, stopped;
    bool smooth;  // the next line carries on a curve

    outline_pen(const helpers::raster_sink_ref* sink_, const helpers::stroke_pen_ref* contour_, int32_t top_, int32_t bottom_, const unit_scale& s, int32_t ox_,
                int32_t oy_, rotation turned_, uint32_t scale_)
        : sink(sink_), contour(contour_), to_pixels(s), ox(ox_), oy(oy_), turned(turned_), scale(scale_), top(top_), bottom(bottom_), x(0), y(0), sx(0), sy(0), open(false), stopped(false),
          smooth(false) {}
    void map(int32_t* px, int32_t* py) const {
        *px = to_pixels(*px);
        *py = -to_pixels(*py);
        if (turned != rotation::none) turn(turned, px, py);
        *px += ox;
        *py += oy;
    }
    // for the curve cutters
    bool outside(int32_t lo, int32_t hi) const { return hi < top || lo > bottom; }
    bool skip(int32_t nx, int32_t ny) {
        if (contour != nullptr) {
            smooth = false;
            return to(nx, ny);
        }
        x = nx;
        y = ny;
        return true;
    }
    bool to(int32_t nx, int32_t ny) {
        const int32_t px = x, py = y;
        x = nx;
        y = ny;
        if (contour != nullptr) {
            if (nx == px && ny == py) return true;
            if (!contour->to(nx, ny, smooth)) stopped = true;
            smooth = true;
            return !stopped;
        }
        if ((py < top && ny < top) || (py > bottom && ny > bottom)) return true;
        if (!sink->line(px, py, nx, ny)) stopped = true;
        return !stopped;
    }
    bool close() {
        const bool was = open;
        open = false;
        if (was && contour != nullptr) {
            if (!contour->end(true)) stopped = true;
            return !stopped;
        }
        return !was || (x == sx && y == sy) || to(sx, sy);
    }
    bool move(int32_t nx, int32_t ny) override {
        if (!close()) return false;
        map(&nx, &ny);
        x = sx = nx;
        y = sy = ny;
        open = true;
        if (contour != nullptr && !contour->begin(x, y)) stopped = true;
        return !stopped;
    }
    bool line(int32_t nx, int32_t ny) override {
        map(&nx, &ny);
        smooth = false;
        return to(nx, ny);
    }
    bool quad(int32_t x1, int32_t y1, int32_t nx, int32_t ny) override {
        map(&x1, &y1);
        map(&nx, &ny);
        smooth = false;
        return helpers::curve_quad(*this, x1, y1, nx, ny, k_tolerance, scale);
    }
    bool cubic(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t nx, int32_t ny) override {
        map(&x1, &y1);
        map(&x2, &y2);
        map(&nx, &ny);
        smooth = false;
        return helpers::curve_cubic(*this, x1, y1, x2, y2, nx, ny, k_tolerance, scale);
    }
};

// coverage into packed rows
struct coverage_writer final {
    uint8_t* out;
    size_t stride;
    const rect16& window;
    unsigned depth;
    gfx_result cover(int x, int y, int len, const uint8_t* cov) {
        uint8_t* const row = out + size_t(y - window.y1) * stride;
        x -= window.x1;
        if (depth == 8) {
            memcpy(row + x, cov, size_t(len));
        } else {
            for (int i = 0; i < len; ++i) helpers::coverage_put(row, x + i, depth, cov[i]);
        }
        return gfx_result::success;
    }
    gfx_result solid(int x, int y, int len, uint8_t a) {
        uint8_t* const row = out + size_t(y - window.y1) * stride;
        x -= window.x1;
        if (depth == 8) {
            memset(row + x, a, size_t(len));
        } else {
            for (int i = 0; i < len; ++i) helpers::coverage_put(row, x + i, depth, a);
        }
        return gfx_result::success;
    }
};
int16_t clamp16(int32_t v) { return int16_t(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
}  // namespace

// ---- vector_font ----

fixed24_8 vector_font::em_size(coord pixels) const {
    const vector_font_metrics m = m_decoder->metrics();
    const int32_t cell = int32_t(m.ascent) + m.descent;
    if (m.units_per_em == 0 || cell <= 0) return fixed24_8::from_raw(pixels.raw);
    // (sizes stop at 1024 pixels, so there's room for two more bits to round by)
    const int32_t p = clamp_size(pixels.raw);
    const uint32_t ratio = math::div_shift(uint32_t(cell), m.units_per_em, 16, 0x3FFFFFFu);
    return fixed24_8::from_raw((helpers::fx16_mul(int32_t(ratio), p * 4) + 2) >> 2);
}
gfx_result vector_font::metrics(fixed24_8 size, font_metrics* out_metrics) const {
    if (out_metrics == nullptr) return gfx_result::invalid_argument;
    if (!m_decoder->initialized()) return gfx_result::invalid_state;
    const vector_font_metrics m = m_decoder->metrics();
    size.raw = clamp_size(size.raw);
    const unit_scale s(m, size.raw);
    out_metrics->ascent = fixed24_8::from_raw(s(int32_t(m.ascent) * 256));
    out_metrics->descent = size - out_metrics->ascent;
    out_metrics->line_advance = size + fixed24_8::from_raw(s(int32_t(m.line_gap) * 256));
    out_metrics->monospace = m.monospace;
    return gfx_result::success;
}
gfx_result vector_font::glyph(fixed24_8 size, int32_t codepoint, int32_t next_codepoint, font_glyph* out_glyph) const {
    if (out_glyph == nullptr) return gfx_result::invalid_argument;
    if (!m_decoder->initialized()) return gfx_result::invalid_state;
    const vector_font_metrics m = m_decoder->metrics();
    const uint32_t index = m_decoder->index(codepoint);
    vector_glyph g;
    const gfx_result r = m_decoder->glyph(index, &g);
    if (r != gfx_result::success) return r;
    size.raw = clamp_size(size.raw);
    const unit_scale s(m, size.raw);
    // the whole pixels it touches with the pen on a whole pixel
    const int32_t x1 = s(int32_t(g.x_min) * 256) >> 8, x2 = (s(int32_t(g.x_max) * 256) + 255) >> 8;
    const int32_t y1 = (-s(int32_t(g.y_max) * 256)) >> 8, y2 = (-s(int32_t(g.y_min) * 256) + 255) >> 8;
    // (a box this big is a damaged file's)
    const bool blank = g.x_max <= g.x_min || g.y_max <= g.y_min || x2 - x1 > 8 * k_max_size || y2 - y1 > 8 * k_max_size;
    out_glyph->dimensions = blank ? size16(0, 0) : size16(uint16_t(x2 - x1), uint16_t(y2 - y1));
    out_glyph->offset = blank ? spoint16(0, 0) : spoint16(clamp16(x1), clamp16(y1));
    out_glyph->advance = fixed24_8::from_raw(s(g.advance * 256));
    out_glyph->size = size;
    out_glyph->depth = uint8_t(m_depth);
    out_glyph->table = 0;
    out_glyph->source = raster_glyph{size16(0, 0), spoint16(0, 0), 0, index};
    if (next_codepoint != 0) out_glyph->advance += kern(*out_glyph, next_codepoint);
    return gfx_result::success;
}
fixed24_8 vector_font::kern(const font_glyph& glyph, int32_t next_codepoint) const {
    const vector_font_metrics m = m_decoder->metrics();
    if (!m.kerning) return fixed24_8();
    return fixed24_8::from_raw(unit_scale(m, glyph.size.raw)(m_decoder->kern(glyph.source.data, m_decoder->index(next_codepoint)) * 256));
}
gfx_result vector_font::render(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const {
    return render_in(glyph, window, out_rows, stride, m_scratch);
}
gfx_result vector_font::render(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride, draw_cache& scratch) const {
    return render_in(glyph, window, out_rows, stride, m_scratch != nullptr ? m_scratch : &scratch);
}
gfx_result vector_font::render_in(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride, draw_cache* scratch) const {
    if (out_rows == nullptr || window.x2 >= glyph.dimensions.width || window.y2 >= glyph.dimensions.height) return gfx_result::invalid_argument;
    const size_t n = helpers::coverage_stride(size_t(window.x2) - window.x1 + 1, glyph.depth);
    for (size_t y = 0; y <= size_t(window.y2) - window.y1; ++y) memset(out_rows + y * stride, 0, n);
    const glyph_edges e(*this, glyph, spoint16(int16_t(-glyph.offset.x), int16_t(-glyph.offset.y)));
    coverage_writer w{out_rows, stride, window, glyph.depth};
    // enough to begin with for most glyphs' lines, so the outline is read once
    if (scratch != nullptr && scratch->can_grow()) (void)scratch->reserve(k_scratch);
    return helpers::rasterize(e, fill_rule::non_zero, srect16(window), scratch, w);
}

// ---- glyph_edges ----

glyph_edges::glyph_edges(const vector_font& f, const font_glyph& glyph, const coord_point& pen, rotation turned)
    : m_font(&f), m_index(glyph.source.data), m_x(pen.x.raw), m_y(pen.y.raw), m_size(glyph.size.raw), m_scale(65536), m_bounds(0, 0, -1, -1), m_turned(turned) {
    if (glyph.dimensions.width == 0 || glyph.dimensions.height == 0) return;
    // its picture's corners, turned about the pen
    int32_t x1 = int32_t(glyph.offset.x) * 256, y1 = int32_t(glyph.offset.y) * 256;
    int32_t x2 = x1 + int32_t(glyph.dimensions.width) * 256, y2 = y1 + int32_t(glyph.dimensions.height) * 256;
    turn(turned, &x1, &y1);
    turn(turned, &x2, &y2);
    const int32_t l = (x1 < x2 ? x1 : x2) + m_x, r = (x1 < x2 ? x2 : x1) + m_x, t = (y1 < y2 ? y1 : y2) + m_y, b = (y1 < y2 ? y2 : y1) + m_y;
    m_bounds = srect16(clamp16(l >> 8), clamp16(t >> 8), clamp16((r - 1) >> 8), clamp16((b - 1) >> 8));
}
void glyph_edges::walk(const helpers::raster_sink_ref* sink, const helpers::stroke_pen_ref* contour, int32_t top, int32_t bottom) const {
    const vector_font_decoder& d = m_font->decoder();
    outline_pen pen(sink, contour, top, bottom, unit_scale(d.metrics(), m_size), m_x, m_y, m_turned, m_scale);
    // (a file that fails partway leaves the outline closed where it stopped)
    (void)d.decode(m_index, pen);
    if (!pen.stopped) (void)pen.close();
}

// ---- text_edges ----

namespace {
struct bounds_state final {
    const vector_font* f;
    srect16 area;
    bool any;
    static gfx_result add(const text_glyph& g, void* state) {
        bounds_state& s = *static_cast<bounds_state*>(state);
        srect16 b;
        if (!glyph_edges(*s.f, g.glyph, g.pen, g.turned).bounds(&b)) return gfx_result::success;
        if (!s.any) s.area = b;
        s.any = true;
        if (b.x1 < s.area.x1) s.area.x1 = b.x1;
        if (b.y1 < s.area.y1) s.area.y1 = b.y1;
        if (b.x2 > s.area.x2) s.area.x2 = b.x2;
        if (b.y2 > s.area.y2) s.area.y2 = b.y2;
        return gfx_result::success;
    }
};
struct walk_state final {
    const vector_font* f;
    // where the lines go, noting when it has had enough
    const helpers::raster_sink_ref* sink;
    const helpers::stroke_pen_ref* contour;
    uint32_t scale;
    int32_t top, bottom;
    bool stopped;
    static bool line(void* ctx, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
        walk_state& s = *static_cast<walk_state*>(ctx);
        if (!s.sink->line(x0, y0, x1, y1)) s.stopped = true;
        return !s.stopped;
    }
    static gfx_result add(const text_glyph& g, void* state) {
        walk_state& s = *static_cast<walk_state*>(state);
        glyph_edges e(*s.f, g.glyph, g.pen, g.turned);
        srect16 b;
        // a glyph that isn't in the band isn't read
        if (!e.bounds(&b) || (int32_t(b.y2) + 1) * 256 < s.top || int32_t(b.y1) * 256 > s.bottom) return gfx_result::success;
        e.scale_steps(s.scale);
        if (s.contour != nullptr) {
            e.contours(*s.contour, s.top, s.bottom);
        } else {
            helpers::raster_sink_ref r{&s, &walk_state::line, s.top, s.bottom};
            e.edges(r);
        }
        return s.stopped ? gfx_result::canceled : gfx_result::success;
    }
};
}  // namespace
text_edges::text_edges(const srect16& bounds, const text_info& info, const text_layout& layout)
    : m_info(info), m_layout(&layout), m_rect(bounds), m_bounds(), m_scale(65536), m_status(gfx_result::success), m_any(false) {
    if (info.text_font == nullptr) {
        m_status = gfx_result::invalid_argument;
        return;
    }
    bounds_state s{info.text_font->outlines(), srect16(), false};
    if (s.f == nullptr) {
        m_status = gfx_result::not_supported;
        return;
    }
    m_status = layout.layout(info, bounds, &bounds_state::add, &s);
    m_bounds = s.area;
    m_any = s.any && m_status == gfx_result::success;
}
void text_edges::walk(const helpers::raster_sink_ref* sink, const helpers::stroke_pen_ref* contour, int32_t top, int32_t bottom) const {
    if (!m_any) return;
    walk_state s{m_info.text_font->outlines(), sink, contour, m_scale, top, bottom, false};
    (void)m_layout->layout(m_info, m_rect, &walk_state::add, &s);
}
}  // namespace gfx
