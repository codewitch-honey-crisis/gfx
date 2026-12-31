#include <string.h>

#include <gfx_draw_icon.hpp>
#include <gfx_draw_image.hpp>
#include <gfx_vector_image.hpp>
namespace gfx {
namespace {
using helpers::paint_rgba;
// Rasterizes a picture's shapes for one draw. It's all in the image's memory, so
// the decoder and the rasterizer have the stack to themselves.
class shape_renderer final : public vector_image_sink, private raster_image_sink {
    const helpers::shapes_draw& m_draw;
    matrix m_place;  // the shapes to the destination
    helpers::raster_xform m_x;
    draw_cache m_own;
    draw_cache* m_cache;
    paint_rgba m_px[GFX_PAINT_CHUNK];
    uint8_t m_al[GFX_PAINT_CHUNK];

    // a gradient, rendered a chunk at a time and passed on with the coverage in its alpha
    template <typename Gradient>
    struct gradient_spans final {
        helpers::gradient_context<paint_rgba, Gradient> context;
        shape_renderer& owner;
        gradient_spans(const Gradient& g, shape_renderer& o)
            : context(g, matrix::create_translate(0, 0), o.m_draw.opacity, o.m_place, o.m_cache), owner(o) {}
        gfx_result run(int x, int y, int len, const uint8_t* cov, uint32_t uniform) {
            if (context.level()) {
                // one color is all the row needs
                context.fill(x, y, 1, owner.m_px, owner.m_al);
                if (owner.m_al[0] == 0) return gfx_result::success;
                owner.m_draw.target.color(owner.m_px[0].opacity8(owner.m_al[0]));
                return cov != nullptr ? owner.m_draw.target.cover(x, y, len, cov) : owner.m_draw.target.solid(x, y, len, uint8_t(uniform));
            }
            while (len > 0) {
                const int n = len < GFX_PAINT_CHUNK ? len : GFX_PAINT_CHUNK;
                context.fill(x, y, n, owner.m_px, owner.m_al);
                if (cov != nullptr || uniform != 255) {
                    for (int i = 0; i < n; ++i) owner.m_al[i] = uint8_t(helpers::div255(uint32_t(owner.m_al[i]) * (cov != nullptr ? cov[i] : uniform)));
                }
                const gfx_result r = owner.m_draw.target.pixels(x, y, n, owner.m_px, owner.m_al);
                if (r != gfx_result::success) return r;
                x += n;
                len -= n;
                if (cov != nullptr) cov += n;
            }
            return gfx_result::success;
        }
        gfx_result cover(int x, int y, int len, const uint8_t* cov) { return run(x, y, len, cov, 255); }
        gfx_result solid(int x, int y, int len, uint8_t a) { return run(x, y, len, nullptr, a); }
    };

    // the gradient in use: a few hundred bytes the stack doesn't have to hold
    using linear_type = linear_gradient<rgba_pixel<32>>;
    using radial_type = radial_gradient<rgba_pixel<32>>;
    union spans_room {
        gradient_spans<linear_type> linear;
        gradient_spans<radial_type> radial;
        spans_room() {}
        ~spans_room() {}
    } m_spans;

    // a paint through the mask in use
    const vector_mask* m_mask;  // or null
    struct mask_spans final {
        const vector_mask& mask;
        const helpers::raster_renderer_ref& to;
        gfx_result run(int x, int y, int len, const uint8_t* cov, uint8_t uniform) {
            uint8_t a[GFX_PAINT_CHUNK];
            for (int n; len > 0; x += n, len -= n) {
                n = len < GFX_PAINT_CHUNK ? len : GFX_PAINT_CHUNK;
                if (cov != nullptr) memcpy(a, cov, size_t(n)); else memset(a, uniform, size_t(n));
                mask.apply(x, y, n, a);
                // (what's empty at either end needn't go on)
                int from = 0, end = n;
                while (from < end && a[from] == 0) ++from;
                while (end > from && a[end - 1] == 0) --end;
                const gfx_result r = from == end ? gfx_result::success : to.cover(x + from, y, end - from, a + from);
                if (r != gfx_result::success) return r;
                if (cov != nullptr) cov += n;
            }
            return gfx_result::success;
        }
        gfx_result cover(int x, int y, int len, const uint8_t* cov) { return run(x, y, len, cov, 255); }
        gfx_result solid(int x, int y, int len, uint8_t a) { return run(x, y, len, nullptr, a); }
    };
    gfx_result fill_mask(const srect16& area, const helpers::raster_renderer_ref& to) {
        mask_spans spans{*m_mask, to};
        if (m_clip_shape != nullptr) return helpers::raster_rasterize_core(*m_clip_shape, area, m_clip_rule, m_cache, helpers::make_raster_renderer(spans));
        gfx_result r = gfx_result::success;
        for (int y = area.y1; y <= area.y2 && r == gfx_result::success; ++y) r = spans.solid(area.x1, y, area.x2 - area.x1 + 1, 255);
        return r;
    }
    gfx_result rasterize(const helpers::raster_source_ref& shape, const srect16& area, fill_rule rule, const helpers::raster_renderer_ref& to) {
        if (m_mask != nullptr) return fill_mask(area, to);
        if (m_clip_shape != nullptr) {
            return helpers::raster_rasterize_clipped_core(shape, rule, *m_clip_shape, m_clip_rule, area, m_cache, to, helpers::raster_clip_side::inside);
        }
        return helpers::raster_rasterize_core(shape, area, rule, m_cache, to);
    }
    // Setting up is in functions of its own, never inlined, so what it works with isn't on
    // the stack for the drawing.
    template <typename Gradient>
    GFX_NOINLINE helpers::raster_renderer_ref begin_gradient(const Gradient& gradient, bool* out_valid) {
        gradient_spans<Gradient>& spans = *new (helpers::place{&m_spans}) gradient_spans<Gradient>(gradient, *this);
        *out_valid = spans.context.valid();
        return helpers::make_raster_renderer(spans);
    }
    template <typename Gradient>
    gfx_result draw_gradient(const helpers::raster_source_ref& shape, const srect16& area, fill_rule rule, const Gradient& gradient) {
        bool valid;
        const helpers::raster_renderer_ref to = begin_gradient(gradient, &valid);
        const gfx_result r = valid ? rasterize(shape, area, rule, to) : gfx_result::success;
        reinterpret_cast<gradient_spans<Gradient>*>(&m_spans)->~gradient_spans<Gradient>();
        return r;
    }
    // a shape's lines, no finer than they'll show: a picture drawn small has small ones
    geometry::view_type lines_of(const geometry& shape) const {
        geometry::view_type v = shape.view();
        const uint32_t scale = m_x.max_scale();
        if (scale != 0 && scale < 65536u) {
            const uint32_t t = uint32_t(shape.tolerance_raw()), most = 0x7FFFFFFFu;
            v.tolerance_raw(int32_t(math::div_shift(t, scale, 16, most)));
        }
        return v;
    }
    // the shape in use, moved to the destination
    using fill_edges_type = transformed_edges<geometry::view_type, helpers::raster_xform>;
    using line_edges_type = transformed_edges<stroke_edges<geometry::view_type>, helpers::raster_xform>;
    union edges_room {
        fill_edges_type fill;
        line_edges_type line;
        edges_room() {}
        ~edges_room() {}
    } m_edges;
    // The clip: what the draw has, and the picture's own. There's room for one shape.
    union clip_room {
        fill_edges_type shape;
        clip_room() {}
        ~clip_room() {}
    } m_clip_edges;
    helpers::raster_source_ref m_own_clip;
    const helpers::raster_source_ref* m_clip_shape;  // or null
    fill_rule m_clip_rule;
    srect16 m_area;
    bool m_hidden;  // there's nothing in it
    // whether a shape is an upright rectangle: two upright lines as tall as it is, and level ones
    struct box_finder final {
        int32_t x[2], y1, y2;
        int count;
        bool box;
        bool line(int32_t ax, int32_t ay, int32_t bx, int32_t by) {
            if (ay == by) return true;
            const int32_t top = ay < by ? ay : by, bottom = ay < by ? by : ay;
            if (ax != bx || count == 2 || (count == 1 && (top != y1 || bottom != y2))) return box = false;
            x[count++] = ax;
            y1 = top;
            y2 = bottom;
            return true;
        }
    };
    static int16_t edge(int32_t v) {
        v = (v + 128) >> 8;
        return int16_t(v < -32767 ? -32767 : v > 32767 ? 32767 : v);
    }
    void narrow(const srect16& to) {
        m_hidden = m_hidden || to.x2 < to.x1 || to.y2 < to.y1 || !m_area.intersects(to);
        if (!m_hidden) m_area = m_area.crop(to);
    }

    // the picture in use: at its size upright, and how it's turned
    size16 m_size;
    spoint16 m_location;
    rotation m_turned;
    srect16 m_shown;
    uint8_t m_opacity;
    const image_block* m_block;
    // a piece of it through a clip: what the rasterizer gives its rows to
    struct block_spans final {
        shape_renderer& owner;
        gfx_result cover(int x, int y, int len, const uint8_t* cov) { return owner.block_row(x, y, len, cov, 255); }
        gfx_result solid(int x, int y, int len, uint8_t a) { return owner.block_row(x, y, len, nullptr, a); }
    };
    gfx_result block_row(int x, int y, int len, const uint8_t* cov, uint32_t uniform) {
        const image_block& b = *m_block;
        const helpers::icon_walk w = helpers::icon_locate(m_turned, m_size.width, m_size.height, int32_t(x) - m_location.x, int32_t(y) - m_location.y);
        const uint8_t* s = b.data + ptrdiff_t(w.sy - b.bounds.y1) * ptrdiff_t(b.stride) + ptrdiff_t(w.sx - b.bounds.x1) * ptrdiff_t(b.format);
        const ptrdiff_t step = ptrdiff_t(w.dx) * ptrdiff_t(b.format) + ptrdiff_t(w.dy) * ptrdiff_t(b.stride);
        const unsigned g = b.format == pixel_format::gray8 ? 0 : 1;
        const bool alpha = b.format == pixel_format::rgba8888;
        const uint32_t all = helpers::div255(uint32_t(m_opacity) * uniform);
        while (len > 0) {
            const int n = len < GFX_PAINT_CHUNK ? len : GFX_PAINT_CHUNK;
            for (int i = 0; i < n; ++i, s += step) {
                m_px[i] = paint_rgba(s[0], s[g], s[g * 2], 255);
                uint32_t a = alpha ? helpers::div255(all * s[3]) : all;
                if (cov != nullptr) a = helpers::div255(a * cov[i]);
                m_al[i] = uint8_t(a);
            }
            const gfx_result r = m_draw.target.pixels(x, y, n, m_px, m_al);
            if (r != gfx_result::success) return r;
            x += n;
            len -= n;
            if (cov != nullptr) cov += n;
        }
        return gfx_result::success;
    }
    // where a pixel of the upright picture goes
    spoint16 turn(int32_t x, int32_t y) const {
        const int32_t w = m_size.width, h = m_size.height;
        if ((uint8_t(m_turned) & 4u) != 0) x = w - 1 - x;
        const unsigned q = uint8_t(m_turned) & 3u;
        const int32_t ox = q == 0 ? x : q == 1 ? h - 1 - y : q == 2 ? w - 1 - x : y, oy = q == 0 ? y : q == 1 ? x : q == 2 ? h - 1 - y : w - 1 - x;
        return spoint16(int16_t(ox + m_location.x), int16_t(oy + m_location.y));
    }
    gfx_result block(const image_block& b) override {
        const spoint16 p = turn(b.bounds.x1, b.bounds.y1), q = turn(b.bounds.x2, b.bounds.y2);
        srect16 area = srect16(p.x, p.y, q.x, q.y).normalize();
        if (!area.intersects(m_shown)) return gfx_result::success;
        area = area.crop(m_shown);
        m_block = &b;
        if (m_clip_shape != nullptr) {
            block_spans spans{*this};
            return helpers::raster_rasterize_core(*m_clip_shape, area, m_clip_rule, m_cache, helpers::make_raster_renderer(spans));
        }
        gfx_result r = gfx_result::success;
        for (int y = area.y1; y <= area.y2 && r == gfx_result::success; ++y) r = block_row(area.x1, y, area.x2 - area.x1 + 1, nullptr, 255);
        return r;
    }

    // false for one with nothing in the clip, which costs nothing more
    template <typename Edges>
    bool visible(const Edges& edges, srect16* out_area, helpers::raster_source_ref* out_shape) const {
        if (m_hidden || !edges.bounds(out_area)) return false;
        *out_area = out_area->normalize();
        if (!out_area->intersects(m_area)) return false;
        *out_area = out_area->crop(m_area);
        *out_shape = helpers::make_raster_source(edges);
        return true;
    }
    GFX_NOINLINE bool begin_fill(const geometry& shape, srect16* out_area, helpers::raster_source_ref* out_shape) {
        return visible(*new (helpers::place{&m_edges.fill}) fill_edges_type(lines_of(shape), m_x), out_area, out_shape);
    }
    GFX_NOINLINE bool begin_stroke(const geometry& shape, const stroke_style& style, srect16* out_area, helpers::raster_source_ref* out_shape) {
        stroke_style s = style;
        if (s.width.raw == 0) {
            // a pixel
            const uint32_t scale = m_x.max_scale(), w = scale == 0 ? 0 : (uint32_t(1) << 24) / scale;
            s.width.raw = w == 0 ? 1 : w > 0x3FFFFFu ? 0x3FFFFF : int32_t(w);
        }
        return visible(*new (helpers::place{&m_edges.line}) line_edges_type(stroke_edges<geometry::view_type>(lines_of(shape), helpers::stroke_params(s)), m_x), out_area, out_shape);
    }
    gfx_result draw(const helpers::raster_source_ref& shape, const srect16& area, fill_rule rule, const vector_paint& paint) {
        if (paint.linear != nullptr) return draw_gradient(shape, area, rule, *paint.linear);
        if (paint.radial != nullptr) return draw_gradient(shape, area, rule, *paint.radial);
        const uint8_t a = uint8_t(helpers::div255(uint32_t(paint.color.opacity8()) * m_draw.opacity));
        if (a == 0) return gfx_result::success;
        m_draw.target.color(paint.color.opacity8(a));
        return rasterize(shape, area, rule, helpers::make_raster_renderer(m_draw.target));
    }

   public:
    shape_renderer(const helpers::shapes_draw& draw, allocator& alloc)
        : m_draw(draw), m_place(draw.transform), m_x(draw.transform), m_own(alloc, 0, GFX_VECTOR_IMAGE_CACHE_SIZE), m_cache(draw.cache), m_px(), m_al(), m_spans(), m_mask(nullptr), m_edges(), m_clip_edges(), m_own_clip(),
          m_clip_shape(draw.clip_shape), m_clip_rule(draw.clip_rule), m_area(draw.clip), m_hidden(false), m_size(), m_location(), m_turned(rotation::none), m_shown(), m_opacity(255), m_block(nullptr) {
        // (a cache with nothing in it that can't grow is no cache)
        if (m_cache == nullptr || (m_cache->size() == 0 && !m_cache->can_grow())) m_cache = &m_own;
    }
    ~shape_renderer() = default;
    void transform(const matrix& value, unsigned doublings) override {
        using helpers::fx16_mul;
        const matrix& to = m_draw.transform;
        auto term = [&](int32_t u, int32_t v, int32_t p, int32_t q) {
            const int32_t w = fx16_mul(u, p) + fx16_mul(v, q);
            return doublings == 0 ? w : ((w >> (doublings - 1u)) + 1) >> 1;
        };
        const int32_t a = value.a.raw, b = value.b.raw, c = value.c.raw, d = value.d.raw, e = value.e.raw, f = value.f.raw;
        m_place = matrix::from_raw(term(a, b, to.a.raw, to.c.raw), term(a, b, to.b.raw, to.d.raw), term(c, d, to.a.raw, to.c.raw), term(c, d, to.b.raw, to.d.raw),
                                   fx16_mul(e, to.a.raw) + fx16_mul(f, to.c.raw) + to.e.raw, fx16_mul(e, to.b.raw) + fx16_mul(f, to.d.raw) + to.f.raw);
        m_x = helpers::raster_xform(m_place);
    }
    gfx_result clip(const geometry* shape, fill_rule rule) override {
        m_clip_shape = m_draw.clip_shape;
        m_clip_rule = m_draw.clip_rule;
        m_area = m_draw.clip;
        m_hidden = false;
        if (shape == nullptr) return gfx_result::success;
        const fill_edges_type& edges = *new (helpers::place{&m_clip_edges.shape}) fill_edges_type(lines_of(*shape), m_x);
        srect16 around;
        if (!edges.bounds(&around)) {
            m_hidden = true;
            return gfx_result::success;
        }
        box_finder found{{0, 0}, 0, 0, 0, true};
        edges.edges(found);
        if (found.box && found.count == 2) {
            const int16_t a = edge(found.x[0]), b = edge(found.x[1]);
            narrow(srect16(a < b ? a : b, edge(found.y1), int16_t((a < b ? b : a) - 1), int16_t(edge(found.y2) - 1)));
            return gfx_result::success;
        }
        if (m_clip_shape != nullptr) return gfx_result::not_supported;
        narrow(around.normalize());
        m_own_clip = helpers::make_raster_source(edges);
        m_clip_shape = &m_own_clip;
        m_clip_rule = rule;
        return gfx_result::success;
    }
    gfx_result picture(const vector_picture& picture, const coord_rect& part, uint8_t opacity) override {
        const coord_point from(part.x1, part.y1), to(part.x2, part.y2);
        const size16 whole = picture.dimensions();
        m_opacity = uint8_t(helpers::div255(uint32_t(opacity) * m_draw.opacity));
        if (m_hidden || whole.width == 0 || whole.height == 0 || m_opacity == 0) return gfx_result::success;
        int32_t corners[4];
        m_x.map(0, 0, &corners[0], &corners[1]);
        m_x.map(int32_t(whole.width) * 256, int32_t(whole.height) * 256, &corners[2], &corners[3]);
        srect16 bounds;
        bool exact;
        if (!helpers::image_upright(whole, m_place, corners, &bounds, &m_turned, &exact)) {
            return picture.draw_through(helpers::picture_draw{m_draw.target, m_place, from, to, m_area, m_clip_shape, m_clip_rule, m_opacity, m_cache});
        }
        if (!bounds.intersects(m_area)) return gfx_result::success;
        m_shown = bounds.crop(m_area);
        // (the part that shows, by its own corners)
        m_x.map(from.x.raw, from.y.raw, &corners[0], &corners[1]);
        m_x.map(to.x.raw, to.y.raw, &corners[2], &corners[3]);
        const int left = corners[0] < corners[2] ? 0 : 2, top = corners[1] < corners[3] ? 1 : 3;
        const srect16 shows(edge(corners[left]), edge(corners[top]), int16_t(edge(corners[2 - left]) - 1), int16_t(edge(corners[4 - top]) - 1));
        if (shows.x2 < shows.x1 || shows.y2 < shows.y1 || !m_shown.intersects(shows)) return gfx_result::success;
        m_shown = m_shown.crop(shows);
        const uint16_t w = uint16_t(bounds.x2 - bounds.x1 + 1), h = uint16_t(bounds.y2 - bounds.y1 + 1);
        m_size = (uint8_t(m_turned) & 1u) != 0 ? size16(h, w) : size16(w, h);
        m_location = spoint16(bounds.x1, bounds.y1);
        const helpers::icon_walk a = helpers::icon_locate(m_turned, m_size.width, m_size.height, int32_t(m_shown.x1) - bounds.x1, int32_t(m_shown.y1) - bounds.y1);
        const helpers::icon_walk b = helpers::icon_locate(m_turned, m_size.width, m_size.height, int32_t(m_shown.x2) - bounds.x1, int32_t(m_shown.y2) - bounds.y1);
        return picture.render(m_size, rect16(uint16_t(a.sx), uint16_t(a.sy), uint16_t(b.sx), uint16_t(b.sy)).normalize(), *this);
    }
    gfx_result mask(vector_mask& mask, const vector_paint& paint) override {
        srect16 area(0, 0, -1, -1);
        if (m_hidden) return gfx_result::success;
        gfx_result r = mask.place(m_place, &area);
        if (r != gfx_result::success || area.x2 < area.x1 || area.y2 < area.y1 || !area.intersects(m_area)) return r;
        m_mask = &mask;
        r = draw(helpers::raster_source_ref{}, area.crop(m_area), fill_rule::non_zero, paint);
        m_mask = nullptr;
        return r;
    }
    gfx_result fill(const geometry& shape, const vector_paint& paint, fill_rule rule) override {
        srect16 area;
        helpers::raster_source_ref edges;
        return begin_fill(shape, &area, &edges) ? draw(edges, area, rule, paint) : gfx_result::success;
    }
    gfx_result stroke(const geometry& shape, const vector_paint& paint, const stroke_style& style) override {
        srect16 area;
        helpers::raster_source_ref edges;
        return begin_stroke(shape, style, &area, &edges) ? draw(edges, area, fill_rule::non_zero, paint) : gfx_result::success;
    }
};
}  // namespace

gfx_result vector_image::draw_shapes(const helpers::shapes_draw& draw) const {
    helpers::shapes_draw d = draw;
    const unsigned doublings = m_decoder->doublings();
    if (doublings != 0) d.transform = matrix::from_raw(65536 >> doublings, 0, 0, 65536 >> doublings, 0, 0) * d.transform;
    void* const memory = m_alloc->allocate(m_alloc->state, sizeof(shape_renderer), alignof(shape_renderer));
    if (memory == nullptr) return gfx_result::out_of_memory;
    shape_renderer& r = *new (helpers::place{memory}) shape_renderer(d, *m_alloc);
    const gfx_result result = m_decoder->decode(r);
    r.~shape_renderer();
    m_alloc->deallocate(m_alloc->state, memory, sizeof(shape_renderer));
    return result;
}
}  // namespace gfx
