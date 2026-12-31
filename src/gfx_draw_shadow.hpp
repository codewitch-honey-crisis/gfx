#ifndef GFX_DRAW_SHADOW_HPP
#define GFX_DRAW_SHADOW_HPP
/// @file gfx_draw_shadow.hpp
/// Soft shadows for the anti-aliased draws: draw::shadow(). A shadow is a call
/// of its own, drawn before the shape it belongs to (an inset one, after it):
///
///   const shadow_style soft({0, 4}, 12);
///   draw::shadow(dst, bounds, rgba_pixel<32>(0, 0, 0, 96), 8, soft, cache);
///   draw::filled_rounded_rectangle(dst, bounds, face, 8, cache);
///
/// The look is CSS's box-shadow (for LVGL's, see shadow_style::like_lvgl()): a Gaussian whose standard deviation is half
/// the blur, as the three box filters browsers use for it, so it reaches 1.5
/// times the blur past the shape. The paint is any paint; its alpha is how
/// strong the shadow is.
///
/// Two ways to work it out:
/// - Rectangles, rounded rectangles and ellipses have a closed form. A row of
///   the shadow is a sum of ramps, one per slice of the corners it can see, so
///   there is no mask and no blur. It is worked out at nodes up to an eighth of
///   the blur apart and interpolated, two rows of nodes at a time, so a bigger
///   blur costs no more memory and a strip of the screen costs its share. The
///   straight sides are flat runs.
/// - Any other edge source (a polygon, a geometry, a stroke, text, a shape
///   through transform()) is rasterized into a small mask whose cells are
///   a quarter of the blur across, blurred there, and drawn enlarged. A bigger
///   blur makes a smaller mask. It is worked out in tiles that fit the memory
///   there is; the pixels are the same however many there are.
///
/// Both work without a cache, in a GFX_SHADOW_STACK_SIZE stack buffer.
#include "gfx_draw_paint.hpp"
#include "gfx_draw_shapes.hpp"
#include "gfx_edges.hpp"

/// @brief The stack buffer draw::shadow() keeps its row or its mask in when it has
/// no cache, in bytes (at least 256).
#ifndef GFX_SHADOW_STACK_SIZE
#define GFX_SHADOW_STACK_SIZE 512
#endif
/// @brief The most of a draw cache that draw::shadow() takes for a mask, in bytes.
/// Bigger shadows are worked out in tiles of this size.
#ifndef GFX_SHADOW_MASK_SIZE
#define GFX_SHADOW_MASK_SIZE 8192
#endif

namespace gfx {
/// @brief Where a shadow stops at the shape that casts it.
enum struct shadow_edge : uint8_t {
    /// @brief The shadow runs on under the shape's edge pixels and skips the ones the
    /// shape covers. The fast one, and right for an opaque shape: its smooth
    /// edge blends into the shadow. A translucent shape shows a line of shadow
    /// through its edge.
    under,
    /// @brief The shadow is cut out along the shape's edge, as CSS does: it takes the
    /// coverage the shape leaves. For translucent shapes. Under an opaque one,
    /// the background shows a little in the edge pixels.
    cutout,
    /// @brief It doesn't: the shadow is drawn whole, under the shape as well, as an HTML canvas
    /// draws one. A translucent shape is darker for it. Beneath an opaque one it looks
    /// the same as under, and takes longer.
    whole
};

/// @brief How a shadow looks. The names are those of CSS's box-shadow.
struct shadow_style {
    /// @brief How far the shadow is moved from the shape.
    coord_point offset;
    /// @brief The blur (0 or less: a hard edge). It fades over about twice this.
    coord blur;
    /// @brief How much bigger than the shape the shadow is on every side (inset: how
    /// much smaller the lit area is). Rectangles, rounded rectangles and
    /// ellipses only; other shapes give gfx_result::not_supported unless it's 0.
    coord spread;
    /// @brief Where the shadow stops at the shape. Inset shadows don't use it.
    shadow_edge edge;
    /// @brief True for a shadow cast into the shape by its edge (a pressed button, a
    /// text field). Draw it after the shape.
    bool inset;
    /// @brief How the shape's overlapping and self-intersecting areas are decided.
    fill_rule rule;

    /// @brief A shadow 2 pixels down with a blur of 6.
    constexpr shadow_style() : shadow_style(coord_point(0, 2), 6) {}
    /// @brief A shadow. Everything takes integers, math::fixed values and floats.
    /// @param offset how far the shadow is moved from the shape
    /// @param blur the blur
    /// @param spread how much bigger than the shape the shadow is on every side
    /// @param edge where it stops at the shape
    constexpr explicit shadow_style(coord_point offset, coord blur, coord spread = coord(), shadow_edge edge = shadow_edge::under)
        : offset(offset), blur(blur), spread(spread), edge(edge), inset(false), rule(fill_rule::non_zero) {}
    /// @brief A shadow that looks like one of LVGL's. They're the same thing as CSS's, but
    /// for the blur: LVGL's shadow_width is about how far the shadow takes to fade from one side
    /// to the other, and spreads half inside the shape and half outside, so the same number
    /// is a much softer shadow in CSS. A blur of 5/16 of it is the closest, over the usual widths.
    /// @param shadow_width LVGL's shadow_width
    /// @param offset LVGL's shadow_offset_x and shadow_offset_y
    /// @param spread LVGL's shadow_spread
    /// @param opaque whether the shape is opaque. LVGL cuts the shadow out if it isn't (a pixel inside
    ///   the edge, where this cuts along it)
    /// @return the style
    static constexpr shadow_style like_lvgl(coord shadow_width, coord_point offset = coord_point(), coord spread = coord(), bool opaque = true) {
        return shadow_style(offset, coord(fixed24_8::from_raw(shadow_width.raw * 5 / 16)), spread, opaque ? shadow_edge::under : shadow_edge::cutout);
    }
    /// @brief A copy of this cast into the shape rather than out of it.
    /// @return the inset style
    constexpr shadow_style as_inset() const {
        shadow_style r = *this;
        r.inset = true;
        return r;
    }
};

namespace helpers {
// true for one that is a box with round corners
template <typename T, typename = void>
struct has_round_box {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool has_round_box_v = has_round_box<T>::value;
template <typename T>
struct has_round_box<T, void_t<decltype(declval_helper<const T&>().round_box())>> {
    static constexpr bool value = true;
};
// the blur used, 24.8: from 0 to 1024 pixels
constexpr int32_t shadow_blur(const shadow_style& s) { return s.blur.raw < 0 ? 0 : s.blur.raw > 262144 ? 262144 : s.blur.raw; }

// the least memory a shadow can be drawn in, in bytes
constexpr size_t shadow_least = 256;
// Memory for the draw: held in the cache while there's room, or the caller's
// stack buffer. A cache's memory moves when it grows, so ask each time.
class shadow_memory final {
    draw_cache* m_cache;
    uint8_t* m_stack;
    size_t m_at, m_size;

   public:
    // least is what makes the cache worth using rather than the stack
    shadow_memory(draw_cache* cache, size_t want, size_t least, uint8_t* stack, size_t stack_size);
    ~shadow_memory() {
        if (m_cache != nullptr) m_cache->release_to(m_at);
    }
    shadow_memory(const shadow_memory&) = delete;
    shadow_memory& operator=(const shadow_memory&) = delete;
    uint8_t* data() const { return m_cache != nullptr ? static_cast<uint8_t*>(m_cache->front()) + m_at : m_stack; }
    size_t size() const { return m_size; }
};

// A shadow's alpha, worked out a row at a time: set row(y), then run(x, xe)
// gives the alpha from x on: *cov is null for one value (*a) through the pixel
// returned, or an alpha per pixel.

// A blurred box with round corners. Its alpha is worked out at nodes 1, 2, 4...
// pixels apart (at most an eighth of the blur) and interpolated: a shadow has
// no detail finer than that. A node is placed by its depth inside the nearest
// side and the nearest of top and bottom, so one quarter does for all four,
// and only the two rows of nodes around the current row are kept.
class shadow_box_field final {
    static constexpr int k_slices = 12;  // slices kept; past this they're worked out as needed
    static constexpr int k_none = -1;
    raster_round_box m_b;
    int32_t m_half;    // half the kernel's reach, 24.8
    uint32_t m_scale;  // kernel table steps per 24.8 unit, Q24
    int m_shift;       // nodes are 1 << m_shift apart, 24.8
    int32_t m_first;   // node k is at depth k * spacing - m_first
    int m_n;           // slices per corner
    int32_t m_da;      // the angle of one, Q16 degrees
    int32_t m_t[k_slices + 1], m_i[k_slices + 1];
    int m_ax1, m_ax2, m_cx1, m_cx2, m_ay1, m_ay2;  // the left and right ramps' columns, and the rows
    const shadow_memory* m_mem;
    int m_nodes, m_cap;  // the nodes across a ramp, and how many the memory holds
    int m_at;            // the first node held
    int m_j[2];          // the rows of nodes held
    int m_row;           // the upper of the two the current row lies between
    uint32_t m_fy;       // and how far below it, of 256
    uint8_t m_flip, m_mid;
    int m_line, m_ramps;  // where in the memory the finished ramps and the slices' ramps are (0: no room)
    bool m_mixed;         // the current row's nodes are worked out
    bool m_lined;         // and its finished ramps
    bool m_ramped;        // the slices' ramps are worked out
    bool m_empty, m_blank;
    uint8_t m_buf[64];

    int32_t before(int32_t d) const;
    void vertex(int k, int32_t* t, int32_t* i) const;
    void arc_vertex(int k, int32_t* t, int32_t* i) const;
    void add_edge(int32_t* acc, int n, int32_t edge, int32_t mass) const;
    void add_corner(int32_t* acc, int n, int32_t depth) const;
    void add_slice(int32_t* acc, int n, int32_t in, int32_t mass) const;
    void nodes(int j);
    void hold(int node);
    void line(bool left, int x, int n, uint8_t* out_coverage);

   public:
    // inset: the alpha of what's outside the box
    shadow_box_field(const raster_round_box& box, const shadow_style& style);
    void memory(const shadow_memory* mem);
    size_t want() const;  // bytes to keep everything worth keeping
    // the pixels with any shadow (not inset); false when there are none
    bool bounds(srect16* out_bounds) const;
    void row(int y);
    int run(int x, int xe, uint8_t* a, const uint8_t** cov);
};

// a tile of a blurred mask, in cells of a quarter of the blur (a pixel or so at least)
class shadow_mask_field final {
    int m_w;           // the box filters' width in cells, 1 to 4
    uint32_t m_inv;    // cells per pixel, 16.16
    int32_t m_ox, m_oy;
    const shadow_memory* m_mem;
    int m_x0, m_cols, m_rows, m_stride;
    uint32_t m_cx, m_cy;  // where the tile's first pixel lies among its blurred cells, 16.16
    int m_y0;
    const uint8_t* m_r0;
    const uint8_t* m_r1;
    uint32_t m_fy;
    uint8_t m_flip;
    uint8_t m_buf[64];

    int margin() const { return 3 * (m_w - 1) + 3; }

   public:
    explicit shadow_mask_field(const shadow_style& style);
    void memory(const shadow_memory* mem) { m_mem = mem; }
    // how far the shadow reaches past the moved shape, in pixels
    int reach() const;
    size_t want(int w, int h) const;
    // the biggest tile the memory holds, at most w by h pixels
    void tile(int w, int h, int* tw, int* th) const;
    // starts a tile: the shape's transform into cells, and the cells' area
    raster_xform begin(const srect16& tile, srect16* cells);
    void blur();
    // the mask is a renderer for the shape
    gfx_result cover(int x, int y, int len, const uint8_t* cov);
    gfx_result solid(int x, int y, int len, uint8_t a);
    void row(int y);
    int run(int x, int xe, uint8_t* a, const uint8_t** cov);
};

// passes a renderer the drawn coverage times the shadow's alpha
template <typename Field>
class shadow_renderer final {
    Field& m_field;
    raster_renderer_ref m_inner;
    int m_y;
    bool m_any;

   public:
    shadow_renderer(Field& field, const raster_renderer_ref& inner) : m_field(field), m_inner(inner), m_y(0), m_any(false) {}
    gfx_result cover(int x, int y, int len, const uint8_t* cov) { return span(x, y, len, cov, 255); }
    gfx_result solid(int x, int y, int len, uint8_t a) { return span(x, y, len, nullptr, a); }
    gfx_result span(int x, int y, int len, const uint8_t* cov, uint32_t a) {
        if (!m_any || y != m_y) {
            m_any = true;
            m_y = y;
            m_field.row(y);
        }
        const int xe = x + len - 1;
        while (x <= xe) {
            uint8_t v;
            const uint8_t* f;
            const int e = m_field.run(x, xe, &v, &f);
            const int n = e - x + 1;
            gfx_result r = gfx_result::success;
            if (cov == nullptr && f == nullptr) {
                const uint32_t t = a == 255 ? v : div255(a * v);
                if (t != 0) r = m_inner.solid(x, y, n, uint8_t(t));
            } else if (cov == nullptr && a == 255) {
                r = m_inner.cover(x, y, n, f);
            } else if (f == nullptr && v == 255) {
                r = m_inner.cover(x, y, n, cov);
            } else if (f != nullptr || v != 0) {
                uint8_t t[32];
                for (int i = 0; i < n && r == gfx_result::success; i += int(sizeof(t))) {
                    const int m = n - i < int(sizeof(t)) ? n - i : int(sizeof(t));
                    for (int j = 0; j < m; ++j) t[j] = uint8_t(div255((cov != nullptr ? cov[i + j] : a) * (f != nullptr ? f[i + j] : v)));
                    r = m_inner.cover(x + i, y, m, t);
                }
            }
            if (r != gfx_result::success) return r;
            x = e + 1;
            if (cov != nullptr) cov += n;
        }
        return gfx_result::success;
    }
};

// a box with round corners as an edge source
class round_box_edges final {
    raster_round_box m_b;

   public:
    explicit round_box_edges(const raster_round_box& box) : m_b(box) {}
    bool bounds(srect16* out_bounds) const {
        *out_bounds = srect16(coord_pixel(m_b.x1), coord_pixel(m_b.y1), coord_pixel(m_b.x2 - 1), coord_pixel(m_b.y2 - 1));
        return m_b.x2 > m_b.x1 && m_b.y2 > m_b.y1;
    }
    template <typename Sink>
    void edges(Sink& sink) const {
        const int32_t r = m_b.rx > m_b.ry ? m_b.rx : m_b.ry;
        raster_emit_rounded_rectangle(sink, m_b.x1, m_b.y1, m_b.x2, m_b.y2, m_b.rx, m_b.ry, raster_quarter_steps(r >> raster_shift));
    }
};
// the box a box's shadow is the blur of
raster_round_box shadow_cast(const raster_round_box& box, const shadow_style& style);
// The shadow around a box, stopping under its edge pixels, over area: rows
// straight from the field, with no rasterizer.
gfx_result shadow_box_rows(shadow_box_field& field, const raster_round_box& box, const srect16& area, const raster_renderer_ref& rn);

// draws a field over area through the shape (inset) or around it, and
// through the caller's clip shape if there is one
template <typename Field>
gfx_result shadow_compose(Field& field, const raster_source_ref& shape, const shadow_style& style, const srect16& area, const raster_source_ref* clip,
                          fill_rule clip_rule, draw_cache* cache, const raster_renderer_ref& inner) {
    shadow_renderer<Field> sr(field, inner);
    const raster_renderer_ref rr = make_raster_renderer(sr);
    if (style.inset) {
        if (clip != nullptr) return raster_rasterize_clipped_core(shape, style.rule, *clip, clip_rule, area, cache, rr, raster_clip_side::inside);
        return raster_rasterize_core(shape, area, style.rule, cache, rr);
    }
    if (style.edge == shadow_edge::whole) {
        if (clip != nullptr) return raster_rasterize_core(*clip, area, clip_rule, cache, rr);
        const rounded_rectangle_edges all(area, corner_radii());
        return raster_rasterize_core(make_raster_source(all), area, fill_rule::non_zero, cache, rr);
    }
    const raster_clip_side side = style.edge == shadow_edge::cutout ? raster_clip_side::outside : raster_clip_side::not_covered;
    if (clip != nullptr) return raster_rasterize_clipped_core(*clip, clip_rule, shape, style.rule, area, cache, rr, side);
    const rounded_rectangle_edges all(area, corner_radii());
    return raster_rasterize_clipped_core(make_raster_source(all), fill_rule::non_zero, shape, style.rule, area, cache, rr, side);
}

// the pixels a box's shadow can touch; false for none (not a template, so the
// field isn't in the frame of the draw)
bool shadow_box_bounds(const raster_round_box& box, const shadow_style& style, srect16* out_bounds);
template <typename Source>
gfx_result shadow_area(const Source& source, const shadow_style& style, srect16* out_bounds, bool* any) {
    *any = false;
    if constexpr (has_round_box_v<Source>) {
        if (!style.inset) {
            *any = shadow_box_bounds(source.round_box(), style, out_bounds);
            return gfx_result::success;
        }
    } else if (style.spread.raw != 0) {
        return gfx_result::not_supported;
    }
    if (!source.bounds(out_bounds)) return gfx_result::success;
    *out_bounds = out_bounds->normalize();
    *any = true;
    if (style.inset) return gfx_result::success;
    const int32_t n = shadow_mask_field(style).reach();
    const int32_t dx = style.offset.x.raw, dy = style.offset.y.raw;
    // in pixels, saturated
    *out_bounds = srect16(coord_pixel((out_bounds->x1 - n) * raster_one + dx), coord_pixel((out_bounds->y1 - n) * raster_one + dy),
                   coord_pixel((out_bounds->x2 + n) * raster_one + dx + 255), coord_pixel((out_bounds->y2 + n) * raster_one + dy + 255));
    return gfx_result::success;
}

// What a shadow is drawn with, whatever casts it.
struct shadow_job final {
    const raster_source_ref& shape;  // where it stops
    const shadow_style& style;
    srect16 area;
    const raster_source_ref* clip;
    fill_rule clip_rule;
    draw_cache* cache;
    const raster_renderer_ref& inner;
    // the caller's stack buffer, or null when the cache has room for the row or the
    // mask (at least shadow_least bytes)
    uint8_t* stack;
    size_t stack_size;
    bool starved;  // set, with nothing drawn, when there was less memory than that after all
    bool enough(const shadow_memory& mem) {
        starved = mem.size() < shadow_least;
        return !starved;
    }
};
// the shadow of cast (moved by offset already in style), stopping at shape, by way of a mask
template <typename Cast>
GFX_NOINLINE gfx_result shadow_masked(const Cast& cast, const shadow_style& style, shadow_job& job) {
    shadow_mask_field field(style);
    const srect16& area = job.area;
    const int w = area.x2 - area.x1 + 1, h = area.y2 - area.y1 + 1;
    const size_t want = field.want(w, h) < shadow_least ? size_t(shadow_least) : field.want(w, h);
    const shadow_memory mem(want > job.stack_size ? job.cache : nullptr, want, job.stack_size < shadow_least ? size_t(shadow_least) : job.stack_size + 1, job.stack, job.stack_size);
    if (!job.enough(mem)) return gfx_result::out_of_memory;
    field.memory(&mem);
    const transformed_source_ref<Cast> ref(cast);
    int tw, th;
    field.tile(w, h, &tw, &th);
    for (int32_t y = area.y1; y <= area.y2; y += th) {
        for (int32_t x = area.x1; x <= area.x2; x += tw) {
            const srect16 tile(int16_t(x), int16_t(y), int16_t(x + tw - 1 < area.x2 ? x + tw - 1 : area.x2), int16_t(y + th - 1 < area.y2 ? y + th - 1 : area.y2));
            srect16 cells;
            const raster_xform m = field.begin(tile, &cells);
            gfx_result r = rasterize(transformed_edges<transformed_source_ref<Cast>, raster_xform>(ref, m), style.rule, cells, job.cache, field);
            if (r != gfx_result::success) return r;
            field.blur();
            r = shadow_compose(field, job.shape, style, tile, job.clip, job.clip_rule, job.cache, job.inner);
            if (r != gfx_result::success) return r;
        }
    }
    return gfx_result::success;
}
// the shadow of a box with round corners
gfx_result shadow_boxed(const raster_round_box& box, shadow_job& job);
// any shape's shadow, in the job's memory
template <typename Source>
gfx_result shadow_run(const Source& source, shadow_job& job) {
    if constexpr (has_round_box_v<Source>) {
        return shadow_boxed(source.round_box(), job);
    } else {
        return shadow_masked(source, job.style, job);
    }
}
template <typename Source>
GFX_NOINLINE gfx_result shadow_on_stack(const Source& source, shadow_job& job) {
    alignas(max_align) uint8_t stack[GFX_SHADOW_STACK_SIZE];
    static_assert(sizeof(stack) >= shadow_least, "GFX_SHADOW_STACK_SIZE must be at least 256");
    job.stack = stack;
    job.stack_size = sizeof(stack);
    return shadow_run(source, job);
}

template <typename Destination, typename Source, typename Paint, typename Clip>
gfx_result shadow_draw(Destination& destination, const Source& source, Paint paint, const shadow_style& style, draw_cache* cache, const Clip& clip) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    gfx_result status = source_status(source);
    if (status == gfx_result::success) status = clip_status(clip);
    if (status != gfx_result::success) return status;
    srect16 area;
    bool any;
    const gfx_result ar = shadow_area(source, style, &area, &any);
    if (ar != gfx_result::success || !any) return ar;
    const srect16* rect;
    raster_source_ref clip_ref{};
    const raster_source_ref* clip_src = nullptr;
    fill_rule clip_rule = fill_rule::non_zero;
    if constexpr (is_shape_clip_v<Clip>) {
        srect16 cb;
        if (!clip.shape.bounds(&cb)) return gfx_result::success;
        cb = cb.normalize();
        if (!area.intersects(cb)) return gfx_result::success;
        area = area.crop(cb);
        rect = clip.rect_ptr();
        clip_ref = make_raster_source(clip.shape);
        clip_src = &clip_ref;
        clip_rule = clip.rule;
    } else {
        rect = clip_rect(clip);
    }
    span_renderer_t<Destination, Paint> rn(destination, paint, rect, identity_matrix(), cache);
    if (!rn.visible() || !area.intersects(rn.clip())) return gfx_result::success;
    const raster_source_ref shape = make_raster_source(source);
    const raster_renderer_ref inner = make_raster_renderer(rn);
    shadow_job job{shape, style, area.crop(rn.clip()), clip_src, clip_rule, cache, inner, nullptr, 0, false};
    if (cache != nullptr) {
        // with room in the cache for its part and the rasterizer's, nothing's on the stack
        constexpr size_t room = 2u * GFX_SHADOW_STACK_SIZE;
        (void)cache->reserve(room);
        if (cache->size() >= room) {
            const gfx_result r = shadow_run(source, job);
            if (!job.starved) return r;
        }
    }
    return shadow_on_stack(source, job);
}
}  // namespace helpers

namespace draw {
/// @brief Draws the shadow of any shape, anti-aliased (see gfx_draw_shadow.hpp).
/// Draw it before the shape, or after it when it's inset. ellipse_edges and
/// rounded_rectangle_edges take the fast way; for a turned or scaled shape
/// pass transform(shape, m).
/// @param destination the draw destination
/// @param shape the edge source that casts it: anything draw::rasterize() takes
/// @param paint a color in any pixel type (usually translucent), or a paint
/// @param style the offset, blur and so on
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw (not_supported for a spread on a shape that isn't a box or an ellipse)
template <typename Destination, typename Source, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_edge_source_v<Source> && helpers::is_draw_clip_v<Clip>, gfx_result> shadow(Destination& destination, const Source& shape,
                                                                                                                Paint paint, const shadow_style& style,
                                                                                                                const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::shadow_draw(destination, shape, paint, style, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief shadow() with a draw cache: scratch memory so big shapes and gradients draw faster.
/// @param destination the draw destination
/// @param shape the edge source that casts it: anything draw::rasterize() takes
/// @param paint a color in any pixel type (usually translucent), or a paint
/// @param style the offset, blur and so on
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw (not_supported for a spread on a shape that isn't a box or an ellipse)
template <typename Destination, typename Source, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_edge_source_v<Source> && helpers::is_draw_clip_v<Clip>, gfx_result> shadow(Destination& destination, const Source& shape,
                                                                                                                Paint paint, const shadow_style& style,
                                                                                                                draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::shadow_draw(destination, shape, paint, style, &cache, helpers::clip_arg(clip));
}
/// @brief Draws the shadow of a rectangle, as filled_rectangle() would draw it.
/// @param destination the draw destination
/// @param bounds the shape's rectangle (inclusive; corners in any order)
/// @param paint a color in any pixel type (usually translucent), or a paint
/// @param style the offset, blur and so on
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> shadow(Destination& destination, const coord_rect& bounds, Paint paint, const shadow_style& style,
                                                                       const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::shadow_draw(destination, rounded_rectangle_edges(bounds, corner_radii()), paint, style, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief The shadow of a rectangle, with a draw cache.
/// @param destination the draw destination
/// @param bounds the shape's rectangle (inclusive; corners in any order)
/// @param paint a color in any pixel type (usually translucent), or a paint
/// @param style the offset, blur and so on
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> shadow(Destination& destination, const coord_rect& bounds, Paint paint, const shadow_style& style,
                                                                       draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::shadow_draw(destination, rounded_rectangle_edges(bounds, corner_radii()), paint, style, &cache, helpers::clip_arg(clip));
}
/// @brief Draws the shadow of a rounded rectangle, as filled_rounded_rectangle()
/// would draw it. A spread grows the corners with the box, as CSS does; square
/// ones stay square.
/// @param destination the draw destination
/// @param bounds the shape's rectangle (inclusive; corners in any order)
/// @param paint a color in any pixel type (usually translucent), or a paint
/// @param radii the corner radii in pixels: one, or a horizontal and a vertical
/// @param style the offset, blur and so on
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> shadow(Destination& destination, const coord_rect& bounds, Paint paint, corner_radii radii,
                                                                       const shadow_style& style, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::shadow_draw(destination, rounded_rectangle_edges(bounds, radii), paint, style, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief The shadow of a rounded rectangle, with a draw cache.
/// @param destination the draw destination
/// @param bounds the shape's rectangle (inclusive; corners in any order)
/// @param paint a color in any pixel type (usually translucent), or a paint
/// @param radii the corner radii in pixels: one, or a horizontal and a vertical
/// @param style the offset, blur and so on
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> shadow(Destination& destination, const coord_rect& bounds, Paint paint, corner_radii radii,
                                                                       const shadow_style& style, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::shadow_draw(destination, rounded_rectangle_edges(bounds, radii), paint, style, &cache, helpers::clip_arg(clip));
}
}  // namespace draw
/// @brief What to redraw when a shape's shadow changes: the rectangle around every pixel
/// that draw::shadow() can change for this shape and style. It allows for the offset, the
/// blur and the spread.
///
/// It's of the shadow alone. When the shape moves too, redraw the shape's own rectangle as
/// well, for where it was and where it is now. (An inset shadow stays inside its shape.)
/// @param shape the edge source that casts it
/// @param style the offset, blur and so on
/// @param out_rect receives the rectangle
/// @return false when there is nothing to draw
template <typename Source>
helpers::enable_if_t<helpers::is_edge_source_v<Source>, bool> shadow_dirty_rect(const Source& shape, const shadow_style& style, srect16* out_rect) {
    bool any;
    return helpers::shadow_area(shape, style, out_rect, &any) == gfx_result::success && any;
}
/// @brief What to redraw when a rectangle's shadow changes. Round corners make no difference.
/// @param bounds the shape's rectangle (inclusive; corners in any order)
/// @param style the offset, blur and so on
/// @param out_rect receives the rectangle
/// @return false when there is nothing to draw
inline bool shadow_dirty_rect(const coord_rect& bounds, const shadow_style& style, srect16* out_rect) {
    return shadow_dirty_rect(rounded_rectangle_edges(bounds, corner_radii()), style, out_rect);
}
}  // namespace gfx
#endif  // GFX_DRAW_SHADOW_HPP
